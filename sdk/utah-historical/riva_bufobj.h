/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 27, lead decision 2): GL_ARB_vertex_buffer_object for the Riva 128 module's Mesa 3.2 core,
 * the buffer objects kept in client memory as later Mesa's core keeps them for drivers without hardware buffer objects
 * (Mesa 6.5.3 src/mesa/main/bufferobj.c: _mesa_buffer_data/_mesa_buffer_subdata/_mesa_buffer_map copy into and hand out
 * a malloc'd store; the array and element pointers are offsets into it, resolved before the core reads them). See
 * riva_bufobj.c. No X, Mesa or kernel type in this interface. */
#ifndef CIUKI_RIVA_BUFOBJ_H
#define CIUKI_RIVA_BUFOBJ_H

/* A GL context of the session was created (`gl` is its GLcontext): its buffer-object state, the share group's name
 * space (Mesa 3.2's gl_shared_state: contexts created with a share list share buffer names too, as they share
 * texture objects and display lists) and the extension in the core's extension list (gl_extensions_add, before the
 * string is first built). 0, or -ENOMEM (the context must then be destroyed: nothing is registered). */
int ciuki_bufobj_context_create(void *gl);
/* The context is about to be destroyed: every reference it holds is dropped; the last context of a share group
 * frees its buffer objects. */
void ciuki_bufobj_context_destroy(void *gl);
/* The entry point of `name` this layer implements or wraps (the buffer-object functions, and the core's array,
 * draw, pointer-query and client-attribute entries, which resolve offsets into buffer objects), NULL otherwise
 * (cm_get_proc then asks the core's own table). */
void *ciuki_bufobj_proc(const char *name);
/* Host-test statistics: live buffer objects (all share groups), bytes of store, draws skipped by the bounds check. */
struct ciuki_bufobj_stats { unsigned objects, spaces, contexts; unsigned long bytes; unsigned skipped_draws; };
void ciuki_bufobj_stats(struct ciuki_bufobj_stats *);
#endif
