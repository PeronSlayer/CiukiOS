/* The module manifest compiled into VMM.ELF (docs/design/kernel-modules.md
 * KM7): parse and lookups. Pure; shared by the kernel and host tests.
 * The blob comes from scripts/kmod_build.py through the .kmod_manifest
 * output section. Every count, offset and cross reference is checked with
 * overflow-checked arithmetic before a table is used.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kmod.h>

static bool table(const uint8_t *base, uint32_t size, uint32_t offset, uint32_t count,
                  uint32_t entry, const void **out)
{
    uint32_t bytes, end;
    *out = 0;
    if (__builtin_mul_overflow(count, entry, &bytes) || __builtin_add_overflow(offset, bytes, &end) ||
        end > size || (offset & 3u)) return false;
    if (count) *out = base + offset;
    return true;
}

static bool cstr(const char *s, unsigned bytes, bool nonempty)
{
    for (unsigned i = 0; i < bytes; i++) if (!s[i]) return !nonempty || i;
    return false;
}

static bool range(uint32_t first, uint32_t count, uint32_t limit)
{
    uint32_t end;
    return !__builtin_add_overflow(first, count, &end) && end <= limit;
}

bool kmod_manifest_parse(const void *blob, size_t bytes, struct kmod_manifest *out)
{
    *out = (struct kmod_manifest){0};
    const uint8_t *b = blob;
    if (!blob || bytes < sizeof(struct kmod_manifest_header) || bytes > 0x7fffffffu ||
        ((uintptr_t)blob & 3u)) return false;
    const struct kmod_manifest_header *h = blob;
    if (h->magic != KMOD_MANIFEST_MAGIC || h->version != KMOD_MANIFEST_VERSION ||
        h->size < sizeof(*h) || h->size > bytes || h->module_count > KMOD_MODULES_MAX * 16u)
        return false;
    struct kmod_manifest m = { .header = h };
    if (!table(b, h->size, h->module_offset, h->module_count, sizeof(*m.modules), (const void **)&m.modules) ||
        !table(b, h->size, h->provider_offset, h->provider_count, sizeof(*m.providers), (const void **)&m.providers) ||
        !table(b, h->size, h->device_offset, h->device_count, sizeof(*m.devices), (const void **)&m.devices) ||
        !table(b, h->size, h->companion_offset, h->companion_count, sizeof(*m.companions), (const void **)&m.companions))
        return false;
    for (uint32_t i = 0; i < h->module_count; i++) {
        const struct kmod_manifest_module *mod = &m.modules[i];
        if (!cstr(mod->name, sizeof(mod->name), true) || mod->name[CKM_NAME_BYTES - 1] ||
            mod->class_id < CKM_DISPLAY || mod->class_id >= CKM_CLASSES || !mod->file_size ||
            !mod->ro_pages || !mod->provider_count || mod->provider_count > CKM_PROVIDERS_MAX ||
            !range(mod->first_provider, mod->provider_count, h->provider_count) ||
            !range(mod->first_device, mod->device_count, h->device_count) ||
            !range(mod->first_companion, mod->companion_count, h->companion_count)) return false;
        for (uint32_t j = 0; j < i; j++)
            if (!__builtin_memcmp(m.modules[j].name, mod->name, sizeof(mod->name))) return false;
        for (uint32_t p = 0; p < mod->provider_count; p++) {
            const struct kmod_manifest_provider *pr = &m.providers[mod->first_provider + p];
            if (pr->module != i || pr->index != p || pr->class_id != mod->class_id) return false;
        }
        for (uint32_t d = 0; d < mod->device_count; d++) {
            const struct kmod_manifest_device *dv = &m.devices[mod->first_device + d];
            if (dv->provider < mod->first_provider || dv->provider - mod->first_provider >= mod->provider_count)
                return false;
        }
        for (uint32_t c = 0; c < mod->companion_count; c++) {
            const struct kmod_manifest_companion *cp = &m.companions[mod->first_companion + c];
            if (cp->provider < mod->first_provider || cp->provider - mod->first_provider >= mod->provider_count ||
                cp->fn_first > cp->fn_last || cp->fn_last > 7) return false;
        }
    }
    for (uint32_t i = 0; i < h->provider_count; i++) {
        const struct kmod_manifest_provider *pr = &m.providers[i];
        if (!cstr(pr->id, sizeof(pr->id), true) || !cstr(pr->name, sizeof(pr->name), true) ||
            pr->module >= h->module_count) return false;
        for (unsigned f = 0; f < CKM_ATTEMPT_FILES; f++)
            if (!cstr(pr->attempt_files[f], sizeof(pr->attempt_files[f]), false)) return false;
        /* The DM8 key grammar (attempt.c key_path): lowercase letters,
         * digits, underscore and hyphen. */
        for (const char *c = pr->id; *c; c++)
            if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-')) return false;
        const struct kmod_manifest_module *mod = &m.modules[pr->module];
        if (i < mod->first_provider || i - mod->first_provider >= mod->provider_count) return false;
    }
    for (uint32_t i = 0; i < h->device_count; i++)
        if ((m.devices[i].kind != CKM_META_PCI && m.devices[i].kind != CKM_META_ISAPNP) ||
            m.devices[i].provider >= h->provider_count) return false;
    *out = m;
    return true;
}

int kmod_manifest_module_find(const struct kmod_manifest *m, const char *name)
{
    if (!m || !m->header || !name) return -1;
    for (uint32_t i = 0; i < m->header->module_count; i++) {
        const char *a = m->modules[i].name;
        unsigned k = 0;
        for (; k < sizeof(m->modules[i].name) && a[k] && a[k] == name[k]; k++) {}
        if (k < sizeof(m->modules[i].name) && !a[k] && !name[k]) return (int)i;
    }
    return -1;
}

int kmod_manifest_provider_find(const struct kmod_manifest *m, unsigned class_id, const char *id)
{
    if (!m || !m->header || !id) return -1;
    for (uint32_t i = 0; i < m->header->provider_count; i++) {
        const char *a = m->providers[i].id;
        unsigned k = 0;
        for (; k < sizeof(m->providers[i].id) && a[k] && a[k] == id[k]; k++) {}
        if (k < sizeof(m->providers[i].id) && !a[k] && !id[k] &&
            (!class_id || m->providers[i].class_id == class_id)) return (int)i;
    }
    return -1;
}
