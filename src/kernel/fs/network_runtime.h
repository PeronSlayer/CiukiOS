/* Shared kernel network frontend. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETWORK_RUNTIME_H
#define CIUKI_NETWORK_RUNTIME_H
#include "vfs_network.h"
struct security_subject;
struct process;
struct ciuki_network_mapping;
int network_runtime_init(struct vfs *);
void network_runtime_detach(struct vfs *);
int network_session_restore(struct vfs *,const struct security_subject *);
void network_session_end(uint32_t);
/* fx-sshfix: PID 1 releases the identities of sessions that have ended. */
void network_sessions_reap(void);
int network_mapping_control(struct vfs *,const struct security_subject *,struct ciuki_network_mapping *);
bool network_logon_ready(uint32_t);
int network_logon_user(struct process *,struct vfs *,uint32_t,uint32_t);
int network_mapping_user(struct process *,struct vfs *,uint32_t,uint32_t);
struct ciuki_print_discovery;
int network_print_control(struct vfs *,const struct security_subject *,struct ciuki_print_discovery *);
int network_print_security(struct vfs *,const struct security_subject *,const char *target,unsigned *user_level);
int network_print_user(struct process *,struct vfs *,uint32_t,uint32_t);
struct ciuki_print_source;
int network_print_source_control(struct process *,struct vfs *,struct ciuki_print_source *);
int network_print_source_user(struct process *,struct vfs *,uint32_t,uint32_t);
int network_identity(const struct security_subject *,struct np_identity *);
struct ciuki_network_admin;
int network_admin_user(struct process *,struct vfs *,uint32_t,uint32_t);
int network_admin_control(struct vfs *,const struct security_subject *,struct ciuki_network_admin *);
uint32_t network_binding_mask(void);
/* fx-pointprint c24: CIUKI_NETWORK_LOGON_REKEY (own password change): re-seal the stored password list from the old key to the new one. */
int network_pwl_rekey(struct vfs *,uint32_t uid,const uint8_t old[32],const uint8_t next[32]);
unsigned network_name_policy(uint32_t [12],char [64]);
/* fx-bc-nw6: also the NetBIOS node type (1 b, 2 p, 4 m, 8 h). */
unsigned network_name_policy_node(uint32_t [12],char [64],unsigned *);
#endif
