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
