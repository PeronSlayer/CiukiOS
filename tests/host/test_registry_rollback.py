"""Untouched 3D-owner rollback against the production resource registry.

Each owner is a separate translation unit; section GC keeps its real release
helper and the real registry. The existing kernel-services fake supplies CPU,
PIC and scheduler boundaries. UBSan by default, optional ASan keeps LSan on.
"""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OWNERS = [
    ('mach64/mach64_3d_owner.c', 'claim', 'claim_generation', 'release_claim'),
    ('matrox/matrox3d_owner.c', 'claims[0]', 'generations[0]', 'release_claims'),
    ('radeon2d/radeon3d_owner.c', 'claims[0]', 'generations[0]', 'release_claims'),
    ('s3savage/savage3d_owner.c', 'claims[0]', 'generations[0]', 'release_claims'),
    ('sis/sis3d_owner.c', 'claims[0]', 'generations[0]', 'release_claims'),
    ('tdfx/tdfx3d_owner.c', 'claims[0]', 'generations[0]', 'release'),
    ('vmwaresvga/vmwaresvga3d_owner.c', 'claim', 'claim_generation', 'release_claim'),
    ('unichrome/unichrome3d_owner.c', 'heap_claim', 'claim_generation', 'release_heap'),
]


class RegistryRollbackTests(unittest.TestCase):
    def test_owner_rollbacks(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-ffunction-sections', '-fdata-sections', '-fsanitize=' + sanitizer,
                 '-fno-sanitize-recover=all', '-I', str(ROOT / 'src/kernel/include')]
        with tempfile.TemporaryDirectory(prefix='registry-rollback-', dir=folder) as temp:
            work = Path(temp)
            backend = work / 'backend.c'
            backend.write_text('#define main unused_kernel_services_main\n'
                f'#include "{ROOT / "tests/host/kernel_sync_test.c"}"\n'
                '#undef main\n'
                'void rollback_before_sti(void) { flags=0; }\n'
                'void vmm_revoke_mmio(void *p,uint32_t n) { (void)p; (void)n; abort(); }\n')
            obj = work / 'backend.o'
            subprocess.run(['clang', *flags, '-c', str(backend), '-o', str(obj)], check=True)
            for source, handle, generation, release in OWNERS:
                with self.subTest(owner=source):
                    wrapper = work / 'owner.c'
                    wrapper.write_text(f'''#include <assert.h>
#include "{ROOT / 'src/kernel/drivers/video' / source}"
void rollback_before_sti(void);
int main(void)
{{
    rollback_before_sti();
    struct registry_stats before,after;
    registry_snapshot(&before);
    int h=registry_claim(RES_MMIO,0xe0000000,0xe0001000,"rollback-owner",false);
    assert(h>=0);
    gen_t g=registry_get(h)->generation;
    {handle}=h; {generation}=g+1;
    assert({release}()==-EINVAL && {handle}==h);
    assert(registry_get(h)->generation==g && registry_get(h)->state==RS_CLAIMED);
    {generation}=g;
    assert(!{release}() && {handle}<0 && registry_get(h)->state==RS_RELEASED);
    assert(!registry_check_leaks("rollback-owner"));
    registry_snapshot(&after);
    assert(before.live==after.live && after.claims==before.claims+1 && after.releases==before.releases+1);
    return 0;
}}
''')
                    binary = work / 'owner'
                    # ELF ASan metadata refers to every global operation
                    # table; retain only metadata for sections this fixture
                    # actually uses (lld.llvm.org/ELF/start-stop-gc.html).
                    subprocess.run(['clang', *flags, '-Wl,--gc-sections,-z,start-stop-gc', str(wrapper), str(obj),
                        str(ROOT / 'tests/host/entropy/unavailable_stub.c'), '-o', str(binary)], check=True)
                    subprocess.run([str(binary)], check=True)
                    print('PASS production registry rollback:', source, flush=True)


if __name__ == '__main__':
    unittest.main()
