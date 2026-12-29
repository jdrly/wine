/*
 * GW2 on Mac: the raw samples of WINE_HEAT_PROF_RAW=1, heat-raw-<pid>.bin
 *
 * heatprof.c takes the samples. This part has no Wine and no Mach in it, so tests/gw2/native/heat_raw.c
 * builds it alone, on Linux too.
 *
 * The file is a struct heat_raw_header and then struct heat_raw_sample back to back, little-endian. It
 * never grows past HEAT_RAW_CAP and never ends in part of a record. Ticks are mach_continuous_time()'s,
 * the clock of FEX's block map. A tool reads both files after the game has ended and finds each pc's x86
 * address there, so nothing has to read FEX's memory while the game runs.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#ifndef __NTDLL_UNIX_HEATRAW_H
#define __NTDLL_UNIX_HEATRAW_H

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#define HEAT_RAW_MAGIC   0x3157415254414548ULL  /* "HEATRAW1" */
#define HEAT_RAW_VERSION 1
#define HEAT_RAW_CAP     (32u << 20)            /* bytes, with the header */

struct heat_raw_header
{
    uint64_t magic;
    uint32_t version;
    uint32_t header_size;
    uint32_t pid;
    uint32_t record_size;
    uint32_t timebase_numer;
    uint32_t timebase_denom;
    uint64_t start_ticks;
    uint64_t dropped_samples;  /* 0 until the file is closed: a full ring, late handlers, the cap, a failed write */
    uint8_t  reserved[16];
};

/* flags */
#define HEAT_RAW_WATERMARK  0x1  /* lo_cursor and hi_cursor are the block map's, otherwise both are 0 */
#define HEAT_RAW_SYSCALL    0x2  /* in Wine's unix side: sp on the thread's kernel stack */
#define HEAT_RAW_GAMETHREAD 0x4  /* the thread WINE_HEAT_PROF_GAME names */

struct heat_raw_sample
{
    uint64_t ticks;
    uint32_t tid;              /* Windows thread id */
    uint32_t flags;
    uint64_t seq;              /* the request's number, over all targets */
    uint64_t lo_cursor;        /* the block map's cursor before I asked for the sample */
    uint64_t hi_cursor;        /* and after I had it */
    uint64_t pc;
    uint64_t lr;
    uint64_t sp;
    uint64_t x17;
    uint64_t x23;              /* the x86 rsp in translated code */
    uint64_t x28;              /* FEX's CpuStateFrame there */
    uint64_t reserved;
};

_Static_assert( offsetof(struct heat_raw_header, magic) == 0x00, "raw header magic" );
_Static_assert( offsetof(struct heat_raw_header, version) == 0x08, "raw header version" );
_Static_assert( offsetof(struct heat_raw_header, header_size) == 0x0c, "raw header header_size" );
_Static_assert( offsetof(struct heat_raw_header, pid) == 0x10, "raw header pid" );
_Static_assert( offsetof(struct heat_raw_header, record_size) == 0x14, "raw header record_size" );
_Static_assert( offsetof(struct heat_raw_header, timebase_numer) == 0x18, "raw header timebase_numer" );
_Static_assert( offsetof(struct heat_raw_header, timebase_denom) == 0x1c, "raw header timebase_denom" );
_Static_assert( offsetof(struct heat_raw_header, start_ticks) == 0x20, "raw header start_ticks" );
_Static_assert( offsetof(struct heat_raw_header, dropped_samples) == 0x28, "raw header dropped_samples" );
_Static_assert( offsetof(struct heat_raw_header, reserved) == 0x30, "raw header reserved" );
_Static_assert( sizeof(struct heat_raw_header) == 64, "raw header" );

_Static_assert( offsetof(struct heat_raw_sample, ticks) == 0x00, "raw sample ticks" );
_Static_assert( offsetof(struct heat_raw_sample, tid) == 0x08, "raw sample tid" );
_Static_assert( offsetof(struct heat_raw_sample, flags) == 0x0c, "raw sample flags" );
_Static_assert( offsetof(struct heat_raw_sample, seq) == 0x10, "raw sample seq" );
_Static_assert( offsetof(struct heat_raw_sample, lo_cursor) == 0x18, "raw sample lo_cursor" );
_Static_assert( offsetof(struct heat_raw_sample, hi_cursor) == 0x20, "raw sample hi_cursor" );
_Static_assert( offsetof(struct heat_raw_sample, pc) == 0x28, "raw sample pc" );
_Static_assert( offsetof(struct heat_raw_sample, lr) == 0x30, "raw sample lr" );
_Static_assert( offsetof(struct heat_raw_sample, sp) == 0x38, "raw sample sp" );
_Static_assert( offsetof(struct heat_raw_sample, x17) == 0x40, "raw sample x17" );
_Static_assert( offsetof(struct heat_raw_sample, x23) == 0x48, "raw sample x23" );
_Static_assert( offsetof(struct heat_raw_sample, x28) == 0x50, "raw sample x28" );
_Static_assert( offsetof(struct heat_raw_sample, reserved) == 0x58, "raw sample reserved" );
_Static_assert( sizeof(struct heat_raw_sample) == 96, "raw sample" );

/* the cursor from after the sample. A map that came between the two readings gives neither. */
static inline void heat_raw_watermark( struct heat_raw_sample *rec, uint64_t hi )
{
    if (rec->lo_cursor && hi)
    {
        rec->hi_cursor = hi;
        rec->flags |= HEAT_RAW_WATERMARK;
    }
    else rec->lo_cursor = rec->hi_cursor = 0;
}

struct heat_raw_file
{
    int      fd;       /* -1: closed, or never opened */
    int      stopped;  /* no more records */
    uint64_t size;
    uint64_t dropped;  /* records I couldn't write */
};

static inline int heat_raw_put( struct heat_raw_file *f, const void *data, size_t size )
{
    ssize_t n;

    do n = write( f->fd, data, size ); while (n == -1 && errno == EINTR);
    if (n == (ssize_t)size)
    {
        f->size += size;
        return 1;
    }
    f->stopped = 1;
    /* a short write leaves no part of a record */
    if (n > 0) n = ftruncate( f->fd, f->size );
    return 0;
}

/* a new file for <pid> in <dir>. 0 if there is one already, or it can't be made. */
static inline int heat_raw_open( struct heat_raw_file *f, const char *dir, unsigned int pid, uint32_t numer,
                                 uint32_t denom, uint64_t start_ticks )
{
    struct heat_raw_header head = { .magic = HEAT_RAW_MAGIC, .version = HEAT_RAW_VERSION, .header_size = sizeof(head),
                                    .pid = pid, .record_size = sizeof(struct heat_raw_sample), .timebase_numer = numer,
                                    .timebase_denom = denom, .start_ticks = start_ticks };
    char path[1100];
    int len = snprintf( path, sizeof(path), "%s/heat-raw-%u.bin", dir, pid );

    f->fd = -1;
    f->stopped = 1;
    f->size = f->dropped = 0;
    if (len < 0 || (size_t)len >= sizeof(path)) return 0;
    if ((f->fd = open( path, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600 )) == -1) return 0;
    f->stopped = 0;
    if (heat_raw_put( f, &head, sizeof(head) )) return 1;
    close( f->fd );
    f->fd = -1;
    return 0;
}

/* one record. 0 when the file takes no more, at the cap or after a failed write, and the record counts
 * as dropped. */
static inline int heat_raw_write( struct heat_raw_file *f, const struct heat_raw_sample *rec )
{
    if (!f->stopped && f->size + sizeof(*rec) > HEAT_RAW_CAP) f->stopped = 1;
    if (!f->stopped && heat_raw_put( f, rec, sizeof(*rec) )) return 1;
    f->dropped++;
    return 0;
}

/* <lost> are the samples that never got as far as heat_raw_write() */
static inline void heat_raw_close( struct heat_raw_file *f, uint64_t lost )
{
    uint64_t dropped = f->dropped + lost;
    ssize_t n;

    if (f->fd == -1) return;
    do n = pwrite( f->fd, &dropped, sizeof(dropped), offsetof(struct heat_raw_header, dropped_samples) );
    while (n == -1 && errno == EINTR);
    close( f->fd );
    f->fd = -1;
    f->stopped = 1;
}

#endif /* __NTDLL_UNIX_HEATRAW_H */
