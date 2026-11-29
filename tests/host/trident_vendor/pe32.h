/* CiukiOS host harness: minimal i386 PE image loader for interoperability
 * analysis of the Trident Blade Windows 2000 OpenGL ICDs (fx-tridentxp round 2; loader adapted from the fx-i740 harness).
 *
 * The vendor driver is untrusted input that is never committed: it is read
 * from the owner driver pack under third_party/ (ignored) and only executed inside this
 * host harness, with every import resolved to a CiukiOS shim.  Legal basis:
 * EU Directive 2009/24/EC art. 6, Italian Law 633/1941 art. 64-quater
 * (observation for interoperability); see docs/design/trident-blade-3d-commands.md.
 */
#ifndef TRIDENT_PE32_H
#define TRIDENT_PE32_H

#include <stddef.h>
#include <stdint.h>

#define W32 __attribute__((stdcall))

struct pe_image {
    char name[64];
    uint8_t *base;
    uint32_t size;
    uint32_t entry_rva;
    uint32_t export_rva;
    uint32_t export_size;
};

typedef void *(*pe_shim_resolver)(const char *dll, const char *name, uint16_t ordinal);

/* Load a PE32 DLL from dir/name.  Dependencies whose name is accepted by
 * the vendor filter are loaded from the same directory; every other import
 * goes through the resolver, and unresolved imports become traps that report
 * dll!name and terminate the harness. */
struct pe_image *pe_load(const char *dir, const char *name, pe_shim_resolver resolve);
void *pe_export(const struct pe_image *img, const char *name);
struct pe_image *pe_find(const char *name);
int pe_call_dllmain(struct pe_image *img, uint32_t reason);

/* Thread environment block with the Windows 98 TLS layout (TEB+0x88). */
void teb_init(void);
uint8_t *teb_base(void);

#endif
