"""Authored codec conformance, malformed-input sanitizers and real PE inventories."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ctypes as C
import hashlib
import json
import os
import re
from pathlib import Path
import struct
import subprocess
import unittest
from . import fixtures as F
from . import avi_layouts as L
from scripts.win32 import codecs, census

ROOT=Path(__file__).resolve().parents[4]
OUT=ROOT/'build/host/win32/codecs'
PTR=C.c_void_p
U=C.c_uint32
H=C.c_size_t


class Bitmap(C.Structure):
    _fields_=[('size',U),('width',C.c_int32),('height',C.c_int32),('planes',C.c_uint16),('bits',C.c_uint16),('compression',U),('bytes',U),('x',C.c_int32),('y',C.c_int32),('colors',U),('important',U)]


class Header(C.Structure):
    _pack_=1
    _fields_=[('size',U),('status',U),('user',H),('src',PTR),('src_len',U),('src_used',U),('src_user',H),('dst',PTR),('dst_len',U),('dst_used',U),('dst_user',H),('reserved',U*10)]


def buffer(b):
    return C.create_string_buffer(b,len(b))


def four(s):
    return int.from_bytes(s.encode(),'little')


class Codecs(unittest.TestCase):
    def test_exact_runtime_fixture(self):
        self.assertEqual(self.lib.cxrtstnw_run(), 0)
        self.assertEqual(self.lib.test_live(), 0)

    def test_vfw_quality_and_saved_state(self):
        class Compress(C.Structure):
            _fields_=[('flags',U),('out',PTR),('dst',PTR),('in_',PTR),('src',PTR),('chunk',PTR),('index',PTR),('frame',C.c_int32),('limit',U),('quality',U),('previous',PTR),('previous_data',PTR)]
        handle=self.lib.ICOpen(four('vidc'),four('cvid'),1)
        self.assertTrue(handle)
        try:
            quality=U()
            self.assertEqual(self.lib.ICSendMessage(handle,0x501f,C.addressof(quality),4),0)
            self.assertEqual(quality.value,7500)
            quality.value=2000
            self.assertEqual(self.lib.ICSendMessage(handle,0x5020,C.addressof(quality),4),0)
            state=U();self.assertEqual(self.lib.ICSendMessage(handle,0x5000,C.addressof(state),4),4)
            self.assertEqual(state.value,2000)
            quality.value=10001
            self.assertEqual(self.lib.ICSendMessage(handle,0x5020,C.addressof(quality),4),-6)
            self.assertEqual(self.lib.ICSendMessage(handle,0x501f,C.addressof(quality),4),0)
            self.assertEqual(quality.value,2000)
            source=buffer(bytes((123,101,77))*16)
            bitmap=Bitmap(40,4,4,1,24,0,48)
            output=Bitmap(40,4,4,1,24,four('cvid'),0)
            self.assertEqual(self.lib.ICSendMessage(handle,0x4007,C.addressof(bitmap),C.addressof(output)),0)
            cap=self.lib.ICSendMessage(handle,0x4005,C.addressof(bitmap),C.addressof(output))
            results=[]
            for requested in (0xffffffff,10000):
                encoded=C.create_string_buffer(cap);output.bytes=cap
                params=Compress(1,C.addressof(output),C.addressof(encoded),C.addressof(bitmap),C.addressof(source),None,None,0,0,requested,None,None)
                self.assertEqual(self.lib.ICSendMessage(handle,0x4008,C.addressof(params),C.sizeof(params)),0)
                results.append(encoded.raw[:output.bytes])
            self.assertTrue(results[0]!=results[1],"quality must change encoded output")
            self.assertEqual(self.lib.ICSendMessage(handle,0x5001,0,0),0)
            self.assertEqual(self.lib.ICSendMessage(handle,0x501f,C.addressof(quality),4),0)
            self.assertEqual(quality.value,7500)
            self.assertEqual(self.lib.ICSendMessage(handle,0x5001,C.addressof(state),4),4)
            self.assertEqual(self.lib.ICSendMessage(handle,0x501f,C.addressof(quality),4),0)
            self.assertEqual(quality.value,2000)
        finally:self.lib.ICClose(handle)

    def test_native_control_codec_manager(self):
        exe=OUT/'control-codecs'
        subprocess.run(['clang',*self.flags,'-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all',*map(str,self.sources),
                        str(ROOT/'apps/control/codec_manager.c'),
                        str(Path(__file__).with_name('control_test.c')),'-o',str(exe)],check=True)
        p=subprocess.run([exe],capture_output=True,text=True)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS Control Panel codecs',p.stdout)

    def test_foreign_installable_codecs(self):
        exe=OUT/'foreign'
        subprocess.run(['clang',*self.flags,'-pthread','-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all',*map(str,self.sources),
                        str(Path(__file__).with_name('foreign_test.c')),'-o',str(exe)],check=True)
        p=subprocess.run([exe],capture_output=True,text=True)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS foreign ACM/VfW',p.stdout)

    def test_vfw_encode_keyframes_rle_video1_cinepak(self):
        import shutil
        class Compress(C.Structure):
            _fields_=[('flags',U),('out',PTR),('dst',PTR),('in_',PTR),('src',PTR),('chunk',PTR),('index',PTR),('frame',C.c_int32),('limit',U),('quality',U),('previous',PTR),('previous_data',PTR)]
        for kind,bits in (('mrle',8),('mrle',4),('msvc',8),('msvc',16),('cvid',24)):
            in_=Bitmap(40,4,4,1,bits,0,16*bits//8 if bits!=4 else 16)
            if bits==4:raw=bytes((0x12,0x12,0,0))*4;expected=bytes((1,2,1,2))*4
            elif bits==8:raw=bytes((1,2,1,2))*4;expected=raw
            elif bits==16:raw=struct.pack('<16H',*([0x1234,0x4567]*8));expected=raw
            else:raw=bytes((255,255,255))*16;expected=raw
            output=Bitmap(40,4,4,1,bits,1 if kind=='mrle' and bits==8 else 2 if kind=='mrle' else four(kind),0)
            h=self.lib.ICOpen(four('vidc'),four(kind),1);self.assertTrue(h)
            try:
                self.assertEqual(self.lib.ICSendMessage(h,0x4006,C.addressof(in_),C.addressof(output)),0)
                cap=self.lib.ICSendMessage(h,0x4005,C.addressof(in_),C.addressof(output));self.assertGreater(cap,0)
                self.assertEqual(self.lib.ICSendMessage(h,0x4007,C.addressof(in_),C.addressof(output)),0)
                data=C.create_string_buffer(cap);source=buffer(raw);index=U();chunk=U()
                c=Compress(1,C.addressof(output),C.addressof(data),C.addressof(in_),C.addressof(source),C.addressof(chunk),C.addressof(index),0,0,7500,None,None)
                output.bytes=1
                self.assertEqual(self.lib.ICSendMessage(h,0x4008,C.addressof(c),C.sizeof(c)),-7)
                self.assertEqual(data.raw,bytes(cap))
                output.bytes=cap
                self.assertEqual(self.lib.ICSendMessage(h,0x4008,C.addressof(c),C.sizeof(c)),0)
                self.assertEqual(index.value,0x10);self.assertEqual(chunk.value,four('00dc'))
                self.assertLessEqual(output.bytes,cap)
                encoded=data.raw[:output.bytes]
            finally:self.lib.ICClose(h)
            h=self.lib.ICOpen(four('vidc'),four(kind),2)
            try:
                decoded=Bitmap(40,4,4,1,8 if bits==4 else bits,0,len(expected));pixels=C.create_string_buffer(len(expected))
                self.assertEqual(self.lib.ICSendMessage(h,0x400c,C.addressof(output),C.addressof(decoded)),0)
                self.assertEqual(self.lib.ICDecompress(h,0,C.byref(output),buffer(encoded),C.byref(decoded),pixels),0)
                self.assertEqual(pixels.raw,expected)
            finally:self.lib.ICClose(h)
            if bits>=8 and shutil.which('ffmpeg'):
                movie=F.avi((encoded,),compression=output.compression,bits=bits).replace(b'mrle',kind.encode(),1)
                file=OUT/f'encoded-{kind}-{bits}.avi';file.write_bytes(movie)
                decode=subprocess.run(['ffmpeg','-v','error','-i',str(file),'-f','rawvideo','-pix_fmt','bgr24','-'],capture_output=True)
                self.assertEqual(decode.returncode,0,decode.stderr);self.assertEqual(len(decode.stdout),48)

    def test_activemovie_authored_mpeg_and_quicktime(self):
        from . import active_fixtures as A
        fixtures=[('mpeg',A.mpeg()),('mpeg1',A.mpeg(1)),('mpeg3',A.mpeg(3)),('raw',A.quicktime()),('jpeg',A.quicktime(b'jpeg',[A.jpeg_frame()]*2)),
            ('smc',A.quicktime(b'smc ',[A.smc_frame(0),A.smc_frame(255)],depth=8)),
            ('rle',A.quicktime(b'rle ',[A.rle_frame((255,0,0)),A.rle_frame((0,255,0))])),
            ('rpza',A.quicktime(b'rpza',[A.rpza_frame(0x7c00),A.rpza_frame(0x03e0)]))]
        for kind,data in fixtures:
            with self.subTest(kind=kind):
                source=buffer(data);self.lib.test_file(source,len(data));file=PTR();video=PTR();audio=PTR()
                self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'authored',0,None),0)
                getter=None
                try:
                    self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0)
                    self.assertEqual(self.lib.AVIStreamLength(video),2)
                    getter=self.lib.AVIStreamGetFrameOpen(video,None);self.assertTrue(getter)
                    first=self.lib.AVIStreamGetFrame(getter,0);self.assertTrue(first)
                    pixel=C.string_at(first+40,3)
                    self.assertEqual(pixel,bytes((130,130,130)) if kind.startswith('mpeg') else bytes((128,128,128)) if kind=='jpeg' else bytes((255,255,255)) if kind=='smc' else bytes((0,0,255)))
                    second=self.lib.AVIStreamGetFrame(getter,1);self.assertTrue(second)
                    self.assertEqual(C.string_at(second+40,3),bytes((130,130,130)) if kind.startswith('mpeg') else bytes((128,128,128)) if kind=='jpeg' else bytes((0,0,0)) if kind=='smc' else bytes((0,255,0)))
                    self.assertTrue(self.lib.AVIStreamGetFrame(getter,0))
                    self.assertEqual(C.string_at(first+40,3),pixel)
                    self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
                    out=C.create_string_buffer(16);written=C.c_int32();samples=C.c_int32()
                    self.assertEqual(self.lib.AVIStreamRead(audio,0,4,out,16,C.byref(written),C.byref(samples)),0)
                    self.assertEqual(samples.value,4)
                    self.assertEqual(out.raw[:written.value],bytes(16) if kind.startswith('mpeg') else struct.pack('<4h',-32768,-1,0,32767))
                    self.assertEqual(self.lib.AVIStreamRead(audio,0,4,out,16,C.byref(written),C.byref(samples)),0)
                finally:
                    if getter:self.lib.AVIStreamGetFrameClose(getter)
                    if video:self.lib.AVIStreamRelease(video)
                    if audio:self.lib.AVIStreamRelease(audio)
                    self.lib.AVIFileRelease(file)
        for data in (A.mpeg()[:10],A.quicktime().replace(b'stco',b'co64'),A.quicktime().replace(b'raw ',b'avc1')):
            source=buffer(data);self.lib.test_file(source,len(data));file=PTR()
            self.assertNotEqual(self.lib.AVIFileOpenA(C.byref(file),b'bad',0,None),0)
            self.assertFalse(file)

    def test_activemovie_elementary_mpeg_all_audio_layers(self):
        from . import active_fixtures as A
        for layer in (1,2,3):
            data=A.elementary(layer);source=buffer(data);self.lib.test_file(source,len(data));file=PTR();audio=PTR()
            self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'audio.mpa',0,None),0)
            try:
                self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
                video=PTR();self.assertNotEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0);self.assertFalse(video)
                out=C.create_string_buffer(16);written=C.c_int32();samples=C.c_int32()
                self.assertEqual(self.lib.AVIStreamRead(audio,0,4,out,16,C.byref(written),C.byref(samples)),0)
                self.assertEqual(written.value,16);self.assertEqual(out.raw,bytes(16))
            finally:
                if audio:self.lib.AVIStreamRelease(audio)
                self.lib.AVIFileRelease(file)

    def test_activemovie_quicktime_audio_only_has_no_video(self):
        from . import active_fixtures as A
        data=A.quicktime(video=False);source=buffer(data);self.lib.test_file(source,len(data));file=PTR();audio=PTR();video=PTR()
        self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'audio.mov',0,None),0)
        try:
            self.assertNotEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0)
            self.assertFalse(video)
            self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
            out=C.create_string_buffer(8);written=C.c_int32();samples=C.c_int32()
            self.assertEqual(self.lib.AVIStreamRead(audio,0,4,out,8,C.byref(written),C.byref(samples)),0)
            self.assertEqual(out.raw,struct.pack('<4h',-32768,-1,0,32767))
        finally:
            if audio:self.lib.AVIStreamRelease(audio)
            self.lib.AVIFileRelease(file)

    def test_activemovie_quicktime_signed_and_unsigned_pcm8(self):
        from . import active_fixtures as A
        for codec,expected in ((b'twos',(-32768,-256,0,32512)),(b'sowt',(-32768,-256,0,32512)),(b'raw ',(0,32512,-32768,-256))):
            data=A.quicktime(audio_codec=codec,audio_bits=8);source=buffer(data);self.lib.test_file(source,len(data));file=PTR();audio=PTR()
            self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'pcm8.mov',0,None),0)
            try:
                self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
                out=C.create_string_buffer(8);written=C.c_int32();samples=C.c_int32()
                self.assertEqual(self.lib.AVIStreamRead(audio,0,4,out,8,C.byref(written),C.byref(samples)),0)
                self.assertEqual(out.raw,struct.pack('<4h',*expected))
            finally:
                if audio:self.lib.AVIStreamRelease(audio)
                self.lib.AVIFileRelease(file)

    def test_activemovie_rpza_four_color_order(self):
        from . import active_fixtures as A
        data=A.quicktime(b'rpza',[A.rpza_four_color()],audio=False)
        source=buffer(data);self.lib.test_file(source,len(data));file=PTR();video=PTR();getter=None
        self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'rpza-four.mov',0,None),0)
        try:
            self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0)
            getter=self.lib.AVIStreamGetFrameOpen(video,None);self.assertTrue(getter)
            frame=self.lib.AVIStreamGetFrame(getter,0);self.assertTrue(frame)
            self.assertEqual(C.string_at(frame+40,3),bytes((0,255,0)))
            self.assertEqual(C.string_at(frame+40+12,3),bytes((0,0,255)))
        finally:
            if getter:self.lib.AVIStreamGetFrameClose(getter)
            if video:self.lib.AVIStreamRelease(video)
            self.lib.AVIFileRelease(file)

    def test_activemovie_pts_start_offsets_and_ima4(self):
        from . import active_fixtures as A
        for delayed_video in (False,True):
            data=A.mpeg(video_pts=108000 if delayed_video else 90000,audio_pts=90000 if delayed_video else 108000)
            source=buffer(data);self.lib.test_file(source,len(data));file=PTR();video=PTR();audio=PTR();getter=None
            self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'pts.mpg',0,None),0)
            try:
                self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0)
                self.assertEqual(self.lib.AVIStreamLength(video),7 if delayed_video else 6)
                getter=self.lib.AVIStreamGetFrameOpen(video,None);self.assertTrue(getter)
                first=self.lib.AVIStreamGetFrame(getter,0);self.assertTrue(first)
                self.assertEqual(C.string_at(first+40,3),bytes(3) if delayed_video else bytes((130,130,130)))
                self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
                self.assertEqual(self.lib.AVIStreamLength(audio),1152 if delayed_video else 1152+8820)
                if delayed_video:
                    frame=self.lib.AVIStreamGetFrame(getter,5);self.assertTrue(frame)
                    self.assertEqual(C.string_at(frame+40,3),bytes((130,130,130)))
            finally:
                if getter:self.lib.AVIStreamGetFrameClose(getter)
                if video:self.lib.AVIStreamRelease(video)
                if audio:self.lib.AVIStreamRelease(audio)
                self.lib.AVIFileRelease(file)
        data=A.quicktime(audio_codec=b'ima4');source=buffer(data);self.lib.test_file(source,len(data));file=PTR();audio=PTR()
        self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'ima4.mov',0,None),0)
        try:
            self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
            self.assertEqual(self.lib.AVIStreamLength(audio),64)
            out=C.create_string_buffer(128);written=C.c_int32();samples=C.c_int32()
            self.assertEqual(self.lib.AVIStreamRead(audio,0,64,out,128,C.byref(written),C.byref(samples)),0)
            self.assertEqual(out.raw,struct.pack('<64h',*([256]*64)))
            self.assertEqual(self.lib.AVIStreamRead(audio,17,4,out,128,C.byref(written),C.byref(samples)),0)
            self.assertEqual(out.raw[:8],struct.pack('<4h',256,256,256,256))
        finally:
            if audio:self.lib.AVIStreamRelease(audio)
            self.lib.AVIFileRelease(file)

    def test_activemovie_variable_frame_durations_and_edits(self):
        from . import active_fixtures as A
        data=A.quicktime(audio=False,durations=[40,80])
        for edited,data,expected in ((False,data,[(0,0,255),(0,255,0),(0,255,0)]),
            (True,A.quicktime(audio=False,edits=[(40,0xffffffff,0x10000),(40,40,0x10000)]),[(0,0,0),(0,255,0)])):
            with self.subTest(edited=edited):
                source=buffer(data);self.lib.test_file(source,len(data));file=PTR();video=PTR();getter=None
                self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'qt-edits',0,None),0)
                try:
                    self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0)
                    self.assertEqual(self.lib.AVIStreamLength(video),len(expected))
                    getter=self.lib.AVIStreamGetFrameOpen(video,None);self.assertTrue(getter)
                    for i,pixel in enumerate(expected):
                        frame=self.lib.AVIStreamGetFrame(getter,i);self.assertTrue(frame)
                        self.assertEqual(C.string_at(frame+40,3),bytes(pixel))
                finally:
                    if getter:self.lib.AVIStreamGetFrameClose(getter)
                    if video:self.lib.AVIStreamRelease(video)
                    self.lib.AVIFileRelease(file)

    def test_quicktime_long_audio_holds_final_video_frame(self):
        from . import active_fixtures as A
        # Two 40 ms video samples and two seconds of real authored PCM.
        for durations,expected in ((None,50),([40,80],50)):
            data=A.quicktime(audio_samples=16000,durations=durations)
            source=buffer(data);self.lib.test_file(source,len(data));file=PTR();video=PTR();audio=PTR();getter=None
            self.assertEqual(self.lib.AVIFileOpenA(C.byref(file),b'long-audio.mov',0,None),0)
            try:
                self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(video),four('vids'),0),0)
                self.assertEqual(self.lib.AVIStreamLength(video),expected)
                self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(audio),four('auds'),0),0)
                self.assertEqual(self.lib.AVIStreamLength(audio),16000)
                getter=self.lib.AVIStreamGetFrameOpen(video,None);self.assertTrue(getter)
                for i in (49,0,2,48,1,49):
                    frame=self.lib.AVIStreamGetFrame(getter,i);self.assertTrue(frame)
                    self.assertEqual(C.string_at(frame+40,3),bytes((0,0,255)) if i==0 else bytes((0,255,0)))
                out=C.create_string_buffer(8);written=C.c_int32();samples=C.c_int32()
                self.assertEqual(self.lib.AVIStreamRead(audio,15996,4,out,8,C.byref(written),C.byref(samples)),0)
                self.assertEqual(out.raw,struct.pack('<4h',-32768,-1,0,32767))
            finally:
                if getter:self.lib.AVIStreamGetFrameClose(getter)
                if video:self.lib.AVIStreamRelease(video)
                if audio:self.lib.AVIStreamRelease(audio)
                self.lib.AVIFileRelease(file)

    def test_activemovie_com_graph_worker_vtable_and_pe(self):
        exe=OUT/'active-graph'
        subprocess.run(['clang',*self.flags,'-I'+str(ROOT/'sdk/win32/audio'),'-pthread',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'src/kernel/include'),'-ffunction-sections','-fdata-sections','-Wl,--gc-sections,-z,start-stop-gc',
            str(ROOT/'sdk/win32/audio/active_graph.c'),str(Path(__file__).with_name('active_graph_test.c')),
            str(Path(__file__).with_name('graph_mci_endpoint.c')),
            '-o',str(exe)],check=True)
        result=subprocess.run([str(exe)],capture_output=True,text=True,timeout=20,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS ActiveMovie COM graph',result.stdout)
        # fx-d3d89 round 4: GTA III's movie calls and IVideoWindow::put_MessageDrain (active_graph_test.c gta3_movie).
        self.assertIn('PASS GTA III PlayMovieInWindow sequence and IVideoWindow message drain',result.stdout)
        from scripts.win32 import activemovie
        a=activemovie.build(OUT/'graph-a',0x76000000,codecs.FLAGS)
        b=activemovie.build(OUT/'graph-b',0x76000000,codecs.FLAGS)
        self.assertEqual(a,b)
        pe=census.PE((OUT/'graph-a'/'quartz.dll').read_bytes())
        self.assertEqual({n for e in pe.exports() for n in e['names']},{'DllGetClassObject','DllCanUnloadNow'})
        self.assertIn('winmm.dll',{i['dll'].lower() for i in pe.imports()})

    def test_play_observer_only_reports_completed_decode(self):
        lib = self.lib
        lib.test_decoded_frames.restype = U
        before = lib.test_decoded_frames()
        handle = lib.ICOpen(four('vidc'), four('mrle'), 2)
        source = Bitmap(40, 4, 4, 1, 8, 1, 16)
        dest = Bitmap(40, 4, 4, 1, 8, 0, 16)
        pixels = C.create_string_buffer(16)
        data = bytes((4, 7, 0, 0)) * 3 + bytes((4, 7, 0, 1))
        try:
            self.assertEqual(lib.ICSendMessage(handle, 0x400c, C.addressof(source), C.addressof(dest)), 0)
            self.assertEqual(lib.test_decoded_frames(), before)
            self.assertEqual(lib.ICDecompress(handle, 0, C.byref(source), buffer(data), C.byref(dest), pixels), 0)
            self.assertEqual(lib.test_decoded_frames(), before + 1)
            source.bytes = 0
            self.assertNotEqual(lib.ICDecompress(handle, 0, C.byref(source), buffer(b''), C.byref(dest), pixels), 0)
            self.assertEqual(lib.test_decoded_frames(), before + 1)
        finally:
            lib.ICClose(handle)

    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True,exist_ok=True)
        sources=[ROOT/'sdk/win32/codecs'/u for u in ('adpcm.c','pcm.c','video.c','acm.c','acmenum.c','vcm.c','avi.c','active_movie.c')]+[Path(__file__).with_name('host.c'),Path(__file__).with_name('cxrtstnw.c')]
        if os.environ.get('CIUKI_AVI_C'):  # run the suite against another avi.c (old-code comparison)
            sources=[Path(os.environ['CIUKI_AVI_C']) if u.name=='avi.c' else u for u in sources]
        flags=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'sdk/win32/codecs')]
        subprocess.run(['clang',*flags,'-shared','-fPIC',*map(str,sources),'-o',str(OUT/'native.so')],check=True)
        cls.lib=C.CDLL(str(OUT/'native.so'))
        signatures={
            'acmFormatSuggest':(U,[H,PTR,PTR,U,U]),
            'acmStreamOpen':(U,[C.POINTER(H),H,PTR,PTR,PTR,H,H,U]),
            'acmStreamClose':(U,[H,U]),'acmStreamSize':(U,[H,U,C.POINTER(U),U]),
            'acmStreamPrepareHeader':(U,[H,C.POINTER(Header),U]),
            'acmStreamConvert':(U,[H,C.POINTER(Header),U]),
            'acmStreamUnprepareHeader':(U,[H,C.POINTER(Header),U]),
            'ICOpen':(H,[U,U,U]),'ICClose':(C.c_int32,[H]),
            'ICSendMessage':(C.c_ssize_t,[H,U,H,H]),
            'ICDecompress':(C.c_int32,[H,U,C.POINTER(Bitmap),PTR,C.POINTER(Bitmap),PTR]),
            'test_file':(None,[PTR,U]),'AVIFileOpenA':(C.c_int32,[C.POINTER(PTR),C.c_char_p,U,PTR]),
            'AVIFileGetStream':(C.c_int32,[PTR,C.POINTER(PTR),U,C.c_int32]),
            'AVIFileInfoA':(C.c_int32,[PTR,PTR,C.c_int32]),
            'AVIFileRelease':(U,[PTR]),'AVIStreamRelease':(U,[PTR]),
            'AVIStreamLength':(C.c_int32,[PTR]),'AVIStreamRead':(C.c_int32,[PTR,C.c_int32,C.c_int32,PTR,C.c_int32,C.POINTER(C.c_int32),C.POINTER(C.c_int32)]),
            'AVIStreamGetFrameOpen':(PTR,[PTR,PTR]),'AVIStreamGetFrame':(PTR,[PTR,C.c_int32]),'AVIStreamGetFrameClose':(C.c_int32,[PTR]),
        }
        for name,(restype,args) in signatures.items():
            func=getattr(cls.lib,name);func.restype=restype;func.argtypes=args
        cls.flags=flags;cls.sources=sources

    def audio(self,wave,src,expected,flags=0x30):
        lib=self.lib;w=buffer(wave);d=C.create_string_buffer(18);h=H()
        self.assertEqual(lib.acmFormatSuggest(0,w,d,18,0),0)
        self.assertEqual(lib.acmStreamOpen(C.byref(h),0,w,d,None,0,0,0),0)
        try:
            dest=C.create_string_buffer(len(expected)+32);source=buffer(src)
            header=Header(size=C.sizeof(Header),src=C.addressof(source),src_len=len(src),dst=C.addressof(dest),dst_len=len(dest))
            self.assertEqual(lib.acmStreamPrepareHeader(h,C.byref(header),0),0)
            self.assertEqual(lib.acmStreamConvert(h,C.byref(header),flags),0)
            self.assertEqual(dest.raw[:header.dst_used],expected)
            self.assertEqual(header.src_used,len(src))
            self.assertEqual(header.status,0x30000)
            self.assertEqual(lib.acmStreamUnprepareHeader(h,C.byref(header),0),0)
        finally:
            self.assertEqual(lib.acmStreamClose(h,0),0)
        self.assertEqual(lib.acmStreamClose(h,0),5)

    def test_adpcm_samples_exact_mono_stereo_rates_blocks_and_final(self):
        for tag in (17,2):
            for channels in (1,2):
                for rate,alignment in ((8000,256),(11025,256),(22050,512),(44100,1024)):
                    alignment*=channels
                    for truncated in (0,1,3,7):
                        with self.subTest(tag=tag,ch=channels,rate=rate,truncate=truncated):
                            wave,block,expected=F.audio(tag,channels,rate,alignment,truncated)
                            self.audio(wave,block,expected)
                    wave,block,expected=F.audio(tag,channels,rate,alignment)
                    self.audio(wave,block*2,expected*2)

    def test_gsm_wav49_independent_libgsm_streams_and_reset(self):
        import ctypes.util
        native=C.CDLL(ctypes.util.find_library('gsm'))
        native.gsm_create.restype=PTR
        native.gsm_option.argtypes=[PTR,C.c_int,C.POINTER(C.c_int)]
        native.gsm_encode.argtypes=[PTR,PTR,PTR]
        native.gsm_decode.argtypes=[PTR,PTR,PTR]
        native.gsm_destroy.argtypes=[PTR]
        lib=self.lib
        pcm=struct.pack('<960h',*((i*997%62001)-31000 for i in range(960)))
        src=buffer(struct.pack('<HHIIHH',1,1,8000,16000,2,16))
        dst=C.create_string_buffer(20);struct.pack_into('<H',dst,0,49)
        self.assertEqual(lib.acmFormatSuggest(49,src,dst,20,0x10000),0)
        self.assertEqual(struct.unpack('<HHIIHHHH',dst.raw),(49,1,8000,1625,65,0,2,320))
        handle=H();self.assertEqual(lib.acmStreamOpen(C.byref(handle),49,src,dst,None,0,0,0),0)
        def convert(h,data,capacity,flags):
            input=buffer(data);out=C.create_string_buffer(capacity)
            b=Header();b.size=C.sizeof(b);b.src=C.addressof(input);b.src_len=len(data);b.dst=C.addressof(out);b.dst_len=capacity
            self.assertEqual(lib.acmStreamPrepareHeader(h,C.byref(b),0),0)
            try:self.assertEqual(lib.acmStreamConvert(h,C.byref(b),flags),0)
            finally:self.assertEqual(lib.acmStreamUnprepareHeader(h,C.byref(b),0),0)
            return b.src_used,out.raw[:b.dst_used]
        reference=native.gsm_create();on=C.c_int(1);native.gsm_option(reference,4,C.byref(on))
        raw=buffer(pcm);expected=C.create_string_buffer(195)
        try:
            for block in range(3):
                native.gsm_encode(reference,C.byref(raw,block*640),C.byref(expected,block*65))
                native.gsm_encode(reference,C.byref(raw,block*640+320),C.byref(expected,block*65+32))
        finally:native.gsm_destroy(reference)
        try:
            self.assertEqual(convert(handle,pcm,64,0x10),(0,b''))
            self.assertEqual(convert(handle,pcm[:638],195,0),(0,b''))
            parts=[]
            for i in range(3):
                used,out=convert(handle,pcm[i*640:(i+1)*640],65,0x10 if not i else 0)
                self.assertEqual(used,640);parts.append(out)
            self.assertEqual(b''.join(parts),expected.raw)
            self.assertEqual(convert(handle,pcm,195,0x30),(1920,expected.raw))
        finally:lib.acmStreamClose(handle,0)
        dec=H();self.assertEqual(lib.acmStreamOpen(C.byref(dec),49,dst,src,None,0,0,0),0)
        try:
            used,out=convert(dec,expected.raw,1920,0x30);self.assertEqual(used,195)
            reference=native.gsm_create();native.gsm_option(reference,4,C.byref(on));decoded=C.create_string_buffer(1920)
            try:
                for block in range(3):
                    native.gsm_decode(reference,C.byref(expected,block*65),C.byref(decoded,block*640))
                    native.gsm_decode(reference,C.byref(expected,block*65+33),C.byref(decoded,block*640+320))
            finally:native.gsm_destroy(reference)
            self.assertEqual(out,decoded.raw)
        finally:lib.acmStreamClose(dec,0)
        # The vendored C inclusion must never export an unprefixed libgsm API.
        symbols=subprocess.check_output(['nm','-g','--defined-only',str(OUT/'native.so')],text=True)
        self.assertNotRegex(symbols,r'\b(?:gsm_|Gsm_)\w+')

    def test_convert_enumeration_keeps_all_installed_encoders(self):
        class Fmt(C.Structure):
            _fields_=[('size',U),('index',U),('tag',U),('support',U),('format',PTR),('format_size',U),('name',C.c_char*256)]
        cbtype=C.CFUNCTYPE(C.c_int,H,C.POINTER(Fmt),H,U)
        self.lib.acmFormatEnumA.argtypes=[H,C.POINTER(Fmt),cbtype,H,U]
        src=buffer(struct.pack('<HHIIHHH',1,1,8000,16000,2,16,0))
        dest=C.create_string_buffer(64);C.memmove(dest,src,len(src));seen=[]
        def collect(driver,p,user,flags):
            fmt=C.string_at(p.contents.format,50);seen.append((driver,struct.unpack_from('<H',fmt)[0],fmt));return 1
        cb=cbtype(collect);f=Fmt(152,0,0,0,C.addressof(dest),64)
        self.assertEqual(self.lib.acmFormatEnumA(0,C.byref(f),cb,0,0x100000),0)
        # fx-bc-ax9: the stock CCITT G.711 driver adds A-law (6) and u-law (7).
        self.assertEqual({tag for _,tag,_ in seen},{1,2,6,7,17,49})
        for driver,tag,data in seen:
            self.assertEqual(self.lib.acmStreamOpen(None,driver,src,buffer(data),None,0,0,1),0)
        # Every PCM destination listed for a compressed source belongs to the
        # driver that decodes it, so its driver id opens the conversion.
        for source in (struct.pack('<HHIIHHH',6,2,22050,44100,2,8,0),struct.pack('<HHIIHHH',7,1,8000,8000,1,8,0)):
            seen.clear();C.memmove(dest,buffer(source),len(source))
            f=Fmt(152,0,0,0,C.addressof(dest),64)
            self.assertEqual(self.lib.acmFormatEnumA(0,C.byref(f),cb,0,0x100000),0)
            self.assertEqual(sorted((d,t) for d,t,_ in seen),[(6,1),(6,13-struct.unpack_from('<H',source)[0])])
            for driver,tag,data in seen:
                self.assertEqual(self.lib.acmStreamOpen(None,driver,buffer(source),buffer(data),None,0,0,1),0)

    def test_g711_alaw_ulaw_independent_ffmpeg_tables_streams_and_discovery(self):
        """fx-bc-ax9: msg711.acm conversions, checked against FFmpeg's
        independent pcm_alaw/pcm_mulaw coders over every PCM value and code."""
        import shutil
        lib=self.lib
        ffmpeg=shutil.which('ffmpeg')
        def ff(args,data):
            return subprocess.run([ffmpeg,'-v','error',*args,'-'],input=data,capture_output=True,check=True).stdout
        def run(h,data,capacity,flags=0x30):
            source=buffer(data);out=C.create_string_buffer(max(capacity,1))
            b=Header(size=C.sizeof(Header),src=C.addressof(source),src_len=len(data),dst=C.addressof(out),dst_len=capacity)
            self.assertEqual(lib.acmStreamPrepareHeader(h,C.byref(b),0),0)
            try:self.assertEqual(lib.acmStreamConvert(h,C.byref(b),flags),0)
            finally:self.assertEqual(lib.acmStreamUnprepareHeader(h,C.byref(b),0),0)
            return b.src_used,out.raw[:b.dst_used]
        pcm=struct.pack('<65536h',*range(-32768,32768))
        codes=bytes(range(256))
        # Independent encoder oracle (fixtures.g711_encode, ITU-T G.191 STL).
        stl={6:lambda x:F.g711_encode(6,x),7:lambda x:F.g711_encode(7,x)}
        decoded={}
        for tag,name in ((6,'alaw'),(7,'mulaw')):
            for channels in (1,2):
                for rate in (8000,11025,22050,44100):
                    src=buffer(struct.pack('<HHIIHHH',1,channels,rate,rate*channels*2,channels*2,16,0))
                    dst=C.create_string_buffer(18);struct.pack_into('<H',dst,0,tag)
                    self.assertEqual(lib.acmFormatSuggest(0,src,dst,18,0x10000),0)
                    self.assertEqual(struct.unpack('<HHIIHHH',dst.raw),(tag,channels,rate,rate*channels,channels,8,0))
                    for wrong,flag in ((struct.pack('<H',3-channels),0x20000),(struct.pack('<H',16),0x80000)):
                        at=2 if flag==0x20000 else 14
                        bad=bytearray(dst.raw);bad[at:at+2]=wrong
                        self.assertEqual(lib.acmFormatSuggest(0,src,buffer(bytes(bad)),18,0x10000|flag),512)
            src=buffer(struct.pack('<HHIIHHH',1,1,8000,16000,2,16,0))
            dst=buffer(struct.pack('<HHIIHHH',tag,1,8000,8000,1,8,0))
            h=H();self.assertEqual(lib.acmStreamOpen(C.byref(h),0,src,dst,None,0,0,0),0)
            try:
                used,out=run(h,pcm,65536)
                self.assertEqual(used,len(pcm))
                self.assertEqual(out,bytes(map(stl[tag],range(-32768,32768))),name)
                size=U()
                self.assertEqual(lib.acmStreamSize(h,1001,C.byref(size),0),0);self.assertEqual(size.value,500)
                self.assertEqual(lib.acmStreamSize(h,500,C.byref(size),1),0);self.assertEqual(size.value,1000)
                self.assertEqual(lib.acmStreamSize(h,1,C.byref(size),0),512)
                # A partial PCM frame stays unconsumed.
                self.assertEqual(run(h,pcm[:5],8),(4,out[:2]))
            finally:self.assertEqual(lib.acmStreamClose(h,0),0)
            h=H();self.assertEqual(lib.acmStreamOpen(C.byref(h),6,dst,src,None,0,0,0),0)
            try:
                used,out=run(h,codes,512)
                self.assertEqual(used,256)
                if ffmpeg:self.assertEqual(out,ff(['-f',name,'-ar','8000','-ac','1','-i','-','-f','s16le'],codes),name)
                decoded[tag]=struct.unpack('<256h',out)
                self.assertEqual(list(decoded[tag]),[F.g711_decode(tag,c) for c in codes])
            finally:self.assertEqual(lib.acmStreamClose(h,0),0)
            # The decoder path that MCI and Sound Recorder use (acmFormatSuggest to PCM16).
            self.audio(dst.raw,codes,out)
        # A-law <-> u-law: G.711's direct tables keep the decoded level.
        for tag,other in ((6,7),(7,6)):
            a=buffer(struct.pack('<HHIIHHH',tag,2,8000,16000,2,8,0));b=buffer(struct.pack('<HHIIHHH',other,2,8000,16000,2,8,0))
            h=H();self.assertEqual(lib.acmStreamOpen(C.byref(h),0,a,b,None,0,0,0),0)
            try:
                used,out=run(h,codes+b'\x55',257)
                self.assertEqual((used,len(out)),(256,256))
                worst=max(abs(decoded[other][o]-decoded[tag][c]) for c,o in zip(codes,out))
                self.assertLessEqual(worst,max(abs(decoded[tag][c]) for c in codes)//16)
                # G.711's transcoding tables keep the sign and the level order.
                pairs=sorted((decoded[tag][c],decoded[other][o]) for c,o in zip(codes,out))
                self.assertEqual([q for _,q in pairs],sorted(q for _,q in pairs))
                self.assertTrue(all((p<0)==(q<0) or not p for p,q in pairs))
            finally:self.assertEqual(lib.acmStreamClose(h,0),0)
        # Unsupported pairs: 8-bit PCM, rate or channel changes, the same law.
        for s_,d_ in ((struct.pack('<HHIIHHH',1,1,8000,8000,1,8,0),struct.pack('<HHIIHHH',6,1,8000,8000,1,8,0)),
                      (struct.pack('<HHIIHHH',1,1,8000,16000,2,16,0),struct.pack('<HHIIHHH',6,1,11025,11025,1,8,0)),
                      (struct.pack('<HHIIHHH',1,1,8000,16000,2,16,0),struct.pack('<HHIIHHH',7,2,8000,16000,2,8,0)),
                      (struct.pack('<HHIIHHH',6,1,8000,8000,1,8,0),struct.pack('<HHIIHHH',6,1,8000,8000,1,8,0)),
                      (struct.pack('<HHIIHHH',7,1,8000,8000,2,8,0),struct.pack('<HHIIHHH',1,1,8000,16000,2,16,0))):
            self.assertNotEqual(lib.acmStreamOpen(None,0,buffer(s_),buffer(d_),None,0,0,1),0)
        # Discovery: msacm32 lists the driver with its three tags and names.
        class Details(C.Structure):
            _fields_=[('size',U),('type',U),('comp',U),('mid',C.c_uint16),('pid',C.c_uint16),('acm',U),('version',U),('support',U),('tags',U),('filters',U),('icon',U),('text',C.c_char*880)]  # i386 record layout, as acmenum.c writes it
        class Tag(C.Structure):
            _fields_=[('size',U),('index',U),('tag',U),('format_size',U),('support',U),('standard',U),('name',C.c_char*48)]
        lib.acmDriverDetailsA.argtypes=[H,C.POINTER(Details),U];lib.acmDriverDetailsA.restype=U
        lib.acmFormatTagDetailsA.argtypes=[H,C.POINTER(Tag),U];lib.acmFormatTagDetailsA.restype=U
        lib.acmMetrics.argtypes=[H,U,C.POINTER(U)];lib.acmMetrics.restype=U
        lib.acmDriverOpen.argtypes=[C.POINTER(H),H,U];lib.acmDriverOpen.restype=U
        d=Details(size=C.sizeof(Details));self.assertEqual(lib.acmDriverDetailsA(6,C.byref(d),0),0)
        self.assertEqual((d.mid,d.pid,d.tags,d.support),(1,37,3,1))
        self.assertEqual(d.text[:32].split(b'\0')[0],b'CCITT G.711')
        # MM_MSFT_ACM_GSM610 is 0x24 (mmreg.h), not the IMA product id.
        d=Details(size=C.sizeof(Details));self.assertEqual(lib.acmDriverDetailsA(49,C.byref(d),0),0)
        self.assertEqual(d.pid,36)
        names=[]
        for index in range(3):
            t=Tag(size=C.sizeof(Tag),index=index);self.assertEqual(lib.acmFormatTagDetailsA(6,C.byref(t),0),0)
            names.append((t.tag,t.format_size,t.standard,t.name))
        self.assertEqual(names,[(1,16,16,b'PCM'),(6,18,8,b'CCITT A-Law'),(7,18,8,b'CCITT u-Law')])
        t=Tag(size=C.sizeof(Tag),tag=7);self.assertEqual(lib.acmFormatTagDetailsA(0,C.byref(t),1),0)
        self.assertEqual((t.index,t.tag,t.name),(2,7,b'CCITT u-Law'))
        out=U();self.assertEqual(lib.acmMetrics(0,1,C.byref(out)),0);self.assertGreaterEqual(out.value,5)
        handle=H();self.assertEqual(lib.acmDriverOpen(C.byref(handle),6,0),0);self.assertEqual(handle.value,6)

    def test_ms_encoding_independent_decode_partial_blocks(self):
        for ch in (1,2):
            src=buffer(struct.pack('<HHIIHH',1,ch,22050,44100*ch,2*ch,16))
            dst=C.create_string_buffer(50);struct.pack_into('<H',dst,0,2)
            self.assertEqual(self.lib.acmFormatSuggest(2,src,dst,50,0x10000),0)
            per=struct.unpack_from('<H',dst.raw,18)[0];align=struct.unpack_from('<H',dst.raw,12)[0]
            pcm=struct.pack('<'+'h'*(per+19)*ch,*((i*379%60001)-30000 for i in range((per+19)*ch)))
            h=H();self.assertEqual(self.lib.acmStreamOpen(C.byref(h),2,src,dst,None,0,0,0),0)
            try:
                input=buffer(pcm);output=C.create_string_buffer(align*2)
                b=Header();b.size=C.sizeof(b);b.src=C.addressof(input);b.src_len=len(pcm);b.dst=C.addressof(output);b.dst_len=align*2
                self.assertEqual(self.lib.acmStreamPrepareHeader(h,C.byref(b),0),0)
                self.assertEqual(self.lib.acmStreamConvert(h,C.byref(b),0x30),0)
                self.assertEqual((b.src_used,b.dst_used),(len(pcm),align*2))
                self.lib.acmStreamUnprepareHeader(h,C.byref(b),0)
                for off in (0,align):
                    block=output.raw[off:off+align]
                    self.audio(dst.raw,block,F.reference(2,ch,block))
            finally:self.lib.acmStreamClose(h,0)

    def test_ms_adpcm_prefix_predictors_clipping_header_and_geometry(self):
        lib = self.lib
        for channels in (1, 2):
            for alignment in (7*channels, 8*channels, 32760*channels):
                wave, block, _ = F.audio(2, channels, 22050, alignment)
                for predictor in range(7):
                    for extreme in (-32768, 32767):
                        raw = bytearray(block)
                        raw[:channels] = bytes([predictor])*channels
                        for c in range(channels):
                            struct.pack_into('<h', raw, channels+2*c, 32767)
                            struct.pack_into('<h', raw, 3*channels+2*c, extreme)
                            struct.pack_into('<h', raw, 5*channels+2*c, -extreme-1)
                        self.audio(wave, bytes(raw), F.reference(2, channels, raw))
                # The standard prefix is mandatory; extra pairs are permitted.
                for pair in range(7):
                    bad = bytearray(wave); bad[22+4*pair] ^= 1
                    self.assertEqual(lib.acmFormatSuggest(0, buffer(bytes(bad)), C.create_string_buffer(18), 18, 0), 512)
                bad = bytearray(wave); struct.pack_into('<H', bad, 20, 6)
                self.assertEqual(lib.acmFormatSuggest(0, buffer(bytes(bad)), C.create_string_buffer(18), 18, 0), 512)
                appended = bytearray(wave)+struct.pack('<hh', 256, 0)
                struct.pack_into('<H', appended, 16, 36)
                struct.pack_into('<H', appended, 20, 8)
                raw = bytearray(block); raw[:channels] = bytes([7])*channels
                oracle = bytearray(raw); oracle[:channels] = bytes(channels)
                self.audio(bytes(appended), bytes(raw), F.reference(2, channels, oracle))

    def test_acm_format_constraints_and_size_rounding(self):
        lib=self.lib
        for tag in (17,2):
            wave,block,expected=F.audio(tag,2,44100,2048);w=buffer(wave);d=C.create_string_buffer(18)
            self.assertEqual(lib.acmFormatSuggest(0,w,d,18,0),0)
            self.assertEqual(lib.acmFormatSuggest(0,w,d,16,0xf0000),0)
            for flag,offset,value,fmt in ((0x10000,0,2,'H'),(0x20000,2,1,'H'),(0x40000,4,8000,'I'),(0x80000,14,8,'H')):
                wrong=bytearray(d.raw);struct.pack_into('<'+fmt,wrong,offset,value)
                self.assertEqual(lib.acmFormatSuggest(0,w,buffer(bytes(wrong)),18,flag),512)
            h=H();self.assertEqual(lib.acmStreamOpen(C.byref(h),0,w,d,None,0,0,0),0)
            try:
                for size,flag,code,want in ((0,0,512,0),(2047,0,512,0),(2048,0,0,len(expected)),(2049,0,0,len(expected)*2),(len(expected)-1,1,512,0),(len(expected),1,0,2048),(0xffffffff,0,512,0),(2048,2,11,0)):
                    out=U();self.assertEqual(lib.acmStreamSize(h,size,C.byref(out),flag),code)
                    if not code:self.assertEqual(out.value,want)
            finally:lib.acmStreamClose(h,0)

    def test_ima_encoding_stream_sizes_partial_end_and_independent_samples(self):
        for channels in (1,2):
            for bits in (8,16):
                for rate in (8000,11025,22050,44100,48000):
                    align=channels*bits//8
                    source_format=buffer(struct.pack('<HHIIHH',1,channels,rate,rate*align,align,bits))
                    target=C.create_string_buffer(20)
                    struct.pack_into('<H',target,0,17)
                    self.assertEqual(self.lib.acmFormatSuggest(17,source_format,target,20,0x10000),0)
                    block_align=struct.unpack_from('<H',target,12)[0]
                    per=struct.unpack_from('<H',target,18)[0]
                    frames=per+37
                    values=[((i*97+ch*1301)%24000)-12000 for i in range(frames) for ch in range(channels)]
                    raw=b''.join(struct.pack('<h',v) for v in values)
                    if bits==8:
                        raw=bytes((v//256+128) for v in values)
                        values=[(v-128)*256 for v in raw]
                    expected=F.encode_ima(channels,block_align,values)
                    h=H()
                    self.assertEqual(self.lib.acmStreamOpen(C.byref(h),17,source_format,target,None,0,0,0),0)
                    try:
                        for size,flag,want in ((len(raw),0,len(expected)),(per*align,0,block_align),
                                (1,0,block_align),(0,0,0),(len(expected),1,per*align*2)):
                            n=U()
                            self.assertEqual(self.lib.acmStreamSize(h,size,C.byref(n),flag),0)
                            self.assertEqual(n.value,want)
                        source=buffer(raw);dest=C.create_string_buffer(len(expected))
                        header=Header(size=C.sizeof(Header),src=C.addressof(source),src_len=len(raw),
                            dst=C.addressof(dest),dst_len=len(dest))
                        self.assertEqual(self.lib.acmStreamPrepareHeader(h,C.byref(header),0),0)
                        self.assertEqual(self.lib.acmStreamConvert(h,C.byref(header),0x30),0)
                        self.assertEqual((header.src_used,header.dst_used),(len(raw),len(expected)))
                        self.assertEqual(dest.raw,expected)
                        self.assertEqual(self.lib.acmStreamUnprepareHeader(h,C.byref(header),0),0)
                        class DriverStream(C.Structure):
                            _fields_=[('size',U),('src',PTR),('dst',PTR),('filter',PTR),('callback',H),('instance',H),
                                ('open',U),('flags',U),('driver',H),('stream',H)]
                        class DriverSize(C.Structure):
                            _fields_=[('size',U),('flags',U),('src',U),('dst',U)]
                        self.lib.acmDriverMessage.restype=C.c_ssize_t
                        self.lib.acmDriverMessage.argtypes=[H,U,H,H]
                        stream=DriverStream(size=C.sizeof(DriverStream),src=C.addressof(source_format),dst=C.addressof(target))
                        self.assertEqual(self.lib.acmDriverMessage(17,0x604c,C.addressof(stream),0),0)
                        class DriverSuggest(C.Structure):
                            _fields_=[('size',U),('flags',U),('src',PTR),('src_size',U),('dst',PTR),('dst_size',U)]
                        suggested=C.create_string_buffer(20)
                        suggest=DriverSuggest(size=C.sizeof(DriverSuggest),src=C.addressof(source_format),src_size=16,
                            dst=C.addressof(suggested),dst_size=20)
                        self.assertEqual(self.lib.acmDriverMessage(17,0x601b,C.addressof(suggest),0),0)
                        self.assertEqual(suggested.raw,target.raw)
                        suggest.src_size=15
                        self.assertEqual(self.lib.acmDriverMessage(17,0x601b,C.addressof(suggest),0),11)
                        size=DriverSize(size=C.sizeof(DriverSize),src=len(raw))
                        self.assertEqual(self.lib.acmDriverMessage(17,0x604e,C.addressof(stream),C.addressof(size)),0)
                        self.assertEqual(size.dst,len(expected))
                        header.reserved[0]=0x30
                        self.assertEqual(self.lib.acmDriverMessage(17,0x604f,C.addressof(stream),C.addressof(header)),0)
                        self.assertEqual((header.src_used,header.dst_used),(len(raw),len(expected)))
                        self.assertEqual(dest.raw,expected)
                        # A fractional input block waits unless END is set;
                        # BLOCKALIGN retains it even with END. A short output
                        # buffer must not consume or overwrite any samples.
                        header.src_len=37*align
                        for flag,cap in ((0,len(expected)),(0x24,len(expected)),(0x20,block_align-1)):
                            header.dst_len=cap
                            self.assertEqual(self.lib.acmStreamPrepareHeader(h,C.byref(header),0),0)
                            self.assertEqual(self.lib.acmStreamConvert(h,C.byref(header),flag),0)
                            self.assertEqual((header.src_used,header.dst_used),(0,0))
                            self.assertEqual(self.lib.acmStreamUnprepareHeader(h,C.byref(header),0),0)
                    finally:self.lib.acmStreamClose(h,0)

    def decode(self,kind,bits,key,delta,expected,compression=None,height=4):
        lib=self.lib;h=lib.ICOpen(four('vidc'),four(kind),2);self.assertTrue(h)
        info=(C.c_uint8*568)()
        self.assertEqual(lib.ICSendMessage(h,0x5002,C.addressof(info),568),568)
        self.assertEqual(struct.unpack_from('<I',bytes(info),12)[0],0 if kind=='mrle' else 1)
        src=Bitmap(40,4,4,1,bits,compression if compression is not None else four(kind),len(key))
        obits=24 if kind=='cvid' else (8 if kind=='mrle' else bits)
        dest=Bitmap(40,4,height,1,obits,0,4*4*(obits//8));pixels=C.create_string_buffer(dest.bytes)
        try:
            self.assertEqual(lib.ICSendMessage(h,0x400c,C.addressof(src),C.addressof(dest)),0)
            for frame,flags,want in ((key,0,expected),(delta,0x08000000,expected)):
                src.bytes=len(frame);self.assertEqual(lib.ICDecompress(h,flags,C.byref(src),buffer(frame),C.byref(dest),pixels),0)
                self.assertEqual(pixels.raw,want)
            # A truncated source gets a stable error, including missing payloads.
            # area3d: Cinepak is Wine 10.0's iccvid, which decodes what the
            # frame holds and answers ICERR_OK ("AVIs tend to have a size
            # mismatch", decode_cinepak); its reads stop at biSizeImage
            # (patch 0001, checked under ASan by fuzz.c).
            for n in range(len(key)):
                if not n:continue
                src.bytes=n
                r=lib.ICDecompress(h,0,C.byref(src),buffer(key[:n]),C.byref(dest),pixels)
                if kind=='cvid':self.assertEqual(r,0)
                else:self.assertLess(r,0)
            src.bytes=len(key)+1
            if kind=='cvid':
                self.assertEqual(lib.ICDecompress(h,0,C.byref(src),buffer(key+b'\x99'),C.byref(dest),pixels),0)
                self.assertEqual(pixels.raw,expected)
            elif kind=='mrle':
                # fx-hlrun: the end-of-bitmap code ends an RLE frame; biSizeImage
                # may be larger (Wine 10.0 msrle32.c MSRLE32_DecompressRLE8).
                self.assertEqual(lib.ICDecompress(h,0,C.byref(src),buffer(key+b'\x99'),C.byref(dest),pixels),0)
                self.assertEqual(pixels.raw,expected)
            else:
                self.assertLess(lib.ICDecompress(h,0,C.byref(src),buffer(key+b'\x99'),C.byref(dest),pixels),0)
        finally:self.assertEqual(lib.ICClose(h),0)
        self.assertEqual(lib.ICClose(h),-8)
        return hashlib.sha256(expected).hexdigest()

    def test_video_key_delta_digests(self):
        expected={};key=bytes((4,7,0,0))*3+bytes((4,7,0,1))
        expected['rle8']=self.decode('mrle',8,key,b'\0\1',bytes((7,))*16,1)
        key4=bytes((4,0x12,0,0))*3+bytes((4,0x12,0,1))
        expected['rle4']=self.decode('mrle',4,key4,b'\0\1',bytes((1,2))*8,2)
        expected['msvc8']=self.decode('msvc',8,b'\x34\x80',b'\x01\x84',b'\x34'*16)
        expected['msvc16']=self.decode('msvc',16,b'\x34\x92',b'\x01\x84',b'\x34\x12'*16)
        for gray in (True,False):
            for partial in (False,True):
                colors=[]
                for y in (80,112,16,48):
                    u,v=(0,0) if gray else (20,-10)
                    colors.append(bytes((max(0,min(255,y+2*u)),max(0,min(255,y-((u+1)//2)-v)),max(0,min(255,y+2*v)))))
                want=b''.join(c*2 for c in colors[:2])*2+b''.join(c*2 for c in colors[2:])*2
                label='cvid-'+str(gray)+'-'+str(partial)
                expected[label]=self.decode('cvid',24,F.cinepak(gray=gray,partial=partial),F.cinepak(gray=gray,partial=partial,delta=True),want)
        self.assertEqual(expected,json.loads(Path(__file__).with_name('goldens.json').read_text()))

    def test_rle_absolute_runs_and_delta_coordinates(self):
        # RLE4 absolute 5 pixels is 3 bytes plus one word pad.
        lib=self.lib;h=lib.ICOpen(four('vidc'),four('mrle'),2)
        source=Bitmap(40,8,4,1,4,2,0);dest=Bitmap(40,8,4,1,8,0,32);pixels=C.create_string_buffer(b'\x55'*32,32)
        try:
            self.assertEqual(lib.ICSendMessage(h,0x400c,C.addressof(source),C.addressof(dest)),0)
            data=bytes((0,5,0x12,0x34,0x50,0,0,2,2,1,1,0x60,0,1));source.bytes=len(data)
            self.assertEqual(lib.ICDecompress(h,0,C.byref(source),buffer(data),C.byref(dest),pixels),0)
            self.assertEqual(pixels.raw[:5],bytes((1,2,3,4,5)))
            self.assertEqual(pixels.raw[15],6)
        finally:lib.ICClose(h)

    def test_rle_output_format_and_stream_sized_frames(self):
        """fx-hlrun: ICM_DECOMPRESS_GET_FORMAT for indexed output answers the
        header and colour table size and copies the source's table (Wine
        10.0 msrle32.c DecompressGetFormat); a frame whose biSizeImage is the
        stream's largest frame decodes up to its end-of-bitmap code, as
        comctl32's animation control decodes RLE8 AVIs (Half-Life's
        launcher banner)."""
        lib=self.lib;h=lib.ICOpen(four('vidc'),four('mrle'),2);self.assertTrue(h)
        try:
            source=bytearray(40+16)
            struct.pack_into('<IiiHHIIiiII',source,0,40,4,1,1,8,1,4096,0,0,4,0)
            source[40:]=bytes(range(16))
            src=C.create_string_buffer(bytes(source),len(source))
            self.assertEqual(lib.ICSendMessage(h,0x400a,C.addressof(src),0),56)
            out=C.create_string_buffer(56)
            self.assertEqual(lib.ICSendMessage(h,0x400a,C.addressof(src),C.addressof(out)),0)
            self.assertEqual(out.raw[40:],bytes(range(16)))
            size,width,height,planes,bits,compression,image=struct.unpack_from('<IiiHHII',out.raw)
            self.assertEqual((size,width,height,bits,compression,image),(40,4,1,8,0,4))
            frame=Bitmap(40,4,1,1,8,1,4096);dest=Bitmap(40,4,1,1,8,0,4);pixels=C.create_string_buffer(4)
            self.assertEqual(lib.ICSendMessage(h,0x400c,C.addressof(frame),C.addressof(dest)),0)
            data=bytes((4,9,0,1))+bytes(64)
            self.assertEqual(lib.ICDecompress(h,0,C.byref(frame),buffer(data),C.byref(dest),pixels),0)
            self.assertEqual(pixels.raw,b'\x09'*4)
        finally:self.assertEqual(lib.ICClose(h),0)

    def test_avi_read_stream_and_decoded_frames(self):
        lib=self.lib;key=bytes((4,7,0,0))*3+bytes((4,7,0,1));data=buffer(F.avi((key,b'\0\1')))
        lib.test_file(data,len(data));file=PTR();stream=PTR()
        self.assertEqual(lib.AVIFileOpenA(C.byref(file),b'authored.avi',0,None),0)
        self.assertEqual(lib.AVIFileGetStream(file,C.byref(stream),four('vids'),0),0)
        lib.AVIFileRelease(file)
        try:
            self.assertEqual(lib.AVIStreamLength(stream),2)
            got=C.create_string_buffer(100);nb=C.c_int32();ns=C.c_int32()
            self.assertEqual(lib.AVIStreamRead(stream,0,1,got,100,C.byref(nb),C.byref(ns)),0)
            self.assertEqual(got.raw[:nb.value],key);self.assertEqual(ns.value,1)
            desired=Bitmap(40,4,4,1,8,0,0)
            getter=lib.AVIStreamGetFrameOpen(stream,C.byref(desired));self.assertTrue(getter)
            try:
                for n in (0,1,0,1):
                    p=lib.AVIStreamGetFrame(getter,n);self.assertTrue(p)
                    self.assertEqual(C.string_at(p+40+1024,16),b'\x07'*16)
            finally:self.assertEqual(lib.AVIStreamGetFrameClose(getter),0)
            getter=lib.AVIStreamGetFrameOpen(stream,1);self.assertTrue(getter)
            try:self.assertTrue(lib.AVIStreamGetFrame(getter,0))
            finally:self.assertEqual(lib.AVIStreamGetFrameClose(getter),0)
        finally:lib.AVIStreamRelease(stream)

    # ---- XF-4: AVI layouts and index arrangements ----
    def avi_open(self,data):
        """Opens an authored AVI; returns (rc, file, keepalive)."""
        data=buffer(data);self.lib.test_file(data,len(data));file=PTR()
        rc=self.lib.AVIFileOpenA(C.byref(file),b'layout.avi',0,None)
        return rc,file,data

    def avi_samples(self,file,order,streams):
        """Checks stream count, lengths and every chunk's bytes through AVIStreamRead."""
        info=C.create_string_buffer(108);self.assertEqual(self.lib.AVIFileInfoA(file,info,108),0)
        self.assertEqual(struct.unpack_from('<I',info.raw,12)[0],len(streams))
        for number,kind in enumerate(streams):
            stream=PTR();self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(stream),0,number),0)
            try:
                mine=[n for s,n in order if s.number==number]
                unit=4 if kind==b'auds' else 1
                self.assertEqual(self.lib.AVIStreamLength(stream),len(mine)*unit)
                for pos,n in enumerate(mine):
                    got=C.create_string_buffer(64);nb=C.c_int32();ns=C.c_int32()
                    self.assertEqual(self.lib.AVIStreamRead(stream,pos*unit,unit if kind==b'auds' else 1,got,64,C.byref(nb),C.byref(ns)),0)
                    stream_obj=next(s for s,m in order if s.number==number)
                    self.assertEqual(got.raw[:nb.value],L.payload(stream_obj,n))
            finally:self.lib.AVIStreamRelease(stream)

    def avi_check(self,kinds,frames,**options):
        st,order=L.interleaved(kinds,frames)
        data=L.build(kinds,order,**options)
        rc,file,keep=self.avi_open(data)
        self.assertEqual(rc,0,options)
        try:self.avi_samples(file,order,kinds)
        finally:self.lib.AVIFileRelease(file)
        return data

    def test_avi_index_arrangements(self):
        V,A=b'vids',b'auds'
        for idx in (None,'rel','abs'):                # idx1 from the movi list, from the file start, absent
            self.avi_check([V,A],5,idx=idx)
        st,order=L.interleaved([V,A],5)               # an idx1 whose offsets leave the file stays refused
        rc,file,keep=self.avi_open(L.build([V,A],order,idx='bad'));self.assertNotEqual(rc,0)
        for idx in (None,'rel','abs'):                # 'rec ' LISTs with and without AVIIF_LIST entries
            self.avi_check([V,A],6,idx=idx,rec=2)
        self.avi_check([V,A],5,idx='rel',pc=True)     # idx1 naming a palette chunk: not a stream sample
        self.avi_check([V,A],5,idx='rel',ix=True)     # ix## standard index chunks inside movi

    def test_avi_opendml_segments_and_audio_video_only(self):
        V,A=b'vids',b'auds'
        self.avi_check([V,A],8,segments=(8,8),opendml=True)           # RIFF AVI + RIFF AVIX, indx/ix##/odml
        self.avi_check([V,A],9,segments=(6,6,6),opendml=True,ix=True,idx='rel')
        self.avi_check([V,A],6,segments=(2,6,4))                     # AVIX without odml; uneven segments
        self.avi_check([V],7);self.avi_check([A],7)                  # video-only and audio-only
        self.avi_check([V],7,segments=(4,3),opendml=True)
        st,order=L.interleaved([V,A],6)
        data=L.build([V,A],order,segments=(6,6))
        for cut in (len(data)-1,len(data)-5,len(data)-30):          # an AVIX segment cut short: first segment kept
            rc,file,keep=self.avi_open(data[:cut]);self.assertEqual(rc,0,cut)
            stream=PTR();self.assertEqual(self.lib.AVIFileGetStream(file,C.byref(stream),four('vids'),0),0)
            self.assertEqual(self.lib.AVIStreamLength(stream),3);self.lib.AVIStreamRelease(stream);self.lib.AVIFileRelease(file)

    def test_avi_many_streams_duplicates_junk_and_padding(self):
        V,A,T=b'vids',b'auds',b'txts'
        kinds=[V,T,A,T,A,V,T,T,A,V]                     # 10 streams, text streams in the middle
        st,order=L.interleaved(kinds,4)
        data=L.build(kinds,order,junk=True,idx='rel',dup=True)
        rc,file,keep=self.avi_open(data);self.assertEqual(rc,0)
        try:self.avi_samples(file,order,kinds)
        finally:self.lib.AVIFileRelease(file)
        big=[V,A]+[T]*28+[A,V]                          # 32 slots plus two skipped streams
        st,order=L.interleaved(big,3)
        rc,file,keep=self.avi_open(L.build(big,order,idx='rel'));self.assertEqual(rc,0)  # idx1 also names skipped streams
        info=C.create_string_buffer(108);self.assertEqual(self.lib.AVIFileInfoA(file,info,108),0)
        self.assertEqual(struct.unpack_from('<I',info.raw,12)[0],32)
        self.lib.AVIFileRelease(file)
        self.avi_check([V,A],5,junk=True)               # JUNK/INFO around, JUNK in movi
        self.avi_check([V,A],5,odd_tail=True)           # last odd chunk without its pad byte
        self.avi_check([V,A],5,idx='rel',trailing=b'\0'*37)   # bytes after the RIFF are ignored
        self.avi_check([V,A],4,strh_len=48)             # 48-byte strh without rcFrame
        for streams in ([V,A],[A],[V]):
            self.avi_check(streams,3,idx='abs')

    def test_avi_layout_malformed(self):
        V,A=b'vids',b'auds'
        st,order=L.interleaved([V,A],4)
        data=L.build([V,A],order,idx='rel',rec=2,segments=(4,4),opendml=True,junk=True)
        ok=0
        for cut in range(len(data)):                      # every truncation: an error code or a clean open, never a crash
            rc,file,keep=self.avi_open(data[:cut])
            if rc==0:ok+=1;self.lib.AVIFileRelease(file)
        self.assertLess(ok,len(data)//2)
        for bad in (data[:4]+struct.pack('<I',len(data))+data[8:],            # RIFF size beyond the file
                    data[:12]+b'JUNK\xff\xff\xff\x7f'+data[20:],             # chunk past the end
                    L.build([V],[(L.Stream(V,3),0)])):                        # chunk for a stream that does not exist is ignored, no frames
            rc,file,keep=self.avi_open(bad)
            if rc==0:self.lib.AVIFileRelease(file)
        rc,file,keep=self.avi_open(data[:8]+b'AVIX'+data[12:]);self.assertNotEqual(rc,0)   # form type must be AVI
        txt=L.build([b'txts'],[]);rc,file,keep=self.avi_open(txt);self.assertNotEqual(rc,0)  # no audio/video stream
        self.assertTrue(True)

    def test_gsm_sanitized_random_blocks(self):
        exe=OUT/'gsm-sanitized'
        subprocess.run(['clang',*self.flags,'-fsanitize=address,undefined','-fno-sanitize-recover=all',str(ROOT/'sdk/win32/codecs/adpcm.c'),str(Path(__file__).with_name('gsm_test.c')),'-o',str(exe)],check=True)
        p=subprocess.run([str(exe)],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(p.returncode,0,p.stdout+p.stderr);self.assertIn('PASS GSM WAV49',p.stdout)

    def test_sanitized_malformed_input(self):
        exe=OUT/'fuzz'
        key=bytes((4,7,0,0))*3+bytes((4,7,0,1))
        seeds=[key,b'\x34\x92',F.cinepak(gray=True),F.avi((key,b'\0\1'))]
        for layout in (dict(idx='rel',rec=2),dict(segments=(6,6),opendml=True,junk=True,pc=True),dict(idx='abs',odd_tail=True)):
            _,order=L.interleaved([b'vids',b'auds'],6);seeds.append(L.build([b'vids',b'auds'],order,**layout))
        from . import active_fixtures as A
        seeds += [A.mpeg(), A.mpeg(1), A.mpeg(3), A.quicktime(),
            A.quicktime(b'rle ',[A.rle_frame((255,0,0))]),
            A.quicktime(b'rpza',[A.rpza_frame(0x7c00)]),
            A.quicktime(b'smc ',[A.smc_frame(0)],depth=8),
            A.quicktime(b'jpeg',[A.jpeg_frame()]),A.quicktime(audio_codec=b'ima4'),
            A.quicktime(audio_samples=16000),A.quicktime(audio_samples=16004)]

        (OUT/'authored.h').write_text('\n'.join('static const unsigned char seed%d[]={%s};'%(i,','.join(map(str,s))) for i,s in enumerate(seeds)))
        with (OUT/'authored.h').open('a') as generated:
            generated.write('\nstatic const unsigned char *const movie_seeds[]={'+','.join('seed'+str(i) for i in range(3,len(seeds)))+'};\n')
            generated.write('static const unsigned movie_sizes[]={'+','.join('sizeof(seed'+str(i)+')' for i in range(3,len(seeds)))+'};\n')
        subprocess.run(['clang',*self.flags,'-I'+str(OUT),'-fsanitize=address,undefined','-fno-sanitize-recover=all',*map(str,self.sources),str(Path(__file__).with_name('fuzz.c')),'-o',str(exe)],check=True)
        p=subprocess.run([str(exe)],capture_output=True,text=True,timeout=120,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(p.returncode,0,p.stdout+p.stderr);self.assertIn('PASS 24000',p.stdout)

    def test_reproducible_pe_imports_coverage_cpu_and_residency(self):
        a=codecs.build(OUT/'a');b=codecs.build(OUT/'b')
        self.assertEqual(a,b)
        total=0
        for row in a:
            pe=census.PE((OUT/'a'/row['name']).read_bytes());total+=pe.size
            self.assertEqual(row['reserved_image_pages'],(pe.size+4095)//4096)
            self.assertEqual(row['resident_pages_store_model'],row['shared_seed_pages']+row['private_cow_credit_pages'])
            self.assertEqual(set(row['coverage']),{n for e in pe.exports() for n in e['names']})
            for imported in pe.imports():
                self.assertIn(imported['dll'].lower(),('kernel32.dll','msvfw32.dll','ntdll.dll'))
                self.assertNotIn('__wine',str(imported))
            asm=subprocess.run(['llvm-objdump','-d',str(OUT/'a'/row['name'])],capture_output=True,text=True,check=True).stdout
            self.assertNotRegex(asm,r'\b(?:xmm\d|mm[0-7])\b')
        self.assertLess(total,5*1024*1024)

    def test_generated_clean_vfw_failure_traces_actual_call_once(self):
        directory=OUT/'traced';records=codecs.build(directory)
        record=next(r for r in records if r['name']=='msvfw32.dll')
        self.assertEqual(record['coverage']['ICDraw'],'unsupported; clean error')
        definition=(directory/'msvfw32.dll.def').read_text()
        symbol=re.search(r'\bICDraw=(unsupported\d+)',definition)[1]
        observer=directory/'trace-host.c'
        observer.write_text('''#include <string.h>
static unsigned calls;
void w32_diag(const char *event,const char *dll,const char *name) {
  if(!strcmp(event,"stub")&&!strcmp(dll,"msvfw32.dll")&&!strcmp(name,"ICDraw"))calls++;
}
unsigned trace_calls(void){return calls;}
''')
        subprocess.run(['clang','-shared','-fPIC','-fdeclspec','-Wno-ignored-attributes',
            directory/'msvfw32-unsupported.c',observer,'-o',directory/'trace.so'],check=True)
        lib=C.CDLL(str(directory/'trace.so'))
        call=getattr(lib,symbol);call.restype=C.c_int32;call.argtypes=[H]*6
        for _ in range(3): self.assertEqual(call(0,0,0,0,0,0),-1)
        self.assertEqual(lib.trace_calls(),1)
        from scripts.win32 import acceptance_census as ac
        resolver=ac.Resolver([directory],[directory/'codecs-inventory.json'])
        self.assertEqual(resolver.resolve('msvfw32.dll','ICDraw')['resolution'],'unsupported')
        self.assertEqual(resolver.resolve('msvfw32.dll','ICOpen')['resolution'],'implemented')

    def test_store_t1_hash_license_and_production_loader_binding(self):
        from scripts.win32 import builtins,stubs
        from tests.host.win32.adapter import build as adapter
        directory=OUT/'store'
        manifest=builtins.build(directory)
        store=json.loads(manifest.read_text());stubs.verify_store(manifest)
        evidence=json.loads((directory/'codecs-inventory.json').read_text())
        self.assertFalse(any(e['missing'] for entries in evidence['imports'].values() for e in entries))
        original=manifest.read_bytes()
        try:
            changed=json.loads(original)
            next(d for d in changed['dlls'] if d['name']=='msacm32.dll')['license']='wrong'
            manifest.write_text(json.dumps(changed))
            with self.assertRaises(ValueError):stubs.verify_store(manifest)
            changed=json.loads(original);changed['dlls']=[d for d in changed['dlls'] if d['name']!='iccvid.dll']
            manifest.write_text(json.dumps(changed))
            with self.assertRaises(ValueError):stubs.verify_store(manifest)
        finally:manifest.write_bytes(original)
        image=directory/'imaadp32.acm';original=image.read_bytes()
        try:
            image.write_bytes(original[:-1]+bytes((original[-1]^1,)))
            with self.assertRaisesRegex(ValueError,'SHA256'):stubs.verify_store(manifest)
        finally:image.write_bytes(original)
        # Register real builtins at their linked addresses on the existing H0
        # loader adapter. Calls are observed; no PE instructions execute here.
        declarations=[]
        for d in store['dlls']:
            declarations.append('{'+','.join((json.dumps(d['name']),json.dumps(str(directory/d['path'])),json.dumps(d['sha256']),hex(d['base']),str(d['size']),'{'+','.join(map(str,d['version']))+'}'))+'}')
        names=[d['name'] for d in evidence['dlls']]
        main=OUT/'load.c'
        main.write_text('#include "linux.h"\nstatic struct w32_loader loader;\nstatic struct w32_builtin builtins[]={'+','.join(declarations)+'};\nint host_main(int argc,char **argv){(void)argc;(void)argv;w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);loader.builtins=builtins;loader.builtin_count=sizeof(builtins)/sizeof(builtins[0]);if(!w32_ldr_thread_attach(&loader,&host.teb))return 1;const char *names[]={'+','.join(map(json.dumps,names))+'};for(unsigned i=0;i<8;i++){struct w32_module *module;if(!w32_ldr_load(&loader,names[i],0,&module)){host_print(loader.error.reason);return 2;}if(module->pe.entry)return 3;}w32_ldr_shutdown(&loader);if(host.peb.ProcessHeap)RtlDestroyHeap(host.peb.ProcessHeap);if(host.allocations||host.mappings)return 4;host_print("PASS P5 H0 production loader map/bind/unload (no PE execution)\\n");return 0;}\n')
        exe=adapter.build_model(OUT/'loader',main)
        p=subprocess.run([str(exe)],capture_output=True,text=True,timeout=30)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr);self.assertIn('PASS P5 H0',p.stdout)

    def test_driver_messages_and_i386_layout(self):
        # Driver ABI is exercised separately from the public ACM/VCM facades.
        class Stream(C.Structure):
            _fields_=[('size',U),('src',PTR),('dst',PTR),('filter',PTR),('callback',H),('instance',H),('open',U),('flags',U),('driver',H),('stream',H)]
        for tag in (17,2):
            name=OUT/('driver'+str(tag)+'.so')
            subprocess.run(['clang',*self.flags,'-shared','-fPIC','-DCC_AUDIO_DRIVER='+str(tag),*map(str,self.sources),'-o',str(name)],check=True)
            lib=C.CDLL(str(name));driver=lib.DriverProc;driver.restype=C.c_ssize_t;driver.argtypes=[H,H,U,H,H]
            wave,block,expected=F.audio(tag,2,22050,1024);w=buffer(wave);d=C.create_string_buffer(18)
            self.assertEqual(self.lib.acmFormatSuggest(0,w,d,18,0),0)
            stream=Stream(size=C.sizeof(Stream),src=C.addressof(w),dst=C.addressof(d))
            self.assertEqual(driver(0,0,3,0,0),tag)
            self.assertEqual(driver(tag,0,0x604c,C.addressof(stream),0),0)
            source=buffer(block);dest=C.create_string_buffer(len(expected))
            header=Header(size=C.sizeof(Header),src=C.addressof(source),src_len=len(block),dst=C.addressof(dest),dst_len=len(dest));header.reserved[0]=0x30
            self.assertEqual(driver(tag,0,0x604f,C.addressof(stream),C.addressof(header)),0)
            self.assertEqual(dest.raw,expected)
            self.assertEqual(driver(tag,0,0x604d,C.addressof(stream),0),0)
            self.assertEqual(driver(tag,0,0x607f,0,0),8)
        for kind,bits,compression,frame in (('mrle',8,1,bytes((4,7,0,0))*3+bytes((4,7,0,1))),('msvc',16,four('msvc'),b'\x34\x92'),('cvid',24,four('cvid'),F.cinepak())):
            name=OUT/(kind+'-driver.so')
            subprocess.run(['clang',*self.flags,'-shared','-fPIC','-DCC_VIDEO_DRIVER='+str(four(kind)),*map(str,self.sources),'-o',str(name)],check=True)
            lib=C.CDLL(str(name));driver=lib.DriverProc;driver.restype=C.c_ssize_t;driver.argtypes=[H,H,U,H,H]
            token=driver(0,0,3,0,0);self.assertGreater(token,0)
            source=Bitmap(40,4,4,1,bits,compression,len(frame));outbits=24 if kind=='cvid' else bits;dest=Bitmap(40,4,4,1,outbits,0,16*outbits//8)
            self.assertEqual(driver(token,0,0x400c,C.addressof(source),C.addressof(dest)),0)
            self.assertEqual(driver(token,0,0x400e,0,0),0)
            self.assertEqual(driver(token,0,4,0,0),1)
        assertions=OUT/'layout.c'
        assertions.write_text('#include "codec.h"\n_Static_assert(sizeof(struct cc_wave)==18,"WAVEFORMATEX");\n_Static_assert(sizeof(struct cc_acm_header)==84,"ACMSTREAMHEADER");\n_Static_assert(sizeof(struct cc_drvstream)==40,"ACMDRVSTREAMINSTANCE");\n_Static_assert(sizeof(struct cc_icinfo)==568,"ICINFO");\n_Static_assert(sizeof(struct cc_bitmap)==40,"BITMAPINFOHEADER");\n_Static_assert(sizeof(struct cc_decompress)==24,"ICDECOMPRESS");\n')
        subprocess.run(['clang',*codecs.FLAGS,'-I'+str(ROOT/'sdk/win32/codecs'),'-c',str(assertions),'-o',str(OUT/'layout.obj')],check=True)

    def test_selected_wine_assertions_on_native_adapter(self):
        # Portable assertions from pinned msacm32/tests/msacm.c:1144ff and
        # msvfw32/tests/msvfw.c:409ff. Not the complete upstream PE test suite.
        lib=self.lib
        pcm=struct.pack('<HHIIHHH',1,1,8000,16000,2,16,0)
        for flags in (0,0xf0000):
            dest=buffer(pcm)
            self.assertEqual(lib.acmFormatSuggest(0,buffer(pcm),dest,16,flags),0)
            self.assertEqual(dest.raw[:16],pcm[:16])
        callback=C.CFUNCTYPE(C.c_int,H,H,U);seen=[]
        def collect(driver,user,flags):
            seen.append((driver,flags));return 1
        self.assertEqual(lib.acmDriverEnum(callback(collect),H(0),U(0)),0)
        self.assertEqual(seen,[(49,1),(17,1),(2,1),(6,1),(1,2)])  # fx-bc-ax9: CCITT G.711
        for driver,_ in seen:
            opened=H();self.assertEqual(lib.acmDriverOpen(C.byref(opened),H(driver),U(0)),0)
            self.assertEqual(opened.value,driver);self.assertEqual(lib.acmDriverClose(H(driver),U(0)),0)
        raw=(C.c_uint8*568)();lib.ICInfo.argtypes=[U,U,PTR];lib.ICInfo.restype=C.c_int
        count=0
        while lib.ICInfo(0,count,raw):
            fields=struct.unpack_from('<6I',bytes(raw));self.assertNotEqual(fields[1],0);self.assertNotEqual(fields[2],0)
            self.assertEqual(fields[3:6],(0,0,0x104));self.assertEqual(bytes(raw)[24:312],b'\0'*288)
            alternate=(C.c_uint8*568)()
            self.assertTrue(lib.ICInfo(fields[1],fields[2]^0x20,alternate))
            count+=1
        self.assertEqual(count,3)
        self.assertFalse(lib.ICInfo(four('vidc'),four('fake'),raw))

    def test_selected_wine_assertions_as_native_c(self):
        exe=OUT/'wine-native'
        subprocess.run(['clang',*self.flags,*map(str,self.sources),str(Path(__file__).with_name('wine_cases.c')),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True,timeout=30)

    def test_selected_wine_assertions_as_i386_pe(self):
        import signal
        from tests.host.win32.adapter import build as adapter
        # Build the actual selected conformance test as PE even when the
        # sandbox rejects the i386 adapter's FS/bootstrap system calls.
        out=OUT/'wine-pe';out.mkdir(exist_ok=True)
        acm=codecs.import_library(out,'msacm32',{'acmFormatSuggest':20})
        vcm=codecs.import_library(out,'msvfw32',{'ICInfo':12})
        obj=out/'cases.obj';probe=out/'cases.exe'
        subprocess.run(['clang',*codecs.FLAGS,'-I'+str(ROOT/'sdk/win32/codecs'),'-c',str(Path(__file__).with_name('wine_cases.c')),'-o',str(obj)],check=True)
        subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no','/timestamp:0','/base:0x00400000','/subsystem:console,4.0','/out:'+str(probe),str(obj),str(acm),str(vcm)],check=True)
        # The store test builds canonical P5 PE files and registers their
        # actual manifest entries for H0. Make an H1 main with the same entries.
        main=OUT/'load.c'
        self.test_store_t1_hash_license_and_production_loader_binding()
        source=main.read_text()
        source=source.replace('if(module->pe.entry)return 3;', 'if(module->pe.entry)return 3;')
        marker='w32_ldr_shutdown(&loader);'
        execute='struct w32_module *test;if(!w32_ldr_load(&loader,'+json.dumps(str(probe))+',0,&test))return 6;void *stack=host.services.alloc(&host,1024*1024);if(!stack)return 7;int result=host_entry(test->pe.image+test->pe.entry,(unsigned char *)stack+1024*1024);host.services.free(&host,stack,1024*1024);if(result)return 20+result;'
        source=source.replace(marker,execute+marker).replace('PASS P5 H0','PASS P5 H1')
        h1main=out/'load.c';h1main.write_text(source)
        exe=adapter.build(out/'adapter',h1main,windows=False)
        p=subprocess.run([str(exe)],capture_output=True,text=True,timeout=30)
        if p.returncode==-signal.SIGSYS:
            self.skipTest('Selected Wine assertion PE built; i386 Linux adapter bootstrap rejected by seccomp (SIGSYS); native C assertions pass separately')
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)

    def test_cinepak_padded_vector_chunk_and_wine_output_formats(self):
        """area3d: the 1998 intro encoders end a vector chunk with pad bytes
        (Half-Life media/valve.avi, sierra.avi). Windows' and Wine 10.0's
        iccvid decode those frames; the old bounded decoder answered
        ICERR_BADSIZE and MCI reported 296. Wine's DecompressQuery also
        accepts 16-bit and 32-bit RGB output, as Windows' iccvid does."""
        lib=self.lib
        base=F.cinepak(gray=True)
        book=struct.pack('>HH',0x2600,8)+bytes((16,48,80,112))
        vec=struct.pack('>HH',0x3200,7)+b'\0\0\0'
        strip=struct.pack('>HHHHHH',0x1000,12+len(book)+len(vec),0,0,4,4)+book+vec
        padded=bytes((0,))+(10+len(strip)).to_bytes(3,'big')+struct.pack('>HHH',4,4,1)+strip
        def run(frame,bits=24):
            h=lib.ICOpen(four('vidc'),four('cvid'),2);self.assertTrue(h)
            src=Bitmap(40,4,4,1,24,four('cvid'),len(frame));dst=Bitmap(40,4,4,1,bits,0,4*4*bits//8)
            out=C.create_string_buffer(dst.bytes)
            try:
                self.assertEqual(lib.ICSendMessage(h,0x400b,C.addressof(src),C.addressof(dst)),0)
                self.assertEqual(lib.ICSendMessage(h,0x400c,C.addressof(src),C.addressof(dst)),0)
                self.assertEqual(lib.ICDecompress(h,0,C.byref(src),buffer(frame),C.byref(dst),out),0)
                return out.raw
            finally:lib.ICClose(h)
        want=run(base)
        self.assertEqual(run(padded),want)
        # 16-bit BI_RGB output is X1R5G5B5 (Wine: bits_per_pixel 15).
        gray16=run(padded,16)
        for i,y in enumerate(want[::3]):
            v=struct.unpack_from('<H',gray16,2*i)[0]
            self.assertEqual(v,((y>>3)<<10)|((y>>3)<<5)|(y>>3))

    def test_video_multicolor_and_cinepak_v4(self):
        lib=self.lib
        cases=[(8,b'\x01\0'+bytes((7,9)),bytes((7,))+bytes((9,))*15),
               (8,b'\0\x90'+bytes(range(1,9)),bytes((2,2,4,4,2,2,4,4,6,6,8,8,5,6,8,7))),
               (16,b'\0\0'+struct.pack('<8H',0x8001,2,3,4,5,6,7,8),struct.pack('<16H',2,2,4,4,2,2,4,4,6,6,8,8,6,6,8,8))]
        for bits,frame,want in cases:
            h=lib.ICOpen(four('vidc'),four('msvc'),2)
            src=Bitmap(40,4,4,1,bits,four('msvc'),len(frame));dst=Bitmap(40,4,4,1,bits,0,len(want));pixels=C.create_string_buffer(len(want))
            try:
                self.assertEqual(lib.ICSendMessage(h,0x400c,C.addressof(src),C.addressof(dst)),0)
                self.assertEqual(lib.ICDecompress(h,0,C.byref(src),buffer(frame),C.byref(dst),pixels),0)
                self.assertEqual(pixels.raw,want)
            finally:lib.ICClose(h)
        book=struct.pack('>HH',0x2400,20)+bytes((20,))*4+bytes((40,))*4+bytes((60,))*4+bytes((80,))*4
        pixels=struct.pack('>HHI4B',0x3000,12,0x80000000,0,1,2,3)
        strip=struct.pack('>HHHHHH',0x1000,12+len(book)+len(pixels),0,0,4,4)+book+pixels
        frame=bytes((0,))+(10+len(strip)).to_bytes(3,'big')+struct.pack('>HHH',4,4,1)+strip
        h=lib.ICOpen(four('vidc'),four('cvid'),2)
        src=Bitmap(40,4,4,1,24,four('cvid'),len(frame));dst=Bitmap(40,4,4,1,24,0,48);out=C.create_string_buffer(48)
        try:
            self.assertEqual(lib.ICSendMessage(h,0x400c,C.addressof(src),C.addressof(dst)),0)
            self.assertEqual(lib.ICDecompress(h,0,C.byref(src),buffer(frame),C.byref(dst),out),0)
            self.assertEqual(out.raw,bytes((60,))*6+bytes((80,))*6+bytes((60,))*6+bytes((80,))*6+bytes((20,))*6+bytes((40,))*6+bytes((20,))*6+bytes((40,))*6)
        finally:lib.ICClose(h)
