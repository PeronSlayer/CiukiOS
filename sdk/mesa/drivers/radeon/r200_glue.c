/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): R200 context teardown items the Mesa 7.11.2 driver
 * allocates and never frees (found by LeakSanitizer), closed in the glue
 * without changing upstream files: r200DestroyContext releases the
 * texture-generation matrices but not tmpmat (r200_context.c:440), and
 * radeon_destroy_atom_list frees only atoms on the atom list while
 * r200InitState allocates the "never" atoms too (ALLOC_STATE, check NULL,
 * insert_at_tail_if skips them). Called just before DestroyContext. */
#include "r200_context.h"
#include "math/m_matrix.h"
void cm_r200_release_context(void *driver_private);
void cm_r200_release_context(void *driver_private)
{
    r200ContextPtr rmesa = driver_private;
    _math_matrix_dtr(&rmesa->tmpmat);
    struct radeon_state_atom *atom = (struct radeon_state_atom *)&rmesa->hw;
    for (unsigned i = 0; i < sizeof(rmesa->hw) / sizeof(*atom); i++) {
        if (atom[i].check) continue; /* on the atom list: freed upstream */
        FREE(atom[i].cmd);
        FREE(atom[i].lastcmd);
        atom[i].cmd = atom[i].lastcmd = NULL;
    }
}
_Static_assert(sizeof(struct r200_hw_state) % sizeof(struct radeon_state_atom) == 0, "r200_hw_state holds atoms only");
