/* Frame adapter shared by V86 INT, extender reflection and 0300h. Guest
 * binding and allocation are negotiated by f3-50; an absent binding chains.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dosvm_internal.h"
#include "dos_file_hook.h"
#include "dos_unified.h"
#include "dos_unified_ifs.h"
#include "dos_file_volume.h"
#include "dosvm_network.h"
#include <ciuki/blkpart.h>
#include <ciuki/probe.h>
#include <ciuki/timing.h>
static bool file_check(void *arg,uint32_t linear,size_t bytes,bool write) {
    /* Conventional/HMA frames are retained for the VM's entire lifetime;
     * destroy waits for its worker before releasing those existing pins. */
    return bytes<=UINT32_MAX && dosvm_range(arg,linear,(unsigned)bytes,write);
}
static void file_read(void *arg,uint32_t linear,void *buffer,size_t bytes) {
    struct dosvm *v=arg;
    if (dosvm_read(v,linear,buffer,(unsigned)bytes)) dosvm_stop(v->info.key,DOSVM_FAULT);
}
static void file_write(void *arg,uint32_t linear,const void *buffer,size_t bytes) {
    struct dosvm *v=arg;
    if (dosvm_write(v,linear,buffer,(unsigned)bytes)) dosvm_stop(v->info.key,DOSVM_FAULT);
}
static void file_release(void *arg) { (void)arg; }
static uint64_t file_wall(void *arg) {
    (void)arg; uint64_t cycles=dosvm_perf_clock();
    return g_tsc_per_ms ? (cycles/g_tsc_per_ms)*1000+(cycles%g_tsc_per_ms)*1000/g_tsc_per_ms : g_ticks*1000;
}
static void file_pause(void *arg) { (void)arg; task_sleep_ms(1); }
static bool file_critical(void *arg,uint64_t token,const struct dos_file_frame *frame,uint8_t flags,uint8_t cause) {
    struct dosvm *v=arg; (void)token; (void)frame; (void)flags; (void)cause;
    return v->info.state!=DOSVM_DEAD && v->info.state!=DOSVM_STOPPING;
}
static bool file_stopped(void *arg) {
    struct dosvm *v=arg; return v->info.state==DOSVM_STOPPING || v->info.state==DOSVM_DEAD;
}
static void file_process_exit(void *arg,uint16_t psp) { dosvm_network_process_exit(arg,psp); }
void dosvm_file_ops_init(struct dosvm *v,struct dos_file_ops *ops) {
    *ops=(struct dos_file_ops){file_check,file_read,file_write,file_release,file_wall,dosvm_file_monitor_us,
        file_pause,file_critical,0,file_stopped,v,file_process_exit,v->country==39 ? 39 : 1};
}
static struct dos_file_frame unpack(const struct v86_frame *f) {
    return (struct dos_file_frame){(uint16_t)f->tf.eax,(uint16_t)f->tf.ebx,(uint16_t)f->tf.ecx,(uint16_t)f->tf.edx,
        (uint16_t)f->ds,(uint16_t)f->es,(uint16_t)f->tf.esi,(uint16_t)f->tf.edi,(uint16_t)f->tf.ebp,
        (uint16_t)f->tf.eflags,(uint16_t)f->tf.cs,(uint16_t)f->tf.eip,(uint16_t)f->tf.user_ss,(uint16_t)f->tf.user_esp};
}
static void pack(struct v86_frame *f,const struct dos_file_frame *r) {
    vm_low(&f->tf.eax,r->ax); vm_low(&f->tf.ebx,r->bx); vm_low(&f->tf.ecx,r->cx); vm_low(&f->tf.edx,r->dx);
    vm_low(&f->ds,r->ds); vm_low(&f->es,r->es); vm_low(&f->tf.esi,r->si); vm_low(&f->tf.edi,r->di); vm_low(&f->tf.ebp,r->bp);
    f->tf.eflags=(f->tf.eflags&~V86_CF)|(r->flags&V86_CF);
}
_Static_assert(DOS_HOOK_DISPATCH>=DPMI_RM_END,"DOS gates overlap DPMI real stubs");
_Static_assert(0xf0000+DOS_HOOK_DISPATCH>DPMI_PM_BASE+DPMI_PM_LIMIT,"DOS gates overlap DPMI PM stubs");
_Static_assert(DOS_HOOK_DISPATCH>DOSVM_MOUSE_RETURN+3,"DOS gates overlap mouse callback");
_Static_assert(DOS_HOOK_END<=0x2000,"DOS ROM exceeds protected F1 page");
_Static_assert(DFV2_DIRECT>=DOS_HOOK_END,"DFV2 gates overlap the v1 ROM");
_Static_assert(DFV2_END<=0x2000,"DFV2 ROM exceeds protected F1 page");
_Static_assert(DFV2_DIRECT>DOSVM_MOUSE_RETURN+3 && DFV2_DIRECT>=DPMI_RM_END,"DFV2 gates overlap mouse/DPMI stubs");
_Static_assert(0xf0000+DFV2_DIRECT>DPMI_PM_BASE+DPMI_PM_LIMIT,"DFV2 gates overlap DPMI PM stubs");
/* v1 is written for every VM exactly as before; DFV2 only for the unified
 * profile (kernel=unified, schema value 2), into the unused 1C00-1C3F. */
void dosvm_file_rom_init(struct dosvm *v) {
    dos_file_hook_rom(P2V(v->frames[0xf1]));
    if (v->kernel==2) dos_unified_rom(P2V(v->frames[0xf1]),v->info.key.generation);
}
struct file_runtime {
    struct dos_file files;
    struct dos_file_volume volume;
    struct blkdev provider;
    struct dos_file_volume *removable;
    struct blkdev removable_provider;
    struct vfs_table native;
    bool native_ready;
};
static int removable_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *data) {
    int e=blkdev_range(dev,lba,count);
    for (unsigned i=0;!e && i<count;i++)
        e=d48_sector(dev->ctx,D48_E_START+(uint32_t)lba+i,(uint8_t *)data+i*512,false);
    return e;
}
static bool file_disk_writable(const struct dosvm *v) {
    return v->overlay_open && (!v->persistent || (v->save_file.writable && !v->save.readonly));
}
static int file_bind(struct dosvm *v,struct dos_file_frame *f,uint16_t caller_cs) {
    /* sec-k05: the retired v1 bridge maps unfiltered host views; only a
     * kernel-internal VM (never user-reachable) may still bind it. */
    if (v->disable_file_bridge || !v->identity.system) return -FS_EACCES;
    if (v->files) return -FS_EINVAL;
    unsigned extra=v->conformance_media.mode ? sizeof(struct dos_file_volume) : 0;
    unsigned bytes=(sizeof(struct file_runtime)+extra+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    if (v->info.resident+bytes>v->info.commitment) return -FS_ENOMEM;
    uint32_t phys=pmm_alloc_contig(bytes/PAGE_SIZE); if (!phys) return -FS_ENOMEM;
    mm_claim(phys,bytes/PAGE_SIZE,MM_VM_PRIVATE);
    struct file_runtime *runtime=P2V(phys); memset(runtime,0,bytes);
    if (extra) runtime->removable=(struct dos_file_volume *)(runtime+1);
    struct dos_file_ops ops; dosvm_file_ops_init(v,&ops);
    dos_file_init(&runtime->files,v->info.key.id,v->info.key.generation,&ops);
    dosvm_disk_provider_init(v,&runtime->provider);
    struct storage *storage=storage_get();
    bool view=dosvm_disk_view_enter(v);
    int e=!storage || !storage->ready ? -FS_EIO :
        dos_file_volume_open(&runtime->volume,&storage->cache,&runtime->provider,file_disk_writable(v));
    if (!e) dosvm_disk_bind_volume(v,&runtime->volume);
    if (!e) e=dos_file_map(&runtime->files,2,&runtime->volume.table,2,!file_disk_writable(v));
    if (!e && vfs_drive_present(&storage->vfs,2)) {
        e=vfs_table_init(&storage->vfs,&runtime->native,2);
        if (!e) { runtime->native_ready=true; e=dos_identity_bind(&v->identity,&runtime->native); }
        if (!e) e=dos_file_native_views(&runtime->files,&runtime->native,false);
    }
    if (!e && v->conformance_media.mode) {
        runtime->removable_provider=(struct blkdev){.read=removable_read,.capacity=D48_VOLUME_SECTORS,
            .sector_size=512,.media_generation=v->conformance_media.generation,.logical=true,.ctx=&v->conformance_media};
        e=dos_file_volume_open(runtime->removable,&storage->cache,&runtime->removable_provider,false);
        if (!e) e=dos_file_map(&runtime->files,4,&runtime->removable->table,2,true);
    }
    if (!e) e=dos_file_hook_bind(&runtime->files,f,caller_cs);
    if (e) {
        /* An unpublished mount can leave a mirror intent. Never seal its
         * uncommitted tail on a later orderly VM close. */
        v->save_discarding=true;
        dos_file_cancel(&runtime->files);
        if (runtime->native_ready) vfs_table_destroy(&runtime->native);
        if (runtime->removable) (void)dos_file_volume_close(runtime->removable);
        (void)dos_file_volume_close(&runtime->volume);
        for (unsigned i=0;i<bytes/PAGE_SIZE;i++) mm_free(phys+i*PAGE_SIZE,MM_VM_PRIVATE);
        dosvm_disk_view_leave(v,view);
        return e;
    }
    v->files=&runtime->files; v->file_volume=&runtime->volume;
    dosvm_disk_view_leave(v,view);
    v->file_phys=phys; v->file_bytes=bytes; v->info.resident+=bytes; return 0;
}
static int file_finish(struct dosvm *v,struct v86_frame *f,const struct dos_file_frame *r) {
    if (f->tf.cs==DOS_HOOK_ROM_SEG && f->tf.eip==DOS_HOOK_DISPATCH+2) {
        uint16_t off=(uint16_t)f->tf.user_esp;
        if (off>65526) return -EFAULT;
        uint16_t flags=r->flags;
        if (dosvm_write(v,vm_ptr(f->tf.user_ss,off+8),&flags,2)) return -EFAULT;
        uint8_t done=DOS_FILE_DONE; struct dos_file_far result=v->files->personality.result;
        if (dosvm_write(v,vm_ptr(result.seg,result.off),&done,1)) return -EFAULT;
    }
    pack(f,r); return 0;
}
/* f3-56/f3-57 DFV2 (private, unified profile only). The state is allocated
 * at the first event-gate call and charged to the VM; an allocation failure
 * is a refused gate call, which CIUKIDF.SYS reports as a contained INIT
 * failure. The backend is the f3-57 live IFS (dos_unified_ifs.c): the final
 * bind mounts this VM's logical C: view through f3-47 (the same provider and
 * generation as BIOS INT 13h, which then serializes through it), maps the
 * subject-authorized host D: and E:, and converts their CDS
 * entries to IFS drives. sec-k05: C: is the VM's private FAT16 (its owner's
 * COW, never the host system volume); D:/E: are host file views whose
 * every path, listing and transfer is authorized as the VM's retained
 * subject (dos_identity.c gate) for a user VM. */
#include "dos_file_failure.inc"
/* E: of a DOS session: the first removable medium; without one, the first
 * mounted CD (fx-acc28). Windows 98 DOS sessions read CD-ROMs through IFSMgr
 * and protected-mode CDFS, without MSCDEX (Resource Kit ch. 28, File System
 * Architecture; docs/validation/fx-calstage.md). The native ISO 9660 volume
 * is an fs_ro volume (no VFS_DRIVE_REMOVABLE); it remains read-only, and
 * the IFS already serves fs_ro geometry (fx-bc-ntfsw). */
extern bool optical_image_visible(struct vfs *, unsigned, const struct security_subject *) __attribute__((weak));
static int dos_e_drive(struct storage *storage, struct vfs_table *table)
{
    for (unsigned i=3;i<26;i++)
        if (vfs_drive_present(&storage->vfs,i) && (storage->vfs.drive_flags[i]&VFS_DRIVE_REMOVABLE)) return (int)i;
    for (unsigned i=3;i<26;i++) {
        struct fs_ro_volume *ro=storage->vfs.ro_volumes[i];
        if (ro && ro->ops==&iso9660_ops && ro->mounted &&
            (!optical_image_visible || optical_image_visible(&storage->vfs,i,table->subject))) return (int)i;
    }
    return -1;
}
struct unified_runtime {
    struct dos_unified unified;
    struct dfv2_ifs ifs;
    struct dos_file_volume volume,removable;
    struct blkdev provider,removable_provider;
    struct vfs_table native;
    bool volume_open,removable_open,native_ready,active_logged;
    struct dos_failure_state failures;
    /* f3-61: C: is a partition of the VM disk (kernel=unified base: MBR,
     * FAT16 at LBA 63); start/sectors map guest INT 13h onto the view. */
    struct partition_table table;
    struct blkpart partition;
    uint32_t start,sectors;
};
/* The partition FreeDOS itself assigns to C: (partition_dos_primary, the
 * K2043 initdisk.c rule shared with game inventory and save export).
 * A disk without a valid partition table (a superfloppy image whose LBA 0
 * is the FAT boot sector) keeps the whole-disk view. */
static struct blkdev *unified_source(struct unified_runtime *r) {
    r->start=0; r->sectors=(uint32_t)r->provider.capacity;
    if (partition_scan(&r->provider,&r->table)) return &r->provider;
    const struct partition *pick=partition_dos_primary(&r->table);
    if (!pick || blkpart_init(&r->partition,&r->provider,pick)) return &r->provider;
    struct blkdev *view=blkpart_device(&r->partition);
    view->logical=true;                  /* the VM provider owns caching/coherence */
    r->start=(uint32_t)pick->start; r->sectors=(uint32_t)pick->count;
    return view;
}
static void unified_unmount(void *arg,struct dfv2_ifs *s) {
    struct dosvm *v=arg; struct unified_runtime *r=(struct unified_runtime *)v->unified; (void)s;
    bool view=dosvm_disk_view_enter(v);
    if (r->volume_open) {
        /* A forced close preserves only the COW's committed frontier. The
         * owner's subject may already be revoked: do not try to publish a
         * FAT clean bit through it, or misreport EACCES as a storage fault. */
        int e=v->save_discarding ? dos_file_volume_abandon(&r->volume) : dos_file_volume_close(&r->volume);
        if (e) {
            if (!v->info.cleanup_error) v->info.cleanup_error=e;
            if (!v->save_discarding && !fs_error_device(e)) { dosvm_disk_view_leave(v,view); return; }
            int retired=fs_error_device(e) ? dos_file_volume_discard(&r->volume) : dos_file_volume_abandon(&r->volume);
            if (retired) { dosvm_disk_view_leave(v,view); return; }
        }
        r->volume_open=false;
    }
    if (v->file_volume==&r->volume) v->file_volume=0;
    if (r->removable_open) {
        int e=v->save_discarding ? dos_file_volume_abandon(&r->removable) : dos_file_volume_close(&r->removable);
        if (e) {
            if (!v->info.cleanup_error) v->info.cleanup_error=e;
            if (!v->save_discarding && !fs_error_device(e)) { dosvm_disk_view_leave(v,view); return; }
            int retired=fs_error_device(e) ? dos_file_volume_discard(&r->removable) : dos_file_volume_abandon(&r->removable);
            if (retired) { dosvm_disk_view_leave(v,view); return; }
        }
        r->removable_open=false;
    }
    if (r->native_ready) { vfs_table_destroy(&r->native); r->native_ready=false; }
    dosvm_disk_view_leave(v,view);
}
/* fx-bc-dospipe: the IFS's standard-handle transfers through the owner's
 * retained pipe ends (dfv2_ifs_stdio, channel_pipe_kernel_rw). */
int channel_pipe_kernel_rw(struct desktop_description *,void *,uint32_t,bool,bool (*)(void *),void *); /* <ciuki/desktop.h> */
#pragma weak channel_pipe_kernel_rw
static int unified_stdio_rw(void *arg,unsigned which,void *buffer,uint32_t n,bool write,bool (*stop)(void *),void *stop_arg) {
    struct dosvm *v=arg;
    if (which>1 || !v->stdio[which] || !channel_pipe_kernel_rw) return -FS_EBADF;
    int e=channel_pipe_kernel_rw(v->stdio[which],buffer,n,write,stop,stop_arg);
    return e>=0 ? e : e==-EINTR ? -VFS_ECANCELLED : e==-EACCES ? -FS_EACCES : e==-EBADF ? -FS_EBADF : -FS_EIO;
}
static int unified_write_ready(void *arg) { return dosvm_disk_write_ready(arg); }
static uint32_t unified_write_progress(void *arg,uint64_t *completed) { return dosvm_disk_write_progress(arg,completed); }
static int unified_mount_view(void *arg,struct dfv2_ifs *s) {
    struct dosvm *v=arg; struct unified_runtime *r=(struct unified_runtime *)v->unified;
    struct storage *storage=storage_get();
    s->write_ready=unified_write_ready;
    s->write_progress=unified_write_progress;
    s->stdio=(struct dfv2_ifs_stdio){unified_stdio_rw,v,(uint8_t)((v->stdio[0] ? 1u<<DFV2_STDIO_IN : 0)|(v->stdio[1] ? 1u<<DFV2_STDIO_OUT : 0))};
    v->save_progress_clock=file_wall;
    if (!storage || !storage->ready || v->file_volume) return -FS_EIO;
    dosvm_disk_provider_init(v,&r->provider);
    int e=dos_file_volume_open(&r->volume,&storage->cache,unified_source(r),file_disk_writable(v));
    if (!e) dosvm_disk_bind_volume(v,&r->volume);
    if (!e) { r->volume_open=true; e=dfv2_ifs_map(s,2,&r->volume.table,2,!file_disk_writable(v)); }
    /* User views carry both the gate and the subject-bound native table.
     * Their writes receive native policy. Internal VMs stay read-only. */
    const struct dos_host_gate *gate=v->identity.system ? 0 : &v->file_gate;
    if (!e && vfs_drive_present(&storage->vfs,2)) {
        e=vfs_table_init(&storage->vfs,&r->native,2);
        if (!e) { r->native_ready=true; e=dos_identity_bind(&v->identity,&r->native); }
        if (!e) e=gate ? dfv2_ifs_map_host(s,3,&r->native,2,gate) : dfv2_ifs_map(s,3,&r->native,2,true);
    }
    if (!e && v->conformance_media.mode) {
        r->removable_provider=(struct blkdev){.read=removable_read,.capacity=D48_VOLUME_SECTORS,
            .sector_size=512,.media_generation=v->conformance_media.generation,.logical=true,.ctx=&v->conformance_media};
        e=dos_file_volume_open(&r->removable,&storage->cache,&r->removable_provider,false);
        if (!e) { r->removable_open=true; e=dfv2_ifs_map(s,4,&r->removable.table,2,true); }
    } else if (!e && r->native_ready) {
        int drive=dos_e_drive(storage,&r->native);
        if (drive>=0) e=gate ? dfv2_ifs_map_host(s,4,&r->native,(unsigned)drive,gate) : dfv2_ifs_map(s,4,&r->native,(unsigned)drive,true);
    }
    if (e) { v->save_discarding=true; unified_unmount(v,s); return e; }
    v->file_volume=&r->volume;
    return 0;
}
static int unified_mount(void *arg,struct dfv2_ifs *s) {
    struct dosvm *v=arg; bool view=dosvm_disk_view_enter(v);
    int e=unified_mount_view(arg,s);
    if (e) v->save_discarding=true;
    dosvm_disk_view_leave(v,view); return e;
}
static int unified_create(struct dosvm *v) {
    unsigned bytes=(sizeof(struct unified_runtime)+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    if (v->info.resident+bytes>v->info.commitment) return -FS_ENOMEM;
    uint32_t phys=pmm_alloc_contig(bytes/PAGE_SIZE); if (!phys) return -FS_ENOMEM;
    mm_claim(phys,bytes/PAGE_SIZE,MM_VM_PRIVATE);
    struct unified_runtime *r=P2V(phys); memset(r,0,bytes);
    struct dos_file_ops ops; dosvm_file_ops_init(v,&ops);
    struct dfv2_ifs_host host={unified_mount,unified_unmount,v};
    struct dfv2_backend backend;
    dfv2_ifs_init(&r->ifs,&r->unified,&ops,&host,v->info.key.id,v->info.key.generation);
    dfv2_ifs_backend(&r->ifs,&backend);
    dos_unified_init(&r->unified,v->info.key.generation,&ops,&backend);
    r->unified.a20_off=!v->a20; /* fx-kfix-r7: kept by dosvm_set_a20 */
    dos_unified_protect(&r->unified,v->protect); /* fx-bc-dos2: PIF Protected */
    r->unified.rm_stack_first=DPMI_RSTACK_SEG<<4;
    r->unified.rm_stack_end=(DPMI_RSTACK_SEG<<4)+DPMI_RSTACK_BYTES;
    /* LOADHIGH/DOS=UMB: processes may live in the UMB arena (dosvm_umb.c). */
    uint32_t upper_first,upper_end; dosvm_umb_range(v,&upper_first,&upper_end);
    dos_unified_upper(&r->unified,upper_first,upper_end);
    v->unified=&r->unified; v->unified_phys=phys; v->unified_bytes=bytes; v->info.resident+=bytes;
    return 0;
}
static int unified_release(struct dosvm *v) {
    if (!v->unified) return 0;
    struct unified_runtime *r=(struct unified_runtime *)v->unified;
    if (!v->save_discarding) {
        bool view=dosvm_disk_view_enter(v);
        int e=r->volume_open ? dos_file_volume_quiesce(&r->volume) : 0;
        if (!e && r->removable_open) e=dos_file_volume_quiesce(&r->removable);
        /* The final seal is fallible too. Keep the binding, descriptions,
         * mounts and runtime until it succeeds, just like unmount I/O. */
        if (!e) e=dosvm_disk_seal(v);
        dosvm_disk_view_leave(v,view);
        /* Retry owns exactly the same runtime, descriptions and mount.
         * Only an explicit forced close or a device failure may abandon. */
        if (e && !fs_error_device(e)) return e;
        if (e && !v->info.cleanup_error) v->info.cleanup_error=e;
    }
    if (v->unified->dead) unified_unmount(v,&r->ifs); /* finish a retained final retirement */
    else dos_unified_destroy(v->unified); /* closes descriptions, then unmounts */
    if (r->volume_open || r->removable_open) return v->info.cleanup_error ? v->info.cleanup_error : -FS_EBUSY;
    for (unsigned i=0;i<v->unified_bytes/PAGE_SIZE;i++) mm_free(v->unified_phys+i*PAGE_SIZE,MM_VM_PRIVATE);
    v->info.resident-=v->unified_bytes; v->unified=0; v->unified_phys=v->unified_bytes=0;
    return 0;
}
/* fx-bc-dos2 Protected: a damaged DOS system area is a contained fault.
 * Windows 98 "notifies the user and ends the MS-DOS-based application"
 * (Resource Kit ch. 25); the VM stops with DOSVM_FAULT, so its uncommitted
 * C: changes are discarded (dosvm.c teardown), and one record names the
 * structure. */
static bool dosvm_file_protect_stop(struct dosvm *v) {
    if (!v->unified || !v->unified->protect.violated) return false;
    if (!v->protect_logged) {
        v->protect_logged=true;
        klog("[dosvm] protected_violation vm=%u generation=%u structure=%s verified=%u refused=%u",
             v->info.key.id,v->info.key.generation,v->unified->protect.violation ? v->unified->protect.violation : "-",
             v->unified->protect.verified,v->unified->protect.refused);
    }
    dosvm_stop(v->info.key,DOSVM_FAULT);
    return true;
}
/* fx-bc-dos3 Protected: after the final bind, write-protect the pages of
 * the recorded system ranges in the VM's page tables (dosvm_protect.inc)
 * with the kernel image and DOS "SD" arena blocks as the code allowed to
 * write them. One attempt per VM; a refusal leaves the dos2 checks. */
static void unified_protect_pages(struct dosvm *v) {
    struct dos_unified *u=v->unified;
    if (v->wp_tried || !u || !u->bound || !u->protect.enabled || !u->protect.armed) return;
    /* After the kernel's initialisation: its INIT code runs relocated in
     * free memory after the final bind and fills DGROUP until it EXECs the
     * shell; DOS ready (the boot's DOSREADY record) is past that. */
    if (!v->info.dos_ready) return;
    v->wp_tried=true;
    static const char *const names[]={"kernel text","kernel data","CIUKIDF device"};
    struct dosvm_wp_map m={0}; struct dfv2_span spans[DOSVM_WP_SPANS];
    for (unsigned i=0;i<u->protect.count && i<DOSVM_WP_RANGES;i++) {
        const struct dfv2_protect_range *r=&u->protect.range[i];
        m.range[m.ranges]=(struct dosvm_wp_span){r->first,r->end};
        m.text[m.ranges]=r->kind==DFV2_PROTECT_TEXT;
        if (r->kind==DFV2_PROTECT_DATA) m.stack=(struct dosvm_wp_span){r->first,r->end};
        m.name[m.ranges++]=r->kind<3 ? names[r->kind] : "DOS system area";
    }
    m.systems=dos_unified_system_spans(u,spans,DOSVM_WP_SPANS);
    for (unsigned i=0;i<m.systems;i++) m.system[i]=(struct dosvm_wp_span){spans[i].first,spans[i].end};
    int e=dosvm_protect_arm(v,&m);
    if (e) {
        /* The layout the walk saw: the first MCB (LoL-2) and the ranges. */
        uint16_t first=0; uint32_t lol=((uint32_t)u->layout.lol.seg<<4)+u->layout.lol.off;
        if (lol>=2) (void)dosvm_read(v,lol-2,&first,2);
        klog("[dosvm] protected_pages refused vm=%u generation=%u error=%d spans=%u first_mcb=%04x "
             "text=%05x-%05x data=%05x-%05x driver=%05x-%05x",v->info.key.id,v->info.key.generation,e,m.systems,first,
             m.range[0].first,m.range[0].end,m.range[1].first,m.range[1].end,m.range[2].first,m.range[2].end);
    }
    else klog("[dosvm] protected_pages vm=%u generation=%u pages=%u data=%u spans=%u kernel=%05x-%05x",
              v->info.key.id,v->info.key.generation,v->wp.pages,v->wp.data_pages,m.systems,
              m.system[0].first,m.system[0].end);
}
/* fx-bc-dos2 Protected: INT 21h parameter validation before the kernel runs
 * (Windows 95/98 adds it on top of global protection): an output buffer the
 * application selected may not overlap the DOS system area. CF=1, AX=5. */
static bool dosvm_file_protect_refuse(struct dosvm *v,struct v86_frame *f) {
    if (!v->unified || !v->unified->protect.enabled) return false;
    struct dos_file_frame r=unpack(f);
    if (dos_unified_user_call(v->unified,&r)) return false;
    if (!v->protect_logged && v->unified->protect.refused<=8)
        klog("[dosvm] protected_refused vm=%u ax=%04x ds=%04x dx=%04x es=%04x di=%04x count=%u",
             v->info.key.id,r.ax,r.ds,r.dx,r.es,r.di,v->unified->protect.refused);
    if ((r.ax>>8)!=0x1a) { r.ax=5; r.flags|=1; pack(f,&r); }
    return true;
}
static int unified_interrupt(struct dosvm *v,struct v86_frame *f,uint8_t vector) {
    struct dos_file_frame r=unpack(f);
    if (vector==0x2f) {
        if (!dos_unified_discover(&r)) return -ENOSYS;
        pack(f,&r); return 0;
    }
    if (vector!=0xfe || f->tf.cs!=DFV2_ROM_SEG) return -ENOSYS;
    uint32_t ip=f->tf.eip;
    if (ip==DFV2_CRITICAL+2) {
        /* Monitor-only PENDING ends here exactly once; anything else stops
         * the VM (contained, no host panic). */
        if (!v->unified || dos_unified_critical(v->unified,&r,f->tf.eax&255)!=DFV2_RESUME) {
            dosvm_stop(v->info.key,DOSVM_FAULT); return 0;
        }
        dosvm_context_restore(v,f,&v->unified_saved); return 0;
    }
    if (ip!=DFV2_DIRECT+2 && ip!=DFV2_LOCAL+2 && ip!=DFV2_EVENT+2) return -ENOSYS;
    if (!v->unified && (ip!=DFV2_EVENT+2 || unified_create(v))) return 0;
    struct unified_runtime *runtime=(struct unified_runtime *)v->unified;
    uint32_t owned=runtime->ifs.stats.owned;
    enum dfv2_outcome outcome=dos_unified_gate(v->unified,&r);
    if (outcome==DFV2_RESUME && runtime->ifs.stats.owned!=owned)
        dosvm_fullscreen_io_progress(v);
    if (dosvm_file_protect_stop(v)) return 0;
    unified_protect_pages(v); /* fx-bc-dos3 */
    if (v->unified->bind_refusal && !v->unified_logged) {
        /* One line per VM: the final bind is one-shot (DOS=LOW is required).
         * f3-57 Amendment 1: a refused activation stops the VM here, at the
         * lifecycle gate, unless CIUKIDF.SYS was loaded with /LOCAL. */
        struct unified_runtime *r=(struct unified_runtime *)v->unified;
        char token[64];
        v->unified_logged=true;
        if (dos_unified_activation_stop(v->unified,r->ifs.why,token,sizeof(token))) {
            klog("[dosvm] unified_activation_refused reason=%s",token);
            dosvm_stop(v->info.key,DOSVM_FAULT); return 0;
        }
        klog("[dosvm] DFV2 bind refused vm=%u generation=%u reason=%s ifs=%s",
             v->info.key.id,v->info.key.generation,v->unified->bind_refusal,r->ifs.why ? r->ifs.why : "-");
    }
    {
        struct unified_runtime *r=(struct unified_runtime *)v->unified;
        if (r->ifs.active && !r->active_logged) {
            klog("[dosvm] DFV2 IFS active vm=%u generation=%u drives=%x",
                 v->info.key.id,v->info.key.generation,r->ifs.owned);
            r->active_logged=true;
        }
    }
    if (outcome!=DFV2_SUSPEND) return 0;
    /* INT 24h callback on the driver stack; IRET returns to the C2 gate. */
    uint16_t ss,sp,vector24[2];
    if (!dos_unified_callback_stack(v->unified,&ss,&sp) || dosvm_read(v,0x24*4,vector24,4)) {
        dosvm_stop(v->info.key,DOSVM_FAULT); return 0;
    }
    uint16_t frame[3]={DFV2_CRITICAL,DFV2_ROM_SEG,
        (uint16_t)((f->tf.eflags&~V86_IF)|(v86_vif(&v->monitor) ? V86_IF : 0))};
    sp=(uint16_t)(sp-6);
    if (dosvm_write(v,vm_ptr(ss,sp),frame,6)) { dosvm_stop(v->info.key,DOSVM_FAULT); return 0; }
    dosvm_context_save(v,&v->unified_saved,f);
    const struct dfv2_critical *c=&v->unified->critical;
    vm_low(&f->tf.eax,c->ax); vm_low(&f->tf.edi,c->di); vm_low(&f->tf.ebp,c->bp); vm_low(&f->tf.esi,c->si);
    vm_low(&f->tf.user_ss,ss); vm_low(&f->tf.user_esp,sp);
    f->tf.cs=vector24[1]; f->tf.eip=vector24[0]; f->tf.eflags&=~V86_TF;
    v86_set_vif(&v->monitor, false);
    return 0;
}
int dosvm_file_interrupt(struct dosvm *v,struct v86_frame *f,uint8_t vector,unsigned origin) {
    if (vector==0x21 && v->kernel==2 && origin==0 && dosvm_file_protect_refuse(v,f)) return 0;
    if (vector==0x21 && v->unified) {
        struct unified_runtime *u=(struct unified_runtime *)v->unified;
        if (u->ifs.active) {
            struct dos_file_frame input=unpack(f);
            dos_failure_enter(v,&u->failures,u->ifs.stats.failed,u->unified.selected,&input,origin);
        }
    }
    if (v->conformance_media.mode && vector==0x21 && (f->tf.eax&0xff00)==0x3d00) {
        static const char path[]="E:\\D48FAULT.DAT";
        char input[sizeof(path)]; struct dos_file_frame r=unpack(f);
        bool matched=(uint16_t)f->tf.edx<=65536-sizeof(path) &&
            !dosvm_read(v,vm_ptr(f->ds,(uint16_t)f->tf.edx),input,sizeof(input)) && !memcmp(input,path,sizeof(path));
        d48_open_enter(&v->conformance_media,&r,matched);
    }
    /* f3-61: kernel=unified always runs with the v1 bridge disabled
     * (dosvm_client.c, dosvm.c: no FreeDOS kernel may bind v1). Its DFV2
     * gates must be served before that refusal; checked after it, CIUKIDF.SYS
     * never found a host and the fork ran unbound on its local FAT. */
    if (v->kernel==2) {
        int unified=unified_interrupt(v,f,vector);
        if (unified!=-ENOSYS) return unified;
    }
    if (v->disable_file_bridge) return -ENOSYS;
    if (vector==0x2f) {
        struct dos_file_frame r=unpack(f);
        uint8_t magic[8];
        bool ciuki=v->files || (!dosvm_read(v,vm_ptr(f->tf.cs,2),magic,8) && !memcmp(magic,"CIUKIDOS",8));
        if (ciuki && dos_file_hook_discover(&r)) { pack(f,&r); return 0; }
    }
    if (vector==0xfe && f->tf.cs==DOS_HOOK_ROM_SEG && f->tf.eip==DOS_HOOK_EVENT+2) {
        uint16_t ret[2]; unsigned sp=(uint16_t)f->tf.user_esp;
        if (sp>65532 || dosvm_read(v,vm_ptr(f->tf.user_ss,sp),ret,4)) return -EFAULT;
        struct dos_file_frame r=unpack(f);
        int e=r.ax==0 ? file_bind(v,&r,ret[1]) :
            v->files ? dos_file_hook_event(v->files,&r,ret[1]) : -FS_EINVAL;
        struct dos_file_error error; dos_file_error_from_fs(&error,e,false);
        r.ax=e ? error.code : 0; r.flags=(uint16_t)((r.flags&~1u)|(e ? 1 : 0)); pack(f,&r); return 0;
    }
    if (!v->files) return -ENOSYS;
    if (vector==0xfe && v->files->critical && f->tf.cs==v->files->binding.critical_return.seg &&
        f->tf.eip==(uint32_t)v->files->binding.critical_return.off+2 &&
        f->tf.user_ss==v->files->callback.ss && (uint16_t)f->tf.user_esp==(uint16_t)(v->files->callback.sp+6)) {
        unsigned reply=f->tf.eax&255; struct dos_file_frame result;
        uint16_t owning=v->files->owning;
        enum dos_file_result completed=dos_file_complete(v->files,v->files->token,reply,&result);
        dosvm_file_dump(v);
        dosvm_context_restore(v,f,&v->file_saved);
        if (reply==2) {
            v86_set_vif(&v->monitor,false); /* abort keeps the critical-handler INT state */
            struct dos_file_far p=v->files->binding.selected_psp;
            if (dosvm_write(v,((uint32_t)p.seg<<4)+p.off,&owning,2)) return -EFAULT;
            vm_low(&f->tf.eax,0x4c00); dosvm_observe_arm(v,f,false); dosvm_observe_termination(v); return v86_reflect(&v->monitor,f,0x21);
        }
        if (completed!=DOS_FILE_DONE) return -FS_EIO;
        int e=file_finish(v,f,&result); v86_set_vif(&v->monitor, (result.flags&V86_IF)!=0); return e;
    }
    bool hook=vector==0xfe && f->tf.cs==DOS_HOOK_ROM_SEG && f->tf.eip==DOS_HOOK_DISPATCH+2 && v->files->personality.live;
    if (v->files->personality.live && !hook) {
        /* File calls are observed once at the hook; the real kernel,
         * console/EXEC and all multiplex calls retain their own traces. */
        if (vector!=0x21 && vector!=0x2f) return -ENOSYS;
        if (vector==0x21 && dos_file_serves(vector,(uint16_t)f->tf.eax)) return -ENOSYS;
    } else if (!hook && vector!=0x21 && vector!=0x2f) return -ENOSYS;
    if (!v->files->sequence && ((g_boot.flags&CBI_F_DIAG_VERBOSE) ||
        (v->probe && !strncmp(v->probe,"dos-conformance",sizeof("dos-conformance"))))) v->files->trace_enabled=true;
    if (!v->files->critical) dosvm_context_save(v,&v->file_saved,f);
    struct dos_file_frame r=unpack(f); v->files->a20=v->a20;
    r.flags=(uint16_t)((r.flags&~V86_IF)|(v86_vif(&v->monitor) ? V86_IF : 0));
    if (hook) {
        unsigned sp=(uint16_t)f->tf.user_esp; uint16_t stack[5];
        if (sp>65526 || dosvm_read(v,vm_ptr(f->tf.user_ss,sp),stack,sizeof(stack))) return -EFAULT;
        if (stack[1]!=v->files->personality.code_seg) return -V86_EPERM;
        r.flags=stack[4]; r.cs=stack[3]; r.ip=stack[2];
    }
    enum dos_file_result result=dos_file_dispatch(v->files,&r,hook ? DOS_FILE_HOOK : (enum dos_file_origin)origin,hook ? 0x21 : vector);
    dosvm_file_dump(v); /* drain before the next guest boundary, including chains */
    if (result==DOS_FILE_CHAIN) {
        if (!hook) return -ENOSYS;
        uint8_t chain=0; struct dos_file_far pointer=v->files->personality.result;
        return dosvm_write(v,vm_ptr(pointer.seg,pointer.off),&chain,1);
    }
    if (result==DOS_FILE_PENDING) {
        if (file_stopped(v)) return 0;
        if (!v->files->critical) return -FS_EIO;
        pack(f,&v->files->callback);
        f->tf.cs=v->files->callback.cs; f->tf.eip=v->files->callback.ip;
        vm_low(&f->tf.user_ss,v->files->callback.ss); vm_low(&f->tf.user_esp,v->files->callback.sp);
        f->tf.eflags=(f->tf.eflags&~(V86_TF|V86_CF))|V86_VM|V86_IF|2;
        v86_set_vif(&v->monitor, false); return 0;
    }
    return file_finish(v,f,&r);
}
int dosvm_file_reflect(struct dosvm *v,struct v86_frame *f,uint8_t vector,unsigned origin,uint16_t image) {
    if (vector==0x21 && v->unified) {
        struct unified_runtime *u=(struct unified_runtime *)v->unified;
        if (u->ifs.active) {
            struct dos_file_frame input=unpack(f);
            input.cs=0xf000; input.ip=DPMI_RM_RETURN; input.sp=(uint16_t)(input.sp+6);
            dos_failure_enter(v,&u->failures,u->ifs.stats.failed,u->unified.selected,&input,origin);
        }
    }
    if (!v->files || v->files->personality.live || (vector!=0x21 && vector!=0x2f)) return -ENOSYS;
    struct v86_frame returned=*f;
    returned.tf.cs=0xf000; returned.tf.eip=DPMI_RM_RETURN;
    vm_low(&returned.tf.user_esp,(uint16_t)returned.tf.user_esp+6);
    returned.tf.eflags=(returned.tf.eflags&~0x0cd5u)|(image&0x0cd5u)|V86_VM|V86_IF|2;
    v86_set_vif(&v->monitor, (image&V86_IF)!=0);
    int e=dosvm_file_interrupt(v,&returned,vector,origin);
    if (!e) *f=returned;
    else v86_set_vif(&v->monitor, false);
    return e;
}
void dosvm_file_return(struct dosvm *v,const struct v86_frame *f) {
    struct dos_file_frame r=unpack(f);
    if (v->unified) {
        struct unified_runtime *u=(struct unified_runtime *)v->unified;
        dos_failure_return(v,&u->failures,u->ifs.stats.failed,&r);
    }
    d48_open_return(&v->conformance_media,&r,v->disable_file_bridge);
    if (!v->files) return;
    r.flags=(uint16_t)((r.flags&~V86_IF)|(v86_vif(&v->monitor) ? V86_IF : 0));
    dos_file_observe_return(v->files,&r);
    dosvm_file_dump(v);
}
void dosvm_file_reflected_return(struct dosvm *v,const struct v86_frame *f,bool vif) {
    struct dos_file_frame r=unpack(f); r.ip=(uint16_t)(r.ip-2);
    if (v->unified) {
        struct unified_runtime *u=(struct unified_runtime *)v->unified;
        dos_failure_return(v,&u->failures,u->ifs.stats.failed,&r);
    }
    if (!v->files) return;
    r.flags=(uint16_t)((r.flags&~V86_IF)|(vif ? V86_IF : 0));
    dos_file_observe_return(v->files,&r);
    dosvm_file_dump(v);
}
bool dosvm_file_unified_info(const struct dosvm *v,struct dosvm_unified_info *out) {
    const struct unified_runtime *r=(const struct unified_runtime *)v->unified;
    *out=(struct dosvm_unified_info){0};
    if (!r) return false;
    const struct dfv2_ifs_stats *t=&r->ifs.stats;
    *out=(struct dosvm_unified_info){.active=r->ifs.active,.owned=r->ifs.owned,.requests=t->requests,.opens=t->opens,
        .closes=t->closes,.reads=t->reads,.failed=t->failed,.critical=t->critical,.expired=t->expired,
        .refusals=t->refusals,.held=dfv2_ifs_held(&r->ifs),.start=r->start,.read_bytes=t->read_bytes,
        .fast_reads=t->fast_reads,.fast_seeks=t->fast_seeks,.fast_declined=t->fast_declined,.fast_bytes=t->fast_bytes};
    _Static_assert(DFV2_IFS_FAILURES==8,"failure list size");
    for (unsigned i=0;i<DFV2_IFS_FAILURES && i<t->failed;i++) {
        out->failure[i].fn=r->ifs.failure[i].fn; out->failure[i].error=r->ifs.failure[i].error;
        memcpy(out->failure[i].name,r->ifs.failure[i].name,sizeof(out->failure[i].name));
    }
    return true;
}
/* fx-fsload: FreeDOS main.c sets IVT 21h to int21_handler in the DOS data
 * segment (the bind record's 40h/42h span). Any other value is a real-mode
 * hook, which must see the call. A set ErrorMode (inside an INT 24h
 * handler) is left to the kernel too: its dispatcher clears it for AH>0Ch. */
bool dosvm_file_kernel_int21(const struct dosvm *v,uint32_t vector) {
    const struct unified_runtime *r=(const struct unified_runtime *)v->unified;
    if (!r || !r->unified.bound || r->unified.dead) return false;
    const struct dfv2_layout *l=&r->unified.layout;
    struct dos_file_far e=l->field[DFV2_ERRMODE]; uint8_t mode=1;
    return (vector>>16)==l->data_seg && (vector&0xffffu)<l->data_bytes &&
        !dosvm_read((struct dosvm *)v,((uint32_t)e.seg<<4)+e.off,&mode,1) && !mode;
}
bool dosvm_file_fast21(struct dosvm *v,struct dosvm_fast21 *q) {
    struct unified_runtime *r=(struct unified_runtime *)v->unified; uint32_t i21;
    if (!r || v->kernel!=2 || v->file_fast_off || !r->ifs.active || file_stopped(v) ||
        dosvm_read(v,0x21*4,&i21,4) || !dosvm_file_kernel_int21(v,i21)) return false;
    /* fx-bc-dos2: a protected destination declines here. A V86 caller's
     * INT 21h check (dosvm_file_interrupt) then refuses the call; a DPMI
     * client's 3Fh never gets here with one, its buffer was refused by the
     * translation's output check (dpmi_dos.c xl_range, fx-kfix-r7 P2-3). */
    if (q->ah==0x3f && !dos_unified_user_write(&r->unified,q->buffer,q->count)) return false;
    struct dfv2_fast f={.ah=q->ah,.al=q->al,.handle=q->handle,.buffer=q->buffer,.count=q->count,.offset=q->offset};
    /* fx-dosvideo r2 (vm_perf_ifs): each read's service time, served or
     * declined to the kernel's own route. */
    uint64_t begin=q->ah==0x3f ? dosvm_perf_stamp() : 0;
    bool served=dfv2_ifs_handle_fast(&r->ifs,&f);
    if (begin) { uint64_t end=dosvm_perf_stamp(); dosvm_cad_ifs(v,end>begin ? end-begin : 0,served ? f.result : 0,served); }
    if (!served) return false;
    q->result=f.result;
    return true;
}
int dosvm_file_disk(struct dosvm *v,uint32_t lba,void *sector,bool write) {
    if (!v->file_volume) return -ENOSYS;
    const struct unified_runtime *r=(const struct unified_runtime *)v->unified;
    if (r && v->file_volume==&r->volume) {
        /* f3-61: guest INT 13h inside the owned partition serializes through
         * the logical view (same provider/generation, raw-write invalidation);
         * the MBR and the gap before it are not part of any FAT view. */
        if (lba<r->start || lba-r->start>=r->sectors) return -ENOSYS;
        lba-=r->start;
    }
    return dos_file_volume_raw(v->file_volume,lba,sector,write,0);
}
int dosvm_file_flush(struct dosvm *v) {
    if (!v->file_volume) return -ENOSYS;
    /* No guest table/request is borrowed by the supervisor. The private
     * writer turn spans each file mutation before the provider's journal
     * commit. Its lifetime is pinned by save_lazy_busy. */
    return dos_file_volume_flush(v->file_volume);
}
int dosvm_file_destroy(struct dosvm *v) {
    int unified_error=unified_release(v);
    if (unified_error) return unified_error;
    if (v->files) {
        dos_file_cancel(v->files);
        dosvm_file_dump(v);
        unsigned pending=0;
        for (unsigned i=0;i<DOS_FILE_OBSERVERS;i++) if (v->files->observer[i].used) pending++;
        dosvm_file_trace_close(v,pending);
        v->info.cleanup_error=v->files->cleanup_status;
    }
    if (v->file_volume) {
        int e=v->save_discarding ? dos_file_volume_abandon(v->file_volume) : dos_file_volume_close(v->file_volume);
        if (e) {
            /* An orderly admission/cancellation failure retains the mount
             * and its acknowledged journal records for the next close. */
            if (!v->save_discarding && !fs_error_device(e)) return e;
            if (!v->info.cleanup_error) v->info.cleanup_error=e;
            /* The worker is joined. Media failure uses failed-mount discard;
             * an interrupted wait or revoked subject uses private abandon,
             * since neither revokes the gate. Both retain foreign claims. */
            int retire=fs_error_device(e) ? dos_file_volume_discard(v->file_volume) :
                dos_file_volume_abandon(v->file_volume);
            if (retire) return e;
        }
        v->file_volume=0;
    }
    if (v->file_phys) {
        struct file_runtime *runtime=(struct file_runtime *)v->files;
        int e=runtime->removable ? dos_file_volume_close(runtime->removable) : 0;
        if (e) return e;
        if (runtime->native_ready) vfs_table_destroy(&runtime->native);
        for (unsigned i=0;i<v->file_bytes/PAGE_SIZE;i++) mm_free(v->file_phys+i*PAGE_SIZE,MM_VM_PRIVATE);
        v->info.resident-=v->file_bytes; v->file_phys=v->file_bytes=0; v->files=0;
    }
    return 0;
}
void dosvm_file_deadline(struct dosvm *v) {
    if (v->files && v->files->critical && v->files->ops.wall(v->files->ops.arg)>=v->files->deadline)
        dosvm_stop(v->info.key,DOSVM_TIMEOUT);
}

#include "dosvm_session.inc"
