"""Build lifecycle adapters with the family gates' exact driver/model objects.

The extra link uses PIC objects from the normal host recipe; it never replaces
production callbacks with a family-labelled synthetic driver. Each adapter
includes its existing fixture to reuse its independent register executor.
"""
from pathlib import Path
import importlib
import os
import runpy
import sys
import subprocess
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
# family: (existing host entry point, fixture, setup, framebuffer, close, mode, fill)
MODELS = {}
EXTRA = {}
PITCH = {}
BPP = {}

def ddx(family, gate, fixture, setup, memory, close, prefix, port='port', width=640, height=480):
    layout = f'(struct xddx_layout){{16,16,{width}}}'
    mode = f'(struct xddx_mode){{{width},{height},60}}'
    MODELS[family] = (gate, fixture, setup, memory, close,
        f'if (entered) {{ int e={prefix}_leave({port}); if(e)return e; }} '
        f'int e={prefix}_enter({port},&{layout},&{mode});entered=!e;return e;',
        f'int e={prefix}_fill({port},x,y,w,h,colour);return e?e:{prefix}_sync({port});', width, height)

ddx('mach64','mach64_ddx.Mach64Ddx.test_model_and_digests','mach64_ddx_test.c',
    'start(0x4750,false,16,NULL,0);','chip.vram','finish();chip_free_all(&chip);','m64_port')
ddx('rage128','r128_ddx.R128Ddx.test_model','r128_ddx_test.c',
    'begin(16);','m.fb','end();','r128_port')
ddx('cirrus','cirrus_ddx.CirrusDdx.test_model','cirrus_ddx_test.c',
    'start(0xb8,false);','c.vram','finish();','cirrus_port')
ddx('tdfx','tdfx_ddx.TdfxDdx.test_model_and_digests','tdfx_ddx_test.c',
    'start(5,0,16u<<20,640,480,16);','chip.vram','finish();free(chip.vram);free(chip.trace);if(chip.regwin)munmap(chip.regwin,CHIP_REGWIN_BYTES);','tdfx_port')
ddx('trident','trident_ddx.TridentDdx.test_model','trident_ddx_test.c', '''
    chip_init(&chip,0x9880);
    static struct xddx_services sv;sv=chip_services(&chip);
    struct xddx_pci pci={.vendor=0x1023,.device=0x9880,.bar0=CHIP_BAR0,.primary=true,
        .bar={CHIP_BAR0,CHIP_BAR1},.bar_bytes={chip.vram_bytes,0x20000}};
    assert(!trident_port_open(&pci,&sv,NULL,0,&fp));''',
    'chip.vram','trident_port_destroy(fp);chip_free_all(&chip);','trident_port',port='fp')
ddx('matrox','mga_ddx.MgaDdx.test_model','mga_ddx_test.c', '''
    memset(&chip,0,sizeof(chip));chip.fb=calloc(1,RAM);assert(chip.fb);
    chip.misc=1;chip.bpp=16;chip.fifo_depth=64;chip.dac[0x1a]=0x19;
    struct xddx_pci pci={.vendor=0x102b,.device=0x521,.revision=0,.bar0=0xe0000000,.primary=true,
        .bar={0xe0000000,0xf0000000},.bar_bytes={RAM,0x4000}};
    static const struct xddx_option opts[]={{"NoDDC1","true"},{"PciRetry","false"},{"AccelMethod","XAA"}};
    assert(!mga_port_open(&pci,&board_services,opts,3,&fp));''',
    'chip.fb','mga_port_destroy(fp);free(chip.fb);','mga_port',port='fp')
for family,device in [('sis300',0x300),('sis315',0x315)]:
    ddx(family,'sis_ddx.SisDdx.test_model','sis_ddx_test.c',f'''
        chip_init(&chip,{device});static struct xddx_services sv;sv=chip_services(&chip);
        struct xddx_pci pci=identity({device});assert(!sis_port_open(&pci,&sv,NULL,0,&fp));''',
        'chip.vram','finish(fp);','sis_port',port='fp',width=800,height=600)


def raw(family,gate,fixture,setup,memory,close,mode,fill,width,height,pitch=None,bpp=16,extra=''):
    if family in ('chipshiqv','riva128','s3trio64','s3virge'):
        count=2 if family.startswith('s3') else 1
        setup=f'memcpy(&module_copy,&ckm_module,sizeof(module_copy));kfam_load(&module_copy,metas,{count},0,0);'+setup
    elif family in ('neomagic','unichrome','vmwaresvga'):
        # Every provider the module declares, as each fixture's own main loads it (fx-h6land: UNICHROM.CKM
        # also carries chrome9_driver since fx-chromeh6 part 3, so a fixed 1 failed kfam_load's count check).
        setup='kfam_load(&ckm_module,metas,sizeof(metas)/sizeof(metas[0]),NULL,0);'+setup
    MODELS[family]=(gate,fixture,setup,memory,close,mode,fill,width,height)
    EXTRA[family]=extra
    PITCH[family]=pitch or str(width)+'*2'
    BPP[family]=bpp

raw('radeon2d','radeon_ddx.RadeonDdxTests.test_native_source_model','radeon_ddx_test.c',
    '', 'vram','end();',
    'if(entered)end();begin(CHIP_FAMILY_RV100,2);assert(RADEONAccelInit(scrn.pScreen));entered=1;return 0;',
    'XAAInfoRecPtr a=accel.accel;a->SetupForSolidFill(&scrn,colour,GXcopy,~0u);'
    'a->SubsequentSolidFillRect(&scrn,x,y,w,h);a->Sync(&scrn);return port.fault?-1:0;',640,64)
raw('chipshiqv','chipshiqv.HiQVTests.test_registers_pixels_and_lifecycle','chipshiqv_test.c',
    '', 'video','assert(!engine.ops.stop(engine.ops.ctx));',
    'if(entered)assert(!engine.ops.stop(engine.ops.ctx));setup(16);activate();entered=1;return 0;',
    'struct fb_rect r={(int)x,(int)y,(int)w,(int)h};return engine.ops.fill_rect(engine.ops.ctx,&r,colour);',
    64,48,'144')
raw('neomagic','neomagic.NeoMagicTests.test_registers_pixels_and_lifecycle','neomagic_driver_test.c',
    '', 'fake.pixels','assert(!engine.ops.stop(engine.ops.ctx));',
    'if(entered)assert(!engine.ops.stop(engine.ops.ctx));setup();model_reset(16,32);leases[0].end=fake.fb.phys+fake.fb.size;activate();entered=1;return 0;',
    'struct fb_rect r={(int)x,(int)y,(int)w,(int)h};return engine.ops.fill_rect(engine.ops.ctx,&r,colour);',
    'fake.fb.width','fake.fb.height','fake.fb.pitch')
raw('unichrome','unichrome.UniChromeTests.test_registers_and_lifecycle','unichrome_test.c',
    '', 'video','assert(!engine.ops.stop(engine.ops.ctx));',
    'if(entered)assert(!engine.ops.stop(engine.ops.ctx));init_direct(16,false);entered=1;return 0;',
    'struct fb_rect r={(int)x,(int)y,(int)w,(int)h};return engine.ops.fill_rect(engine.ops.ctx,&r,colour);',64,64)
for family,newer in [('i740','false'),('i810','true')]:
    raw(family,'intel_legacy_video.IntelLegacyTests.test_registers_pixels_and_lifecycle','intel_legacy_video_test.c',
        '', 'model.vram','assert(!fs->ops.stop(fs));',
        f'if(entered)assert(!fs->ops.stop(fs));setup({newer},16);make_core({newer},&fa,&fbcore);'
        f'fs={newer}?&fa.native:&fbcore.native;entered=1;return 0;',
        'struct fb_rect r={(int)x,(int)y,(int)w,(int)h};return fs->ops.fill_rect(fs,&r,colour);',32,32,
        extra='static struct i810_engine fa;static struct i740_engine fbcore;static struct video_native *fs;')
for family,backend,device in [('s3trio64','s3trio64_backend','0x8811')]:
    raw(family,'s3legacy.S3Tests.test_registers_and_goldens','s3legacy_test.c',
        '', 'f.pixels','assert(!fs.ops.stop(&fs));',
        f'if(entered)assert(!fs.ops.stop(&fs));setup(&{backend},16,{device});fs=device(&{backend});activate(&fs);entered=1;return 0;',
        'f.count=0;struct fb_rect r={(int)x,(int)y,(int)w,(int)h};return fs.ops.fill_rect(&fs,&r,colour);',640,32,
        extra='static struct s3_device fs;')
raw('riva128','riva128.Riva128.test_adapter','riva128_adapter_test.c',
    '', 'chip.frame','cleanup();',
    'reset(24);assert(activate());assert(!attempt_end(&fs));entered=1;fm.pixels=chip.frame;return 0;',
    'struct fb_rect r={(int)x,(int)y,(int)w,(int)h};exclusive=true;int e=engine.ops.fill_rect(&engine,&r,colour);exclusive=false;return e;',640,480,'2560',32)
raw('vmwaresvga','vmwaresvga.SvgaTests.test_registry_lifecycle','vmwaresvga_driver_test.c',
    '', 'fake.pixels','assert(!owner_ops.stop(owner_ops.ctx));',
    'if(entered)assert(!owner_ops.stop(owner_ops.ctx));setup(false);activate();entered=1;return 0;',
    'int e=owner_ops.sync(owner_ops.ctx);if(e)return e;assert(owner_ops.cpu_ready(owner_ops.ctx));'
    'for(unsigned yy=y;yy<y+h;yy++)for(unsigned xx=x;xx<x+w;xx++)'
    'memcpy(fake.pixels+yy*fake.fb.pitch+xx*4,&colour,4);return 0;',
    'fake.fb.width','fake.fb.height','fake.fb.pitch',32)

raw('s3savage','display_driver_model.DisplayDriverTests.test_savage_fullscreen_stop','savage_fullscreen_test.c',
    '', 'device.mapped','assert(!acceleration->stop(acceleration->ctx));finish();',
    'if(entered){assert(!acceleration->stop(acceleration->ctx));finish();}start();entered=1;fm.pixels=device.mapped;return 0;',
    'struct fb_rect r={(int)x,(int)y,(int)w,(int)h};return acceleration->fill_rect(acceleration->ctx,&r,colour);',
    'device.width','device.height','device.pitch',32)
raw('vesa','vesa_ddx.VesaDdxTests.test_driver_model','vesa_ddx_test.c',
    'start(0x030000,true);', 'vram','stop();',
    'struct vesa_ddx_result result;return set(0x111,&result);',
    'for(unsigned yy=y;yy<y+h;yy++)for(unsigned xx=x;xx<x+w;xx++)memcpy(vram+yy*1280+xx*2,&colour,2);return 0;',640,480)
raw('intel2d','test_i915_owner.py','i915_owner_test.c', '''
    model_memory_alloc();
    model_reset(0x27a2,0x27a0,true);M.ifpaddr=IFP_BUS|1u;
    dm_firmware(true,2048);dm_make_rom(true,true);
    dm_make_edid(DM.edid[0],false);DM.has_edid[0]=true;DM.crt_load=true;
    dm_make_edid(DM.edid[1],true);DM.has_edid[1]=true;
    owner_fb=(struct fb_device){.width=1024,.height=768,.pitch=2048,.size=2048u*768,.phys=GMADR_BUS,.mapped=M.scan,
        .bpp=16,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,.mode_id=0x118,
        .present=true,.handle=1,.generation=42};
    owner_io=(struct intel_io){0,o_read,o_write,o_pte,o_set_pte,o_publish3,o_status,o_now,o_relax,o_valid};
    assert(!intel_reserve(&owner_engine,&owner_fb,&owner_io,(uint32_t *)(M.window+RAM_PAGES*4096u),
        WINDOW_BUS+RAM_PAGES*4096u,ENTRIES,M.device));assert(!intel_engine_start(&owner_engine));
    struct pci_func pci={.vendor=0x8086,.device=M.device};
    assert(!intel_i915_bind((struct vfs *)(uintptr_t)1,&pci));
    struct ciuki_display_info info={0};assert(provider && !provider->query(&info));
    for(unsigned i=0;i<info.mode_count;i++)if(info.modes[i].width==owner_fb.width &&
        info.modes[i].height==owner_fb.height && info.modes[i].bpp==owner_fb.bpp)stable_mode=info.modes[i].id;
    assert(stable_mode);
    ''', 'owner_fb.mapped','assert(!intel_i915_shutdown());model_memory_free();',
    'void *kept=owner_fb.mapped;unsigned gen=owner_fb.generation;int e=provider->set(stable_mode,0);'
    'assert(!e && owner_fb.mapped==kept && owner_fb.generation==gen);return e;',
    'for(unsigned yy=y;yy<y+h;yy++)for(unsigned xx=x;xx<x+w;xx++)'
    'memcpy(owner_fb.mapped+yy*owner_fb.pitch+xx*(owner_fb.bpp/8),&colour,owner_fb.bpp/8);return 0;',
    'owner_fb.width','owner_fb.height','owner_fb.pitch','owner_fb.bpp',extra='static uint16_t stable_mode;')

raw('nv2d','nv30_lp64','nv30_port_test.c','''
    memory_init();cookies=mmap(NULL,COOKIE_BYTES,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0);
    assert(cookies!=MAP_FAILED && !linuxdrm_init(&platform));
    static const struct chip c={"NV40",0x040000a1,0x0040,0x40,0x40,0x05,
        ((0x6aa0u*6+16*1024)*32+1024*1024+4095)&~4095u,
        0x406e,0x4097,0x4497,{0x05,0x40,0x02,0x13,0x01},399600,399600,548100,-19,0};
    assert(!board_up(&c,ROM_PROM));H.g.dac_load=1;
    struct nv61_io io=make_io();struct nv61_config cfg=make_config(&c);
    struct linuxdrm_owner own=make_owner(&c,HEAP_FIRST,HEAP_BYTES);
    assert(!nv61_bind_display(&io,&cfg,&own,&NV));DEV=nv61_device(NV);
    nvclient=nouveau_ddx_lifecycle_open(NV,c.pci_device);assert(nvclient);
    ''','nvclient->pixels',
    'nvclient->close();assert(!nv61_unbind(NV));NV=NULL;DEV=NULL;board_down();'
    'munmap(cookies,COOKIE_BYTES);munmap(arena,(size_t)ARENA_PAGES*4096);munmap(vram,VRAM);close(ramfd);close(vramfd);',
    'int e=nvclient->mode(game);fm.pixels=nvclient->pixels;fm.pitch=nvclient->pitch;return e;',
    'return nvclient->fill(x,y,w,h,colour);',640,480,'nvclient->pitch',32,
    extra='static struct fslife_model *nvclient;extern struct fslife_model *nouveau_ddx_lifecycle_open(struct nv61 *,uint16_t);')

ddx('s3virge','s3virge_ddx.S3VirgeDdx.test_model_and_digests','s3virge_ddx_test.c',
    'kind=&kinds[0];start(NULL,0);','chip.vram','finish();','s3v_port')


def adapter(family):
    gate, fixture, setup, memory, close, mode, fill, width, height = MODELS[family]
    extra=EXTRA.get(family,'')
    return f'''/* Generated host adapter; production model is included verbatim. */
#include "{ROOT/'tests/host'/fixture}"
#include "{ROOT/'tests/host/fullscreen_model.h'}"
#include <assert.h>
#include <string.h>
static struct xddx *fp __attribute__((unused));
{extra}
static int entered __attribute__((unused));
static struct fslife_model fm;
static int fmode(int game) {{ (void)game; {mode} }}
static int ffill_real(unsigned x,unsigned y,unsigned w,unsigned h,uint32_t colour) {{ {fill} }}
static int ffill(unsigned x,unsigned y,unsigned w,unsigned h,uint32_t colour)
{{
    int e=ffill_real(x,y,w,h,colour);
    if(!e && getenv("CIUKI_FSLIFE_CORRUPT_FRAME"))fm.pixels[0]^=1;
    return e;
}}
static void fclose_model(void) {{ {close} }}
__attribute__((visibility("default"))) struct fslife_model *fslife_backend_open(const char *family)
{{
    if(strcmp(family,"{family}"))return NULL;
    {setup}
    assert(!fmode(0));
    fm=(struct fslife_model){{"{family}",{width},{height},{PITCH.get(family,str(width)+'*2')},{BPP.get(family,16)},{memory},fmode,ffill,fclose_model}};
    return &fm;
}}
'''


def build_model(family, out):
    """Use the existing host recipe, adding a shared link of its model fixture.

    PIC affects addressing only. Normal driver tests and their golden register
    traces still run. The lifecycle link uses precisely those compiled objects,
    before temporary recipe directories are removed.
    """
    if str(ROOT/'tests/host') not in sys.path:sys.path.insert(0,str(ROOT/'tests/host'))
    if family not in MODELS:
        raise ValueError(f'No registered lifecycle model: {family}')
    out.mkdir(parents=True,exist_ok=True)
    gate, fixture, *_ = MODELS[family]
    wrapper=out/(family+'.c');wrapper.write_text(adapter(family))
    library=out/(family+'.so')
    original=subprocess.run
    built=False
    fixture_object=None
    wrapper_object=out/(family+".o")
    def run(command,*args,**kw):
        nonlocal built,fixture_object
        cmd=list(map(str,command))
        if 'env' in kw and 'ASAN_OPTIONS' in os.environ:
            kw['env']=dict(kw['env'],ASAN_OPTIONS=os.environ['ASAN_OPTIONS'])
        compiler=Path(cmd[0]).name in ('clang','cc','gcc')
        host=compiler and '-m32' not in cmd and '--target=i686-elf' not in cmd and not any('target=i686' in a for a in cmd)
        if host:
            cmd += ['-fPIC']
        if host and '-c' in cmd and any(Path(a).name==fixture for a in cmd):
            extra=[str(wrapper) if Path(a).name==fixture else a for a in cmd]
            fixture_object=cmd[cmd.index('-o')+1]
            extra[extra.index('-o')+1]=str(wrapper_object)
            original(extra,check=True,cwd=ROOT,env=os.environ)
        if host and '-c' not in cmd and (any(Path(a).name==fixture for a in cmd) or fixture_object in cmd) and not built:
            shared=[str(wrapper) if Path(a).name==fixture else str(wrapper_object) if a==fixture_object else a for a in cmd]
            shared[shared.index('-o')+1]=str(library)
            shared=[a for a in shared if a not in ('-no-pie','-fno-pie')]
            shared += ['-shared','-fPIC','-Wl,-Bsymbolic','-I'+str(ROOT/'src/kernel/include')]
            # The i915 fixture prints allocation backtraces relative to its
            # executable anchor. A DSO uses its exported model entry point
            # as the diagnostic anchor (it has no executable start symbol).
            if family=='intel2d':shared += ['-Wl,--defsym=__executable_start=fslife_backend_open']
            original(shared,check=True,cwd=ROOT,env=os.environ)
            built=True
        return original(cmd,*args,**kw)
    with patch('subprocess.run',run):
        if gate=='nv30_lp64':
            case=importlib.import_module('tests.host.test_nv30_port')
            binary,_=case.host_build('address,undefined',out/'nv30',ddx=True,ddx_lp64=True)
            original([str(binary)],check=True,env=dict(os.environ,NV30_DDX_MODEL='1'))
            success=True
        elif gate.endswith('.py'):
            runpy.run_path(str(ROOT/'tests/host'/gate),run_name='__main__')
            success=True
        else:
            module,cls,method=gate.split('.')
            case=importlib.import_module('tests.host.test_'+module)
            suite=unittest.TestSuite([getattr(case,cls)(method)])
            success=unittest.TextTestRunner(verbosity=1).run(suite).wasSuccessful()
    if not success or not built:
        raise AssertionError(f'{family}: driver gate or lifecycle model link failed')
    return library
