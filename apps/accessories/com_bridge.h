/* Private native application/COM worker boundary. SPDX-License-Identifier: MIT */
#ifndef ACC_COM_BRIDGE_H
#define ACC_COM_BRIDGE_H
#define ACC_COM_INTERACTIVE (1u<<31)
int acc_com_run(const char *program,const char *const *arguments,unsigned count,unsigned path_mask,
                int (*checkpoint)(void *),void *ctx);
int acc_com_worker(const char *program,const char *const *paths,unsigned count,
                   int (*checkpoint)(void *),void *ctx);
#endif
