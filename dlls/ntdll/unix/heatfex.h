/*
 * GW2 on Mac: FEX's counters (FEX_PROFILESTATS=1) as heatreq.c and heatprof.c read them, and the head
 * of FEX's block map (FEX_BLOCKMAP_DIR) as heatprof.c reads it
 *
 * No Wine header and nothing of the process: tests/gw2/native/fexstats.c builds it natively and
 * feeds it stats objects of its own, and heat_raw.c there does the same with block maps. That one runs
 * on Linux too, so what needs Mach is for macOS only.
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

#ifndef __NTDLL_UNIX_HEATFEX_H
#define __NTDLL_UNIX_HEATFEX_H

#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#endif

/* FEX_PROFILESTATS=1: the shared memory object fex-<pid>-stats
 * (Source/Windows/UnixLib/FEXUnixLib.cpp:154-157), a ThreadStatsHeader and then ThreadStats slots
 * (FEXCore/include/FEXCore/Utils/SHMStats.h:45-78). A slot with TID 0 is free. Times are in
 * CNTVCT_EL0 ticks (GetCycleCounter(), SHMStats.h:18), whose rate heat_fex_ms() measures. My FEX
 * fork asserts each of these against FEX's own types (Source/Windows/Common/GW2ContractStats.h).
 * The object's Size grows as slots are given out, so the walk to Size reads only the part in use.
 *
 * Two versions, and FEX only appends to a slot (SHMStats.h:45), so the reader takes a slot at least
 * as large as its version's and reads the fields it knows by offset:
 *   2  the engine's FEX: 112-byte slots, twelve fields
 *   3  my fork since jdrly/gw2-on-mac#117: 144-byte slots, the twelve and four more
 * Another version, or a smaller slot, it doesn't read at all. */
#define HEAT_FEX_STATS_VERSION   2
#define HEAT_FEX_STATS_VERSION_3 3
#define HEAT_FEX_STATS_HEADER    64   /* sizeof(ThreadStatsHeader) */
#define HEAT_FEX_STATS_SLOT      112  /* sizeof(ThreadStats) at 9d4fa4b46b1 and 597e7ccbedd, also ThreadStatsHeader::ThreadStatsSize */
#define HEAT_FEX_STATS_H_VERSION 0    /* uint8_t Version */
#define HEAT_FEX_STATS_H_SLOT    2    /* uint16_t ThreadStatsSize */
#define HEAT_FEX_STATS_H_SIZE    56   /* uint32_t Size: the bytes in use */
#define HEAT_FEX_STATS_TID       4    /* uint32_t TID: the Windows thread id */
#define HEAT_FEX_STATS_JIT_TIME  8    /* AccumulatedJITTime: compiling */
#define HEAT_FEX_STATS_SIG_TIME  16   /* AccumulatedSignalTime */
#define HEAT_FEX_STATS_SIGBUS    24   /* AccumulatedSIGBUSCount */
#define HEAT_FEX_STATS_SMC       32   /* AccumulatedSMCCount: writes to pages with translated code */
#define HEAT_FEX_STATS_FLOAT     40   /* AccumulatedFloatFallbackCount */
#define HEAT_FEX_STATS_MISS      48   /* AccumulatedCacheMissCount: lookup cache misses */
#define HEAT_FEX_STATS_RLOCK     56   /* AccumulatedCacheReadLockTime */
#define HEAT_FEX_STATS_WLOCK     64   /* AccumulatedCacheWriteLockTime */
#define HEAT_FEX_STATS_JIT_COUNT 72   /* AccumulatedJITCount: blocks compiled */
#define HEAT_FEX_STATS_DC_HIT    80   /* AccumulatedDiskCacheHitCount */
#define HEAT_FEX_STATS_DC_MISS   88   /* AccumulatedDiskCacheMissCount */
#define HEAT_FEX_STATS_DC_TIME   96   /* AccumulatedDiskCacheLookupTime */
/* version 3 (jdrly/gw2-on-mac#117): four counts after Padding (at 104), in a slot of 144 bytes */
#define HEAT_FEX_STATS_SLOT_3    144
#define HEAT_FEX_STATS_TSO       112  /* hardware TSO switches */
#define HEAT_FEX_STATS_EXITS     120  /* exits into native code */
#define HEAT_FEX_STATS_CODEBUF   128  /* moves to a new code buffer */
#define HEAT_FEX_STATS_L1        136  /* L1 resizes */

/* The fields of the requests log's fex line (jdrly/gw2-on-mac#111), in its order. The first nine
 * are the sampler's fex thread line in the heat log, names and order the same; the last four only
 * in version 3. */
#define HEAT_FEX_FIELDS     16
#define HEAT_FEX_FIELDS_112 12
#define HEAT_FEX_FIELDS_OLD 9

struct heat_fex_field
{
    const char    *name;
    unsigned short at;  /* in the slot */
    unsigned short ms;  /* a time in ticks, printed in ms */
};

static const struct heat_fex_field heat_fex_fields[HEAT_FEX_FIELDS] =
{
    { "jit_ms", HEAT_FEX_STATS_JIT_TIME, 1 }, { "jit", HEAT_FEX_STATS_JIT_COUNT, 0 },
    { "miss", HEAT_FEX_STATS_MISS, 0 }, { "rlock_ms", HEAT_FEX_STATS_RLOCK, 1 },
    { "wlock_ms", HEAT_FEX_STATS_WLOCK, 1 }, { "smc", HEAT_FEX_STATS_SMC, 0 },
    { "sigbus", HEAT_FEX_STATS_SIGBUS, 0 }, { "float", HEAT_FEX_STATS_FLOAT, 0 },
    { "signal_ms", HEAT_FEX_STATS_SIG_TIME, 1 },
    { "dcache_hit", HEAT_FEX_STATS_DC_HIT, 0 }, { "dcache_miss", HEAT_FEX_STATS_DC_MISS, 0 },
    { "dcache_ms", HEAT_FEX_STATS_DC_TIME, 1 },
    { "tso_switches", HEAT_FEX_STATS_TSO, 0 }, { "native_exits", HEAT_FEX_STATS_EXITS, 0 },
    { "code_buffer_moves", HEAT_FEX_STATS_CODEBUF, 0 }, { "l1_resizes", HEAT_FEX_STATS_L1, 0 },
};

/* FEX's clock against Mach's, read together (jdrly/gw2-on-mac#156) */
struct heat_fex_clock
{
    unsigned long long cnt;   /* CNTVCT_EL0, as FEX reads it */
    unsigned long long mach;  /* mach_absolute_time() */
};

#ifdef __APPLE__
/* one instruction a line: Apple's assembler takes ';' for the start of a comment */
static inline void heat_fex_clock_read( struct heat_fex_clock *c )
{
    c->mach = mach_absolute_time();
    __asm__ volatile( "isb\n\tmrs %0, CNTVCT_EL0" : "=r"(c->cnt) );
}
#endif

/* Milliseconds per FEX tick, from a reading at <start> and one at <now>, <mach_ms> being
 * milliseconds per Mach tick. FEX counts in CNTVCT_EL0 ticks, and on my M5 Max they aren't Mach's:
 * mach_absolute_time() runs at 24 MHz there (hw.tbfrequency), and FEX's times only fit a 1 GHz
 * counter (jdrly/gw2-on-mac#156). CNTFRQ_EL0 states a rate; the reader measures the one the counter
 * keeps instead, over everything since <start>. heat_init takes <start> and the lines come every
 * 5 s from then, so the time between the two reads of a pair, nanoseconds unless the thread is
 * preempted right there, is a part in a million of that. 0 when the counter didn't move. */
static inline double heat_fex_ms( const struct heat_fex_clock *start, const struct heat_fex_clock *now, double mach_ms )
{
    if (now->cnt <= start->cnt) return 0;
    return mach_ms * (double)(now->mach - start->mach) / (double)(now->cnt - start->cnt);
}

/* <tid>'s slot in the stats object at <base>, <bytes> long and at least HEAT_FEX_STATS_HEADER.
 * 1 and *slot: found. 0: no slot of that thread. -1: a version or slot size this reader doesn't
 * read. *slot_size is the header's, *slots the slots in the bytes in use. */
static inline int heat_fex_find( const unsigned char *base, size_t bytes, unsigned int tid,
                                 const unsigned char **slot, unsigned int *slot_size, unsigned int *slots )
{
    unsigned char version = base[HEAT_FEX_STATS_H_VERSION];
    unsigned short ss;
    unsigned int used, off, t;

    memcpy( &ss, base + HEAT_FEX_STATS_H_SLOT, sizeof(ss) );
    memcpy( &used, base + HEAT_FEX_STATS_H_SIZE, sizeof(used) );
    *slot_size = ss;
    *slots = 0;
    if (!(version == HEAT_FEX_STATS_VERSION && ss >= HEAT_FEX_STATS_SLOT) &&
        !(version == HEAT_FEX_STATS_VERSION_3 && ss >= HEAT_FEX_STATS_SLOT_3))
        return -1;
    if (used > bytes) used = bytes;
    if (used > HEAT_FEX_STATS_HEADER) *slots = (used - HEAT_FEX_STATS_HEADER) / ss;
    for (off = HEAT_FEX_STATS_HEADER; tid && off + ss <= used; off += ss)
    {
        memcpy( &t, base + off + HEAT_FEX_STATS_TID, sizeof(t) );
        if (t != tid) continue;
        *slot = base + off;
        return 1;
    }
    return 0;
}

/* The requests log's line for <tid> (jdrly/gw2-on-mac#111), one of
 *
 *   fex jit_ms 812.375 jit 20411 miss 5120 ... dcache_ms 0.000   each field's change since <prev>
 *   fex has no slot of 36                                      the slots in use
 *   fex stats version 4 slot 176                               a header it doesn't read
 *
 * <prev> holds the thread's values at its last line, 0 before the first, and gets the new ones. A
 * value smaller than before is printed as it is: FEX gave the slot to another thread with the same
 * id, and zeroed it. <ms> is milliseconds per tick. Returns the length, at most size - 1. */
static inline int heat_fex_line( char *buf, int size, const unsigned char *base, size_t bytes, unsigned int tid,
                                 unsigned long long *prev, double ms )
{
    const unsigned char *slot = NULL;
    unsigned long long v, d[HEAT_FEX_FIELDS];
    unsigned int slot_size, slots, n, i;
    int len = 0;

    if (size <= 0) return 0;
    switch (heat_fex_find( base, bytes, tid, &slot, &slot_size, &slots ))
    {
    case -1:
        len = snprintf( buf, size, "fex stats version %u slot %u\n", base[HEAT_FEX_STATS_H_VERSION], slot_size );
        break;
    case 0:
        len = snprintf( buf, size, "fex has no slot of %u\n", slots );
        break;
    default:
        n = base[HEAT_FEX_STATS_H_VERSION] == HEAT_FEX_STATS_VERSION_3 ? HEAT_FEX_FIELDS : HEAT_FEX_FIELDS_112;
        for (i = 0; i < n; i++)
        {
            memcpy( &v, slot + heat_fex_fields[i].at, sizeof(v) );
            d[i] = v >= prev[i] ? v - prev[i] : v;
            prev[i] = v;
        }
        len = snprintf( buf, size, "fex" );
        for (i = 0; i < n && len < size; i++)
        {
            if (heat_fex_fields[i].ms) len += snprintf( buf + len, size - len, " %s %.3f", heat_fex_fields[i].name, d[i] * ms );
            else len += snprintf( buf + len, size - len, " %s %llu", heat_fex_fields[i].name, d[i] );
        }
        if (len < size) len += snprintf( buf + len, size - len, "\n" );
        break;
    }
    return len < size ? len : size - 1;
}

/* WINE_HEAT_PROF_FEX (jdrly/gw2-on-mac#111): "<GUID>:<age>:<SizeOfImage>", as my FEX's VERSION
 * gives them on its line "libarm64ecfex.dll: build id <GUID> age <age>, SizeOfImage <size>": the
 * CodeView record's 16 GUID bytes as 32 hex digits in file order, the age in decimal, SizeOfImage
 * in hex with 0x (decimal works too). TRUE and the three values if <s> is exactly that; FALSE and
 * nothing written otherwise. */
static inline int heat_fex_parse_id( const char *s, unsigned char guid[16], unsigned int *age, unsigned int *size )
{
    unsigned char g[16];
    unsigned long a, n;
    char hex[3] = { 0 }, *end;
    int i;

    if (strspn( s, "0123456789abcdefABCDEF" ) != 32 || s[32] != ':' || !(s[33] >= '0' && s[33] <= '9')) return 0;
    for (i = 0; i < 16; i++)
    {
        memcpy( hex, s + 2 * i, 2 );
        g[i] = strtoul( hex, NULL, 16 );
    }
    a = strtoul( s + 33, &end, 10 );
    if (*end != ':' || !(end[1] >= '0' && end[1] <= '9')) return 0;
    n = strtoul( end + 1, &end, 0 );
    if (*end || !n || a > 0xffffffff || n > 0xffffffff) return 0;
    memcpy( guid, g, 16 );
    *age = a;
    *size = n;
    return 1;
}

/***********************************************************************
 *  FEX's block map, fex-blockmap-<pid>.bin (WINE_HEAT_PROF_RAW=1)
 *
 * With FEX_BLOCKMAP_DIR set, my FEX fork writes down there which x86 code each piece of its translated
 * code came from. I read only the head, for the cursor: the offset where the next record goes. FEX's
 * writers move it before they write a record, so two readings around a sample say which records can
 * have come in between. My fork asserts the same layout in Source/Windows/Common/GW2Contract.h.
 */
#define HEAT_FEX_BMAP_MAGIC   0x3150414d42584546ULL  /* "FEXBMAP1" */
#define HEAT_FEX_BMAP_VERSION 1
#define HEAT_FEX_BMAP_HEADER  256  /* sizeof(struct heat_fex_bmap), and the cursor's first value */

struct heat_fex_bmap
{
    uint64_t magic;
    uint32_t version;
    uint32_t header_size;
    uint32_t pid;
    uint32_t flags;           /* 1 sealed, 2 overflow */
    uint64_t capacity;        /* the file's size with this header */
    uint32_t timebase_numer;
    uint32_t timebase_denom;
    uint64_t start_ticks;
    char     build_id[48];
    uint8_t  reserved0[32];
    uint64_t cursor;          /* atomic, as the two after it */
    uint64_t dropped;
    uint64_t next_lifetime;
    uint8_t  reserved1[104];
};

_Static_assert( offsetof(struct heat_fex_bmap, magic) == 0x00, "block map magic" );
_Static_assert( offsetof(struct heat_fex_bmap, version) == 0x08, "block map version" );
_Static_assert( offsetof(struct heat_fex_bmap, header_size) == 0x0c, "block map header_size" );
_Static_assert( offsetof(struct heat_fex_bmap, pid) == 0x10, "block map pid" );
_Static_assert( offsetof(struct heat_fex_bmap, flags) == 0x14, "block map flags" );
_Static_assert( offsetof(struct heat_fex_bmap, capacity) == 0x18, "block map capacity" );
_Static_assert( offsetof(struct heat_fex_bmap, timebase_numer) == 0x20, "block map timebase_numer" );
_Static_assert( offsetof(struct heat_fex_bmap, timebase_denom) == 0x24, "block map timebase_denom" );
_Static_assert( offsetof(struct heat_fex_bmap, start_ticks) == 0x28, "block map start_ticks" );
_Static_assert( offsetof(struct heat_fex_bmap, build_id) == 0x30, "block map build_id" );
_Static_assert( offsetof(struct heat_fex_bmap, reserved0) == 0x60, "block map reserved0" );
_Static_assert( offsetof(struct heat_fex_bmap, cursor) == 0x80, "block map cursor" );
_Static_assert( offsetof(struct heat_fex_bmap, dropped) == 0x88, "block map dropped" );
_Static_assert( offsetof(struct heat_fex_bmap, next_lifetime) == 0x90, "block map next_lifetime" );
_Static_assert( offsetof(struct heat_fex_bmap, reserved1) == 0x98, "block map reserved1" );
_Static_assert( sizeof(struct heat_fex_bmap) == HEAT_FEX_BMAP_HEADER, "block map header" );

/* the cursor, 0 without a map */
static inline uint64_t heat_fex_bmap_cursor( const struct heat_fex_bmap *map )
{
    return map ? __atomic_load_n( &map->cursor, __ATOMIC_ACQUIRE ) : 0;
}

/* The head of <pid>'s block map in <dir>, mapped read-only for good, or NULL when there is none that I
 * can read yet. FEX sizes the file before it fills in the header, so I can come too early and the caller
 * tries again. Nothing here waits: O_NONBLOCK is for a pipe that has the file's name. */
static inline const struct heat_fex_bmap *heat_fex_bmap_open( const char *dir, unsigned int pid )
{
    const struct heat_fex_bmap *map;
    void *base = MAP_FAILED;
    char path[1100];
    struct stat st;
    int fd, len = snprintf( path, sizeof(path), "%s/fex-blockmap-%u.bin", dir, pid );

    if (len < 0 || (size_t)len >= sizeof(path)) return NULL;
    if ((fd = open( path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC )) == -1) return NULL;
    /* reading a mapping past the file's end would be a SIGBUS */
    if (!fstat( fd, &st ) && S_ISREG( st.st_mode ) && st.st_size >= HEAT_FEX_BMAP_HEADER)
        base = mmap( NULL, HEAT_FEX_BMAP_HEADER, PROT_READ, MAP_SHARED, fd, 0 );
    close( fd );
    if (base == MAP_FAILED) return NULL;
    map = base;
    if (map->magic == HEAT_FEX_BMAP_MAGIC && map->version == HEAT_FEX_BMAP_VERSION &&
        map->header_size >= HEAT_FEX_BMAP_HEADER && map->pid == pid && map->capacity >= HEAT_FEX_BMAP_HEADER &&
        heat_fex_bmap_cursor( map ) >= HEAT_FEX_BMAP_HEADER)
        return map;
    munmap( base, HEAT_FEX_BMAP_HEADER );
    return NULL;
}

#endif /* __NTDLL_UNIX_HEATFEX_H */
