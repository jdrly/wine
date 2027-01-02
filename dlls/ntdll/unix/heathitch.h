/*
 * GW2 on Mac: which frames were hitches, and what part of the samples to keep (WINE_HEAT_PROF_HITCH)
 *
 * heatprof.c has the samples and the files. This part has no Wine and no Mach in it, so I can build
 * and try it alone. Times are nanoseconds of mach_absolute_time(), as CLOCK_UPTIME_RAW gives them.
 *
 * A frame of HEAT_HITCH_NS or more is a hitch, and its window goes from HEAT_HITCH_PRE before it began
 * to HEAT_HITCH_POST after it ended. A hitch whose window ends within HEAT_HITCH_SPAN of the first
 * one's start joins that window, so a run of slow frames makes one dump every few seconds and not one
 * a frame. A frame open for HEAT_HITCH_STALL makes a stall window at once, in case it never ends.
 * If it does end, it is a hitch as well.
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

#ifndef __NTDLL_UNIX_HEATHITCH_H
#define __NTDLL_UNIX_HEATHITCH_H

#define HEAT_HITCH_NS     50000000ull
#define HEAT_HITCH_STALL  500000000ull
#define HEAT_HITCH_PRE    500000000ull
#define HEAT_HITCH_POST   250000000ull
#define HEAT_HITCH_SPAN   3000000000ull
#define HEAT_HITCH_QUEUE  64
#define HEAT_HITCH_FRAMES 32  /* hitches of one window */

struct heat_hitch_frame
{
    unsigned long long begin, end;  /* end 0: still open */
    unsigned int       flags;
};

struct heat_hitch
{
    /* the presenting thread writes these */
    unsigned long long      open;    /* when the frame that hasn't ended began, 0 for none */
    unsigned int            busy;
    unsigned int            write;
    unsigned int            missed;  /* hitches the queue had no room for */
    struct heat_hitch_frame queue[HEAT_HITCH_QUEUE];
    /* the sampler's */
    unsigned int            read;
    unsigned long long      stalled; /* the open frame that had its stall window */
    unsigned long long      lo, hi;  /* the window, when count isn't 0 */
    unsigned int            count;
    struct heat_hitch_frame frames[HEAT_HITCH_FRAMES];
};

enum heat_hitch_kind { HEAT_HITCH_NONE, HEAT_HITCH_FRAME, HEAT_HITCH_STALLED };

/* A frame ended, and the next one began. Takes no lock: two threads that present at the same moment
 * can lose a hitch, which missed counts. */
static inline void heat_hitch_ended( struct heat_hitch *h, unsigned long long begin, unsigned long long end,
                                     unsigned int flags )
{
    unsigned int w;

    if (end < begin) return;
    __atomic_store_n( &h->open, end, __ATOMIC_RELEASE );
    if (end - begin < HEAT_HITCH_NS) return;
    if (__atomic_exchange_n( &h->busy, 1, __ATOMIC_ACQUIRE ))
    {
        __atomic_fetch_add( &h->missed, 1, __ATOMIC_RELAXED );
        return;
    }
    w = h->write;
    if (w - __atomic_load_n( &h->read, __ATOMIC_ACQUIRE ) >= HEAT_HITCH_QUEUE)
        __atomic_fetch_add( &h->missed, 1, __ATOMIC_RELAXED );
    else
    {
        h->queue[w % HEAT_HITCH_QUEUE].begin = begin;
        h->queue[w % HEAT_HITCH_QUEUE].end = end;
        h->queue[w % HEAT_HITCH_QUEUE].flags = flags;
        __atomic_store_n( &h->write, w + 1, __ATOMIC_RELEASE );
    }
    __atomic_store_n( &h->busy, 0, __ATOMIC_RELEASE );
}

/* Whether a window is complete at <now>: lo, hi, frames and count then have it, and the caller sets
 * count to 0 once it wrote the samples and asks again. With <flush> I don't wait for its end. */
static inline enum heat_hitch_kind heat_hitch_due( struct heat_hitch *h, unsigned long long now, int flush )
{
    unsigned long long open;

    while (h->count < HEAT_HITCH_FRAMES && h->read != __atomic_load_n( &h->write, __ATOMIC_ACQUIRE ))
    {
        struct heat_hitch_frame f = h->queue[h->read % HEAT_HITCH_QUEUE];

        if (!h->count) h->lo = f.begin > HEAT_HITCH_PRE ? f.begin - HEAT_HITCH_PRE : 0;
        else if (f.end + HEAT_HITCH_POST > h->lo + HEAT_HITCH_SPAN) break;
        if (!h->count || f.end + HEAT_HITCH_POST > h->hi) h->hi = f.end + HEAT_HITCH_POST;
        h->frames[h->count++] = f;
        __atomic_store_n( &h->read, h->read + 1, __ATOMIC_RELEASE );
    }
    if (h->count) return flush || now >= h->hi ? HEAT_HITCH_FRAME : HEAT_HITCH_NONE;

    open = __atomic_load_n( &h->open, __ATOMIC_ACQUIRE );
    if (!open || open == h->stalled || now < open || now - open < HEAT_HITCH_STALL) return HEAT_HITCH_NONE;
    h->stalled = open;
    h->lo = open > HEAT_HITCH_PRE ? open - HEAT_HITCH_PRE : 0;
    h->hi = now;
    h->frames[0].begin = open;
    h->frames[0].end = 0;
    h->frames[0].flags = 0;
    h->count = 1;
    return HEAT_HITCH_STALLED;
}

#endif /* __NTDLL_UNIX_HEATHITCH_H */
