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
