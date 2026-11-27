/* Built-in display binding for the GL replay's native adapter.
 * Module entry refusal/draining is covered by kmod_native_entry_test.c.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <ciuki/display_driver.h>

bool display_driver_enter(struct display_binding_ref *token)
{
    assert(token);
    *token = (struct display_binding_ref){0};
    return true;
}

void display_driver_leave(const struct display_binding_ref *token)
{
    assert(token && !token->index && !token->generation);
}
