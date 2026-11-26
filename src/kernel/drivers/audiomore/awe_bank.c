/* SPDX-License-Identifier: GPL-2.0-only
 * Optional user-owned AWE bank, loaded before the audio worker starts.
 * The stream is concatenated Linux SFNT records; never redistribute a bank. */
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/folder_path.h>
#include <ciuki/files.h>
#include "../../fs/vfs_table_pages.h"
/* These are private allocator calls; no Linux macro overlay reaches VFS. */
void *audiomore_alloc(size_t,bool);
void audiomore_free(void *);
bool audiomore_awe_ready(struct audio_dma_device *);
int audiomore_awe_load_bank(struct vfs *v)
{
 if(!v || !audiomore_awe_ready(&audio_dma))return 0;
 char path[64];
 if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_SYSTEM,"AWE.PAT"))return -EINVAL;
 struct vfs_table *t=0;
 int e=vfs_table_open(v,&t,2);if(e)return e;
 int fd=vfs_open(t,path,VFS_READ,VFS_DENY_WRITE,0);
 if(fd<0){vfs_table_close(&t);return fd==-FS_ENOENT ? 0 : fd;}
 unsigned total=0,records=0;
 for(;;) {
  unsigned char header[16];size_t got=0;
  e=vfs_read(t,fd,header,sizeof(header),&got);if(e || !got)break;
  if(got!=sizeof(header)){e=-EINVAL;break;}
  unsigned n=(unsigned)header[8]|(unsigned)header[9]<<8|(unsigned)header[10]<<16|(unsigned)header[11]<<24;
  if(n>1024*1024-16 || total>32*1024*1024u-n-16 || records++>=4096){e=-EOVERFLOW;break;}
  unsigned char *record=audiomore_alloc(n+16,false);if(!record){e=-ENOMEM;break;}
  memcpy(record,header,16);
  e=vfs_read(t,fd,record+16,n,&got);
  if(!e && got!=n)e=-EINVAL;
  if(!e)e=audiomore_awe_load_patch(&audio_dma,record,n+16);
  audiomore_free(record);if(e)break;total+=n+16;
 }
 vfs_close(t,fd);vfs_table_close(&t);
 klog("[audio] AWE bank records=%u bytes=%u result=%d",records,total,e);
 return e;
}
