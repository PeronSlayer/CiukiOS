"""Indexed acceptance recipes and actual screenshot checks; no guest runs."""
from functools import lru_cache
import json
from pathlib import Path
import unittest
from tests.host.test_acceptance import Base, ROOT, acceptance, res
from tests.host.test_normal_boot import frame as desktop_frame
from scripts.test import indexed_ddraw_cases as cases
from scripts.win32 import census, indexed_ddraw


@lru_cache(maxsize=24)
def physical_frame(width, height, cycled, native=(640, 480), broken=None):
    nw, nh = native
    scale = min(3, nw//width, nh//height)
    ox, oy = (nw-width*scale)//2, (nh-height*scale)//2
    pixels = bytearray(nw*nh*3)
    for y in range(height):
        row = bytearray()
        for x in range(width):
            opaque = 16 <= x < 80 and 16 <= y < 48 and ((x-16)//8+(y-16)//8) % 2
            if broken == 'key': opaque = 16 <= x < 80 and 16 <= y < 48
            color = ((255, 255, 0) if opaque else (0, 0, 255)) if cycled and broken != 'palette' else ((0, 255, 0) if opaque else (255, 0, 0))
            if broken == 'upload': color = (0, 0, 255) if cycled else (255, 0, 0)
            row.extend(bytes(color)*scale)
        for sy in range(scale):
            at = ((oy+y*scale+sy)*nw+ox)*3
            pixels[at:at+len(row)] = row
    if broken == 'pixel': pixels[(oy*nw+ox)*3] ^= 1
    return f'P6\n{nw} {nh}\n255\n'.encode()+pixels


class IndexedAcceptanceTests(Base):
    def test_suite_has_both_complete_blocking_recipes(self):
        suite=json.loads((ROOT/'tests/suites/acc-t23.json').read_text())
        for width in (320,640):
            case=next(c for c in suite['cases'] if c['id']==f'acc-indexed-ddraw-{width}')
            self.assertEqual(case,cases.acceptance_case(width))
            acceptance.validate_case(case)
            for kind in ('lost','restored'):
                self.assertEqual(len([s for s in case['steps'] if s.get('name','').startswith(kind+'-')]),10)
            self.assertFalse(any(not s.get('required',True) or 'known_failure' in s for s in case['steps']))
        source=(ROOT/'scripts/win32/builtins.py').read_text()
        self.assertIn('indexed_ddraw.build(fixture_source)',source)
        self.assertIn('hashes[indexed.name]',source)

    def test_checkpoint_pixels_and_negative_frames_on_scanout_geometries(self):
        for width,height,native in ((320,200,(640,400)),(320,200,(640,480)),(640,480,(640,480)),(640,480,(800,600))):
            for cycled in (False,True):
                for broken in (None,'pixel','key','upload',*(['palette'] if cycled else [])):
                    spec=cases.screen(width,height,cycled)
                    c=cases.acceptance_case(width)
                    c['steps']=[{'name':'frame','screen':spec}]
                    s,q=self.session(c,frames=[physical_frame(width,height,cycled,native,broken)])
                    s.tick(0,q)
                    self.assertEqual(bool(s.failed),broken is not None,(width,native,cycled,broken))
                    if broken is None:
                        self.assertTrue(s.done)
                        self.assertIn('gameplay_sha256',s.state[0])
        with self.assertRaises(ValueError): cases.checkpoint(640,480,True,320,200)

    def test_rejects_malformed_oracle_and_unsupported_logical_modes(self):
        for wrong in ({'width':800,'height':600,'cycled':True}, {'width':320,'height':200,'cycled':1},
                      {'width':320,'height':200}, {'width':320,'height':200,'cycled':True,'sha256':'0'*64}):
            c=cases.acceptance_case(320);c['steps']=[{'name':'frame','screen':{'desktop':False,'indexed_ddraw':wrong}}]
            with self.assertRaises(res.Refusal): acceptance.validate_case(c)

    def replay(self,width,omit=None,corrupt=None):
        case=cases.acceptance_case(width)
        case['steps']=case['steps'][4:]  # Boot/input injection have their own runner tests.
        s,q=self.session(case)
        original=q.command
        def command(name,args=None):
            if name=='screendump':
                spec=s.steps[s.index].get('screen',{})
                if 'indexed_ddraw' in spec:
                    m=spec['indexed_ddraw']
                    data=physical_frame(m['width'],m['height'],m['cycled'],broken=corrupt)
                else: data=desktop_frame()
                Path(args['filename']).write_bytes(data)
                return {}
            return original(name,args)
        q.command=command
        fed=set(); now=0.0
        while now<400 and not s.failed and not s.done:
            if s.phase=='wait' and s.index not in fed:
                step=s.steps[s.index];name=step['name'];line=None
                if name=='start': line=r'[win32] start pid=12 exe=C:\System\Win32\Fixtures\indexed-ddraw.exe pe=1:2 shims='
                elif name in ('initial','cycled','done'):
                    line=f'[user 9] [dd8] {name} round={10 if name=="done" else 0}'
                elif name.startswith(('lost-','restored-')):
                    kind,round=name.split('-');line=f'[user 9] [dd8] {kind} round={round}'
                elif name=='exit': line='[win32] exit pid=12 code=00000000 reason=normal'
                elif name=='input-start': line=r'[win32] start pid=13 exe=C:\WINDOWS\CDPLAYER.EXE pe=1:2 shims='
                elif name=='input-window': line='[user 7] [desktop] focus pid=13 window=4 titled=1 internal=0 app=win32'
                elif name=='input-exit': line='[win32] exit pid=13 code=00000000 reason=normal'
                if line and name!=omit: s.parser.feed((line+'\n').encode())
                fed.add(s.index)
            s.tick(now,q); now+=0.5
        return s,q

    def test_ten_round_order_success_and_missing_loss_restore_exit_or_input_blocks(self):
        for width in (320,640):
            s,q=self.replay(width)
            self.assertTrue(s.done,s.failed)
            self.assertFalse(s.failed)
            self.assertEqual(q.pressed().count('tab'),20)
        for omit in ('lost-1','restored-10','done','exit','input-start','input-window','input-exit'):
            s,_=self.replay(320,omit=omit)
            self.assertTrue(s.failed,omit)

    def test_guest_pe_is_reproducible_uses_real_directdraw_and_has_no_adapter_imports(self):
        out=ROOT/'build/host/win32/ddraw/acceptance-pe'
        pe=indexed_ddraw.build(out);first=pe.read_bytes()
        self.assertEqual(first,indexed_ddraw.build(out).read_bytes())
        info=census.inspect(first)
        self.assertEqual(info['machine'],'i386')
        imports={n for dll in info['imports'] for n in dll['symbols']}
        self.assertTrue({'DirectDrawCreate','PeekMessageA','DispatchMessageA','GetCommandLineA'}<=imports)
        self.assertFalse(any(n.startswith(('Adapter','test_')) for n in imports))


if __name__=='__main__': unittest.main()
