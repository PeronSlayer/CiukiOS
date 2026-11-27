"""Real NetSurf rendering of CHM resources through the hosted-view protocol.

Build the isolated host browser first; this test never builds a browser or
an OS image. The fixture service uses the complete libmspack CHM decoder.
This is engine/protocol evidence, not guest HWND or Wine ITSS qualification.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import array
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import threading
import unittest
import urllib.parse
import zlib

ROOT=Path(__file__).resolve().parents[4]
BROWSER=ROOT/'build/external/netsurf-host'

def setUpModule():
    """fx-redsc: hold the shared NetSurf host-folder lock (sdk/netsurf/build.py,
    fx-redsb) for the whole module. Without it a parallel module's cache-miss
    rebuild deleted build/external/netsurf-host while this one linked against
    it (hostfull6 2026-11-23: missing prefix/lib/libbearssl.a)."""
    import importlib.util
    spec=importlib.util.spec_from_file_location('help_render_netsurf',ROOT/'sdk/netsurf/build.py')
    recipe=importlib.util.module_from_spec(spec);spec.loader.exec_module(recipe)
    recipe.build(host=True)

MAGIC=0x48575031


def png():
    def chunk(kind,data):
        return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data))
    return b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',1,1,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(b'\0\xff\0\0'))+chunk(b'IEND',b'')


class HelpRenderTests(unittest.TestCase):
    def test_chm_css_images_and_binary_index(self):
        from tests.host.desktop.help_fixtures import chm
        from tests.host.win32.wine.help_fixtures import binary_index, binary_members
        binary=BROWSER/'stage/Programs/netsurf'
        self.assertTrue(binary.is_file(),'build the host help browser first')
        parent=ROOT/'build/host/win32';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='help-render-',dir=parent) as directory:
            out=Path(directory);helper=out/'extract'
            decoder=ROOT/'sdk/win32/lz32/mspack'
            subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra',
                            '-DHAVE_INTTYPES_H=1','-DSIZEOF_OFF_T=8','-I'+str(decoder),
                            str(Path(__file__).with_name('chm_extract_fixture.c')),
                            str(decoder/'chmd.c'),str(decoder/'lzxd.c'),'-o',str(helper)],check=True)
            html=(b'<html><head><title>Hosted CHM acceptance</title><link rel="stylesheet" href="/styles/main.css"></head>'
                  b'<body><div id="panel">CHM layout</div><img id="probe" src="/pictures/probe.png">'
                  b'<a href="sub/second.htm">Destination</a></body></html>')
            members={'/first.htm':html,'/styles/main.css':b'@import "nested/base.css";html,body{margin:0;padding:0;background:#123456}#panel{width:128px;height:64px;background:#aabbcc}',
                     '/styles/nested/base.css':b'#probe{position:absolute;left:32px;top:100px;width:16px;height:16px}',
                     '/pictures/probe.png':png(),**binary_members()}
            fixture=out/'authored.chm';fixture.write_bytes(chm(extras=members))
            self.assertEqual(subprocess.check_output([helper,fixture,'/$WWKeywordLinks/BTree']),binary_index())
            for name,data in members.items():
                self.assertEqual(subprocess.check_output([helper,fixture,name]),data)
            # Genuine CHM/LZX storage also passes the same open decoder.
            compressed=out/'compressed.chm';compressed.write_bytes(chm(compressed=True,extras=members))
            self.assertEqual(subprocess.check_output([helper,compressed,'/first.htm']),html)
            server,client=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
            server.settimeout(.2)
            stop=threading.Event();errors=[];requested=[]
            def serve():
                token=0;pending=bytearray();total=0
                try:
                    while not stop.is_set():
                        try: raw=server.recv(288)
                        except socket.timeout: continue
                        if not raw: break
                        self.assertEqual(len(raw),288)
                        length,count=struct.unpack_from('<II',raw)
                        self.assertEqual(count,0)
                        magic,op,request,want,offset=struct.unpack_from('<5I',raw,32)
                        self.assertEqual((magic,op),(MAGIC,1))
                        if not offset: token=request;pending=bytearray();total=want
                        self.assertEqual((request,want,offset),(token,total,len(pending)))
                        pending+=raw[52:32+length]
                        if len(pending)!=total: continue
                        url=pending[:-1].decode('utf-8');self.assertEqual(pending[-1],0)
                        name=urllib.parse.unquote(url.split('::',1)[1].split('#',1)[0].split('?',1)[0])
                        requested.append(name)
                        extracted=subprocess.run([helper,compressed,name],capture_output=True,timeout=10)
                        data=extracted.stdout if not extracted.returncode else b''
                        status=int(extracted.returncode!=0)
                        mime='text/css' if name.endswith('.css') else 'image/png' if name.endswith('.png') else 'text/html'
                        payload=struct.pack('<7I',MAGIC,2,token,0,0,status,len(data))+mime.encode()+b'\0'
                        response=bytearray(288);struct.pack_into('<II',response,0,len(payload),int(bool(data)))
                        response[32:32+len(payload)]=payload
                        if data:
                            fd=os.memfd_create('help-fixture',0)
                            try:
                                os.write(fd,data)
                                server.sendmsg([response],[(socket.SOL_SOCKET,socket.SCM_RIGHTS,array.array('i',[fd]))])
                            finally: os.close(fd)
                        else: server.send(response)
                except BaseException as error: errors.append(error)
            thread=threading.Thread(target=serve,daemon=True);thread.start()
            capture=out/'page.xrgb';printed=out/'page.ps'
            try:
                completed=subprocess.run([binary,'-w','640','-h','480','-f','ram',
                    '--ciuki-resources='+str(BROWSER/'stage/system/netsurf'),'--ciuki-capture='+str(capture),
                    '--ciuki-print-sink='+str(printed),
                    '--help-store-fd='+str(client.fileno()),'its:'+str(fixture)+'::/first.htm'],
                    pass_fds=(client.fileno(),),capture_output=True,text=True,timeout=45)
            finally:
                client.close();stop.set();thread.join(timeout=3);server.close()
            self.assertFalse(thread.is_alive())
            self.assertEqual(errors,[],str(errors))
            self.assertEqual(completed.returncode,0,completed.stdout+completed.stderr)
            self.assertIn('NetSurf local title: Hosted CHM acceptance',completed.stderr)
            self.assertNotIn('NetSurf error page:',completed.stderr)
            self.assertTrue({'/first.htm','/styles/main.css','/styles/nested/base.css','/pictures/probe.png'}<=set(requested),requested)
            raw=capture.read_bytes();self.assertEqual(len(raw),640*480*4)
            def pixel(x,y): return struct.unpack_from('<I',raw,(y*640+x)*4)[0]&0xffffff
            self.assertEqual(pixel(120,30),0xaabbcc)
            self.assertEqual(pixel(200,30),0x123456)
            self.assertEqual(pixel(38,106),0xff0000)
            self.assertTrue(printed.read_bytes().startswith(b'%!PS-Adobe-3.0'))
            self.assertIn(b'%%Page:',printed.read_bytes())
            print('PASS real NetSurf CHM/LZX body transport, absolute and nested CSS URLs, image resource, layout pixels and real PostScript printing; binary index stream retained')


if __name__=='__main__':
    unittest.main()
