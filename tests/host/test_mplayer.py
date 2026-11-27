"""fx-mplayer: generated media, production MCI client and native UI model."""
import os
from pathlib import Path
import struct
import subprocess
import unittest
from tests.host.win32.media import fixtures as F
from tests.host.win32.media import test_media as M
from tests.host.win32.audio.fixture import soundfont

ROOT=Path(__file__).resolve().parents[2]
HERE=ROOT/'tests/host/mplayer'
OUT=ROOT/'build/host/mplayer'


def run(exe,*args):
    p=subprocess.run([str(exe),*map(str,args)],capture_output=True,text=True,env=M.env(),timeout=120)
    if p.returncode:
        raise AssertionError(p.stdout+p.stderr)
    return p.stdout


class MediaPlayer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True,exist_ok=True)
        M.OUT.mkdir(parents=True,exist_ok=True)

    def test_selection_and_clipboard(self):
        exe=M.compile_program('mplayer-model',[HERE/'model_test.c',ROOT/'apps/mplayer/model.c',ROOT/'apps/libdeskui/clipstore.c',ROOT/'apps/desktop/protocol.c'])
        self.assertIn('PASS selection',run(exe))

    def test_idle_gate(self):
        exe=M.compile_program('mplayer-idle',[HERE/'idle_test.c',M.AUDIO/'mediaidle.c'])
        self.assertIn('PASS idle',run(exe))

    def test_smf_render_seek_position(self):
        smf=b'MThd'+struct.pack('>IHHH',6,0,1,96)+F.track([
            (0,b'\xc0\x00'),(0,b'\x90\x3c\x64'),(192,b'\x80\x3c\x00'),(0,b'\xff\x2f\x00')])
        (OUT/'song.mid').write_bytes(smf)
        (OUT/'song.rmi').write_bytes(F.chunk(b'RIFF',b'RMID'+F.chunk(b'data',smf)))
        (OUT/'authored.sf2').write_bytes(soundfont())
        exe=M.compile_program('mplayer-midi',[HERE/'midi_test.c',HERE/'real_synth.c',
            ROOT/'apps/mplayer/session.c',*M.MCI_SOURCES],['-DMPLAYER_REAL_SYNTH','-lm'])
        self.assertIn('PASS generated SMF/RMID',run(exe,OUT))

    def test_cd_session(self):
        M.CD.write_all(OUT)
        exe=M.compile_program('mplayer-cd',[HERE/'cd_test.c',ROOT/'apps/mplayer/session.c',*M.MCI_SOURCES],['-DMCI_TEST_CD'])
        self.assertIn('PASS CD session',run(exe,OUT))

    def test_runtime_lifetime(self):
        exe=M.compile_program('mplayer-runtime',[HERE/'runtime_test.c',ROOT/'apps/mplayer/runtime.c'],
            ['-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),'-pthread',
             '-Dkill=mp_kill','-Dwaitpid=mp_waitpid','-Dclose=mp_close'])
        self.assertIn('PASS sleeping broker queue',run(exe))

    def test_fm_fallback(self):
        smf=b'MThd'+struct.pack('>IHHH',6,0,1,96)+F.track([
            (0,b'\xc0\x00'),(0,b'\x90\x3c\x64'),(192,b'\x80\x3c\x00'),(0,b'\xff\x2f\x00')])
        (OUT/'song.mid').write_bytes(smf)
        exe=M.compile_program('mplayer-fm',[HERE/'fm_test.c',*M.MCI_SOURCES],['-DMPLAYER_TEST_FM'])
        self.assertIn('PASS absent SoundFont',run(exe,OUT))

    def test_avi_decoding_sync(self):
        media=M.Media();media.fixtures=OUT
        F.write_all(OUT)
        for kind in ('rle','dib','cvid'):
            _,_,pcm=F.avi_clip(width=4,height=4)
            # Rebuild explicit streams rather than editing RIFF offsets.
            compression={'rle':1,'dib':0,'cvid':int.from_bytes(b'cvid','little')}[kind]
            bits=24 if kind=='cvid' else 8
            fmt=struct.pack('<IiiHHIIiiII',40,4,4,1,bits,compression,0,0,0,256 if bits==8 else 0,0)
            if bits==8:fmt+=b''.join(bytes((i,i,i,0)) for i in range(256))
            vstr=struct.pack('<4s4sIHHIIIIIIIIhhhh',b'vids',b'cvid' if kind=='cvid' else b'mrle' if kind=='rle' else b'DIB ',0,0,0,0,1,15,0,6,0,0,0,0,0,4,4)
            astr=struct.pack('<4s4sIHHIIIIIIIIhhhh',b'auds',b'\0'*4,0,0,0,0,1,22050,0,8820,0,0,2,0,0,0,0)
            afmt=struct.pack('<HHIIHHH',1,1,22050,44100,2,16,0)
            headers=F.chunk(b'LIST',b'hdrl'+F.chunk(b'LIST',b'strl'+F.chunk(b'strh',vstr)+F.chunk(b'strf',fmt))+F.chunk(b'LIST',b'strl'+F.chunk(b'strh',astr)+F.chunk(b'strf',afmt)))
            movi=b'movi'
            from tests.host.win32.codecs.fixtures import cinepak
            for f in range(6):
                c=20+f*20
                video=bytes((4,c,0,0))*4+b'\0\1' if kind=='rle' else bytes([c])*16 if kind=='dib' else cinepak()
                movi+=F.chunk(b'01wb',pcm[f*2940:(f+1)*2940])+F.chunk(b'00dc',video)
            (OUT/f'mp-{kind}.avi').write_bytes(F.avi_index(F.chunk(b'RIFF',b'AVI '+headers+F.chunk(b'LIST',movi))))
            (OUT/'mp-audio.pcm').write_bytes(pcm)
        # Malformed raw headers and undersized frames must not read beyond
        # their declared RIFF/sample extents.
        original=(OUT/'mp-dib.avi').read_bytes()
        for name,field,value in [('planes',12,2),('width',4,0x7fffffff),('height',8,0x80000000)]:
            data=bytearray(original);at=data.index(b'strf')+8+field
            data[at:at+(2 if name=='planes' else 4)]=value.to_bytes(2 if name=='planes' else 4,'little')
            (OUT/f'mp-bad-{name}.avi').write_bytes(data)
        data=bytearray(original);at=data.index(b'00dc');data[at+4:at+8]=(1).to_bytes(4,'little')
        (OUT/'mp-bad-frame.avi').write_bytes(data)
        stdout=run(media.avi_program(mplayer=True),OUT,OUT/'avi.trace')
        self.assertIn('PASS Media Player generated MSRLE/DIB/Cinepak',stdout)

    def test_associations_and_packaging(self):
        catalog=(ROOT/'apps/desktop/catalog.h').read_text()
        # iconaudit (bddcc5085): the program's own Tango-composed icon replaced the generic video document icon.
        self.assertIn('"mplayer", "Media Player", "tango-media-player", 1, "mid|rmi|avi"',catalog)
        defaults=(ROOT/'apps/w32srv/defaults.c').read_text()
        for ext in ('mid','rmi','avi'):
            self.assertIn('{".'+ext+'","CiukiOS.Media"}',defaults)
        self.assertIn('CiukiOS.Media\\\\shell\\\\open\\\\command',defaults)
        self.assertIn('/Programs/mplayer',defaults)
        shell=(ROOT/'apps/desktop/shell.c').read_text()
        self.assertIn('"mplayer", N_("Media Player"), "tango-media-player", "entertainment"',shell)   # fx-l10n: labels are marked
        # fx-l10n: the label may be marked for translation (_(), C_("ctx", ...), an accelerator).
        self.assertRegex(shell,r'(?:_\(|C_\("[^"]*",\s*)?"&?Entertainment"\)?,\s*"folder",\s*SH_ACT_SUBMENU,\s*SH_MENU_ENTERTAINMENT')
        image=(ROOT/'scripts/build_image.py').read_text()
        self.assertIn('"/Programs/mplayer": DESKTOP / "mplayer"',image)
        self.assertIn('sources["/System/Win32/mplayer.exe"]',image)


if __name__=='__main__':unittest.main()
