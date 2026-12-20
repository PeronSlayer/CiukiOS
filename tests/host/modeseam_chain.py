"""One linked production USER/desktop/kernel chain; only hardware is a fixture."""
import subprocess
from tests.host.test_modeseam import ROOT, OUT


def isolate(objects, output, exports):
    subprocess.run(['clang','-nostdlib','-r','-Wl,-d',*map(str,objects),'-o',str(output)],check=True)
    # Rename private definitions as well as localizing them: ASan COMDAT
    # group signatures must be unique beside USER's independent kernel fixture.
    symbols=subprocess.check_output(['nm','--defined-only',str(output)],text=True)
    names={line.split()[-1] for line in symbols.splitlines() if len(line.split())==3}
    # Every instrumented unit registers the whole ELF global range once.
    # Its compiler guard must remain shared with USER's instrumented units.
    visible=exports|{'___asan_globals_registered'}
    private=names-visible
    prefix=output.parent.name+'_'+output.stem+'_'
    renames=output.with_suffix('.renames')
    renames.write_text(''.join(n+' '+prefix+n+'\n' for n in sorted(private)))
    subprocess.run(['objcopy','--redefine-syms='+str(renames),str(output)],check=True)
    locals_file=output.with_suffix('.locals')
    locals_file.write_text(''.join(prefix+n+'\n' for n in sorted(private)))
    subprocess.run(['objcopy','--localize-symbols='+str(locals_file),str(output)],check=True)
    symbols=subprocess.check_output(['nm','-g','--defined-only',str(output)],text=True)
    assert {line.split()[-1] for line in symbols.splitlines() if len(line.split())==3}==visible



def build_chain(tag, substitute=None):
    from tests.host.desktop.test_desktop import SHELL_SOURCES
    from tests.host.win32.user32.test_user32 import build_fixture
    work=OUT/tag;work.mkdir(parents=True,exist_ok=True)
    flags=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fno-pie',
           '-fsanitize=address,undefined','-ffunction-sections','-fdata-sections',
           '-I'+str(ROOT/'src/kernel/include')]
    kernel_sources=[ROOT/'tests/host/modeseam_chain_kernel.c',ROOT/'src/kernel/core/display_present.c',
                    ROOT/'src/kernel/vm/vga_presenter.c',ROOT/'src/kernel/vm/virtual_vga.c']
    objects=[]
    for i,source in enumerate(kernel_sources):
        obj=work/f'kernel-{i}.o';objects.append(obj)
        subprocess.run(['clang',*flags,*(['-DMODESEAM_FIXTURE="'+str(substitute[0])+'"'] if substitute and i==0 else []),
                        '-I'+str(ROOT/'tests/host'),'-I'+str(ROOT/'src/kernel/core'),'-I'+str(ROOT/'src/kernel/drivers'),
                        '-c',str(substitute[1] if substitute and i==1 else source),'-o',str(obj)],check=True)
    kernel=work/'kernel.o'
    isolate(objects,kernel,{'modeseam_kernel_'+s for s in ('init','fault','call','check','finish')})
    sources=[ROOT/'apps/desktop'/n for n in ('protocol.c','client.c','input.c','compositor.c','theme.c','win32_presenter.c')]
    sources+=SHELL_SOURCES
    sources+=[ROOT/'apps/libdeskui'/n for n in ('icons.c','icon_map.c','iconx.c','fileicon.c','v3.c')]
    sources+=[ROOT/'tests/host/desktop/fake.c',ROOT/'tests/host/desktop/modeseam_chain.c',ROOT/'tests/host/fullscreen_model_client.c']
    if substitute:
        # input.c too: fx-hlmenu5's input.c calls desk_v3_gdi_screen, which the
        # round 2 client.c does not define.
        for name in ('client.c','input.c','win32_presenter.c'):
            target=work/('parent-'+name)
            target.write_text(subprocess.check_output(['git','show','735de4145:apps/desktop/'+name],cwd=ROOT,text=True))
            sources=[target if source==ROOT/'apps/desktop'/name else source for source in sources]
    objects=[kernel]
    for i,source in enumerate(sources):
        obj=work/f'desktop-{i}.o';objects.append(obj)
        subprocess.run(['clang',*flags,'-D_POSIX_C_SOURCE=200809L','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                        '-I'+str(ROOT/'apps/desktop'),'-c',str(source),'-o',str(obj)],check=True)
    desktop=work/'desktop-kernel.o'
    isolate(objects,desktop,{'modeseam_chain_'+s for s in ('init','fault','request','finish')})
    user_substitute=None
    if substitute:
        data=subprocess.check_output(['git','show','735de4145:sdk/win32/user32/display.c'],cwd=ROOT,text=True)
        # The old presenter has no private publication buffer: keep its
        # direct shared-surface behavior beside the current paint caller.
        data+='\nBOOL u32_display_publish(struct u32_window *w) {(void)w;return 1;}\n'
        # fx-hlfps: today's paint.c asks whether a paint scan is open.
        data+='\nBOOL u32_paint_scanning(void) {return scan.active;}\n'
        target=work/'parent-user-display.c';target.write_text(data)
        user_substitute={ROOT/'sdk/win32/user32/display.c':target}
    return build_fixture(work/'user',extra_libraries=(desktop,),extra_flags=('-DMODESEAM_CHAIN',),
                         extra_includes=(ROOT/'sdk/win32/user32',),substitute=user_substitute)
