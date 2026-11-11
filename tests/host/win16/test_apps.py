"""Real Watcom CRT fixtures on the production Win16 host and USER/GDI."""
import os, json, re, shutil, struct, zlib
from pathlib import Path
import subprocess
import unittest
from tests.host.win16 import app_fixtures
from tests.host.win32.user32.test_user32 import build_fixture
from scripts.win16 import ui, fixtures
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/host/win16/app-production'
def production_binary():
    """The production host, USER/GDI and fixture transports, built once per run."""
    global _BINARY
    if _BINARY:return _BINARY
    sources=[ROOT/'tests/host/win16/app16_host_test.c',ROOT/'tests/host/win16/x86run.c',ROOT/'tests/host/dosvm_guest_cpu.c',
        ROOT/'tests/host/win16/app16_lz_test.c',ROOT/'tests/host/win16/app16_files.c',ROOT/'tests/host/win16/app16_gdi.c',
        *[ROOT/'sdk/win32/lz32'/n for n in ('lz32.c','decode.c')],
        *[ROOT/'sdk/win32/lz32/mspack'/n for n in ('kwajd.c','szddd.c','lzssd.c','mszipd.c')],
        ROOT/'sdk/win32/gdi32/native_font.c',ROOT/'sdk/libfont/font.c',
        ROOT/'sdk/win32/ntdll/critical.c',ROOT/'sdk/win32/advapi32/text.c',ROOT/'sdk/win32/kernel32/profile.c',ROOT/'sdk/win32/version/version.c',ROOT/'sdk/win32/version/install.c',
        *sorted((ROOT/'sdk/win16/host').glob('*.c')),*sorted((ROOT/'sdk/win16/rt').glob('*.c')),
        ROOT/'sdk/win16/ne/ne.c',*[ui.DIRECTORY/s for s in ui.SOURCES],
        *[ui.DIRECTORY/(s+'.c') for s in ('runtime_binding','runtime_adapter','runtime_kernel','toolhelp','procedures')]]
    sources=[s for s in sources if s.name!='main.c']
    includes=OUT/'include/ciuki';includes.mkdir(parents=True,exist_ok=True)
    font=includes/'font.h'
    if not font.exists():font.symlink_to(ROOT/'sdk/sysroot-overlay/include/ciuki/font.h')
    binary=build_fixture(OUT,extra_sources=sources,extra_includes=[ROOT/'sdk/win16/rt',OUT/'include','/usr/include/freetype2'],extra_libraries=['-lx86emu','-lfreetype'],extra_flags=['-DMSPACK_NO_DEFAULT_SYSTEM','-Wno-unused-parameter','-Wno-sign-compare','-I'+str(ROOT/'sdk/win32/lz32/mspack')])
    _BINARY=binary
    return binary
_BINARY=None
def setup_media():
    """The SZDD-compressed versioned DLL every fixture run checks LZEXPAND against."""
    OUT.mkdir(parents=True,exist_ok=True)
    fixed=struct.pack('<13I',0xfeef04bd,0x10000,0x10002,0,0x10002,0,0x3f,0,0x40004,2,0,0,0)
    version=bytearray(struct.pack('<HH',0,52)+b'VS_VERSION_INFO\0')
    version+=b'\0'*(-len(version)%4);version+=fixed;struct.pack_into('<H',version,0,len(version))
    image=fixtures.synthetic({'model':{'header':{'flags':0x8000,'heap':0,'stack':0},'segments':[],
        'resident':[['CIUKIDLL',0]],'resources':[{'type':16,'name':1,'hex':version.hex()}]}})
    (OUT/'CIUKIDLL.DLL').write_bytes(image)
    compressed=b'SZDD\x88\xf0\x27\x33AL'+struct.pack('<I',len(image))
    compressed+=b''.join(bytes([(1<<len(image[i:i+8]))-1])+image[i:i+8] for i in range(0,len(image),8))
    (OUT/'CIUKIDLL.DL_').write_bytes(compressed)
    return image
class Apps(unittest.TestCase):
    def test_production_apps(self):
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        apps=app_fixtures.build_all(tools)
        image=setup_media()
        binary=production_binary()
        for name,app in apps.items():
            with self.subTest(fixture=name):
                log=OUT/(name+'.log')
                with log.open('w') as f:
                    r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                        env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_FRAME=str(OUT/(name+'.ppm')),CIUKI_APP16_IMAGE=str(app),CIUKI_APP16_COMMAND=app_fixtures.manifest()['fixtures'][name]['command']))
                text=log.read_text()
                self.assertEqual(r.returncode,0,text[-5000:])
                spec=app_fixtures.manifest();row=spec['fixtures'][name]
                self.assertIn(f"status=0 exit={row['exit']} faults=0",text)
                calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
                _,names=app_fixtures.import_names(tools)
                self.assertEqual(calls[:len(spec['crt_prefix']+row['after_crt'])],
                    [names[call] for call in spec['crt_prefix']+row['after_crt']])
                # The specified GDI path must occur in order, amid creation/paint calls.
                wanted=iter([names[call] for call in row['gdi_sequence']]);next_call=next(wanted,None)
                for call in calls:
                    if call==next_call:next_call=next(wanted,None)
                self.assertIsNone(next_call,f'missing GDI subsequence at {next_call}')
                screen=int(re.search(r'APP16_SCREEN ([0-9a-f]+)',text)[1],16)
                if row['screen_crc32'] is not None:self.assertEqual(screen,int(row['screen_crc32'],16))
                trace,gdi=re.search(r'trace=([0-9a-f]+) gdi=\d+/([0-9a-f]+)',text).groups()
                if 'trace_fnv1a' in row:self.assertEqual(trace,row['trace_fnv1a'])
                if 'gdi_fnv1a' in row:self.assertEqual(gdi,row['gdi_fnv1a'])
                frame=OUT/(name+'.ppm')
                if frame.exists():
                    magic,dimensions,maximum,rgb=frame.read_bytes().split(b'\n',3)
                    self.assertEqual((magic,maximum),(b'P6',b'255'));w,h=map(int,dimensions.split())
                    self.assertGreater(len(set(rgb)),4,'blank window is not rendering evidence')
                    def chunk(kind,data):return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data))
                    png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))
                    png+=chunk(b'IDAT',zlib.compress(b''.join(b'\0'+rgb[y*w*3:(y+1)*w*3] for y in range(h))))+chunk(b'IEND',b'')
                    (OUT/(name+'.png')).write_bytes(png);frame.unlink()
                disk=Path(re.search(r'APP16_FILES (.+)',text)[1])
                try:
                    if name=='notepad16':self.assertEqual((disk/'C/CIUKI.TXT').read_bytes(),b'woof')
                    if name=='write16':
                        self.assertIn('GDI.377 StartDoc',text);self.assertIn('GDI.380 EndPage',text);self.assertIn('GDI.378 EndDoc',text)
                        self.assertTrue(list((disk/'WINDOWS/SPOOL').glob('j*/job')))
                    if name=='install16':
                        self.assertEqual((disk/'C/CIUKI/NOTEPAD16.EXE').read_bytes(),b'woof')
                        self.assertEqual((disk/'C/CIUKI/README.TXT').read_bytes(),b'Classic computing, one woof at a time.\r\n')
                        self.assertEqual((disk/'C/WINDOWS/SYSTEM/CIUKIDLL.DLL').read_bytes(),image)
                        self.assertIn(b'Installed=1',(disk/'C/WINDOWS/WIN.INI').read_bytes())
                        self.assertIn(b'CiukiDevice=CIUKI.386',(disk/'C/WINDOWS/SYSTEM.INI').read_bytes())
                        self.assertTrue(list((disk/'C/WINDOWS/Start Menu/Programs/CiukiOS Apps').glob('*.lnk')))
                finally:shutil.rmtree(disk)
                print(f"{name}: exit={row['exit']} trace={trace} gdi={gdi} screen={screen:08x}")

    def test_win386_apps(self):
        """fx-bc-w16c: Watcom Win386 programs (a 32-bit REX image bound to the
        win386.ext supervisor) run on the production host as Windows 98 runs
        them: the supervisor's NE imports bind (SOUND/KEYBOARD modules,
        undefined dynalinks), its DPMI flat selectors and alias cache are
        accepted, the 32-bit code calls Windows through the supervisor glue
        and is called back through its 16-bit window-procedure thunks."""
        tools=app_fixtures.watcom386()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        apps=app_fixtures.build_win386(tools)
        setup_media()
        binary=production_binary()
        cases={'w386demo':('/w386','C:\\APPS\\W386DEMO.EXE',43),'generic':('woof386','C:\\APPS\\GENERIC.EXE',0)}
        for name,(command,guest,code) in cases.items():
            with self.subTest(fixture=name):
                log=OUT/(name+'.log')
                with log.open('w') as f:
                    r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                        env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                            CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(apps[name]),
                            CIUKI_APP16_GUEST=guest,CIUKI_APP16_COMMAND=command))
                text=log.read_text()
                self.assertEqual(r.returncode,0,text[-5000:])
                self.assertIn(f'status=0 exit={code} faults=0',text)
                self.assertNotIn('undefined dynalink',text)
                calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
                # The supervisor's own start: its module file is read back as the bound image.
                self.assertEqual(calls[:4],['KERNEL.91','KERNEL.30','USER.5','KERNEL.49'])
                disk=Path(re.search(r'APP16_FILES (.+)',text)[1])
                try:
                    if name=='w386demo':
                        self.assertEqual((disk/'C/W386.TXT').read_bytes(),b'/w386|10|C:\\WINDOWS')
                    else:
                        for call in ('USER.57','USER.41','USER.136','USER.135','USER.1','USER.6'):self.assertIn(call,calls)
                        self.assertIn('APP16_MESSAGEBOX Program Information: Command string was "woof386"',text)
                finally:shutil.rmtree(disk)
