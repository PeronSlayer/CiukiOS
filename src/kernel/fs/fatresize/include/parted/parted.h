/* The libparted subset that GNU parted 3.6's FAT resizer (libparted/fs/r/fat
 * and libparted/fs/r/filesys.c, third_party/parted-fatresize) is written
 * against. Declarations follow parted 3.6's include/parted/{device,geometry,
 * exception,timer,constraint,filesys,natmath}.h; the implementation is the
 * CiukiOS glue in fs/fatresize/ped_shim.c (block I/O on a CiukiOS blkdev
 * through the resize journal, no other parted library code).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CIUKI_PED_PARTED_H
#define CIUKI_PED_PARTED_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define _GL_ATTRIBUTE_PURE __attribute__((__pure__))
#define _GL_ATTRIBUTE_CONST __attribute__((__const__))

typedef long long PedSector;

#define PED_SECTOR_SIZE_DEFAULT 512LL
#define PED_MIN(a, b) (((a) < (b)) ? (a) : (b))
#define PED_MAX(a, b) (((a) > (b)) ? (a) : (b))

typedef struct _PedCHSGeometry {
    int cylinders, heads, sectors;
} PedCHSGeometry;

struct fr_io;
typedef struct _PedDevice {
    long long sector_size;      /* logical sector size (always 512 here) */
    long long phys_sector_size;
    PedSector length;           /* whole disk, in sectors */
    PedCHSGeometry bios_geom, hw_geom;
    int open_count;
    struct fr_io *io;           /* CiukiOS: the journalled block layer */
} PedDevice;

typedef struct _PedGeometry {
    PedDevice *dev;
    PedSector start, length, end;
} PedGeometry;

typedef struct _PedAlignment { PedSector offset, grain_size; } PedAlignment;
extern const PedAlignment *ped_alignment_any;

typedef struct _PedConstraint {
    PedAlignment *start_align, *end_align;
    PedGeometry *start_range, *end_range;
    PedSector min_size, max_size;
} PedConstraint;

typedef struct _PedTimer PedTimer;
typedef void PedTimerHandler (PedTimer *timer, void *context);
struct _PedTimer {
    /* CiukiOS: an integer fraction (the kernel has no FPU code); see the
     * port note C5 in third_party/parted-fatresize/PORTING.md. */
    unsigned done, total;
    const char *state_name;
    PedTimerHandler *handler;
    void *context;
};

typedef struct _PedFileSystemType {
    struct _PedFileSystemType *next;
    const char *name;
} PedFileSystemType;

typedef struct _PedFileSystem {
    PedFileSystemType *type;
    PedGeometry *geom;
    int checked;
    void *type_specific;
} PedFileSystem;

typedef struct _PedPartition PedPartition;

typedef enum {
    PED_EXCEPTION_INFORMATION = 1,
    PED_EXCEPTION_WARNING = 2,
    PED_EXCEPTION_ERROR = 3,
    PED_EXCEPTION_FATAL = 4,
    PED_EXCEPTION_BUG = 5,
    PED_EXCEPTION_NO_FEATURE = 6
} PedExceptionType;

typedef enum {
    PED_EXCEPTION_UNHANDLED = 0,
    PED_EXCEPTION_FIX = 1,
    PED_EXCEPTION_YES = 2,
    PED_EXCEPTION_NO = 4,
    PED_EXCEPTION_OK = 8,
    PED_EXCEPTION_RETRY = 16,
    PED_EXCEPTION_IGNORE = 32,
    PED_EXCEPTION_CANCEL = 64
} PedExceptionOption;
#define PED_EXCEPTION_OK_CANCEL (PED_EXCEPTION_OK + PED_EXCEPTION_CANCEL)
#define PED_EXCEPTION_YES_NO (PED_EXCEPTION_YES + PED_EXCEPTION_NO)
#define PED_EXCEPTION_YES_NO_CANCEL (PED_EXCEPTION_YES_NO + PED_EXCEPTION_CANCEL)
#define PED_EXCEPTION_IGNORE_CANCEL (PED_EXCEPTION_IGNORE + PED_EXCEPTION_CANCEL)
#define PED_EXCEPTION_RETRY_CANCEL (PED_EXCEPTION_RETRY + PED_EXCEPTION_CANCEL)
#define PED_EXCEPTION_RETRY_IGNORE_CANCEL (PED_EXCEPTION_RETRY + PED_EXCEPTION_IGNORE_CANCEL)

PedExceptionOption ped_exception_throw (PedExceptionType ex_type, PedExceptionOption ex_opt,
                                        const char *message, ...)
    __attribute__((format(printf, 3, 4)));
void ped_exception_fetch_all (void);
void ped_exception_leave_all (void);
void ped_exception_catch (void);

void *ped_malloc (size_t size);
void ped_free (void *p);
char *ped_strdup (const char *s);

int ped_device_open (PedDevice *dev);
int ped_device_close (PedDevice *dev);

int ped_geometry_init (PedGeometry *geom, const PedDevice *dev, PedSector start, PedSector length);
PedGeometry *ped_geometry_new (const PedDevice *dev, PedSector start, PedSector length);
PedGeometry *ped_geometry_duplicate (const PedGeometry *geom);
void ped_geometry_destroy (PedGeometry *geom);
int ped_geometry_set_end (PedGeometry *geom, PedSector end);
int ped_geometry_test_overlap (const PedGeometry *a, const PedGeometry *b);
int ped_geometry_test_inside (const PedGeometry *a, const PedGeometry *b);
int ped_geometry_test_sector_inside (const PedGeometry *geom, PedSector sect);
int ped_geometry_read (const PedGeometry *geom, void *buffer, PedSector offset, PedSector count);
int ped_geometry_read_alloc (const PedGeometry *geom, void **buffer, PedSector offset, PedSector count);
int ped_geometry_write (PedGeometry *geom, const void *buffer, PedSector offset, PedSector count);
int ped_geometry_sync (PedGeometry *geom);
PedSector ped_geometry_map (const PedGeometry *dst, const PedGeometry *src, PedSector sector);

PedConstraint *ped_constraint_new (const PedAlignment *start_align, const PedAlignment *end_align,
                                   const PedGeometry *start_range, const PedGeometry *end_range,
                                   PedSector min_size, PedSector max_size);
void ped_constraint_destroy (PedConstraint *constraint);

void ped_timer_reset (PedTimer *timer);
void ped_timer_set_state_name (PedTimer *timer, const char *state_name);
void ped_timer_update_ratio (PedTimer *timer, long long done, long long total);

char *ped_unit_format (const PedDevice *dev, PedSector sector);

PedSector ped_div_round_up (PedSector numerator, PedSector divisor);

PedFileSystemType *ped_file_system_probe (PedGeometry *geom);
/* libparted/fs/r/filesys.c (vendored) */
PedFileSystem *ped_file_system_open (PedGeometry *geom);
int ped_file_system_close (PedFileSystem *fs);
int ped_file_system_resize (PedFileSystem *fs, PedGeometry *geom, PedTimer *timer);
PedConstraint *ped_file_system_get_resize_constraint (const PedFileSystem *fs);
PedGeometry *ped_file_system_probe_specific (const PedFileSystemType *fs_type, PedGeometry *geom);
int ptt_geom_clear_sectors (PedGeometry *geom, PedSector start, PedSector count);

/* CiukiOS: exit() and failed assertions in the resizer abandon the whole
 * operation through the glue's guard (nothing has been committed). */
_Noreturn void ped_abort_operation (const char *file, int line, const char *what);
_Noreturn void ped_abort_exit (int code);
#endif
