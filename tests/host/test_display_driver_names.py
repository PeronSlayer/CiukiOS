"""DM12: forbid graphics-family policy/calls in generic source, not substrings."""
from pathlib import Path
import re
import unittest

ROOT=Path(__file__).resolve().parents[2]
FAMILY=r'(?:s3trio64|s3virge|trio64|virge|s3savage|savage(?:2d)?|supersavage|chipshiqv|mach64|rage(?:128)?|radeon(?:2d)?|nv2d|nvidia|riva(?:128)?|nv3|matrox|mga|i740|i810|i830|intel2d|voodoo|tdfx|trident|sis(?:300|315)?|neomagic|via|unichrome|cirrus|gd54\w*|vmwaresvga)'
NAME=re.compile(r'\b'+FAMILY+r'(?:_[a-z0-9_]+)?\b',re.I)
# Native implementation and private headers are confined to the driver tree.
PRIVATE_DRIVERS=(
    'src/kernel/drivers/video/chipshiqv/',
    'src/kernel/drivers/video/panelprobe/',   # fx-edid: early chip panel probes
    'sdk/mesa/drivers/',                      # fx-mesasavage: per-chip Mesa DRI glue (shared core stays generic)
    'src/kernel/drivers/video/cirrus/',
    'src/kernel/drivers/video/i740/',
    'src/kernel/drivers/video/i810/',
    'src/kernel/drivers/video/intel2d/',
    'src/kernel/drivers/video/intelddx/',      # fx-intelops: private legacy DDX display transaction
    'src/kernel/drivers/video/mach64/',
    'src/kernel/drivers/video/matrox/',
    'src/kernel/drivers/video/neomagic/',
    'src/kernel/drivers/video/nv2d/',
    'src/kernel/drivers/video/radeon2d/',
    'src/kernel/drivers/video/radeon_kms/',     # fx-r300: Radeon KMS owner and private Linux glue
    'src/kernel/drivers/video/rage128/',
    'src/kernel/drivers/video/riva128/',
    'src/kernel/drivers/video/s3legacy/',
    'src/kernel/drivers/video/s3savage/',
    'src/kernel/drivers/video/s3trio64/',
    'src/kernel/drivers/video/s3virge/',
    'src/kernel/drivers/video/sis/',
    'src/kernel/drivers/video/tdfx/',
    'src/kernel/drivers/video/trident/',
    'src/kernel/drivers/video/unichrome/',
    'src/kernel/drivers/video/vmwaresvga/',
    # fx-integfix6: the 3dfx Voodoo Graphics/Voodoo2 add-in board family: its
    # kernel owner and binding (generic code reaches it only through
    # ciuki/display_addin.h, listed by drivers/video/addin.c) and its Glide
    # and Mesa client SDK.
    'src/kernel/drivers/video/voodoo/',
    'sdk/voodoo/',
    # fx-i740 round 3 (registered by fx-gpumerge round 4): the Intel740 GL module's renderer, DRI bootstrap and
    # cm_* boundary over the Mesa 6.5.3 core (ciukigl-i740.dll); opengl32 reaches it only by family number and
    # DLL name (module.c gl_module_dll).
    'sdk/mesa-historical/i740/',
)
PRIVATE_DRIVER='src/kernel/drivers/video/s3savage/'
FAMILY_FILES=(
    'sdk/gallium/r300.c',  # fx-r300: family-specific Mesa screen/winsys constructor
    # fx-integfix6: family pages and adapters reached only through generic
    # provider interfaces (apps/control/board_page.h, sdk/win32/opengl32/board.h).
    'apps/control/voodoo_page.inc',         # the board's Display Properties page (board_pages.h provider)
    'apps/control/voodoo_page.h',
    'apps/control/voodoo_settings.h',
    'apps/control/voodoo_settings.inc',
    'sdk/win32/opengl32/voodoo_board.c',    # the board's GL adapter and private request channel
    # fx-gpuhist: exact family adapters. The shared historical owner, pool,
    # transport/backend/server and Mesa frontend remain generic and checked.
    'sdk/mesa-historical/trident_loader.c',
    'sdk/mesa-historical/trident_probe.c',
    'sdk/mesa-historical/trident_render.c',
    'sdk/mesa-historical/trident_render.h',
    'sdk/mesa-historical/trident_xp.c',     # fx-tridentxp round 2: Blade XP scene records
    'sdk/mesa-historical/trident_xp.h',
    # fx-tridentxp round 3: the Trident GL module (client library, X-less loader, cm_* boundary, wire numbers)
    'sdk/mesa-historical/trident_client.c',
    'sdk/mesa-historical/trident_client.h',
    'sdk/mesa-historical/trident_gl.c',
    'sdk/mesa-historical/trident_gl.h',
    'sdk/mesa-historical/trident_module.c',
    'sdk/mesa-historical/trident_wire.h',
    'sdk/mesa-historical/trident_span.c',
    'sdk/mesa-historical/trident_span.h',
    # fx-sis315 round 2: the SiS 315/330 encoder and its Mesa 6.5.3 render stage.
    'sdk/mesa-historical/sis315_emit.c',
    'sdk/mesa-historical/sis315_emit.h',
    'sdk/mesa-historical/sis315_render.c',
    'sdk/mesa-historical/sis315_render.h',
    # fx-sis315 round 3: spans, the DRI bootstrap, the module boundary and wire of ciukigl-sis315.dll.
    'sdk/mesa-historical/sis315_spans.c',
    'sdk/mesa-historical/sis315_spans.h',
    'sdk/mesa-historical/sis315_dri.c',
    'sdk/mesa-historical/sis315_module.c',
    'sdk/mesa-historical/sis315_module.py',
    'sdk/mesa-historical/sis315_wire.h',
    'sdk/mesa-historical/s3v_loader.c',
    'sdk/mesa-historical/s3v_probe.c',
    'sdk/mesa-historical/s3v_records.c',
    'sdk/mesa-historical/s3v_records.h',
    'sdk/mesa-historical/s3v_transport.c',
    'sdk/mesa-historical/s3v_transport.h',
    'src/kernel/drivers/video/historical/s3v_ddx.c',
    'src/kernel/drivers/video/historical/s3v_ddx.h',
    'src/kernel/drivers/video/historical/s3v_dma.c',
    'src/kernel/drivers/video/historical/s3v_dma.h',
    'src/kernel/drivers/video/historical/s3v_dma_port.h',
    'src/kernel/drivers/video/historical/s3v_3d_owner.c',
    'src/kernel/drivers/video/historical/s3v_3d_owner.h',
    'src/kernel/drivers/video/historical/trident_3d_owner.c',
    'src/kernel/drivers/video/historical/trident_3d_owner.h',
    'src/kernel/drivers/video/s3virge/dri_session.c',
    'src/kernel/drivers/video/trident/dri_session.c',
    'src/kernel/drivers/video/historical/s3v_layout.c',
    'src/kernel/drivers/video/historical/s3v_layout.h',
    'src/kernel/drivers/video/historical/s3v_verify.c',
    'src/kernel/drivers/video/historical/s3v_verify.h',
    'src/kernel/drivers/video/historical/trident_ddx.c',
    'src/kernel/drivers/video/historical/trident_ddx.h',
    'src/kernel/drivers/video/historical/trident_layout.c',
    'src/kernel/drivers/video/historical/trident_layout.h',
    'src/kernel/drivers/video/historical/trident_submit.c',
    'src/kernel/drivers/video/historical/trident_submit.h',
    'src/kernel/drivers/video/historical/trident_verify.c',
    'src/kernel/drivers/video/historical/trident_verify.h',
    # fx-tridentxp round 2: the Blade XP command-DMA verifier and executor.
    'src/kernel/drivers/video/historical/trident_xp_verify.c',
    'src/kernel/drivers/video/historical/trident_xp_verify.h',
    'src/kernel/drivers/video/historical/trident_xp_dma.c',
    'src/kernel/drivers/video/historical/trident_xp_dma.h',
    # fx-gpuhist rounds 14-17: the Riva 128 client of the Utah-GLX module (exact family adapter: the module's glue,
    # its DRM client library, its GL half and its cm_* boundary; the generic opengl32 side is module.c, below)
    'sdk/utah-historical/riva_bufobj.c',   # fx-gpuhist round 27: the module's buffer-object layer
    'sdk/utah-historical/riva_bufobj.h',
    'sdk/utah-historical/riva_capture.h',
    'sdk/utah-historical/riva_client.c',
    'sdk/utah-historical/riva_client.h',
    'sdk/utah-historical/riva_drm.h',
    'sdk/utah-historical/riva_gl.c',
    'sdk/utah-historical/riva_gl.h',
    'sdk/utah-historical/riva_glue.c',
    'sdk/utah-historical/riva_glue.h',
    'sdk/utah-historical/riva_module.c',
    'sdk/utah-historical/riva_wire.c',
    'sdk/utah-historical/riva_wire.h',
)
# Scope (lead decision, 2026-10-23): DM12 covers generic DISPLAY code only.
# Audio (AC97 and PCI audio backends), ACPI/APM power (the Control Panel Power
# page) and the non-display device records legitimately name chip vendors.
# Files whose whole subject is not display are exempt as files; files that mix
# display with other subjects (the device inventory, the Control Panel shell)
# exempt only the exact non-display lines listed in EXACT, so any display code
# in them is still checked. Display generic code itself stays name-free.
NON_DISPLAY_FILES=(
    'src/kernel/include/ciuki/ac97.h',          # audio: AC97 controller quirks
    'src/kernel/include/ciuki/audio_backend.h', # audio: PCI audio backends
    'apps/desktop/about_facts.h',               # processor identification (CPUID vendor and family names in About)
    'src/kernel/core/pci_irq.c',                # fx-pirq: PCI interrupt routers (VIA, SiS, ALi... south bridges, Linux arch/x86/pci/irq.c), not display
)
# These exact lines are allowed, not all occurrences of a chip substring or an
# entire generic file: declarative registration and non-display identity.
EXACT={
    'src/kernel/drivers/video/xddx/glx_remote.c': {
        # fx-intelops shares only the wire declarations through this
        # include. Keep checking every line of server implementation.
        '#include "../../../../../sdk/mesa/drivers/i810/glx_wire.h"',
    },
    'sdk/netsurf/port/js_fetch.c': {  # Fetch forbidden request headers (the HTTP 'Via' header, not the chip vendor)
        '"origin", "referer", "set-cookie", "te", "trailer", "transfer-encoding", "upgrade", "via",',
    },
    'src/kernel/drivers/video/registry.c': {
        # fx-kmod K2: the nomination order names the stable IDs of the manifest's display
        # providers (strings, not symbols): every family is a loadable module, the table
        # holds stubs, and no driver symbol is referenced (the linker enforces it).
        '{"mach64"}, {"rage128"}, {"radeon2d"}, {"cirrus"}, {"trident"}, {"matrox"}, {"chipshiqv"},',
        '{"sis300"}, {"sis315"}, {"neomagic"}, {"nv2d"}, {"unichrome"}, {"tdfx"}, {"riva128"},',
        '{"vmwaresvga"}, {"s3savage"}, {"s3trio64"}, {"s3virge"}, {"i740"}, {"i810"}, {"intel2d"},',
    },
    # fx-gpuhist round 17: opengl32's declarative module table names the DLL of family 16
    'sdk/win32/opengl32/module.c': {
        'case GL_MODULE_FAMILY_RIVA128: return "ciukigl-riva128.dll";',
        # fx-tridentxp round 3: the Trident family's module, declarative (family number -> DLL name)
        'case GL_MODULE_FAMILY_TRIDENT: return "ciukigl-trident.dll";',
        # fx-i740 round 3 (fx-gpumerge round 4): the Intel740's module, declarative
        'case GL_MODULE_FAMILY_I740: return "ciukigl-i740.dll";',
        # fx-sis315 round 3 (fx-gpumerge round 5): the SiS 315/330 module, declarative
        'case GL_MODULE_FAMILY_SIS315: return "ciukigl-sis315.dll";',
    },
    # fx-integfix6: the 3D add-in boards' declarative table (ciuki/display_addin.h)
    'src/kernel/drivers/video/addin.c': {
        '{.stub_id="voodoo", .token=CIUKI_DRM_VOODOO_TOKEN, .binding=KMOD_BINDING_NONE},'
    },
    # fx-integfix6: the add-in board pages' declarative registration (board_page.h)
    'apps/control/board_pages.h': {
        '#include "voodoo_page.inc" /* declarative registration */',
    },
    'src/kernel/core/devices.c': {
        # audio driver description
        '{"ac97", "Intel ICH, SiS 7012 and nForce AC97; safe mode disables activation", CIUKI_DEVICE_SOUND},',
        # audio, storage and PC Card owners represented by their own records
        '!strncmp(r->owner, "usb-", 4) || !strncmp(r->owner, "net-", 4) || !strncmp(r->owner, "pccard-", 7) || equal(r->owner, "ata0") || equal(r->owner, "ata1") || equal(r->owner, "ac97") || equal(r->owner, "ac97-dma") || equal(r->owner, "es137x") || equal(r->owner, "via82xx") || equal(r->owner, "ess1978") || equal(r->owner, "emu10k1") || equal(r->owner, "cmipci") || equal(r->owner, "ymfpci") || equal(r->owner, "trident") || equal(r->owner, "ali5451") || equal(r->owner, "maestro3") || equal(r->owner, "audiomore") || equal(r->owner, "isapnp") || equal(r->owner, "solo1") || equal(r->owner, "vortex") || equal(r->owner, "cs4281") || equal(r->owner, "cs46xx") || equal(r->owner, "sb16")) continue;',
        # ATA chipset family names in the disk record
        'static const char *const chips[] = {"firmware", "PIIX/ICH", "VIA", "SiS", "ALi", "NVIDIA", "AMD",',
    },
    'apps/control/app.c': {
        # Power page: the ACPI/APM provider label ("via" is the variable)
        'const char *via=p.provider==CIUKI_POWER_PROVIDER_ACPI ? " (ACPI)" : p.provider==CIUKI_POWER_PROVIDER_APM ? " (APM 1.2)" : "";',
        'p.ownership==CIUKI_POWER_QUARANTINED ? _("Uncertain; claims retained") : _("Pending"),via,p.error);',   # fx-l10n: marked for translation
    },
    'apps/hwreport/bundle.c': {
        # Collect logs for CiukiOS: the display drivers' own record tags that
        # select the display driver-state digest (log identity, not policy)
        '"[savage-ddx]","[mach64]","[s3virge]","[tdfx]",',
    },
    'apps/hwreport/scrub.c': {
        # Privacy filter: the display drivers' task names in its
        # table of the kernel's own tasks (log identity). fx-testerlogs
        # round 4: the record tags moved to the generated schema
        # (log_schema.inc, hashes only, scripts/gen_log_schema.py).
        '"savage-3d-probe","unichrome-3d-probe","i810-handback",',
    },
    'apps/control/setting_search.h': {
        # Font-search translation: Italian "and so on", not the VIA chipset.
        '{CP_FONTS, "Hide Variations (Bold, Italic, etc.) | Nascondi varianti (Grassetto, Corsivo e così via)"}, /* l10n-ignore: bilingual index from marked source text; never displayed */',
    },
}
VENDORED=('sdk/win32/lz32/mspack/',)

def violations(path,source):
    if path.startswith(PRIVATE_DRIVERS) or path.startswith(VENDORED) or path in FAMILY_FILES or path in NON_DISPLAY_FILES: return []
    # Comments are not policy or calls. Retain newlines for actionable locations.
    source=re.sub(r'/\*.*?\*/|//[^\n]*',lambda m:'\n'*m[0].count('\n'),source,flags=re.S)
    result=[]
    original=(ROOT/path).read_text().splitlines() if (ROOT/path).exists() else source.splitlines()
    for number,line in enumerate(source.splitlines(),1):
        if NAME.search(line) and original[number-1].strip() not in EXACT.get(path,set()):
            result.append((path,number,line.strip()))
    return result

class NamesTests(unittest.TestCase):
    def test_generic_sources(self):
        paths=[ROOT/'src/kernel/drivers/fbdev.c',ROOT/'src/kernel/drivers/video/registry.c']
        for folder in ('src/kernel/core','src/kernel/drivers/video','src/kernel/include/ciuki','apps','sdk'):
            paths.extend(p for p in (ROOT/folder).rglob('*') if p.suffix in ('.c','.h'))
        bad=[]
        for path in sorted(set(paths)):
            bad.extend(violations(path.relative_to(ROOT).as_posix(),path.read_text()))
        self.assertEqual(bad,[],'\n'.join(f'{p}:{n}: {s}' for p,n,s in bad))

    def test_policy_examples(self):
        self.assertTrue(violations('src/kernel/drivers/video/xddx/glx_remote.c','i810_match(fb);'))
        self.assertTrue(violations('example.c','savage2d_init(fb,0);'))
        self.assertTrue(violations('example.c','if (!strcmp(id,"radeon")) activate();'))
        self.assertFalse(violations('example.c','static int private_data; /* via a private map */'))
        self.assertTrue(violations('example.c','void nvidia_fill(void);'))
        self.assertTrue(violations('example.c','riva128_start(fb,0);'))
        self.assertTrue(violations('example.c','nv3_engine_init(engine,io,fb,ram);'))
        self.assertTrue(violations('src/kernel/include/ciuki/savage2d.h','void savage2d_init(void);'))
        self.assertTrue(violations('src/kernel/drivers/video/another/adapter.c','void savage2d_init(void);'))
        self.assertFalse(violations(PRIVATE_DRIVER+'savage2d.h','void savage2d_init(void);'))

        self.assertFalse(violations('sdk/gallium/r300.c','radeon_drm_winsys_create(fd, config, screen);'))
        self.assertTrue(violations('sdk/gallium/frontend.c','radeon_drm_winsys_create(fd, config, screen);'))
        self.assertFalse(violations('src/kernel/drivers/video/radeon_kms/owner.c','radeon_kms_load(id, params);'))
        self.assertTrue(violations('src/kernel/drivers/video/linuxdrm/core.c','radeon_kms_load(id, params);'))

        self.assertTrue(violations('example.c','radeon2d_driver.start(fb,0);'))
        self.assertTrue(violations('example.c','cirrus_start(fb);'))
        self.assertFalse(violations('src/kernel/drivers/video/radeon_kms/owner.c','void radeon_kms_start(void);'))
        self.assertFalse(violations('sdk/gallium/r300.c','struct radeon_winsys *rw;'))
        self.assertTrue(violations('sdk/gallium/other.c','struct radeon_winsys *rw;'))
        # fx-integfix6: generic code reaches a 3D add-in board only through
        # ciuki/display_addin.h and the provider interfaces; the family's
        # directories, pages and adapters are private.
        self.assertTrue(violations('src/kernel/core/init.c','if (voodoo_boot && !safe) voodoo_boot();'))
        self.assertFalse(violations('src/kernel/core/init.c','if (display_addin_boot && !safe) display_addin_boot();'))
        self.assertTrue(violations('src/kernel/drivers/video/addin.c','extern void voodoo_boot(void);'))
        self.assertFalse(violations('src/kernel/drivers/video/voodoo/driver.c','void voodoo_boot(void);'))
        self.assertTrue(violations('apps/control/app.c','if (voodoo_event(a, e)) return;'))
        self.assertFalse(violations('apps/control/voodoo_page.h','extern struct cpv_page voodoo_state;'))
        self.assertTrue(violations('sdk/win32/opengl32/mesa.c','static int voodoo_bind(struct gl_context *c);'))
        self.assertFalse(violations('sdk/win32/opengl32/voodoo_board.c','static const char reason[]="voodoo";'))
        self.assertFalse(violations('sdk/voodoo/mesa/frontend.c','#include "voodoo_wire.h"'))
        self.assertFalse(violations('sdk/mesa-historical/trident_render.c','#include "trident_render.h"'))
        self.assertFalse(violations('src/kernel/drivers/video/historical/s3v_ddx.h','#define S3VIRGE_VERSION_MAJOR 2'))
        self.assertFalse(violations('src/kernel/drivers/video/historical/trident_submit.c','#include "trident_submit.h"'))
        for generic in ('dri_owner.c', 'dri_backend.c', 'dri_transport.c', 'dma_pool.c', 'another_adapter.c'):
            self.assertTrue(violations('src/kernel/drivers/video/historical/'+generic,'trident_start();'))
        self.assertTrue(violations('sdk/mesa-historical/frontend.c','trident_start();'))

    def test_non_display_scope(self):
        # Lead decision 2026-10-23: only the listed non-display files are exempt
        # as files; display headers and mixed files keep the check.
        self.assertFalse(violations('src/kernel/include/ciuki/audio_backend.h','bool trident_match(void);'))
        self.assertTrue(violations('src/kernel/include/ciuki/display.h','bool trident_match(void);'))
        self.assertTrue(violations('src/kernel/include/ciuki/accel.h','bool sis, nvidia;'))
        self.assertTrue(violations('apps/control/app.c','savage2d_init(fb,0);'))
        self.assertTrue(violations('src/kernel/core/devices.c','equal(r->owner, "trident")'))

    def test_allowlist_is_current(self):
        # Every exempt file and exact line still exists, so stale exemptions
        # cannot silently cover new code.
        for path in NON_DISPLAY_FILES + FAMILY_FILES:
            self.assertTrue((ROOT/path).is_file(),path)
        for path,lines in EXACT.items():
            present={line.strip() for line in (ROOT/path).read_text().splitlines()}
            self.assertEqual(sorted(lines-present),[],path)

if __name__=='__main__': unittest.main()
