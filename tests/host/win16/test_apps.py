"""Real Watcom CRT fixtures on the production Win16 host and USER/GDI."""
import os, sys, json, re, shutil, struct, zlib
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
    # user32_test.c run() keeps the USER server state in build/host/win32/user32 (a relative
    # mkdtemp); create it as test_user32.run_fixture does, so win16 (discovered before
    # win32) does not depend on discovery order or an earlier run.
    (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
    global _BINARY
    if _BINARY:return _BINARY
    sources=[ROOT/'tests/host/win16/app16_host_test.c',ROOT/'tests/host/win16/x86run.c',ROOT/'tests/host/dosvm_guest_cpu.c',
        ROOT/'tests/host/win16/app16_lz_test.c',ROOT/'tests/host/win16/app16_files.c',ROOT/'tests/host/win16/app16_fold.c',ROOT/'tests/host/win16/app16_gdi.c',ROOT/'tests/host/win16/app16_registry.c',ROOT/'tests/host/win16/app16_fiber.c',ROOT/'tests/host/win16/app16_snapshot.c',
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
def is5_authored_media(directory,files):
    """fx-is5win16: authored stand-ins for the files an incomplete original
    copy lacks (SETUP.LID languages, a SETUP.INS placeholder and an engine
    archive in the installshield5-bootstrap.md format: 82-byte header
    2a ab 79 d8 00 01, member count at 78, literal-only DCL streams as
    tests/host/win32/installers/is5boot_test.c builds them)."""
    def dcl(data):
        bits=[]
        for b in data:bits+=[0]+[(b>>i)&1 for i in range(8)]
        bits+=[1]+[0]*7+[1]*8
        out=bytearray([0,6])
        for i in range(0,len(bits),8):out.append(sum(v<<j for j,v in enumerate(bits[i:i+8])))
        return bytes(out)
    pe=bytearray(64);pe[0:2]=b'MZ';pe[60]=64;pe+=b'PE\0\0'+struct.pack('<HHIIIHH',0x14c,0,0,0,0,0xe0,0x102)+bytes(0xe0)
    members=[('INSTALL.EXE','_INS5576._MP',bytes(pe)),('zdata.dll','ZDataI51.dll',bytes(pe)),('WUTL95i.DLL','_WUTL951.DLL',bytes(pe))]
    packed=[dcl(d) for _,_,d in members];header=bytearray(82);header[0:6]=bytes([0x2a,0xab,0x79,0xd8,0,1])
    struct.pack_into('<I',header,78,len(members));at=82+sum(24+len(a)+len(b) for a,b,_ in members);entries=bytearray()
    for (a,b,d),p in zip(members,packed):
        entries+=struct.pack('<III',at,len(p),len(d))+bytes(8)+struct.pack('<H',len(a))+a.encode()+struct.pack('<H',len(b))+b.encode()
        at+=len(p)
    blobs={'SETUP.LID':b'[Languages]\r\nDefault=0x0009\r\ncount=1\r\nkey0=0x0009\r\n','SETUP.INS':b'authored script',
           '_INST32I.EX_':bytes(header)+bytes(entries)+b''.join(packed)}
    for name,data in blobs.items():
        if name not in files:(directory/name).write_bytes(data)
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

    def test_win386_dll(self):
        """fx-bc-w16c round 3: a Watcom Win386 DLL (Open Watcom 1.9's
        samples/dll: DLL32.DLL bound to the w386dll.ext supervisor) loaded by
        the sample's 16-bit GEN16.EXE on the production host. The
        supervisor's LibMain reads its own module file and runs the 32-bit
        WinMain (DefineDLLEntry), Win386LibEntry dispatches Lib1..Lib3 by the
        index in the last argument (WORD/DWORD/far pointer conversions), the
        supervisor's WEP runs the 32-bit WEP and frees its flat selectors,
        and the caller continues past FreeLibrary although its suspended GS
        named one of them."""
        tools16,tools386=app_fixtures.watcom(),app_fixtures.watcom386()
        self.assertIsNotNone(tools16,'pinned Open Watcom installer required')
        self.assertIsNotNone(tools386,'pinned Open Watcom installer required')
        files=app_fixtures.build_win386_dll(tools16,tools386)
        setup_media()
        binary=production_binary()
        log=OUT/'gen16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(files['gen16']),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_LIBDIR=str(files['gen16'].parent)))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=0 faults=0',text)
        self.assertNotIn('undefined dynalink',text)
        boxes=[b for b in re.findall(r'^APP16_MESSAGEBOX (.+)$',text,re.M) if not b.startswith(('DLL16: DLL16 Started','DLL32: DLL32 Started'))]
        self.assertEqual(boxes,['DLL16: Lib1: a=1, b=11110000, c=1100, d=10, e=22222222','Gen16: RC = 33333333',
            'DLL16: Lib2: a=1, b=11110000, c=1100, d=10, e=22222222','Gen16: RC (cdecl) = 33333333',
            'DLL32: Lib1: w1=666, w2=77777111, w3=6969','Gen16: RC1 = 77777777',
            'DLL32: Lib2: w1=12345678, w2=8888','Gen16: RC2 = 12345679',
            'DLL32: Lib3: string ==>A Test String<==','DLL32: Lib3: a=1, b=2, c=3','DLL32: Lib3: d1=abcddcba, d2=12344321',
            'Gen16: RC3 = be021fdb',boxes[-1]])
        self.assertRegex(boxes[-1],r'^Gen16: RC WEP = [0-9a-f]*0001$')  # WEP returns AX=1
        self.assertIn('APP16_MESSAGEBOX DLL32: DLL32 Started, SS=',text)
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1]);shutil.rmtree(disk)

    def test_generic_thunks(self):
        """fx-bc-w16c round 2: Windows 95 generic thunks (KERNEL.513-518). A
        Win16 program finds them with GetProcAddress (by name and ordinal),
        loads a 32-bit DLL into the host process, calls stdcall and cdecl
        targets with Pascal/cdecl frames and pointer-conversion masks, and
        frees it; the host model of THUNK32.DLL records what the 32-bit side
        received (the production host calls the PE DLL natively)."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'thunk16')
        setup_media()
        binary=production_binary()
        log=OUT/'thunk16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND=''))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=255 faults=0',text)
        calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
        for call in ('KERNEL.513','KERNEL.514','KERNEL.515','KERNEL.516','KERNEL.517','KERNEL.518'):self.assertIn(call,calls)
        thunk=re.findall(r'^APP16_THUNK32 (.+)$',text,re.M)
        self.assertEqual(thunk[:2],['load NOSUCH32.DLL 0 0','load THUNK32.DLL 0 0'])
        self.assertIn('call 10001000 3 stdcall 1 2 3',thunk)
        self.assertIn('call 10001002 3 cdecl 4 5 6',thunk)
        upper=[t for t in thunk if t.startswith('call 10001001 2 stdcall ')]
        self.assertEqual(len(upper),1);self.assertTrue(upper[0].endswith(' 4'))
        self.assertIn('call 10001003 1 stdcall 0',thunk)
        self.assertEqual(thunk[-1],'free 0')
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1]);shutil.rmtree(disk)

    def test_messagebox_help_callback(self):
        """fx-pointprint c34: a Win16 program's MessageBoxIndirect (USER.827) with a MSGBOXCALLBACK and no MB_HELP
        runs USER32's real box; F1 on the focused OK button is a help event (Windows / Wine 10.0 MSGBOX_DlgProc), which
        reaches the 16-bit callback through the W16UI_PROC_HELP entry as a far call with the 18-byte Win16 HELPINFO:
        cbSize 18, HELPINFO_WINDOW, control IDOK, the button's 16-bit HWND (USER answers its id and its box), the box's
        context id and the pointer position GetCursorPos gives. A second box reuses the callback's entry."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'helpbox16')
        setup_media()
        binary=production_binary()
        log=OUT/'helpbox16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND=''))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=0 faults=0',text)
        self.assertEqual(re.findall(r'^APP16_MESSAGEBOXINDIRECT (.+)$',text,re.M),['HelpBox16: Printer is offline']*3)
        self.assertEqual(len(re.findall(r'^APP16_HELP_CALLBACK ',text,re.M)),1)
        self.assertIn('APP16_MESSAGEBOX HelpBox16 result: r=1,1 calls=2 cb=18 type=1 ctrl=1 item=1 owner=1 pos=1 '
                      'ctx=12345678,0badf00d',text)
        self.assertNotIn('help callback failed',text)
        # fx-pointprint c35: a box without a callback owned by a Win16 window: F1 is WM_HELP to the owner's 16-bit
        # procedure with the same 18-byte HELPINFO (the OK button of the box, the box's context id); a Win16
        # SendMessage of WM_HELP to a child reaches the parent through DefWindowProc with the program's own record.
        self.assertIn('APP16_MESSAGEBOX HelpOwner16 result: r=1 calls=2 box: cb=18 type=1 ctrl=1 item=1 ok=1 ctx=0c0ffee5 '
                      'child: cb=18 ctrl=77 item=77 ok=1 ctx=00abcdef pos=-3,1000',text)
        self.assertNotIn('callback 53 failed',text)

    def test_flat_thunks(self):
        """fx-bc-w16c rounds 2 and 3: Windows 95 flat thunks, 16->32 and 32->16. A 16-bit DLL in
        the thunk compiler's form (expected version 4.0, DllEntryPoint ->
        ThunkConnect16, entries jumping to C16ThkSL01) is loaded by a Win16
        program; the first thunk call loads the paired 32-bit DLL, whose
        ThunkConnect32 registers the target table, and each call reaches the
        32-bit body with EBX on the 16-bit frame and returns DX:AX, popping
        the CL bytes the body reports."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        dll=app_fixtures.build_thunk_dll(tools)
        exe=app_fixtures.build_app(tools,'thkapp16')
        setup_media()
        binary=production_binary()
        log=OUT/'thkapp16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_LIBDIR=str(dll.parent)))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=31 faults=0',text)
        calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
        self.assertEqual(calls.count('KERNEL.651'),4)  # SL01 and LS01, attach and detach
        self.assertEqual(calls.count('KERNEL.631'),4)
        thunk=re.findall(r'^APP16_THUNK32 (.+)$',text,re.M)
        # Round 3: ThkLs's 32-bit body connects LS01 and calls the five
        # 16-bit targets back (QT, MapLS, FT structure, cdecl, registers).
        self.assertEqual(thunk,['load THUNK32.DLL 0 0','connect 1 data=set','sl ThkAdd 5 10000 return=far',
            'sl ThkNeg 7','sl ThkAdd 65535 1 return=far','ls connect 1 table=set mask=7ff','free 0'])
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1]);shutil.rmtree(disk)
        # Without ThunkConnect32 each call returns the API database's error
        # value and pops its argument bytes (the program continues, exit 1).
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_LIBDIR=str(dll.parent),CIUKI_APP16_NOCONNECT='1'))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=1 faults=0',text)
        self.assertEqual(re.findall(r'^APP16_THUNK32 (.+)$',text,re.M),['load THUNK32.DLL 0 0','free 0'])
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1]);shutil.rmtree(disk)

    def test_backspace_in_edit(self):
        """fx-bksp: a Win16 program's EDIT under IsDialogMessage/TranslateMessage on the
        production host and USER: Backspace erases with the kernel's TEXT, with the TEXT 0
        the desktop sent before fx-bksp and with no TEXT; Enter presses OK."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'bksp16')
        setup_media()
        binary=production_binary()
        log=OUT/'bksp16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_DEFAULTS='40',CIUKI_APP16_POLL_TICK='1',
                    CIUKI_APP16_SCRIPT='abxy|BKSP|BKSP0|BKSPN|c|ENTER'))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=77 faults=0',text,text[-5000:])
        disk=re.search(r'APP16_FILES (.+)',text)
        if disk:shutil.rmtree(Path(disk[1]),ignore_errors=True)

    def test_native_timerproc_round_trip(self):
        """fx-accmisc (acc-t23 acc-win16-install, run 68373420): the installed notepad16
        with a focused EDIT gets a WM_TIMER whose lParam is a native TIMERPROC, as USER32's
        caret blink (user32/classic.c caret_timer, id 0xfffe) sends it on the trial machine.
        GetMessage hands the 16-bit program a W16NAT stub; DispatchMessage must give the
        native procedure back (Wine 10.0 user.exe16 WINPROC_AllocProc16) so native
        DispatchMessageA calls it with the tick. Before the fix the bridge made a 16-bit
        relay into the stub, W16NAT.1 ran with dwTime as lParam, failed
        "win16-callback-selector" and the program "performed an illegal operation" instead
        of exiting 0 after WM_CLOSE."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'notepad16',('commdlg.lib',),'notepad16.rc')
        setup_media()
        binary=production_binary()
        log=OUT/'notepad16-native-timer.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND='CIUKI.TXT',
                    CIUKI_APP16_NATIVE_TIMER='1'))
        text=log.read_text()
        disk=re.search(r'APP16_FILES (.+)',text)
        if disk:shutil.rmtree(Path(disk[1]),ignore_errors=True)
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=0 faults=0',text,text[-5000:])
        self.assertIn('APP16_NATIVE_TIMER fired=1 window=1 message=0113 id=fffe',text,text[-5000:])
        self.assertIn('APP16_TIMER fired=1 stub_relays=0',text,text[-5000:])
        self.assertNotIn('win16-callback-selector',text)
        self.assertNotIn('APP16_STUB_RELAY',text)

    def test_keyboard_driver_api(self):
        """fx-bc-w16c round 2: the KEYBOARD.DRV API ordinals (ToAscii, the
        ANSI/OEM conversions and their Buff forms, OemKeyScan, VkKeyScan,
        GetKeyboardType, MapVirtualKey, GetKBCodePage, GetKeyNameText) called
        by a Win16 program on the production host and USER."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'kbd16')
        setup_media()
        binary=production_binary()
        log=OUT/'kbd16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND=''))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=77 faults=0',text)
        calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
        for ordinal in (4,5,6,128,129,130,131,132,133,134,135):self.assertIn(f'KEYBOARD.{ordinal}',calls)
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1]);shutil.rmtree(disk)

    def test_setup_toolkit_installer(self):
        """fx-bc-w16c round 4: a Windows 3.x setup in the Microsoft Setup
        Toolkit form runs to the end on the production host: the SETUP.EXE
        bootstrapper reads SETUP.LST, makes its temporary directory on the
        GetTempDrive drive (INT 21h 39h), expands the LZ-compressed engine
        and VER.DLL, WinExecs the engine as a second task and waits on
        GetModuleUsage with Yield, then removes its files (41h) and
        directory (3Ah). The engine uses GetTempFileName, VerFindFile and
        VerInstallFile: COMMDLG.DLL (3.10) is older than the builtin the
        VER layer reports with the Windows 98 SE version 4.10.2222, so it
        stays a temporary file and nothing is copied into SYSTEM."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        setup_media()
        image=(OUT/'CIUKIDLL.DLL').read_bytes()
        media=OUT/'setup-media'
        bootstrap,app=app_fixtures.setup_media(tools,media)
        binary=production_binary()
        log=OUT/'setup16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(bootstrap),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_GUEST='A:\\SETUP.EXE',CIUKI_APP16_MEDIA=str(media),
                    CIUKI_APP16_MEDIA_FILES=';'.join(sorted(p.name for p in media.iterdir()))))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('APP16_CHILD status=0 exit=0',text,text[-3000:])
        self.assertIn('status=0 exit=42 faults=0',text,text[-3000:])
        calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
        for call in ('KERNEL.92','KERNEL.97','KERNEL.166','KERNEL.48','KERNEL.29','LZEXPAND.2','LZEXPAND.1',
                     'VER.8','VER.9','VER.6','VER.7','VER.11'):
            self.assertIn(call,calls)
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1])
        try:
            self.assertEqual((disk/'C/CIUKIAPP/APP.EXE').read_bytes(),app.read_bytes())
            self.assertEqual((disk/'C/WINDOWS/SYSTEM/CIUKIDLL.DLL').read_bytes(),image)
            self.assertFalse((disk/'C/WINDOWS/SYSTEM/COMMDLG.DLL').exists())
            self.assertEqual([p.name for p in (disk/'C/WINDOWS/SYSTEM').iterdir() if p.suffix.upper()=='.TMP'],[])
            self.assertFalse((disk/'C/~MSSTFQF.T').exists())
            self.assertIn(b'Installed=1',(disk/'C/CIUKIAPP/CIUKIAPP.INI').read_bytes())
            self.assertEqual((disk/'C/CIUKIAPP/SETUP.LOG').read_bytes(),b'ok\r\n')
        finally:shutil.rmtree(disk)

    def test_data_transfers(self):
        """fx-bc-w16c round 4: DDE REQUEST/DATA, POKE, ADVISE hot link,
        UNADVISE and TERMINATE between two windows of a Win16 task, the
        16-bit clipboard (CF_TEXT, a registered format, CF_METAFILEPICT,
        CF_BITMAP), GDI metafiles and WM_DROPFILES with SHELL drag-drop, on
        the production host and USER/GDI (exit 55)."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'xfer16',('shell.lib',))
        setup_media()
        binary=production_binary()
        log=OUT/'xfer16.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND=''))
        text=log.read_text()
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=55 faults=0',text,text[-3000:])
        calls=re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M)
        for call in ('USER.141','USER.142','USER.139','USER.146','USER.402','GDI.123','GDI.125','GDI.126','GDI.151','GDI.61','GDI.175','GDI.176',
                     'GDI.159','GDI.160','SHELL.11','SHELL.12','SHELL.13'):
            self.assertIn(call,calls)
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1]);shutil.rmtree(disk)

    def test_installer_stub_api(self):
        """fx-is5win16: the KERNEL/USER/GDI calls of the InstallShield 5
        16-bit stub family with Windows 3.1 results (apps/compat16.c): the
        ANSI text helpers, RECT16 helpers, DrawText/ExtTextOut, palettes,
        window placement, IsDialogMessage dispatch, IsWindow of a destroyed
        window, missing resources, LockSegment/SetErrorMode/GetDOSEnvironment/
        GetFreeSpace, huge _hread/_hwrite/hmemcpy across 64 KiB, OpenFile
        OF_EXIST/OF_DELETE and the Windows 3.1 search order (exit 88); then
        DOS3Call AH=4Ch (42), FatalAppExit (255, its message box) and
        FatalExit (33) end the task. The old host bound the 23 imports as
        undefined dynalinks and failed at the first call."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        exe=app_fixtures.build_app(tools,'compat16')
        setup_media()
        binary=production_binary()
        for command,code in (('',88),('dos3call',42),('fatal',255),('fatalexit',33)):
            with self.subTest(command=command):
                log=OUT/f'compat16-{command or "checks"}.log'
                with log.open('w') as f:
                    r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                        env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                            CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(exe),CIUKI_APP16_COMMAND=command,
                            CIUKI_APP16_GUEST='C:\\APPS\\COMPAT16.EXE'))
                text=log.read_text(errors='replace')
                self.assertEqual(r.returncode,0,text[-5000:])
                self.assertIn(f'status=0 exit={code} faults=0',text,text[-3000:])
                calls=set(re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M))
                if not command:
                    for call in ('USER.85','USER.90','USER.118','USER.244','USER.282','USER.283','USER.370','USER.371',
                                 'USER.373','USER.431','USER.432','USER.433','USER.437','USER.438','USER.472','USER.473',
                                 'GDI.150','GDI.351','GDI.375','KERNEL.23','KERNEL.24','KERNEL.107','KERNEL.131',
                                 'KERNEL.169','KERNEL.348','KERNEL.349','KERNEL.350'):
                        self.assertIn(call,calls)
                if command=='fatal':self.assertIn('APP16_MESSAGEBOX : woof',text)
                shutil.rmtree(Path(re.search(r'APP16_FILES (.+)',text)[1]))

    def test_installshield5_original_stubs(self):
        """fx-is5win16 host trace: original InstallShield 5 16-bit stubs on
        the production Win16 host, read in place (never copied into tracked
        paths; the fixture disk lives under build/ and is removed). A stub
        with complete media expands its 32-bit engine and starts it: the
        hand-off is the Win32 launch of _INS*._MP (WinExec of a PE). The
        owner's Worms Armageddon copy lacks the CD's layout files: its stub
        loads _SETUP.DLL and stops at the media check with its own dialog.
        CIUKI_IS5_ORIGINALS (os.pathsep-separated directories) overrides
        the default local locations; an absent directory is skipped."""
        configured=os.environ.get('CIUKI_IS5_ORIGINALS')
        bases=[Path(p) for p in configured.split(os.pathsep)] if configured else \
            [base/rel for base in (ROOT,ROOT.parent/'CiukiOS',Path.home()/'Desktop/CiukiOS')
             for rel in ('legacy/local/worms-cd','build/win32-workloads/starcraft-shareware/cd/ISP/PRIMENET',
                         'build/win32-workloads/starcraft-shareware/cd/ISP/ATT/NS3230E/DISK1',
                         'third_party/mswin98rskt/APPS/IMAGINE_LE')]
        seen=set();sets=[]
        for base in bases:
            if not base.is_dir() or base.name in seen:continue
            files={p.name.upper():p for p in base.iterdir() if p.is_file()}
            stub=files.get('SETUP.EXE') or files.get('INSTALL.EXE')
            if not stub or '_SETUP.DLL' not in files:continue
            seen.add(base.name);sets.append((base.name,stub,files))
        if not sets:self.skipTest('no local InstallShield 5 original media')
        setup_media()
        binary=production_binary()
        for name,stub,files in sets:
            with self.subTest(media=name):
                media=OUT/'is5-media'/name
                if media.exists():shutil.rmtree(media)
                media.mkdir(parents=True)
                for upper,path in files.items():
                    if path.stat().st_size<=8<<20:(media/upper).symlink_to(path)
                complete='_INST32I.EX_' in files and 'SETUP.INS' in files
                if not complete:is5_authored_media(media,files)
                log=OUT/f'is5-{name}.log'
                with log.open('w') as f:
                    r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=600,
                        env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                            CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(stub),CIUKI_APP16_COMMAND='',
                            CIUKI_APP16_GUEST='A:\\'+stub.name.upper(),CIUKI_APP16_MEDIA=str(media),
                            CIUKI_APP16_MEDIA_FILES=';'.join(sorted(p.name for p in media.iterdir()))))
                text=log.read_text(errors='replace')
                shutil.rmtree(media)
                self.assertEqual(r.returncode,0,text[-5000:])
                self.assertIn('faults=0',text,text[-3000:])
                calls=set(re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M))
                self.assertIn('KERNEL.91',calls)
                launch=re.search(r'^APP16_LAUNCH_PE show=\d+ "([^"]+)"',text,re.M)
                disk=Path(re.search(r'APP16_FILES (.+)',text)[1])
                try:
                    if complete:
                        self.assertIsNotNone(launch,'no hand-off to the 32-bit engine')
                        self.assertRegex(launch[1].upper(),r'\\_INS\d{4}\._MP$')
                        # The fixture does not run the engine: the stub goes on as if it had returned and _ISDEL.EXE
                        # deletes it (a task of its own since fx-inst-win16), so the engine is read from the copy the
                        # fixture keeps of the file as it was at the launch (LAUNCH\\ on the disk).
                        name=launch[1].upper().rsplit('\\',1)[1]
                        data=next((p for p in (disk/'LAUNCH').iterdir() if p.name.upper()==name)).read_bytes()
                        offset=int.from_bytes(data[60:64],'little')
                        self.assertEqual((data[:2],data[offset:offset+4]),(b'MZ',b'PE\0\0'))
                        self.assertIn('KERNEL.166',calls)
                    else:
                        # _SETUP.DLL loaded and initialised (its LibMain's
                        # GetDOSEnvironment and LockSegment), then the
                        # stub's own media dialog ends the run.
                        for call in ('KERNEL.95','KERNEL.131','KERNEL.23','KERNEL.24'):self.assertIn(call,calls)
                        self.assertIn('APP16_MESSAGEBOX',text)
                finally:shutil.rmtree(disk)
                print(f'{name}: complete={complete} handoff={launch[1] if launch else None}')

    def test_installshield_stub_nested_mouse_burst(self):
        """win16fix (upd12f, owner 2026-11-19 22:13): on the trial machine the Worms Armageddon
        CD's 16-bit InstallShield stub (D:\\Install\\install.exe) crashed with 20 nested
        [win16] fault records at USER.107/USER.135, 0x4a bytes apart: its LgoBitmapCls window
        procedure was re-entered from inside DefWindowProc by the mouse's WM_NCHITTEST, one level
        per queued event, and the USER bridge counted every API scope against the 32 callback
        levels, so the 20th level failed (win16-callback-depth) and ended the group. Here 40
        such deliveries nest in the real stub (CIUKI_APP16_REENTER), with the clock running as on
        the machine (CIUKI_APP16_POLL_TICK): every level up to the contract's 32 runs, the next
        one is declined with 0 as Wine does past MAX_WINPROC_RECURSION, and the stub goes on to
        expand its engine and hand off like on Windows 98. Skipped without the private CD."""
        configured=os.environ.get('CIUKI_IS5_CDROM')
        bases=[Path(configured)] if configured else \
            [base/'legacy/local/worms-cd/full' for base in (ROOT,ROOT.parent/'CiukiOS',Path.home()/'Desktop/CiukiOS')]
        cd=next((b for b in bases if (b/'Install'/'Install.exe').is_file() and (b/'Install'/'setup.ins').is_file()),None)
        if not cd:self.skipTest('no local complete InstallShield 5 CD')
        setup_media()
        binary=production_binary()
        log=OUT/'is3-burst.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=900,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(cd/'Install'/'Install.exe'),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_GUEST='D:\\Install\\install.exe',CIUKI_APP16_CDROM=str(cd),
                    CIUKI_APP16_REENTER='40',CIUKI_APP16_POLL_TICK='20'))
        text=log.read_text(errors='replace')
        disk=re.search(r'APP16_FILES (.+)',text)
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=0 faults=0',text,text[-3000:])
        self.assertNotIn('win16-api-service',text)
        self.assertEqual(text.count('callback 84 failed 8 win16-callback-depth'),1,text[-3000:])
        # the host's diagnostic op (production: one "[win32] warning check=win16-callback-depth:8" line)
        self.assertEqual(text.count('APP16_DIAGNOSTIC win16-callback-depth:8'),1,text[-3000:])
        launch=re.search(r'^APP16_LAUNCH_PE show=\d+ "([^"]+)"',text,re.M)
        self.assertIsNotNone(launch,'no hand-off to the 32-bit engine')
        self.assertRegex(launch[1].upper(),r'^C:\\WINDOWS\\_INS\d+\._MP$')
        # the engine as it was at the hand-off (the stub deletes it afterwards): the fixture's LAUNCH copy
        try:
            self.assertIsNotNone(disk,'no fixture disk')
            launched=Path(disk[1])/'LAUNCH'
            engine=next(p for p in launched.iterdir() if p.name.upper()==launch[1].upper().rsplit('\\',1)[1])
            data=engine.read_bytes();offset=int.from_bytes(data[60:64],'little')
            self.assertEqual((data[:2],data[offset:offset+4]),(b'MZ',b'PE\0\0'))
        finally:
            if disk:shutil.rmtree(Path(disk[1]),ignore_errors=True)

    def test_installshield5_original_cd_on_drive_d(self):
        """fx-wormsw16: the owner's complete Worms Armageddon CD as the
        read-only CD-ROM drive D: (read in place through a symlink, never
        copied; CIUKI_IS5_CDROM overrides the local location), its stub
        started by full path as the trial machine's Setup.exe starts it
        (D:\\Install\\install.exe). The stub loads _SETUP.DLL from its own
        directory, enumerates the media (INT 21h 1Ah/4Eh), expands its
        32-bit engine into the Windows directory and hands off by WinExec:
        the engine command line names D:\\Install\\SETUP.INS. Nothing is
        written to D:. Skipped without the private media."""
        configured=os.environ.get('CIUKI_IS5_CDROM')
        bases=[Path(configured)] if configured else \
            [base/'legacy/local/worms-cd/full' for base in (ROOT,ROOT.parent/'CiukiOS',Path.home()/'Desktop/CiukiOS')]
        cd=next((b for b in bases if (b/'Install'/'Install.exe').is_file() and (b/'Install'/'setup.ins').is_file()),None)
        if not cd:self.skipTest('no local complete InstallShield 5 CD')
        setup_media()
        binary=production_binary()
        stub=cd/'Install'/'Install.exe'
        log=OUT/'is5-cdrom.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=900,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(stub),CIUKI_APP16_COMMAND='',
                    CIUKI_APP16_GUEST='D:\\Install\\install.exe',CIUKI_APP16_CDROM=str(cd)))
        text=log.read_text(errors='replace')
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=0 faults=0',text,text[-3000:])
        self.assertNotIn('fixture DOS',text)
        self.assertNotIn('APP16_MESSAGEBOX',text)
        calls=set(re.findall(r'^([A-Z0-9]+\.\d+) ',text,re.M))
        for call in ('KERNEL.91','KERNEL.95','KERNEL.102','KERNEL.166','USER.13'):self.assertIn(call,calls)
        launch=re.search(r'^APP16_LAUNCH_PE show=\d+ "([^"]+)"',text,re.M)
        self.assertIsNotNone(launch,'no hand-off to the 32-bit engine')
        self.assertRegex(launch[1].upper(),r'^C:\\WINDOWS\\_INS\d+\._MP$')
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1])
        try:
            self.assertTrue((disk/'D').is_symlink())
            # The stub's _ISDEL.EXE deletes the engine after the stub ends (the fixture does not run the engine): the
            # files are read from the copy the fixture keeps as they were at the launch.
            launched=disk/'LAUNCH'
            engine=next(p for p in launched.iterdir() if p.name.upper()==launch[1].upper().rsplit('\\',1)[1])
            data=engine.read_bytes();offset=int.from_bytes(data[60:64],'little')
            self.assertEqual((data[:2],data[offset:offset+4]),(b'MZ',b'PE\0\0'))
            ini=next(p for p in launched.iterdir() if p.name.upper()=='_INS0432.INI').read_text(errors='replace')
            self.assertIn('-fD:\\Install\\SETUP.INS',ini)
        finally:shutil.rmtree(disk)

    def test_win16_installer_cd(self):
        """fx-betacases (acc-win16-install, beta item 12): the host twin of the
        Win16 installer CD (scripts/test/iso_fixtures.py win16_files), read in
        place as the read-only drive D: and started as the QEMU case starts it,
        `D:\\SETUP.EXE D:`. The setup creates C:\\CIUKI itself (INT 21h 39h;
        only this harness would create parents implicitly), expands the real
        notepad16 NE, installs the 1.2 CIUKIDLL.DLL into SYSTEM, writes both
        INI files and makes the Program Manager group; then the installed
        NOTEPAD16.EXE runs to its exit 0. The bytes asserted here are the
        disk pins of the acceptance case (tests/suites/acc-t23.json)."""
        tools=app_fixtures.watcom()
        self.assertIsNotNone(tools,'pinned Open Watcom installer required')
        sys.path.insert(0,str(ROOT/'scripts/test'))
        import iso_fixtures
        files=iso_fixtures.win16_files()
        cd=OUT/'win16-cd'
        if cd.exists():shutil.rmtree(cd)
        cd.mkdir(parents=True)
        for name,data in files.items():(cd/name).write_bytes(data)
        setup_media()
        binary=production_binary()
        log=OUT/'win16-cd.log'
        with log.open('w') as f:
            r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=300,
                env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                    CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(cd/'SETUP.EXE'),CIUKI_APP16_COMMAND='D:',
                    CIUKI_APP16_GUEST='D:\\SETUP.EXE',CIUKI_APP16_CDROM=str(cd),CIUKI_APP16_DOSTRACE='1'))
        text=log.read_text(errors='replace')
        self.assertEqual(r.returncode,0,text[-5000:])
        self.assertIn('status=0 exit=0 faults=0',text,text[-3000:])
        self.assertRegex(text,r'(?m)^DOS 39\w\w .* C:\\CIUKI -> e=0 ','the setup creates its directory with INT 21h 39h')
        disk=Path(re.search(r'APP16_FILES (.+)',text)[1])
        notepad=app_fixtures.build_app(tools,'notepad16',('commdlg.lib',),'notepad16.rc').read_bytes()
        try:
            self.assertTrue((disk/'D').is_symlink())
            self.assertEqual((disk/'C/CIUKI/NOTEPAD16.EXE').read_bytes(),notepad)
            self.assertEqual((disk/'C/CIUKI/README.TXT').read_bytes(),iso_fixtures.WIN16_README)
            self.assertEqual((disk/'C/WINDOWS/SYSTEM/CIUKIDLL.DLL').read_bytes(),iso_fixtures.win16_dll())
            self.assertIn(b'Installed=1',(disk/'C/WINDOWS/WIN.INI').read_bytes())
            self.assertIn(b'CiukiDevice=CIUKI.386',(disk/'C/WINDOWS/SYSTEM.INI').read_bytes())
            self.assertTrue(list((disk/'C/WINDOWS/Start Menu/Programs/CiukiOS Apps').glob('*.lnk')))
            # The harness drives a program whose image path names "notepad" (app16_host_test.c: Save, then
            # WM_CLOSE): the installed bytes run from such a copy.
            installed=OUT/'win16-cd-notepad16.exe'
            shutil.copyfile(disk/'C/CIUKI/NOTEPAD16.EXE',installed)
            run=OUT/'win16-cd-notepad.log'
            with run.open('w') as f:
                r=subprocess.run([str(binary)],stdout=f,stderr=subprocess.STDOUT,timeout=120,
                    env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0',
                        CIUKI_APP16_DLL=str(OUT/'CIUKIDLL.DL_'),CIUKI_APP16_IMAGE=str(installed),CIUKI_APP16_COMMAND='',
                        CIUKI_APP16_GUEST='C:\\CIUKI\\NOTEPAD16.EXE'))
            ran=run.read_text(errors='replace')
            self.assertEqual(r.returncode,0,ran[-5000:])
            self.assertIn('status=0 exit=0 faults=0',ran,ran[-3000:])
            ran_disk=re.search(r'APP16_FILES (.+)',ran)
            if ran_disk:shutil.rmtree(ran_disk[1],ignore_errors=True)
        finally:
            shutil.rmtree(disk)
            shutil.rmtree(cd)
            (OUT/'win16-cd-notepad16.exe').unlink(missing_ok=True)
