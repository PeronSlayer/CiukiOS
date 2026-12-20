"""Original installer census gates cannot be closed with authored evidence."""
import unittest
from scripts.win16 import closure,census,fixtures
from tests.host.win16.test_execution import program
import hashlib

class Closure(unittest.TestCase):
    def test_authored_crt_chain_and_dynamic_import(self):
        data=program();image=dict(census.inspect(data),sha256=hashlib.sha256(data).hexdigest(),role='engine')
        trace=[dict(sha256=image['sha256'],module='KRNL386.EXE',name='GetVersion')]
        result=closure.close([image],trace)
        self.assertTrue(result['closed'],result)
        trace.append(dict(sha256=image['sha256'],module='USER',name='MissingOriginalDemand'))
        result=closure.close([image],trace)
        self.assertFalse(result['closed']);self.assertEqual(result['missing'][0]['kind'],'dynamic')

    def test_authored_launcher_engine_helper_uninstaller_chain(self):
        images=[];traces=[]
        for role,ordinal in (('launcher',166),('engine',91),('helper',85),('uninstaller',81)):
            data=fixtures.synthetic({'model':{'modules':['KERNEL'],'segments':[
                {'flags':0x40,'hex':'9a00000000cb','allocation':16,
                 'relocs':[dict(source=1,type=3,flags=1,target1=1,target2=ordinal)]},
                {'flags':0x41,'zero':True,'allocation':128}],
                'resident':[[role.upper(),0],['Main',1]]}})
            digest=hashlib.sha256(data).hexdigest()
            images.append(dict(census.inspect(data),sha256=digest,role=role,provenance='authored-fixture'))
            traces.append(dict(sha256=digest,module='WINMEM32',name='GetWinMem32Version'))
        result=closure.close(images,traces)
        self.assertTrue(result['closed'],result)
        self.assertEqual((result['images'],result['static_demands'],result['dynamic_demands']),(4,4,4))
        self.assertFalse(closure.close(images,traces,original=True)['closed'])
        traces.append(dict(sha256=images[0]['sha256'],module='WINMEM32',ordinal=0))
        self.assertFalse(closure.close(images,traces)['closed'])

    def test_missing_original_media_is_precise_and_never_fabricated(self):
        result=closure.close([],original=True)
        self.assertFalse(result['closed']);self.assertIn('original-media-absent',result['errors'])
        data=fixtures.synthetic({'model':{}})
        image=dict(census.inspect(data),sha256=hashlib.sha256(data).hexdigest(),role='engine',provenance='authored-fixture')
        result=closure.close([image],original=True)
        self.assertIn('original-provenance-required',result['errors']);self.assertIn('dynamic-trace-absent',result['errors'])

    def test_no_trace_or_cross_image_identity_substitution(self):
        data=program();image=dict(census.inspect(data),sha256=hashlib.sha256(data).hexdigest(),role='engine')
        result=closure.close([image],[dict(sha256='f'*64,module='KERNEL',ordinal=3)])
        self.assertEqual(result['errors'],['trace-image-not-in-census'])

    def test_installshield5_stub_import_set(self):
        """fx-is5win16: the static imports of the InstallShield 5 16-bit stub
        family (SETUP.EXE, _SETUP.DLL, _ISDEL.EXE of five local originals,
        measured with census.py; ordinals of Wine 10.0's 16-bit specs) are
        all exported. A synthetic stub carries exactly that set; KEYBOARD.6
        also proves the SOUND/KEYBOARD driver rows are read (they use their
        own macros in run.c and were reported missing before)."""
        demands={'KERNEL':(1,23,24,107,131,137,169,349,350,348),
                 'USER':(85,90,118,244,282,283,370,371,373,431,432,433,434,435,436,437,438,472,473),
                 'GDI':(150,351,375),'KEYBOARD':(6,),'SOUND':(1,)}
        modules=list(demands);code=bytearray();relocs=[]
        for index,(module,ordinals) in enumerate(demands.items(),1):
            for ordinal in ordinals:
                relocs.append(dict(source=len(code)+1,type=3,flags=1,target1=index,target2=ordinal))
                code+=b'\x9a\0\0\0\0'
        code+=b'\xcb'
        data=fixtures.synthetic({'model':{'modules':modules,'segments':[
            {'flags':0x40,'hex':code.hex(),'allocation':len(code),'relocs':relocs},{'flags':0x41,'zero':True,'allocation':128}],
            'resident':[['IS5STUB',0],['Main',1]]}})
        image=dict(census.inspect(data),sha256=hashlib.sha256(data).hexdigest(),role='launcher')
        result=closure.close([image])
        self.assertEqual(result['static_demands'],sum(len(v) for v in demands.values()))
        self.assertEqual(result['missing'],[],result)
        self.assertTrue(result['closed'],result)


class NativeBindings(unittest.TestCase):
    """fx-wormsw16: every Win32 export the Win16 USER/GDI/KERNEL adapters
    bind at run time is exported by the DLL the image installs under that
    name. The fixture host resolves natives by name from its own table and
    ignores the module, so a row naming the wrong DLL or a function the
    production DLL lacks passed every fixture and failed only on the real
    host ("win16-native-export-missing", 127): the original Worms
    Armageddon stub calls USER.13 GetTickCount, bound to user32.dll, which
    has no GetTickCount (Wine 10.0 user.exe16.spec binds KERNEL32's)."""

    @classmethod
    def setUpClass(cls):
        import json
        from pathlib import Path
        from scripts.win32 import builtins,upper_dlls
        cls.root=Path(__file__).resolve().parents[3]
        cls.folder=cls.root/'build/host/win16/native-closure'
        builtins.build(cls.folder)
        record=json.loads(upper_dlls.UPPER_RECORD.read_text())
        # A qualified reused Wine DLL replaces the builtin of that name in
        # the image (upper_dlls.stage_reused); its exports are Wine's PE's.
        cls.reused={n.lower() for n,r in record['dlls'].items() if r['qualified'] is True}
        cls.reused_pe=upper_dlls.UPPER_PE
        cls.cache={}

    def exports(self,dll):
        from scripts.win32 import census
        dll=dll.lower()
        if dll not in self.cache:
            path=None
            if dll in self.reused:
                path=next((p for p in self.reused_pe.iterdir() if p.name.lower()==dll),None) if self.reused_pe.is_dir() else None
                if path is None:self.cache[dll]=None;return None   # reused PE not cached here: not checkable
            else:path=next((p for p in self.folder.iterdir() if p.name.lower()==dll),None)
            self.assertIsNotNone(path,'no image DLL '+dll)
            self.cache[dll]={n for e in census.inspect(path.read_bytes())['exports'] for n in e['names']}
        return self.cache[dll]

    def bindings(self):
        """(dll, symbol, origin): the typed rows that resolve
        (backend, symbol) (exports.c, non-special rows), the MMSYSTEM
        names multimedia.c builds, and every literal resolve in sdk/win16."""
        import re
        ui=self.root/'sdk/win16/ui'
        rows=[l for l in (ui/'export_table.inc').read_text().splitlines() if l.startswith('{')]
        symbols=re.findall(r'W16_SYMBOL\("([^"]*)"\)',(ui/'export_symbols.inc').read_text())
        special=re.findall(r'^([01]),$',(ui/'export_special.inc').read_text(),re.M)
        self.assertEqual((len(rows),len(symbols)),(len(special),len(special)))
        out=[]
        for row,symbol,flag in zip(rows,symbols,special):
            f=re.match(r'\{"([^"]*)","([^"]*)","([^"]*)",(\d+),(\d+),\'(.)\',"([^"]*)"\},?$',row)
            self.assertIsNotNone(f,row)
            module,name,ordinal,backend=f[1],f[2],int(f[4]),f[7]
            if flag=='0':out.append((backend,symbol,f'{module}.{ordinal} {name}'))
            elif module=='MMSYSTEM' and not (700<=ordinal<800 or ordinal>=1200):
                wide=ordinal in (2,3) or (200<=ordinal<600 and ordinal%100 in (2,3))
                out.append(('winmm.dll','midiOutGetErrorTextA' if ordinal==303 else name+('A' if wide else ''),f'{module}.{ordinal} {name}'))
        for path in sorted((self.root/'sdk/win16').rglob('*.c')):
            text=path.read_text(errors='replace')
            for m in re.finditer(r'resolve\([^,()]*,\s*"([A-Za-z0-9_]+\.dll)"\s*,\s*"([A-Za-z0-9_]+)"',text):
                out.append((m[1],m[2],path.name))
            # fx-win16beta: the NATIVE(dll, symbol, ...) rows of comm16.c, compat31.c, inst16.c, win31api.c and
            # win98api.c resolve through c->ops.resolve, which the literal pattern above does not see.
            for m in re.finditer(r'\bNATIVE\(\s*"([A-Za-z0-9_]+\.dll)"\s*,\s*"([A-Za-z0-9_]+)"',text):
                out.append((m[1],m[2],path.name))
            if path.name=='multimedia_extra.c':
                for call in re.findall(r'\bresolve\(c,([^;]*?)\)',text):
                    out+=[('winmm.dll',n,path.name) for n in re.findall(r'"([A-Za-z0-9_]+)"',call)]
        return out

    def test_every_native_binding_is_exported_by_the_image_dll(self):
        bindings=self.bindings()
        self.assertGreater(len(bindings),300)
        missing=[];checked=0
        for dll,symbol,origin in bindings:
            names=self.exports(dll)
            if names is None:continue
            checked+=1
            if symbol not in names:missing.append(f'{origin}: {dll}!{symbol}')
        self.assertEqual(missing,[])
        self.assertIn(('kernel32.dll','GetTickCount','USER.13 GetTickCount'),bindings)
        print(f'win16 native bindings: {len(bindings)} checked={checked}')
