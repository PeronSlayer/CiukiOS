"""Whole libdrm-intel 2.4.33 for native UXA, beside the one XDDX server.

No SDK CPU shadow and no host libc/thread personality. Source list is the
release's libdrm_intel_la_SOURCES, including the fake manager and decoder.
The final Intel DDX link localizes these internal library symbols.
"""
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DRM = ROOT / 'third_party/libdrm-intel'
SERVER = HERE.parent / 'xddx'


def sources():
    block = (DRM / 'intel/Makefile.am').read_text().split('libdrm_intel_la_SOURCES =', 1)[1].split('\n\n', 1)[0]
    paths = [DRM / 'intel' / n for n in re.findall(r'\b[a-z_]+\.c\b', block)]
    # The AUB writer serializes exactly two words, not the unused 4094-word
    # tail of this local array. Preserve every emitted byte without a 16K
    # frame on a 16K kernel stack. No capture packet/feature is removed.
    patches = {
        'intel_bufmgr_gem.c': [
            (b'\tuint32_t ringbuffer[4096];', b'\tuint32_t ringbuffer[2];'),
            (b'\tdata = malloc(bo->size);\n', b'\tdata = malloc(bo->size);\n\tif (!data) abort();\n'),
            (b'\tdrm_intel_bo_get_subdata(bo, offset, size, data);\n',
             b'\tif (drm_intel_bo_get_subdata(bo, offset, size, data)) { free(data); abort(); }\n'),
            (b'\tif (!enable) {\n\t\tif (bufmgr_gem->aub_file) {\n'
             b'\t\t\tfclose(bufmgr_gem->aub_file);\n\t\t\tbufmgr_gem->aub_file = NULL;\n\t\t}\n\t}\n',
             b'\tif (bufmgr_gem->aub_file) {\n\t\tfclose(bufmgr_gem->aub_file);\n'
             b'\t\tbufmgr_gem->aub_file = NULL;\n\t}\n\tif (!enable) return;\n'),
            (b'\tfree(bufmgr_gem->exec2_objects);\n',
             b'\tif (bufmgr_gem->aub_file) fclose(bufmgr_gem->aub_file);\n\tfree(bufmgr_gem->exec2_objects);\n'),
            (b'\tif (ret == 0)\n\t\tbufmgr_gem->gtt_size = aperture.aper_available_size;\n',
             b'\tif (ret) { pthread_mutex_destroy(&bufmgr_gem->lock); free(bufmgr_gem); return NULL; }\n'
             b'\tif (ret == 0)\n\t\tbufmgr_gem->gtt_size = aperture.aper_available_size;\n'),
            (b'\tgp.param = I915_PARAM_CHIPSET_ID;\n', b'\tdevid = 0;\n\tgp.param = I915_PARAM_CHIPSET_ID;\n'),
            (b'\tbufmgr_gem->pci_device = get_pci_device_id(bufmgr_gem);\n',
             b'\tbufmgr_gem->pci_device = get_pci_device_id(bufmgr_gem);\n'
             b'\tif (!bufmgr_gem->pci_device) { pthread_mutex_destroy(&bufmgr_gem->lock); free(bufmgr_gem); return NULL; }\n'),
            (b'\t\tbufmgr_gem->has_llc = ret == 0;\n', b'\t\tbufmgr_gem->has_llc = *gp.value;\n'),
            # Upstream fix of libdrm 2.4.41 (Chris Wilson, "intel: Remove the fence
            # count contributions when clearing relocs", fdo bug 59639), as
            # retained libdrm 2.4.110 intel_bufmgr_gem.c 2198-2205 has it: the
            # cleared targets' fences leave the parent's count. Without it the
            # two batch objects UXA alternates (intel_batchbuffer.c
            # intel_next_batch) keep every fence they ever named, and once the
            # count passes the available fences every check_aperture_space
            # fails, so every UXA operation falls back to the CPU.
            (b'\tfor (i = start; i < bo_gem->reloc_count; i++) {\n'
             b'\t\tif (bo_gem->reloc_target_info[i].bo != bo) {\n\t\t\tdrm_intel_gem_bo_unreference_locked_timed(bo_gem->\n',
             b'\tfor (i = start; i < bo_gem->reloc_count; i++) {\n'
             b'\t\tif (bo_gem->reloc_target_info[i].bo != bo) {\n'
             b'\t\t\tbo_gem->reloc_tree_fences -= ((drm_intel_bo_gem *) bo_gem->reloc_target_info[i].bo)->reloc_tree_fences;\n'
             b'\t\t\tdrm_intel_gem_bo_unreference_locked_timed(bo_gem->\n')],
        'intel_bufmgr_fake.c': [
            (b'\tbufmgr_fake = calloc(1, sizeof(*bufmgr_fake));\n',
             b'\tbufmgr_fake = calloc(1, sizeof(*bufmgr_fake));\n\tif (!bufmgr_fake) return NULL;\n'),
            (b'\tbufmgr_fake->heap = mmInit(low_offset, size);\n',
             b'\tbufmgr_fake->heap = mmInit(low_offset, size);\n'
             b'\tif (!bufmgr_fake->heap) { pthread_mutex_destroy(&bufmgr_fake->lock); free(bufmgr_fake); return NULL; }\n'),
            (b'\t\t    malloc(sizeof(struct fake_buffer_reloc) * MAX_RELOCS);\n',
             b'\t\t    malloc(sizeof(struct fake_buffer_reloc) * MAX_RELOCS);\n'
             b'\t\tif (!bo_fake->relocs) { pthread_mutex_unlock(&bufmgr_fake->lock); return -ENOMEM; }\n')],
        'intel_decode.c': [
            (b'\ttemp = malloc(size + 4096);\n', b'\ttemp = malloc(size + 4096);\n\tif (!temp) { errno = ENOMEM; return; }\n')]
    }
    result = []
    for original in paths:
        if original.name not in patches:
            result.append(original); continue
        text = original.read_bytes()
        for old, new in patches[original.name]:
            if text.count(old) != 1:
                raise SystemExit('libdrm-intel native context changed: ' + original.name + ': ' + repr(old))
            text = text.replace(old, new)
        view = ROOT / 'build/external/libdrm-intel-native/upstream' / original.name
        view.parent.mkdir(parents=True, exist_ok=True)
        if not view.is_file() or view.read_bytes() != text: view.write_bytes(text)
        result.append(view)
    return result


def includes(freestanding=True):
    dirs = [SERVER / 'include/libdrm']
    if freestanding:
        dirs += [SERVER / 'include/libc']
    dirs += [SERVER / 'include', ROOT / 'third_party/xorg-server-headers/include',
             ROOT / 'third_party/xorg-server-headers/ciuki', DRM / 'intel',
             DRM / 'include/drm', DRM, ROOT / 'third_party/libdrm-headers']
    return [a for p in dirs for a in ('-I', str(p))]


def flags(frame_limit):
    return ['-std=gnu99', '-Wno-everything', '-Werror=implicit-function-declaration',
            '-Werror=frame-larger-than', f'-Wframe-larger-than={frame_limit}',
            '-ffunction-sections', '-fdata-sections', '-include', str(HERE / 'bufmgr_platform.h')]
