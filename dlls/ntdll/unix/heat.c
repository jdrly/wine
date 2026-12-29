/*
 * GW2 on Mac: the WINE_HEAT_* switches of one process, and its counters
 *
 * I read WINE_HEAT_NO_AVX once at prefix boot, before compatdb (#509).
 * Everything else here is off unless one of these is set and the process's image (the last part of
 * its ImagePathName) is WINE_HEAT_EXE, default Gw2-64.exe. The decision is made once, in
 * heat_init() right after load_compatdb(), since a compatdb rule's env= entries arrive in that
 * call:
 *
 *   WINE_HEAT_COUNT=1     per-thread counters (enum heat_counter), which a thread of their own
 *                         adds up and writes to $WINE_HEAT_LOG/heat-<pid>.log (default /tmp)
 *                         through heat-<pid>.log.tmp and a rename, so a reader gets a whole file,
 *                         every 5 seconds (WINE_HEAT_DUMP_MS, 100 to 60000, for the tests) and
 *                         at exit. No clock is read while it is off.
 *                         The server requests of the game thread and two more go to
 *                         heat-requests-<pid>.log (jdrly/gw2-on-mac#60, heatreq.c).
 *                         With FEX_PROFILESTATS=1 each of those blocks has its thread's FEX
 *                         counters (jdrly/gw2-on-mac#111).
 *   WINE_HEAT_WAKE=one    a semaphore release of count n makes at most n wake-one calls and
 *                         stops at the first that finds no waiter. msync wakes every waiter on
 *                         every release. Events and mutexes keep that (msync.c).
 *   WINE_HEAT_WAKE=skip   a release of a semaphore that only this process has looked up, with
 *                         no thread of it asleep on it, makes no wake call (heatwake.c).
 *                         "one,skip" for both.
 *   WINE_HEAT_WAKE=eventcount  skip, and a single wait on such a semaphore with a finite timeout
 *                         sleeps on a word private to the process. Only the first release after
 *                         it went to sleep makes a wake call, not every one until it runs
 *                         (heatevc.h). "one,eventcount" adds one for the other sleepers.
 *   WINE_HEAT_EVPOOL=1    NtClose of an event that only this process can hold parks the handle,
 *                         and NtCreateEvent takes one that has been parked for 2 ms: neither asks
 *                         the server (jdrly/gw2-on-mac#42, heatpool.c). "1,mask" blocks signals
 *                         around the pool's mutex, as 0.1.x did, instead of the per-thread flag.
 *   WINE_HEAT_SPIN=lock=<us>,wlock=<us>,event=<us>,sem=<us>  spin up to that long (1 to 1000 us,
 *                         each kind optional) before a lock sleep, a worker's (ABOVE_NORMAL) lock
 *                         sleep when lock leaves it out, a sleep on events only, or a single
 *                         wait's sleep on a semaphore (jdrly/gw2-on-mac#45, #532).
 *                         A kind may end in a scope: ":not=<p>" leaves out the threads whose
 *                         priority is p, and repeats; ":game" is ":not=1", GW2's ABOVE_NORMAL
 *                         workers; ":all", the default, leaves out none.
 *                         ":game+halfworkers" is ":game", except that every other ABOVE_NORMAL
 *                         thread spins (jdrly/gw2-on-mac#368).
 *   WINE_HEAT_SPIN_PAUSE=<n>  waits without a spin after 4 misses in a row (default 32)
 *   WINE_HEAT_PROF=1     the game thread's sampler under FEX (heatprof.c, jdrly/gw2-on-mac#43).
 *                         With FEX_PROFILESTATS=1 the log also gets the game thread's FEX counters.
 *   WINE_HEAT_PROF_RAW=1  with WINE_HEAT_PROF=1 and WINE_HEAT_LOG set, the same sampler, writing
 *                         registers alone for a tool to resolve later (heatprof.c, heatraw.h).
 *   WINE_HEAT_PROF_HITCH=1  the same sampler, keeping its samples in memory and writing those around
 *                         a slow frame (heatprof.c, heathitch.h).
 *   WINE_HEAT_PROF_GAME=<name>  the game thread, for the sampler and for the counters, is the one
 *                         that gave itself exactly this name (SetThreadDescription). It doesn't
 *                         change whom WINE_HEAT_GAME_PRIO raises.
 *   WINE_HEAT_GAME_PRIO=1 find the active game thread (the busiest unnamed non-ABOVE_NORMAL
 *                         thread started in the exe, or the initial thread in a single-thread
 *                         program), raise its Mach THREAD_PRECEDENCE_POLICY importance to 9
 *                         (Wine's HIGHEST, above ABOVE_NORMAL's 5) and keep it at least there
 *                         across priority changes, leaving workers untouched
 *                         (jdrly/gw2-on-mac#453, #468).
 *   WINE_HEAT_APFLG=1     preserve Apple hardware PF and AF (NZCV bits 26 and 27) across
 *                         signals, exceptions and thread contexts (jdrly/gw2-on-mac#463).
 *
 * See jdrly/gw2-on-mac#40 and, for 0.1.x's version of the same switches, gw2-on-mac's
 * docs/research/heat-locks-2026-10-29.md. This file has the switches, heat_init(), the counters
 * and the dumper; heat_private.h has what the five files share (jdrly/gw2-on-mac#106), and
 * heatpool.c has heat_mode and why.
 *
 * The counters file has a "total" line and a "thread <tid>" line per thread, each with name and value
 * pairs: the counters of enum heat_counter, then the timers in milliseconds (*_ms). A thread's line
 * ends in "start <hex> name <text>": its start address, and the name it gave itself
 * (SetThreadDescription), with _ for a space and - for no name. Since jdrly/gw2-on-mac#99:
 *
 *   lock_ms      the time in NtWaitForAlertByThreadId's sleeps, which lock_sleep counts
 *   lock_5us lock_20us lock_100us lock_1ms lock_long  those sleeps by length: under 5 us, 20 us,
 *                100 us, 1 ms, and longer, as the yield's
 *   wait_sleep   the sleeps in msync_wait_single and msync_wait_multiple, timed in wait_ms
 *   wait_5us wait_20us wait_100us wait_1ms wait_long  those sleeps by length
 *   wake_ms      the time in signal_all's wake calls, and in the one a wait-all passes on
 *   alert        NtAlertThreadByThreadId calls; alert_wake those that made the wake call, timed in
 *                alert_ms
 *   event_set    msync_set_event_obj calls; event_wake and event_wake_none the wake calls on an event,
 *                a set's or a pulse's, that woke a thread and that found none
 *   wake_none    as before, but on semaphores and mutexes only: up to jdrly/gw2-on-mac#99 it counted
 *                events too
 *   wait         msync_wait_objs calls; wait_timed those with a timeout neither infinite nor zero,
 *                wait_poll those with a zero timeout
 *
 * Since jdrly/gw2-on-mac#249, at the end of the counters:
 *
 *   wake_shared  with WINE_HEAT_WAKE=skip, the releases that made the wake call because msync's
 *                reference count was above 2: another process, or a second handle of this one,
 *                had looked the semaphore up
 *   evc_wake     with WINE_HEAT_WAKE=eventcount, the wake calls on its private word, timed in
 *                wake_ms. wake_none counts those that found no thread too. wake_skipped is about
 *                the shared word alone, so a release can count in it and in evc_wake.
 *                COUNT=detail's producer lines have the shared word's calls only
 *
 * Since jdrly/gw2-on-mac#365, at the end of the counters and the timers:
 *
 *   lock_wait    NtWaitForAlertByThreadId calls outside the x86 emulator, with or without a sleep
 *   alert_wake_none  alerts whose wake call returned ENOENT: no thread waited on the alert
 *   lock_sleep_guest  the lock_wait calls that went to futex_wait, once a call: one whose alert
 *                came before the kernel compared the word returns at once and still counts.
 *                lock_guest_ms is all their time in futex_wait, and lock_guest_5us to
 *                lock_guest_long the length of each call's first one: a call goes again after
 *                EINTR. lock_sleep stays every futex_wait, FEX's own and the second ones included,
 *                as the logs before had it. lock_wait minus lock_sleep_guest is the calls that
 *                took their alert before futex_wait
 *   cpu_user_ms cpu_sys_ms  the thread's CPU time, from thread_info() at the dump. A thread that
 *                ended keeps what it had at the dump before it ended.
 *
 * and after the "total" line, the 16 busiest call sites of each kind, one line each
 * (jdrly/gw2-on-mac#365, #483):
 *
 *   lock_site <addr> <caller> <n>       a lock_sleep_guest call, at its first futex_wait: <addr>
 *                                       is the first word on the PE stack in the image's code
 *                                       sections whose preceding bytes decode as an x86-64 call
 *                                       instruction (e8 rel32 or ff /2), and <caller> is the next
 *                                       such return address above it (0 when none), so locks
 *                                       taken through a small helper are told apart by the
 *                                       helper's caller (heat_site())
 *   wake_site <addr> <caller> <n>       an alert's wake call outside the emulator, the same way
 *   game_lock_site <addr> <caller> <n>  lock_site for the current game epoch only
 *   game_wake_site <addr> <caller> <n>  wake_site for the current game epoch only
 *
 * I print "game tid <hex> epoch <n>" before the sites and the first requests block. In count
 * mode alone I pick the unnamed thread with the most releases since the last watcher tick,
 * breaking ties by CPU time. I keep that producer across quiet ticks. Before any releases I
 * use CPU activity, leaving out ABOVE_NORMAL workers. With GAME_PRIO I follow its target.
 * Epoch 0 means I fall back to the first row without sites. I pack the epoch above the low 40
 * count bits so a late update from the previous thread can't add to the new thread's count.
 *
 * With WINE_HEAT_PROF_GAME the game epoch starts when a thread takes that name, and the last one to
 * take it stays the game thread, also after it ended. The sites then include calls in the program's
 * own DLLs, a renderer's for instance: every module outside the prefix's windows folder, HEAT_DLLS of
 * them at most, which I look for at each dump. A line for each comes before the sites:
 *
 *   site_module <base> <size> <name>
 *
 * In heat-requests (#484, #532) I group each interval's producer deltas by row at the dump (game,
 * workers as in heatreq.c, other). With plain WINE_HEAT_COUNT=1 I record a thread's first 64
 * sites of each kind and then sample heat_site() 1 in 31, and skip per-release/per-wake producer
 * breakdown, gap recording and SEQ_CST would_skip_zero reads; with WINE_HEAT_COUNT=detail (or
 * 1,detail) I record every site, single and larger semaphore posts, credits, prior count,
 * multiple_waiters (multi) and reference class (ref) at release, first and later call times in
 * ns, wake-one/all successes, empty calls and errors, would_skip_zero when an ordered read just
 * before the call already sees zero, and release_gap_us/wake_gap_us. alert_woke, alert_empty
 * (ENOENT, including pre-park calls) and alert_error cover alerts in both modes. The eight gap
 * bins end at 2, 5, 10, 20, 50, 100, 500 us inclusive and above.
 *
 * Since jdrly/gw2-on-mac#368 a thread's line has "spin 1" or "spin 0" before "start": 1 when the
 * lock spin's scope took the thread at its last lock wait, 0 when it left it out, before its first
 * lock wait, and with the lock spin off (heatspin.c). With WINE_HEAT_COUNT=1,prio
 * (jdrly/gw2-on-mac#453) it also has "prio <n>" (or "prio err=<kr>") after "spin", the thread's
 * Mach THREAD_PRECEDENCE_POLICY importance as the dumper last read it; plain WINE_HEAT_COUNT=1
 * leaves the row format unchanged.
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

#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#ifdef __APPLE__
#include <mach/mach_vm.h>
#include <libproc.h>
#endif

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winternl.h"
#include "unix_private.h"
#include "heat.h"
#include "heatprof.h"
#define HEAT_INLINE  /* this file has heat_add(), heat_now() and heat_time() */
#include "heat_private.h"

/***********************************************************************
 *  counters
 *
 * Each thread writes only its own row, so no cache line moves between threads. The rows come
 * from one mapping made at the start, since a count can happen in a signal handler, where
 * malloc isn't safe, and they are never freed: a thread's counts stay in the totals after it
 * ends.
 *
 * The rows, heat_row(), heat_add(), heat_now() and heat_time() are in heat_private.h, since
 * heatreq.c, heatwake.c, heatpool.c and heatspin.c count too.
 */
char heat_game_name[64];  /* WINE_HEAT_PROF_GAME, empty for none */
static char heat_spin_line[256];  /* the log's line for WINE_HEAT_SPIN, empty without it */
/* jdrly/gw2-on-mac#453, #468: WINE_HEAT_GAME_PRIO
 *
 * A watcher thread periodically scans unnamed user threads started in the exe (plus the initial
 * thread for single-thread programs), excludes ABOVE_NORMAL workers and named threads, and keeps
 * the busiest eligible thread's Mach THREAD_PRECEDENCE_POLICY importance at least 9. On handoff
 * away from a previously boosted thread, it restores that thread's pre-boost importance if nothing
 * else raised it in the meantime.
 *
 * Lock order: heat_game_prio_mutex -> heat_game_list_mutex, never reversed. */
#define HEAT_GAME_PRIO_IMPORTANCE   9  /* Wine's HIGHEST (effective 10 -> 9), above ABOVE_NORMAL (9 -> 5) */
#define HEAT_BASE_PRIO_ABOVE_NORMAL 1
#define HEAT_BASE_PRIO_HIGHEST      2
#define HEAT_GAME_THREADS           4096
#define HEAT_GAME_PRIO_SWITCH_NS    10000000ull  /* 10 ms minimum CPU delta to hand off */

struct heat_game_thread
{
    struct thread_data *data;          /* NULL: free */
    pthread_t           thread;
    unsigned long long  gen;
    unsigned long long  utid;          /* macOS thread id, 0 until queried */
    unsigned long long  cpu;           /* CPU time at last retarget, ns */
    DWORD               tid;
    LONG                base_prio;     /* last ThreadBasePriority set on self */
    unsigned char       is_main;       /* initial process thread (start == 0) */
    unsigned char       has_base_prio;
};

static struct heat_game_thread heat_game_threads[HEAT_GAME_THREADS];
static unsigned int heat_game_high;
static unsigned long long heat_game_gen;
static pthread_mutex_t heat_game_list_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t heat_game_prio_mutex = PTHREAD_MUTEX_INITIALIZER;
static __thread BOOL heat_game_prio_locked;
static __thread DWORD heat_game_prio_target_tid;
static DWORD heat_main_tid;
static DWORD heat_game_tid;
static unsigned long long heat_selection;
static unsigned int heat_epoch;
static int heat_game_entry = -1;
static int heat_game_saved_imp;
static BOOL heat_game_boosted;
static BOOL heat_game_prio_boost;  /* TRUE when WINE_HEAT_GAME_PRIO=1 (vs count-only tracking, #483) */
#ifdef __APPLE__
static mach_port_t heat_game_port;
#endif
/* Seqlock snapshot read by heat_dump() without taking heat_game_prio_mutex */
static unsigned int heat_game_prio_seq;
static DWORD heat_game_prio_snap_tid;
static int heat_game_prio_snap_imp;
static int heat_game_prio_snap_err;

static void heat_game_prio_publish( DWORD tid, int imp, int err )
{
    unsigned int seq = __atomic_load_n( &heat_game_prio_seq, __ATOMIC_RELAXED );

    __atomic_store_n( &heat_game_prio_seq, seq + 1, __ATOMIC_RELAXED );
    __atomic_thread_fence( __ATOMIC_RELEASE );
    __atomic_store_n( &heat_game_prio_snap_tid, tid, __ATOMIC_RELAXED );
    __atomic_store_n( &heat_game_prio_snap_imp, imp, __ATOMIC_RELAXED );
    __atomic_store_n( &heat_game_prio_snap_err, err, __ATOMIC_RELAXED );
    __atomic_store_n( &heat_game_prio_seq, seq + 2, __ATOMIC_RELEASE );
}

static void heat_game_prio_read( DWORD *tid, int *imp, int *err )
{
    unsigned int s1, s2;

    do
    {
        while ((s1 = __atomic_load_n( &heat_game_prio_seq, __ATOMIC_ACQUIRE )) & 1) heat_pause( FALSE );
        *tid = __atomic_load_n( &heat_game_prio_snap_tid, __ATOMIC_RELAXED );
        *imp = __atomic_load_n( &heat_game_prio_snap_imp, __ATOMIC_RELAXED );
        *err = __atomic_load_n( &heat_game_prio_snap_err, __ATOMIC_RELAXED );
        __atomic_thread_fence( __ATOMIC_ACQUIRE );
        s2 = __atomic_load_n( &heat_game_prio_seq, __ATOMIC_RELAXED );
    } while (s1 != s2);
}

/* Under heat_game_prio_mutex. Keeps heat_game_port at least HEAT_GAME_PRIO_IMPORTANCE. */
static int heat_game_prio_apply_locked( BOOL fresh_target )
{
#ifdef __APPLE__
    thread_precedence_policy_data_t policy;
    mach_msg_type_number_t count = THREAD_PRECEDENCE_POLICY_COUNT;
    boolean_t get_default = FALSE;
    kern_return_t kr;
    int imp;

    if (heat_game_port == MACH_PORT_NULL) return KERN_INVALID_ARGUMENT;
    kr = thread_policy_get( heat_game_port, THREAD_PRECEDENCE_POLICY, (thread_policy_t)&policy,
                            &count, &get_default );
    if (kr != KERN_SUCCESS)
    {
        heat_game_prio_publish( heat_game_tid, 0, kr );
        return kr;
    }
    imp = get_default ? 0 : policy.importance;
    if (fresh_target && heat_game_tid != heat_main_tid && !get_default && policy.importance > 0)
        return -1;  /* raised above NORMAL (e.g. ABOVE_NORMAL worker) since snapshot; leave untouched */
    if (!get_default && policy.importance >= HEAT_GAME_PRIO_IMPORTANCE)
    {
        if (fresh_target || policy.importance > HEAT_GAME_PRIO_IMPORTANCE)
        {
            heat_game_saved_imp = policy.importance;
            heat_game_boosted = FALSE;
        }
        heat_game_prio_publish( heat_game_tid, policy.importance, 0 );
        return KERN_SUCCESS;
    }
    policy.importance = HEAT_GAME_PRIO_IMPORTANCE;
    kr = thread_policy_set( heat_game_port, THREAD_PRECEDENCE_POLICY, (thread_policy_t)&policy,
                            THREAD_PRECEDENCE_POLICY_COUNT );
    if (kr != KERN_SUCCESS)
    {
        heat_game_prio_publish( heat_game_tid, 0, kr );
        return kr;
    }
    heat_game_saved_imp = imp;
    heat_game_boosted = TRUE;
    heat_game_prio_publish( heat_game_tid, HEAT_GAME_PRIO_IMPORTANCE, 0 );
    return KERN_SUCCESS;
#else
    heat_game_saved_imp = 0;
    heat_game_boosted = TRUE;
    heat_game_prio_publish( heat_game_tid, HEAT_GAME_PRIO_IMPORTANCE, 0 );
    return 0;
#endif
}

/* Under heat_game_prio_mutex. Restores the old target's pre-boost importance if it still sits at
 * the boosted value, leaving any higher priority set by the program untouched. */
static void heat_game_prio_restore_locked(void)
{
#ifdef __APPLE__
    thread_precedence_policy_data_t policy;
    mach_msg_type_number_t count = THREAD_PRECEDENCE_POLICY_COUNT;
    boolean_t get_default = FALSE;

    if (!heat_game_boosted || heat_game_port == MACH_PORT_NULL) return;
    if (thread_policy_get( heat_game_port, THREAD_PRECEDENCE_POLICY, (thread_policy_t)&policy,
                           &count, &get_default ) != KERN_SUCCESS)
        return;
    if (!get_default && policy.importance == HEAT_GAME_PRIO_IMPORTANCE)
    {
        policy.importance = heat_game_saved_imp;
        thread_policy_set( heat_game_port, THREAD_PRECEDENCE_POLICY, (thread_policy_t)&policy,
                           THREAD_PRECEDENCE_POLICY_COUNT );
    }
#endif
}

static void heat_game_prio_clear_target_locked( mach_port_t *out_port )
{
    *out_port = heat_game_port;
    heat_game_port = MACH_PORT_NULL;
    if ((heat_mode & HEAT_COUNT) && !heat_game_name[0]) __atomic_store_n( &heat_selection, 0, __ATOMIC_RELEASE );
    __atomic_store_n( &heat_game_tid, 0, __ATOMIC_RELEASE );
    heat_game_entry = -1;
    heat_game_boosted = FALSE;
    heat_game_saved_imp = 0;
    if (heat_game_prio_boost) heat_game_prio_publish( 0, 0, 0 );
}

void heat_game_prio_thread_lock(void)
{
    pthread_mutex_lock( &heat_game_list_mutex );
}

/* With heat_game_list_mutex held, which it releases; <thread> 0 if pthread_create failed. */
void heat_game_prio_thread_add( struct thread_data *data, pthread_t thread )
{
    ULONG_PTR start = data ? (ULONG_PTR)data->start : 0;
    unsigned int i;

    if (thread && data && data->teb && start >= heat_code_lo && start < heat_code_hi)
    {
        for (i = 0; i < HEAT_GAME_THREADS; i++)
        {
            if (heat_game_threads[i].data) continue;
            heat_game_threads[i].data = data;
            heat_game_threads[i].thread = thread;
            heat_game_threads[i].gen = ++heat_game_gen;
            heat_game_threads[i].utid = 0;
            heat_game_threads[i].cpu = 0;
            heat_game_threads[i].tid = data->tid;
            heat_game_threads[i].base_prio = 0;
            heat_game_threads[i].is_main = 0;
            heat_game_threads[i].has_base_prio = 0;
            if (i >= heat_game_high) heat_game_high = i + 1;
            break;
        }
    }
    pthread_mutex_unlock( &heat_game_list_mutex );
}

void heat_game_prio_thread_gone( struct thread_data *data )
{
#ifdef __APPLE__
    mach_port_t old_port = MACH_PORT_NULL;
#else
    unsigned int old_port = 0;
#endif
    ULONG_PTR start;
    unsigned int i;

    if (process_exiting || heat_game_prio_locked || !data || !data->teb) return;
    start = (ULONG_PTR)data->start;
    if (start && (start < heat_code_lo || start >= heat_code_hi)) return;

    pthread_mutex_lock( &heat_game_prio_mutex );
    pthread_mutex_lock( &heat_game_list_mutex );
    for (i = 0; i < heat_game_high; i++)
    {
        if (heat_game_threads[i].data != data) continue;
        if (heat_game_entry == (int)i) heat_game_prio_clear_target_locked( &old_port );
        heat_game_threads[i].data = NULL;
        heat_game_threads[i].thread = (pthread_t)0;
        break;
    }
    pthread_mutex_unlock( &heat_game_list_mutex );
    pthread_mutex_unlock( &heat_game_prio_mutex );
#ifdef __APPLE__
    if (old_port != MACH_PORT_NULL) mach_port_deallocate( mach_task_self(), old_port );
#endif
}

static DWORD heat_game_prio_handle_tid( HANDLE handle )
{
    THREAD_BASIC_INFORMATION info;

    if (handle == NtCurrentThread()) return get_thread_data()->tid;
    if (!NtQueryInformationThread( handle, ThreadBasicInformation, &info, sizeof(info), NULL ) &&
        HandleToULong( info.ClientId.UniqueProcess ) == pid)
        return HandleToULong( info.ClientId.UniqueThread );
    return 0;
}

BOOL heat_game_prio_begin( HANDLE handle, sigset_t *sigset )
{
    DWORD target_tid = heat_game_prio_handle_tid( handle );

    server_enter_uninterrupted_section( &heat_game_prio_mutex, sigset );
    heat_game_prio_locked = TRUE;
    heat_game_prio_target_tid = target_tid;
    return TRUE;
}

static void heat_game_prio_finish( NTSTATUS status, sigset_t *sigset, HANDLE handle,
                                   LONG base_priority, BOOL has_base_prio )
{
    DWORD target_tid = heat_game_prio_target_tid;
#ifdef __APPLE__
    mach_port_t old_port = MACH_PORT_NULL;
#else
    unsigned int old_port = 0;
#endif

    if (!status)
    {
        if (has_base_prio && target_tid)
        {
            unsigned int i;

            pthread_mutex_lock( &heat_game_list_mutex );
            for (i = 0; i < heat_game_high; i++)
            {
                if (!heat_game_threads[i].data || heat_game_threads[i].tid != target_tid) continue;
                heat_game_threads[i].base_prio = base_priority;
                heat_game_threads[i].has_base_prio = 1;
                break;
            }
            pthread_mutex_unlock( &heat_game_list_mutex );
        }
        if (heat_game_tid)
        {
            if (has_base_prio && base_priority == HEAT_BASE_PRIO_ABOVE_NORMAL && heat_game_tid != heat_main_tid)
            {
                BOOL drop = (target_tid != 0 && target_tid == heat_game_tid);
#ifdef __APPLE__
                if (!target_tid && handle != NtCurrentThread() && heat_game_port != MACH_PORT_NULL)
                {
                    thread_precedence_policy_data_t policy;
                    mach_msg_type_number_t count = THREAD_PRECEDENCE_POLICY_COUNT;
                    boolean_t get_default = FALSE;

                    if (thread_policy_get( heat_game_port, THREAD_PRECEDENCE_POLICY,
                                           (thread_policy_t)&policy, &count, &get_default ) == KERN_SUCCESS &&
                        (get_default || policy.importance < HEAT_GAME_PRIO_IMPORTANCE))
                        drop = TRUE;
                }
#endif
                if (drop)
                {
                    /* Leave wineserver's ABOVE_NORMAL importance (5) untouched. Only mark the
                     * entry when target_tid was resolved above, so an inferred drop cannot
                     * permanently exclude the game thread. */
                    heat_game_prio_clear_target_locked( &old_port );
                }
                else
                {
                    heat_game_prio_apply_locked( FALSE );
                }
            }
            else
            {
                if (has_base_prio && base_priority >= HEAT_BASE_PRIO_HIGHEST && target_tid == heat_game_tid)
                {
                    heat_game_boosted = FALSE;
                    heat_game_saved_imp = HEAT_GAME_PRIO_IMPORTANCE;
                }
                heat_game_prio_apply_locked( FALSE );
            }
        }
    }
    heat_game_prio_target_tid = 0;
    heat_game_prio_locked = FALSE;
    server_leave_uninterrupted_section( &heat_game_prio_mutex, sigset );
#ifdef __APPLE__
    if (old_port != MACH_PORT_NULL) mach_port_deallocate( mach_task_self(), old_port );
#endif
}

void heat_game_prio_end( NTSTATUS status, sigset_t *sigset )
{
    heat_game_prio_finish( status, sigset, 0, 0, FALSE );
}

void heat_game_prio_base_end( NTSTATUS status, sigset_t *sigset, HANDLE handle, LONG base_priority )
{
    heat_game_prio_finish( status, sigset, handle, base_priority, TRUE );
}

void heat_game_prio_init_done(void)
{
    sigset_t sigset;

    server_enter_uninterrupted_section( &heat_game_prio_mutex, &sigset );
    heat_game_prio_locked = TRUE;
    if (heat_game_tid) heat_game_prio_apply_locked( FALSE );
    heat_game_prio_locked = FALSE;
    server_leave_uninterrupted_section( &heat_game_prio_mutex, &sigset );
}

void heat_game_prio_abort(void)
{
    if (!heat_game_prio_locked) return;
    heat_game_prio_target_tid = 0;
    heat_game_prio_locked = FALSE;
    mutex_unlock( &heat_game_prio_mutex );
}

static unsigned int heat_port_row( unsigned int port )
{
    unsigned int i, rows = __atomic_load_n( &heat_nrows, __ATOMIC_RELAXED );

    for (i = 0; i < rows && i < HEAT_ROWS; i++)
        if (__atomic_load_n( &heat_rows[i].port, __ATOMIC_ACQUIRE ) == port) return i;
    return HEAT_ROWS;
}

static void heat_game_prio_retarget(void)
{
#ifdef __APPLE__
    static struct
    {
        int                entry;
        struct thread_data *data;
        unsigned long long gen, utid, cpu;
        DWORD              tid;
        mach_port_t        port;
        unsigned int       row;
        int                imp;
        unsigned char      alive, named, imp_ok;
    } seen[HEAT_GAME_THREADS];
    mach_port_t old_port = MACH_PORT_NULL;
    unsigned int n = 0, i;
    int cur_idx = -1, best_idx = -1, best_other_idx = -1, pick = -1;
    unsigned long long cur_d = 0, best_d = 0, best_other_d = 0;
    BOOL cur_seen = FALSE, cur_producer = FALSE;
    unsigned long long most = 0, producer_cpu = 0;
    int producer = -1;

    pthread_mutex_lock( &heat_game_list_mutex );
    for (i = 0; i < heat_game_high; i++)
    {
        struct heat_game_thread *e = &heat_game_threads[i];
        mach_port_t port;

        if (!e->data || !e->thread) continue;
        if (!e->utid && (pthread_threadid_np( e->thread, &e->utid ) || !e->utid)) continue;
        port = pthread_mach_thread_np( e->thread );
        if (port == MACH_PORT_NULL ||
            mach_port_mod_refs( mach_task_self(), port, MACH_PORT_RIGHT_SEND, 1 ) != KERN_SUCCESS)
            continue;
        seen[n].entry = (int)i;
        seen[n].data = e->data;
        seen[n].gen = e->gen;
        seen[n].utid = e->utid;
        seen[n].tid = e->tid;
        seen[n].port = port;
        seen[n].alive = 0;
        seen[n].named = 0;
        seen[n].imp = 0;
        seen[n].imp_ok = 0;
        n++;
    }
    pthread_mutex_unlock( &heat_game_list_mutex );

    /* Query CPU time, pthread name and Mach precedence without holding any mutex. */
    for (i = 0; i < n; i++)
    {
        struct proc_threadinfo pti;
        thread_precedence_policy_data_t prec;
        mach_msg_type_number_t pcount = THREAD_PRECEDENCE_POLICY_COUNT;
        boolean_t get_default = FALSE;

        if (proc_pidinfo( getpid(), PROC_PIDTHREADID64INFO, seen[i].utid, &pti, sizeof(pti) ) != sizeof(pti))
            continue;
        seen[i].alive = 1;
        if (heat_mode & HEAT_COUNT) seen[i].row = heat_port_row( seen[i].port );
        seen[i].cpu = pti.pth_user_time + pti.pth_system_time;
        seen[i].named = pti.pth_name[0] != 0;
        if (thread_policy_get( seen[i].port, THREAD_PRECEDENCE_POLICY, (thread_policy_t)&prec,
                               &pcount, &get_default ) == KERN_SUCCESS)
        {
            seen[i].imp = get_default ? 0 : prec.importance;
            seen[i].imp_ok = 1;
        }
    }

    pthread_mutex_lock( &heat_game_prio_mutex );
    pthread_mutex_lock( &heat_game_list_mutex );
    for (i = 0; i < n; i++)
    {
        struct heat_game_thread *e = &heat_game_threads[seen[i].entry];
        unsigned long long d;
        BOOL is_cur, eligible;

        if (!seen[i].alive || e->data != seen[i].data || e->gen != seen[i].gen) continue;
        d = seen[i].cpu >= e->cpu ? seen[i].cpu - e->cpu : 0;
        e->cpu = seen[i].cpu;

        is_cur = (seen[i].entry == heat_game_entry);
        if (is_cur) cur_seen = TRUE;

        eligible = !seen[i].named;
        if (eligible && e->has_base_prio && e->base_prio == HEAT_BASE_PRIO_ABOVE_NORMAL && !e->is_main)
            eligible = FALSE;
        if (!heat_game_prio_boost)
        {
            struct heat_row *row;
            unsigned long long releases, delta;

            if (seen[i].row == HEAT_ROWS) continue;
            row = &heat_rows[seen[i].row];
            releases = __atomic_load_n( &row->c[HC_RELEASE], __ATOMIC_RELAXED );
            delta = releases - row->sampled_releases;
            row->sampled_releases = releases;
            if (!e->is_main && seen[i].imp_ok && seen[i].imp == 5) eligible = FALSE;
            if (eligible && delta && (delta > most || (delta == most && d > producer_cpu)))
            {
                producer = i;
                most = delta;
                producer_cpu = d;
            }
            if (is_cur && releases) cur_producer = TRUE;
        }
        else if (!is_cur && !e->is_main && seen[i].imp_ok && seen[i].imp > 0)
            eligible = FALSE;

        if (!eligible) continue;
        if (is_cur)
        {
            cur_idx = (int)i;
            cur_d = d;
        }
        else if (d > 0 && (best_other_idx == -1 || d > best_other_d))
        {
            best_other_idx = (int)i;
            best_other_d = d;
        }
        if (d > 0 && (best_idx == -1 || d > best_d))
        {
            best_idx = (int)i;
            best_d = d;
        }
    }

    if (heat_game_entry != -1 && cur_idx == -1)
    {
        if (heat_game_prio_boost && cur_seen) heat_game_prio_restore_locked();
        heat_game_prio_clear_target_locked( &old_port );
    }

    if (producer != -1)
    {
        if (producer != cur_idx) pick = producer;
    }
    else if (heat_game_entry == -1)
    {
        pick = best_idx;
    }
    else if (!cur_producer && best_other_idx != -1 && best_other_d >= HEAT_GAME_PRIO_SWITCH_NS && best_other_d / 2 > cur_d)
    {
        if (heat_game_prio_boost) heat_game_prio_restore_locked();
        heat_game_prio_clear_target_locked( &old_port );
        pick = best_other_idx;
    }
    else if (heat_game_prio_boost && cur_idx != -1 && seen[cur_idx].imp_ok && seen[cur_idx].imp < HEAT_GAME_PRIO_IMPORTANCE)
    {
        heat_game_prio_apply_locked( FALSE );
    }

    if (pick != -1)
    {
        __atomic_store_n( &heat_game_tid, seen[pick].tid, __ATOMIC_RELEASE );
        heat_game_entry = seen[pick].entry;
        if (heat_game_prio_boost)
        {
            heat_game_port = seen[pick].port;
            if (heat_game_prio_apply_locked( TRUE ) == KERN_SUCCESS)
            {
                seen[pick].port = MACH_PORT_NULL;  /* transferred to heat_game_port */
            }
            else
            {
                heat_game_port = MACH_PORT_NULL;
                __atomic_store_n( &heat_game_tid, 0, __ATOMIC_RELEASE );
                heat_game_entry = -1;
                heat_game_boosted = FALSE;
                heat_game_saved_imp = 0;
            }
        }
    }
    if ((heat_mode & HEAT_COUNT) && !heat_game_name[0] && heat_game_entry != -1)
    {
        unsigned int row = seen[pick != -1 ? pick : cur_idx].row;
        unsigned long long old = __atomic_load_n( &heat_selection, __ATOMIC_RELAXED );

        if (row == HEAT_ROWS) __atomic_store_n( &heat_selection, 0, __ATOMIC_RELEASE );
        else if (!old || (unsigned int)old != row)
            __atomic_store_n( &heat_selection, (unsigned long long)++heat_epoch << 32 | row, __ATOMIC_RELEASE );
    }
    pthread_mutex_unlock( &heat_game_list_mutex );
    pthread_mutex_unlock( &heat_game_prio_mutex );

    if (old_port != MACH_PORT_NULL) mach_port_deallocate( mach_task_self(), old_port );
    for (i = 0; i < n; i++)
        if (seen[i].port != MACH_PORT_NULL) mach_port_deallocate( mach_task_self(), seen[i].port );
#endif
}

static void *heat_game_prio_watcher( void *arg )
{
    unsigned int ticks = 0;

    while (!process_exiting)
    {
        unsigned int ms = !ticks ? 50 :
                          (ticks < 10 || !__atomic_load_n( &heat_game_tid, __ATOMIC_ACQUIRE )) ? 150 : 500;
        struct timespec period = { ms / 1000, (ms % 1000) * 1000000 };

        nanosleep( &period, NULL );
        if (process_exiting) break;
        heat_game_prio_retarget();
        ticks++;
    }
    return NULL;
}

static BOOL heat_game_prio_init(void)
{
    struct thread_data *data = get_thread_data();
    sigset_t all, old;
    pthread_t thread;
    int ret;

    heat_main_tid = data->tid;
    heat_game_threads[0].data = data;
    heat_game_threads[0].thread = pthread_self();
    heat_game_threads[0].gen = ++heat_game_gen;
    heat_game_threads[0].utid = 0;
    heat_game_threads[0].cpu = 0;
    heat_game_threads[0].tid = data->tid;
    heat_game_threads[0].base_prio = 0;
    heat_game_threads[0].is_main = 1;
    heat_game_threads[0].has_base_prio = 0;
    heat_game_high = 1;

    /* Not a Wine thread: no signal of Wine's may land on it. */
    sigfillset( &all );
    pthread_sigmask( SIG_SETMASK, &all, &old );
    if (!(ret = pthread_create( &thread, NULL, heat_game_prio_watcher, NULL ))) pthread_detach( thread );
    pthread_sigmask( SIG_SETMASK, &old, NULL );
    return !ret;
}

struct heat_row *heat_rows;
unsigned int heat_nrows;
__thread struct heat_row *heat_self;
mach_timebase_info_data_t heat_timebase;
struct heat_fex_clock heat_fex_started;  /* jdrly/gw2-on-mac#156 */
ULONG_PTR heat_code_lo, heat_code_hi;    /* jdrly/gw2-on-mac#365 */

struct heat_row *heat_row_new(void)
{
    struct thread_data *data = get_thread_data();
    unsigned int i;

    if ((i = __atomic_fetch_add( &heat_nrows, 1, __ATOMIC_RELAXED )) >= HEAT_ROWS) return NULL;
    heat_self = &heat_rows[i];
    __atomic_store_n( &heat_self->start, (ULONG_PTR)data->start, __ATOMIC_RELAXED );
    __atomic_store_n( &heat_self->tid, data->tid, __ATOMIC_RELAXED );
    /* jdrly/gw2-on-mac#365: a Mach trap, safe in a signal handler too */
    __atomic_store_n( &heat_self->port, mach_thread_self(), __ATOMIC_RELEASE );
    return heat_self;
}

/* the thread's CPU time into its row's HT_CPU_USER and HT_CPU_SYS, which only the dumper writes.
 * A thread that ended keeps what it had at the dump before (jdrly/gw2-on-mac#365). */
static void heat_cpu_read( struct heat_row *row )
{
    unsigned int port = __atomic_load_n( &row->port, __ATOMIC_RELAXED );
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    thread_basic_info_data_t info;

    if (heat_mode & HEAT_COUNT_PRIO)
    {
#ifdef __APPLE__
        thread_precedence_policy_data_t prec;
        mach_msg_type_number_t pcount = THREAD_PRECEDENCE_POLICY_COUNT;
        boolean_t get_default = FALSE;
        kern_return_t kr;

        if (port && (kr = thread_policy_get( port, THREAD_PRECEDENCE_POLICY,
                                             (thread_policy_t)&prec, &pcount, &get_default )) == KERN_SUCCESS)
        {
            row->prio = prec.importance;
            row->prio_ok = 1;
            row->prio_err = 0;
        }
        else
        {
            row->prio_ok = 0;
            row->prio_err = port ? kr : KERN_INVALID_ARGUMENT;
        }
#else
        row->prio_ok = 0;
        row->prio_err = -1;
#endif
    }
    if (!port || thread_info( port, THREAD_BASIC_INFO, (thread_info_t)&info, &count ) != KERN_SUCCESS) return;
    __atomic_store_n( &row->t[HT_CPU_USER], info.user_time.seconds * 1000000000ull + info.user_time.microseconds * 1000ull,
                      __ATOMIC_RELAXED );
    __atomic_store_n( &row->t[HT_CPU_SYS], info.system_time.seconds * 1000000000ull + info.system_time.microseconds * 1000ull,
                      __ATOMIC_RELAXED );
}

/***********************************************************************
 *  call sites (WINE_HEAT_COUNT=1, jdrly/gw2-on-mac#365, #483)
 *
 * The site of a lock sleep or an alert's wake call is the first two return addresses on the PE
 * stack, from the syscall frame's sp up, that point into the image's executable sections and follow
 * an x86-64 near call instruction (E8 rel32 or FF /2): the immediate return address and the next
 * valid one above it (0 when there is none), so locks taken through a small helper are told apart
 * by the helper's caller. Words that fail the call check (leftover code pointers in intermediate
 * frames) are skipped. Each valid pair is packed into one 64-bit key of two 32-bit image RVAs so
 * slot insertion stays one atomic CAS, and is counted in the process table and, when the thread is
 * the active game thread, in the game-thread table as well. Only calls outside the emulator have a
 * site.
 */
#define HEAT_CODE_SECS  32    /* executable sections of the main exe */
#define HEAT_SITE_BITS  11    /* 2048 site pairs of a kind, open addressing */
#define HEAT_SITES      (1u << HEAT_SITE_BITS)
#define HEAT_SITE_TOP   16    /* the log's lines of a kind */
#define HEAT_SITE_WORDS 512   /* the most words of stack a scan reads */

struct heat_code_sec
{
    ULONG_PTR lo;
    ULONG_PTR hi;
};

static ULONG_PTR heat_code_base;
static struct heat_code_sec heat_code_secs[HEAT_CODE_SECS];
static unsigned int heat_code_nsecs;

enum heat_site_kind
{
    HEAT_SITE_LOCK,
    HEAT_SITE_WAKE,
    HEAT_SITE_GAME_LOCK,
    HEAT_SITE_GAME_WAKE,
    HEAT_SITE_KINDS
};

struct heat_site
{
    ULONG64            key;  /* low 32 bits: first RVA (nonzero); high 32 bits: caller RVA (0 if none); 0: free */
    unsigned long long n;
};

static struct heat_site heat_sites[HEAT_SITE_KINDS][HEAT_SITES];

/* outside the x86 emulator: NtWaitForAlertByThreadId's test of the thread's CPU area */
static BOOL heat_in_guest(void)
{
#ifdef __aarch64__
    struct thread_data *data = get_thread_data();
    CHPE_V2_CPU_AREA_INFO *cpu = data && data->teb ? data->teb->ChpeV2CpuAreaInfo : NULL;

    return !cpu || (!cpu->InSimulation && !cpu->InSyscallCallback);
#else
    return TRUE;
#endif
}

/* TRUE when the bytes immediately before <p> (within <avail> bytes of section start) decode as an
 * x86-64 near call instruction: E8 rel32 (5 bytes), or FF /2 with ModRM, optional SIB and
 * displacement (2, 3, 4, 6 or 7 bytes from the 0xff opcode; any REX or legacy prefix sits before
 * 0xff and does not change those bytes). (jdrly/gw2-on-mac#483) */
static BOOL heat_is_call_bytes( const unsigned char *p, size_t avail )
{
    static const unsigned char ff_lens[] = { 2, 3, 4, 6, 7 };
    unsigned int k;

    if (avail >= 5 && p[-5] == 0xe8) return TRUE;
    for (k = 0; k < sizeof(ff_lens); k++)
    {
        unsigned int len = ff_lens[k], need = 2;
        unsigned char modrm, mod, rm;

        if (avail < len) break;
        if (p[-(int)len] != 0xff) continue;
        modrm = p[-(int)len + 1];
        if ((modrm & 0x38) != 0x10) continue;  /* /2 only */
        mod = modrm >> 6;
        rm = modrm & 7;
        if (mod != 3)
        {
            if (rm == 4)  /* SIB follows */
            {
                if (len < 3) continue;
                need = 3;
                if (mod == 0)
                {
                    if ((p[-(int)len + 2] & 7) == 5) need += 4;
                }
                else if (mod == 1) need += 1;
                else need += 4;
            }
            else
            {
                if (mod == 0)
                {
                    if (rm == 5) need += 4;  /* [rip + disp32] */
                }
                else if (mod == 1) need += 1;
                else need += 4;
            }
        }
        if (need == len) return TRUE;
    }
    return FALSE;
}

/* TRUE when <addr> lies inside an executable section of the main exe right after a call */
static BOOL heat_is_call( ULONG_PTR addr )
{
    unsigned int i;

    if (addr <= heat_code_lo || addr >= heat_code_hi) return FALSE;
    for (i = 0; i < heat_code_nsecs; i++)
    {
        if (addr > heat_code_secs[i].lo && addr < heat_code_secs[i].hi)
            return heat_is_call_bytes( (const unsigned char *)addr, (size_t)(addr - heat_code_secs[i].lo) );
    }
    return FALSE;
}

/***********************************************************************
 *  call sites in the program's DLLs (WINE_HEAT_PROF_GAME)
 *
 * A site's 32 bits are an RVA of the image, whose top bit is 0, or HEAT_DLL_BIT, the DLL's index in
 * heat_dlls and an RVA of its first 64 MB. An entry never changes once heat_ndlls counts it, but for
 * live, so a site keeps its DLL when that is unloaded. All reads of a DLL's memory go through the
 * kernel, since the program may unload it at any time.
 */
#define HEAT_DLLS     32
#define HEAT_DLL_BIT  0x80000000u
#define HEAT_DLL_RVA  26  /* bits */

struct heat_dll
{
    ULONG_PTR    base;
    unsigned int size;
    unsigned int lo, hi;    /* the RVAs its executable sections span */
    unsigned int live;      /* still loaded at the last dump */
    char         name[64];
};

static struct heat_dll heat_dlls[HEAT_DLLS];
static unsigned int heat_ndlls;

static BOOL heat_read( void *dst, ULONG_PTR src, size_t size )
{
#ifdef __APPLE__
    mach_vm_size_t got = 0;

    return src && mach_vm_read_overwrite( mach_task_self(), src, size, (mach_vm_address_t)(ULONG_PTR)dst, &got ) == KERN_SUCCESS &&
           got == size;
#else
    return FALSE;
#endif
}

/* the site of <addr> when it lies in one of the DLLs right after a call, or 0 */
static unsigned int heat_dll_site( ULONG_PTR addr )
{
    unsigned int i, n = __atomic_load_n( &heat_ndlls, __ATOMIC_ACQUIRE );
    unsigned char code[7];

    for (i = 0; i < n; i++)
    {
        const struct heat_dll *dll = &heat_dlls[i];

        if (addr < dll->base + dll->lo + sizeof(code) || addr >= dll->base + dll->hi) continue;
        if (!__atomic_load_n( &dll->live, __ATOMIC_RELAXED )) continue;
        if (!heat_read( code, addr - sizeof(code), sizeof(code) )) return 0;
        if (!heat_is_call_bytes( code + sizeof(code), sizeof(code) )) return 0;
        return HEAT_DLL_BIT | i << HEAT_DLL_RVA | (unsigned int)(addr - dll->base);
    }
    return 0;
}

static ULONG_PTR heat_site_addr( unsigned int site )
{
    if (!(site & HEAT_DLL_BIT)) return heat_code_base + site;
    return heat_dlls[(site & ~HEAT_DLL_BIT) >> HEAT_DLL_RVA].base + (site & ((1u << HEAT_DLL_RVA) - 1));
}

/* the RVAs <dll>'s executable sections span, FALSE if I can't tell or it has none */
static BOOL heat_dll_code( struct heat_dll *dll )
{
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    IMAGE_SECTION_HEADER sec;
    ULONG_PTR at;
    unsigned int i, end;

    if (!heat_read( &dos, dll->base, sizeof(dos) ) || dos.e_magic != IMAGE_DOS_SIGNATURE) return FALSE;
    at = dll->base + dos.e_lfanew;
    if (!heat_read( &nt, at, sizeof(nt) ) || nt.Signature != IMAGE_NT_SIGNATURE) return FALSE;
    at += offsetof( IMAGE_NT_HEADERS64, OptionalHeader ) + nt.FileHeader.SizeOfOptionalHeader;
    dll->lo = dll->hi = 0;
    for (i = 0; i < nt.FileHeader.NumberOfSections; i++, at += sizeof(sec))
    {
        if (!heat_read( &sec, at, sizeof(sec) )) return FALSE;
        if (!(sec.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        end = min( sec.VirtualAddress + sec.Misc.VirtualSize, min( dll->size, 1u << HEAT_DLL_RVA ) );
        if (sec.VirtualAddress >= end) continue;
        if (!dll->hi || sec.VirtualAddress < dll->lo) dll->lo = sec.VirtualAddress;
        if (end > dll->hi) dll->hi = end;
    }
    return dll->hi != 0;
}

/* Under heat_dump_mutex: the DLLs loaded now. PE code changes the loader's list under a lock of its
 * own, so a walk that finds the list broken ends there. */
static void heat_dlls_find(void)
{
    BOOL seen[HEAT_DLLS] = { FALSE };
    LDR_DATA_TABLE_ENTRY m;
    PEB_LDR_DATA *ldr;
    LIST_ENTRY link;
    ULONG_PTR head, e;
    unsigned int n, i, k, len;

    if (!heat_read( &ldr, (ULONG_PTR)&peb->LdrData, sizeof(ldr) ) || !ldr) return;
    head = (ULONG_PTR)&ldr->InLoadOrderModuleList;
    if (!heat_read( &link, head, sizeof(link) )) return;
    for (n = 0, e = (ULONG_PTR)link.Flink; e != head && n < 4096; n++, e = (ULONG_PTR)m.InLoadOrderLinks.Flink)
    {
        struct heat_dll dll = { 0 };
        WCHAR path[260];
        char pathA[260];

        if (!heat_read( &m, e, offsetof(LDR_DATA_TABLE_ENTRY, Flags) )) return;
        len = min( m.FullDllName.Length / sizeof(WCHAR), ARRAY_SIZE(path) - 1 );
        if (!len || m.DllBase == peb->ImageBaseAddress) continue;
        if (!heat_read( path, (ULONG_PTR)m.FullDllName.Buffer, len * sizeof(WCHAR) )) continue;
        for (i = k = 0; i < len; i++)
        {
            pathA[i] = path[i] > ' ' && path[i] < 0x7f ? path[i] : '?';
            if (path[i] == '\\') k = i + 1;
        }
        pathA[len] = 0;
        if (len > 11 && !strncasecmp( pathA + 1, ":\\windows\\", 10 )) continue;
        dll.base = (ULONG_PTR)m.DllBase;
        dll.size = m.SizeOfImage;
        dll.live = 1;
        snprintf( dll.name, sizeof(dll.name), "%s", pathA + k );
        for (i = 0; i < heat_ndlls; i++)
            if (heat_dlls[i].base == dll.base && heat_dlls[i].size == dll.size && !strcmp( heat_dlls[i].name, dll.name )) break;
        if (i == HEAT_DLLS) continue;
        if (i == heat_ndlls)
        {
            if (!heat_dll_code( &dll )) continue;
            heat_dlls[i] = dll;
            __atomic_store_n( &heat_ndlls, i + 1, __ATOMIC_RELEASE );
        }
        seen[i] = TRUE;
    }
    for (i = 0; i < heat_ndlls; i++) __atomic_store_n( &heat_dlls[i].live, seen[i], __ATOMIC_RELAXED );
}

static int heat_dlls_print( char *buf, size_t size )
{
    unsigned int i;
    int len = 0;

    for (i = 0; i < heat_ndlls && len < size; i++)
        len += snprintf( buf + len, size - len, "site_module %#lx %#x %s\n", (unsigned long)heat_dlls[i].base,
                         heat_dlls[i].size, heat_dlls[i].name );
    return len < size ? len : size - 1;
}

static void heat_site_add( struct heat_site *table, ULONG64 key, unsigned int h, unsigned int epoch )
{
    ULONG64 seen;
    unsigned int i;

    for (i = 0; i < 32; i++)
    {
        struct heat_site *e = &table[(h + i) & (HEAT_SITES - 1)];

        if (!(seen = __atomic_load_n( &e->key, __ATOMIC_ACQUIRE )))
            __atomic_compare_exchange_n( &e->key, &seen, key, FALSE, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE );
        /* seen stays 0 when this thread took the slot */
        if (!seen || seen == key)
        {
            unsigned long long old, next;

            if (!epoch)
            {
                __atomic_fetch_add( &e->n, 1, __ATOMIC_RELEASE );
                return;
            }
            old = __atomic_load_n( &e->n, __ATOMIC_RELAXED );
            do
            {
                if ((old >> 40) > epoch) return;
                next = (old >> 40) == epoch ? old + 1 : ((unsigned long long)epoch << 40) | 1;
            } while (!__atomic_compare_exchange_n( &e->n, &old, next, FALSE, __ATOMIC_RELEASE, __ATOMIC_RELAXED ));
            return;
        }
    }
}

static __thread unsigned int heat_site_seen[2];
static __thread unsigned int heat_site_skip[2];

/* counts this thread's site of <kind> (HEAT_SITE_LOCK or HEAT_SITE_WAKE); touches no errno */
static void heat_site( enum heat_site_kind kind )
{
    struct thread_data *data;
    const ULONG_PTR *sp, *top;
    const ULONG64 *frame;
    ULONG64 key, x, selection;
    unsigned int i, h, site, addr = 0, caller = 0;

    if (!(heat_mode & HEAT_COUNT_DETAIL))
    {
        if (heat_site_seen[kind] < 64)
        {
            heat_site_seen[kind]++;
        }
        else
        {
            unsigned int skip = heat_site_skip[kind];
            if (skip)
            {
                heat_site_skip[kind] = skip - 1;
                return;
            }
            heat_site_skip[kind] = 30;  /* 1 in 31 after first 64: prime stride avoids aliasing */
        }
    }
    data = get_thread_data();

    if (!heat_code_nsecs || !data || !data->teb || !(frame = (const ULONG64 *)get_syscall_frame( data ))) return;
    sp = (const ULONG_PTR *)((frame[HEAT_SYSCALL_SP] + 7) & ~7ull);
    top = data->teb->Tib.StackBase;
    if (sp < (const ULONG_PTR *)data->teb->Tib.StackLimit || sp >= top) return;
    for (i = 0; i < HEAT_SITE_WORDS && sp < top; i++, sp++)
    {
        if (heat_is_call( *sp )) site = *sp - heat_code_base;
        else if (!__atomic_load_n( &heat_ndlls, __ATOMIC_RELAXED ) || !(site = heat_dll_site( *sp ))) continue;
        if (!addr) addr = site;
        else { caller = site; break; }
    }
    if (!addr) return;
    key = addr | (ULONG64)caller << 32;
    x = key;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    h = (unsigned int)((x ^ (x >> 31)) >> (64 - HEAT_SITE_BITS));
    heat_site_add( heat_sites[kind], key, h, 0 );
    selection = __atomic_load_n( &heat_selection, __ATOMIC_ACQUIRE );
    if (selection && heat_self == &heat_rows[(unsigned int)selection])
        heat_site_add( heat_sites[kind == HEAT_SITE_LOCK ? HEAT_SITE_GAME_LOCK : HEAT_SITE_GAME_WAKE],
                       key, h, selection >> 32 );
}

/* the HEAT_SITE_TOP busiest sites of each kind, a line each: "<kind> <addr> <caller> <n>" */
static int heat_sites_print( char *buf, size_t size, unsigned int epoch )
{
    static const char * const names[HEAT_SITE_KINDS] = { "lock_site", "wake_site", "game_lock_site", "game_wake_site" };
    static unsigned long long n[HEAT_SITES];  /* under heat_dump_mutex */
    unsigned int kind, i, k, best;
    int len = 0;

    for (kind = 0; kind < HEAT_SITE_KINDS; kind++)
    {
        for (i = 0; i < HEAT_SITES; i++)
        {
            n[i] = __atomic_load_n( &heat_sites[kind][i].n, __ATOMIC_ACQUIRE );
            if (kind >= HEAT_SITE_GAME_LOCK)
                n[i] = (n[i] >> 40) == epoch ? n[i] & ((1ull << 40) - 1) : 0;
        }
        for (k = 0; k < HEAT_SITE_TOP && len < size; k++)
        {
            ULONG64 key;
            unsigned long long addr, caller;

            for (best = HEAT_SITES, i = 0; i < HEAT_SITES; i++) if (n[i] && (best == HEAT_SITES || n[i] > n[best])) best = i;
            if (best == HEAT_SITES) break;
            key = __atomic_load_n( &heat_sites[kind][best].key, __ATOMIC_RELAXED );
            addr = heat_site_addr( key );
            caller = (key >> 32) ? heat_site_addr( key >> 32 ) : 0;
            len += snprintf( buf + len, size - len, "%s %#llx %#llx %llu\n", names[kind], addr, caller, n[best] );
            n[best] = 0;
        }
    }
    return len < size ? len : size - 1;
}

/* the image's executable sections, read once by heat_init(): the main exe is mapped by then */
static void heat_code_find(void)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)peb->ImageBaseAddress;
    const IMAGE_NT_HEADERS64 *nt;
    const IMAGE_SECTION_HEADER *sec;
    ULONG_PTR base = (ULONG_PTR)dos, lo = 0, hi = 0, img_end, s, e;
    unsigned int i, n = 0;

    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return;
    img_end = base + nt->OptionalHeader.SizeOfImage;
    sec = IMAGE_FIRST_SECTION( nt );
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++)
    {
        ULONG size;

        if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (!size || sec[i].VirtualAddress >= nt->OptionalHeader.SizeOfImage) continue;
        s = base + sec[i].VirtualAddress;
        e = s + size;
        if (e < s || e > img_end) e = img_end;
        if (s >= e) continue;
        if (n < HEAT_CODE_SECS)
        {
            heat_code_secs[n].lo = s;
            heat_code_secs[n].hi = e;
            n++;
        }
        if (!hi || s < lo) lo = s;
        if (e > hi) hi = e;
    }
    heat_code_base = base;
    heat_code_nsecs = n;
    heat_code_lo = lo;
    heat_code_hi = hi;
}
static char heat_log_path[1024];
static char heat_log_tmp[sizeof(heat_log_path) + 4];  /* heat_log_path and .tmp */
static char heat_exe[256];
static unsigned long long heat_started;
static unsigned int heat_dump_ms = 5000;  /* WINE_HEAT_DUMP_MS: the dumper's period */

/* a sleep of <d> ns: counted as <c>, timed in <t>, and in the bucket of its length among the five
 * from <first> (under 5 us, 20 us, 100 us, 1 ms, and longer) */
static void heat_slept_for( struct heat_row *row, enum heat_counter c, enum heat_counter first, enum heat_timer t,
                            unsigned long long d )
{
    unsigned int bucket;

    if (d < 5000) bucket = 0;
    else if (d < 20000) bucket = 1;
    else if (d < 100000) bucket = 2;
    else if (d < 1000000) bucket = 3;
    else bucket = 4;
    heat_bump( &row->c[c], 1 );
    heat_bump( &row->c[first + bucket], 1 );
    heat_bump( &row->t[t], d );
}

/* a sleep that began at <start>, as heat_slept_for() */
static void heat_slept( enum heat_counter c, enum heat_counter first, enum heat_timer t, unsigned long long start )
{
    struct heat_row *row = heat_row();
    unsigned long long d = heat_now() - start;

    if (row) heat_slept_for( row, c, first, t, d );
}

void heat_yield_done( unsigned long long start )
{
    heat_slept( HC_YIELD, HC_YIELD_5US, HT_YIELD, start );
}

/***********************************************************************
 *  sleeps and wakes (WINE_HEAT_COUNT=1, jdrly/gw2-on-mac#99)
 *
 * Each call site reads the clock through heat_start(), which is 0 without counting, and calls
 * one of these only when it isn't.
 */

/* jdrly/gw2-on-mac#365: this thread's NtWaitForAlertByThreadId call has counted its guest sleep */
static __thread BOOL heat_lock_counted;

/* NtWaitForAlertByThreadId's futex_wait returned. Keeps errno. */
void heat_lock_slept( unsigned long long start )
{
    struct heat_row *row = heat_row();
    unsigned long long d = heat_now() - start;

    if (!row) return;
    heat_slept_for( row, HC_LOCK_SLEEP, HC_LOCK_5US, HT_LOCK, d );
    /* jdrly/gw2-on-mac#365: outside the emulator, once a call, with the first sleep's length and
     * site. A call sleeps again after EINTR; that sleep adds only its time. */
    if (!heat_in_guest()) return;
    if (heat_lock_counted)
    {
        heat_bump( &row->t[HT_LOCK_GUEST], d );
        return;
    }
    heat_lock_counted = TRUE;
    heat_slept_for( row, HC_LOCK_SLEEP_GUEST, HC_LOCK_GUEST_5US, HT_LOCK_GUEST, d );
    heat_site( HEAT_SITE_LOCK );
}

/* NtWaitForAlertByThreadId was called (jdrly/gw2-on-mac#365) */
void heat_lock_called(void)
{
    heat_lock_counted = FALSE;
    if (heat_in_guest()) heat_add( HC_LOCK_WAIT );
}

/* NtAlertThreadByThreadId's wake call returned, <error> ENOENT when no thread slept on the alert
 * (jdrly/gw2-on-mac#365) */
void heat_alert_woke( int error, unsigned long long start )
{
    struct heat_row *row = heat_row();

    if (!row) return;
    heat_bump( &row->c[HC_ALERT], 1 );
    heat_bump( &row->c[HC_ALERT_WAKE], 1 );
    heat_bump( &row->t[HT_ALERT], heat_now() - start );
    if (error == ENOENT) heat_bump( &row->c[HC_ALERT_WAKE_NONE], 1 );
    heat_bump( &row->producer[!error ? HP_alert_woke : error == ENOENT ? HP_alert_empty : HP_alert_error], 1 );
    if (heat_in_guest()) heat_site( HEAT_SITE_WAKE );
}

/* msync_wait_single's or msync_wait_multiple's ulock_wait returned */
void heat_wait_slept( unsigned long long start )
{
    heat_slept( HC_WAIT_SLEEP, HC_WAIT_5US, HT_WAIT, start );
}

static void heat_gap_record( struct heat_row *row, unsigned int slot, unsigned long long now,
                             enum heat_producer_field field, BOOL first )
{
    static const unsigned int limits[] = {2000, 5000, 10000, 20000, 50000, 100000, 500000};
    struct heat_gap *gap = &row->gaps[field == HP_wake_gap][slot % 32];
    unsigned long long prev;
    unsigned int i, tag;

    tag = __atomic_exchange_n( &gap->slot, ~0u, __ATOMIC_ACQUIRE );
    if (tag == ~0u) return;
    prev = gap->time;
    gap->time = now;
    __atomic_store_n( &gap->slot, slot + 1, __ATOMIC_RELEASE );
    if (!first || tag != slot + 1 || now < prev) return;
    for (i = 0; i < ARRAY_SIZE(limits) && now - prev > limits[i]; i++) ;
    heat_bump( &row->producer[field + i], 1 );
}

void heat_sem_release( unsigned int slot, ULONG count, ULONG prior, int multi, unsigned int refs )
{
    struct heat_row *row = heat_row();

    if (!row) return;
    heat_bump( &row->c[HC_RELEASE], 1 );
    if (!(heat_mode & HEAT_COUNT_DETAIL)) return;
    heat_gap_record( row, slot, heat_now(), HP_release_gap, TRUE );
    heat_bump( &row->producer[count == 1 ? HP_n_one : HP_n_many], 1 );
    heat_bump( &row->producer[HP_credits], count );
    heat_bump( &row->producer[prior ? HP_prior_positive : HP_prior_zero], 1 );
    heat_bump( &row->producer[!multi ? HP_multi_zero : multi == 1 ? HP_multi_one : HP_multi_many], 1 );
    heat_bump( &row->producer[refs == 1 ? HP_ref_one : refs == 2 ? HP_ref_two : HP_ref_other], 1 );
}

void heat_sem_woke( unsigned int slot, BOOL first, BOOL one, int remaining, int ret, unsigned long long start )
{
    unsigned long long elapsed = heat_now() - start;
    struct heat_row *row = heat_row();

    if (!row) return;
    if (one || ret == -ENOENT) heat_bump( &row->c[ret == -ENOENT ? HC_WAKE_NONE : HC_WAKE_ONE], 1 );
    heat_bump( &row->t[HT_WAKE], elapsed );
    if (!(heat_mode & HEAT_COUNT_DETAIL)) return;
    heat_gap_record( row, slot, start, HP_wake_gap, first );
    heat_bump( &row->producer[first ? HP_first : HP_later], 1 );
    heat_bump( &row->producer[first ? HP_first_ns : HP_later_ns], elapsed );
    if (!remaining) heat_bump( &row->producer[HP_would_skip_zero], 1 );
    heat_bump( &row->producer[ret == -ENOENT ? HP_wake_none : ret < 0 ? HP_wake_error :
                              one ? HP_wake_one : HP_wake_all], 1 );
}

/* signal_all's wake-all call returned: on an event or not, and whether it found a waiter */
void heat_wake_done( BOOL event, BOOL found, unsigned long long start )
{
    struct heat_row *row = heat_row();

    if (!row) return;
    if (event) heat_bump( &row->c[found ? HC_EVENT_WAKE : HC_EVENT_WAKE_NONE], 1 );
    else if (!found) heat_bump( &row->c[HC_WAKE_NONE], 1 );
    heat_bump( &row->t[HT_WAKE], heat_now() - start );
}

/* time without a count of its own */
void heat_add_time( enum heat_timer t, unsigned long long start )
{
    struct heat_row *row = heat_row();
    if (row) heat_bump( &row->t[t], heat_now() - start );
}

void heat_wait_counted( const LARGE_INTEGER *timeout )
{
    struct heat_row *row = heat_row();

    if (!row) return;
    heat_bump( &row->c[HC_WAIT], 1 );
    if (timeout && !timeout->QuadPart) heat_bump( &row->c[HC_WAIT_POLL], 1 );
    else if (timeout && timeout->QuadPart != TIMEOUT_INFINITE) heat_bump( &row->c[HC_WAIT_TIMED], 1 );
}

/* Only the row's own thread writes its name, a byte at a time, so the dumper reads no torn byte;
 * a dump during a rename may print a mix of the two names. */
void heat_named( const char *name )
{
    struct heat_row *row = heat_row();
    unsigned int i;

    if (!row) return;
    for (i = 0; i < sizeof(row->name) - 1 && name[i]; i++) __atomic_store_n( &row->name[i], name[i], __ATOMIC_RELAXED );
    __atomic_store_n( &row->name[i], 0, __ATOMIC_RELAXED );
    /* WINE_HEAT_PROF_GAME: this is the game thread now, and heat_game_prio_retarget() picks none */
    if (heat_game_name[0] && !strcmp( name, heat_game_name ))
    {
        unsigned long long old = __atomic_load_n( &heat_selection, __ATOMIC_RELAXED );

        if (!old || (unsigned int)old != row - heat_rows)
            __atomic_store_n( &heat_selection, (unsigned long long)__atomic_add_fetch( &heat_epoch, 1, __ATOMIC_RELAXED ) << 32 |
                              (row - heat_rows), __ATOMIC_RELEASE );
    }
}

/* <row>'s name as one word of the log: _ for a space or a control character, - for no name */
static void heat_row_name( const struct heat_row *row, char *out )
{
    unsigned int i;
    char c;

    for (i = 0; i < sizeof(row->name) - 1 && (c = __atomic_load_n( &row->name[i], __ATOMIC_RELAXED )); i++)
        out[i] = (unsigned char)c <= ' ' || c == 0x7f ? '_' : c;
    if (!i) out[i++] = '-';
    out[i] = 0;
}

static int heat_print_row( char *buf, size_t size, const unsigned long long *c, const unsigned long long *t )
{
    int i, len = 0;

    for (i = 0; i < HC_NB && len < size; i++)
        len += snprintf( buf + len, size - len, " %s %llu", heat_counter_names[i], c[i] );
    for (i = 0; i < HT_NB && len < size; i++)
        len += snprintf( buf + len, size - len, " %s %.3f", heat_timer_names[i], t[i] / 1e6 );
    return len < size ? len : size - 1;
}

/* the whole file again: a header, the totals, then one line per thread */
static void heat_dump( const char *game_line, unsigned int epoch )
{
    static char buf[1 << 20];
    unsigned long long total_c[HC_NB] = {0}, total_t[HT_NB] = {0}, c[HC_NB], t[HT_NB];
    unsigned int i, j, n = __atomic_load_n( &heat_nrows, __ATOMIC_RELAXED );
    char name[sizeof(heat_rows->name)], game_prio[64] = "";
    int len, fd;
    BOOL ok;

    if (n > HEAT_ROWS) n = HEAT_ROWS;
    if (heat_mode & HEAT_GAME_PRIO)
    {
        /* Read before heat_cpu_read() so a freshly promoted tid is already at its new importance
         * when its row runs thread_policy_get(); a handoff between the two reads can still show
         * the restored importance for one dump. */
        DWORD gtid;
        int imp, err;

        heat_game_prio_read( &gtid, &imp, &err );
        if (!gtid && !err) snprintf( game_prio, sizeof(game_prio), " game_prio none" );
        else if (!err) snprintf( game_prio, sizeof(game_prio), " game_prio %d tid %04x", imp, (unsigned int)gtid );
        else if (gtid) snprintf( game_prio, sizeof(game_prio), " game_prio err=%d tid %04x", err, (unsigned int)gtid );
        else snprintf( game_prio, sizeof(game_prio), " game_prio err=%d", err );
    }
    for (i = 0; i < n; i++)
    {
        heat_cpu_read( &heat_rows[i] );  /* jdrly/gw2-on-mac#365 */
        for (j = 0; j < HC_NB; j++) total_c[j] += __atomic_load_n( &heat_rows[i].c[j], __ATOMIC_RELAXED );
        for (j = 0; j < HT_NB; j++) total_t[j] += __atomic_load_n( &heat_rows[i].t[j], __ATOMIC_RELAXED );
    }
    len = snprintf( buf, sizeof(buf), "heat pid %d exe %s mode%s%s%s%s%s%s%s%s%s%s%s seconds %.1f threads %u%s\n%s",
                    getpid(), heat_exe,
                    (heat_mode & (HEAT_COUNT_PRIO | HEAT_COUNT_DETAIL)) == (HEAT_COUNT_PRIO | HEAT_COUNT_DETAIL) ? " count,prio,detail" :
                    heat_mode & HEAT_COUNT_PRIO ? " count,prio" :
                    heat_mode & HEAT_COUNT_DETAIL ? " count,detail" :
                    heat_mode & HEAT_COUNT ? " count" : "",
                    heat_mode & HEAT_WAKE_ONE ? " one" : "", heat_mode & HEAT_WAKE_SKIP ? " skip" : "",
                    heat_mode & HEAT_WAKE_EVC ? " eventcount" : "",
                    heat_mode & HEAT_EVPOOL_MASK ? " evpool,mask" : heat_mode & HEAT_EVPOOL ? " evpool" : "",
                    heat_mode & HEAT_PROF ? " prof" : "",
                    heat_mode & HEAT_GAME_PRIO ? " game_prio" : "",
                    heat_mode & HEAT_APFLG ? " apflg" : "",
                    heat_mode & HEAT_ALERT_PARK ? " alert_park" : "",
                    heat_mode & HEAT_SEM_ONE_SPIN ? " sem_one_spin" : "",
                    heat_mode & HEAT_SPIN_ISB ? " spin_isb" : "",
                    (heat_now() - heat_started) / 1e9, n, game_prio, heat_spin_line );
    /* jdrly/gw2-on-mac#43: FEX's counters of the game thread, when FEX keeps them */
    if (heat_mode & HEAT_PROF) len += heat_prof_fex_stats( buf + len, sizeof(buf) - len );
    if (heat_mode & HEAT_COUNT)
    {
        len += snprintf( buf + len, sizeof(buf) - len, "total" );
        len += heat_print_row( buf + len, sizeof(buf) - len, total_c, total_t );
        len += snprintf( buf + len, sizeof(buf) - len, "\n" );
        /* jdrly/gw2-on-mac#365: before the threads, whose lines can fill the buffer */
        len += snprintf( buf + len, sizeof(buf) - len, "%s", game_line );
        len += heat_dlls_print( buf + len, sizeof(buf) - len );
        len += heat_sites_print( buf + len, sizeof(buf) - len, epoch );
    }
    for (i = 0; i < n && len < sizeof(buf) - 1; i++)
    {
        for (j = 0; j < HC_NB; j++) c[j] = __atomic_load_n( &heat_rows[i].c[j], __ATOMIC_RELAXED );
        for (j = 0; j < HT_NB; j++) t[j] = __atomic_load_n( &heat_rows[i].t[j], __ATOMIC_RELAXED );
        len += snprintf( buf + len, sizeof(buf) - len, "thread %04x",
                         __atomic_load_n( &heat_rows[i].tid, __ATOMIC_RELAXED ) );
        if (len < sizeof(buf) - 1) len += heat_print_row( buf + len, sizeof(buf) - len, c, t );
        /* jdrly/gw2-on-mac#99: last, so that a reader of name and value pairs reads them as two more.
         * jdrly/gw2-on-mac#368: spin before them; jdrly/gw2-on-mac#453: Mach importance with count,prio. */
        heat_row_name( &heat_rows[i], name );
        if (len < sizeof(buf) - 1)
        {
            char prio_str[32] = "";
            if (heat_mode & HEAT_COUNT_PRIO)
            {
                if (heat_rows[i].prio_ok) snprintf( prio_str, sizeof(prio_str), " prio %d", heat_rows[i].prio );
                else snprintf( prio_str, sizeof(prio_str), " prio err=%d", heat_rows[i].prio_err );
            }
            len += snprintf( buf + len, sizeof(buf) - len, " spin %u%s start %#llx name %s\n",
                             __atomic_load_n( &heat_rows[i].spin, __ATOMIC_RELAXED ), prio_str,
                             (unsigned long long)__atomic_load_n( &heat_rows[i].start, __ATOMIC_RELAXED ), name );
        }
    }
    if (len > sizeof(buf) - 1) len = sizeof(buf) - 1;
    /* jdrly/gw2-on-mac#222: a reader sees the last whole file or this one, never one cut short. On
     * an error the old file stays and the counting goes on. */
    if ((fd = open( heat_log_tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644 )) == -1) return;
    ok = write( fd, buf, len ) == len;
    if (close( fd )) ok = FALSE;
    if (!ok || rename( heat_log_tmp, heat_log_path )) unlink( heat_log_tmp );
}

/* the server requests' log (heatreq.c has the rules). heat_req_dump() is here since
 * heat_dump_locked() inlines it. */
static char heat_req_path[1024];
static BOOL heat_req_fex;                    /* FEX_PROFILESTATS=1 (jdrly/gw2-on-mac#111) */

/* Under heat_dump_mutex. The game thread's block, then those of the two other threads with the
 * most server time since the last dump (jdrly/gw2-on-mac#99), then the workers row
 * (jdrly/gw2-on-mac#365), in one write. */
static void heat_req_dump( const char *game_line, unsigned int game )
{
    static char buf[4 * 8192];
    unsigned long long server, d, most[2] = {0};
    unsigned int i, rows = __atomic_load_n( &heat_nrows, __ATOMIC_RELAXED ), busy[2];
    double now = (heat_now() - heat_started) / 1e9;
    const unsigned char *fex = NULL;
    size_t fex_size = 0;
    int len, fd;

    if (rows > HEAT_ROWS) rows = HEAT_ROWS;
    if (!rows) return;
    busy[0] = busy[1] = rows;
    for (i = 0; i < rows; i++)
    {
        server = __atomic_load_n( &heat_rows[i].t[HT_SERVER], __ATOMIC_RELAXED );
        d = server - heat_reqs_prev[i].server;
        heat_reqs_prev[i].server = server;
        if (i == game || !d) continue;
        if (d > most[0])
        {
            busy[1] = busy[0];
            most[1] = most[0];
            busy[0] = i;
            most[0] = d;
        }
        else if (d > most[1])
        {
            busy[1] = i;
            most[1] = d;
        }
    }

    /* jdrly/gw2-on-mac#111: no fex line while FEX hasn't made its stats object, or makes none */
    if (heat_req_fex) fex = heat_prof_fex_map( &fex_size );
    len = snprintf( buf, sizeof(buf), "%s", game_line );
    len += heat_req_block( buf + len, sizeof(buf) - len, game, now, fex, fex_size );
    for (i = 0; i < 2 && busy[i] < rows; i++)
        len += heat_req_block( buf + len, sizeof(buf) - len, busy[i], now, fex, fex_size );
    if (fex) munmap( (void *)fex, fex_size );
    len += heat_req_workers( buf + len, sizeof(buf) - len, rows, game, now );

    if ((fd = open( heat_req_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644 )) == -1) return;
    write( fd, buf, len );
    close( fd );
}

static pthread_mutex_t heat_dump_mutex = PTHREAD_MUTEX_INITIALIZER;

static void heat_dump_locked(void)
{
    unsigned long long selection;
    char game_line[64] = "";

    pthread_mutex_lock( &heat_dump_mutex );
    if ((heat_mode & HEAT_COUNT) && heat_game_name[0]) heat_dlls_find();
    selection = __atomic_load_n( &heat_selection, __ATOMIC_ACQUIRE );
    if (heat_mode & HEAT_COUNT)
        snprintf( game_line, sizeof(game_line), "game tid %04x epoch %u\n",
                  __atomic_load_n( &heat_rows[(unsigned int)selection].tid, __ATOMIC_RELAXED ),
                  (unsigned int)(selection >> 32) );
    heat_dump( game_line, selection >> 32 );
    if (heat_mode & HEAT_COUNT) heat_req_dump( game_line, (unsigned int)selection );
    pthread_mutex_unlock( &heat_dump_mutex );
}

static void *heat_dumper( void *arg )
{
    for (;;)
    {
        struct timespec period = { heat_dump_ms / 1000, (heat_dump_ms % 1000) * 1000000 };

        nanosleep( &period, NULL );
        heat_dump_locked();
    }
    return NULL;
}

/***********************************************************************
 *  WINE_HEAT_SPIN (heatspin.c has the rules)
 */
static const char * const heat_spin_names[HEAT_SPIN_KINDS] = { "lock", "event", "sem" };

/* "<kind>=<us>[:all|:game|:not=<p>]...", the kinds separated by commas. A kind with a time out of
 * range or a word it doesn't know stays off. Returns the HEAT_SPIN_* bits of the kinds on. */
static unsigned int heat_spin_parse( const char *spec )
{
    char buf[256], *item, *save = NULL, *p, *end;
    unsigned int mode = 0, kind, not;
    size_t n;
    long us, prio;
    BOOL ok, half;

    snprintf( buf, sizeof(buf), "%s", spec );
    for (item = strtok_r( buf, ",", &save ); item; item = strtok_r( NULL, ",", &save ))
    {
        if (!(p = strchr( item, '=' ))) continue;
        *p++ = 0;
        if (!strcmp( item, "wlock" ))
        {
            us = strtol( p, &end, 10 );
            if (end == p || *end || us < 1 || us > 1000) continue;
            heat_spin_wlock_ns = (unsigned long long)us * 1000;
            mode |= HEAT_SPIN_LOCK;
            continue;
        }
        for (kind = 0; kind < HEAT_SPIN_KINDS; kind++) if (!strcmp( item, heat_spin_names[kind] )) break;
        if (kind == HEAT_SPIN_KINDS) continue;
        us = strtol( p, &end, 10 );
        if (end == p || us < 1 || us > 1000) continue;
        not = 0;
        half = FALSE;
        ok = TRUE;
        for (p = end; ok && *p; p += n)
        {
            if (*p++ != ':') { ok = FALSE; break; }
            n = strcspn( p, ":" );
            if (n == 3 && !strncmp( p, "all", 3 )) not = 0, half = FALSE;
            else if (n == 4 && !strncmp( p, "game", 4 )) not |= HEAT_PRIORITY_BIT( 1 );
            /* jdrly/gw2-on-mac#368 */
            else if (n == 16 && !strncmp( p, "game+halfworkers", 16 )) not |= HEAT_PRIORITY_BIT( 1 ), half = TRUE;
            else if (n > 4 && !strncmp( p, "not=", 4 ) && (prio = strtol( p + 4, &end, 10 )) >= -15 &&
                     prio <= 15 && end == p + n)
                not |= HEAT_PRIORITY_BIT( prio );
            else ok = FALSE;
        }
        if (!ok) continue;
        heat_spin_ns[kind] = us * 1000;
        heat_spin_not[kind] = not;
        heat_spin_half = (heat_spin_half & ~(1u << kind)) | (half ? 1u << kind : 0);
        mode |= HEAT_SPIN_LOCK << kind;
    }
    return mode;
}

/* the log's line: each kind's time and the priorities it leaves out */
static void heat_spin_describe( unsigned int mode )
{
    size_t len = snprintf( heat_spin_line, sizeof(heat_spin_line), "spin" );
    unsigned int kind;
    int prio;

    for (kind = 0; kind < HEAT_SPIN_KINDS && len < sizeof(heat_spin_line); kind++)
    {
        if (!(mode & (HEAT_SPIN_LOCK << kind)) || !heat_spin_ns[kind])
        {
            len += snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, " %s=off", heat_spin_names[kind] );
        }
        else
        {
            len += snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, " %s=%lluus",
                             heat_spin_names[kind], heat_spin_ns[kind] / 1000 );
            if (!heat_spin_not[kind] && len < sizeof(heat_spin_line))
                len += snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, ":all" );
            for (prio = -15; prio <= 15 && len < sizeof(heat_spin_line); prio++)
                if (heat_spin_not[kind] & HEAT_PRIORITY_BIT( prio ))
                    len += snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, ":not=%d", prio );
            if ((heat_spin_half & (1u << kind)) && len < sizeof(heat_spin_line))  /* jdrly/gw2-on-mac#368 */
                len += snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, "+halfworkers" );
        }
        if (kind == HEAT_SPIN_KIND_LOCK && heat_spin_wlock_ns && len < sizeof(heat_spin_line))
            len += snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, " wlock=%lluus",
                             heat_spin_wlock_ns / 1000 );
    }
    if (len < sizeof(heat_spin_line))
        snprintf( heat_spin_line + len, sizeof(heat_spin_line) - len, " pause %u\n", heat_spin_pause );
    else
        heat_spin_line[sizeof(heat_spin_line) - 2] = '\n';
}

BOOL heat_hide_avx(void)
{
    const char *value = getenv( "WINE_HEAT_NO_AVX" );

    return value && !strcmp( value, "1" );
}

/***********************************************************************
 *  heat_init
 *
 * Called once, from start_main_thread() right after load_compatdb(), while this is the only
 * thread.
 */
static BOOL heat_is_exe( const char *want )
{
    const UNICODE_STRING *path = &peb->ProcessParameters->ImagePathName;
    unsigned int len = path->Length / sizeof(WCHAR), start = len, i;

    while (start && path->Buffer[start - 1] != '\\' && path->Buffer[start - 1] != '/') start--;
    for (i = 0; start + i < len; i++)
    {
        WCHAR c = path->Buffer[start + i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (!want[i] || c != (want[i] >= 'A' && want[i] <= 'Z' ? want[i] + 'a' - 'A' : want[i])) return FALSE;
    }
    return !want[i];
}

static void *heat_map( size_t size )
{
    void *ptr = mmap( NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0 );
    return ptr == MAP_FAILED ? NULL : ptr;
}

static unsigned int heat_count_parse( const char *value )
{
    unsigned int mode = 0;
    const char *p;

    if (!value || !*value) return 0;
    for (p = value; *p;)
    {
        size_t n = strcspn( p, "," );
        if (n == 1 && *p == '1') mode |= HEAT_COUNT;
        else if (n == 6 && !strncmp( p, "detail", 6 )) mode |= HEAT_COUNT | HEAT_COUNT_DETAIL;
        else if (n == 4 && !strncmp( p, "prio", 4 )) mode |= HEAT_COUNT_PRIO;
        else return 0;
        p += n;
        if (*p == ',')
        {
            p++;
            if (!*p) return 0;
        }
    }
    return (mode & HEAT_COUNT) ? mode : 0;
}

void heat_init(void)
{
    const char *count = getenv( "WINE_HEAT_COUNT" ), *wake = getenv( "WINE_HEAT_WAKE" );
    const char *evpool = getenv( "WINE_HEAT_EVPOOL" );
    const char *exe = getenv( "WINE_HEAT_EXE" ), *dir = getenv( "WINE_HEAT_LOG" ), *p;
    unsigned int mode = 0;
    BOOL hitch;
    sigset_t all, old;
    pthread_t thread;

    mode |= heat_count_parse( count );
    for (p = wake; p && *p; p += strcspn( p, "," ), p += (*p == ','))
    {
        size_t n = strcspn( p, "," );
        if (n == 3 && !strncmp( p, "one", 3 )) mode |= HEAT_WAKE_ONE;
        else if (n == 4 && !strncmp( p, "skip", 4 )) mode |= HEAT_WAKE_SKIP;
        else if (n == 10 && !strncmp( p, "eventcount", 10 )) mode |= HEAT_WAKE_SKIP | HEAT_WAKE_EVC;
    }
    if (evpool && !strcmp( evpool, "1" )) mode |= HEAT_EVPOOL;
    else if (evpool && !strcmp( evpool, "1,mask" )) mode |= HEAT_EVPOOL | HEAT_EVPOOL_MASK;
    /* jdrly/gw2-on-mac#45 */
    if ((p = getenv( "WINE_HEAT_SPIN" ))) mode |= heat_spin_parse( p );
    if ((p = getenv( "WINE_HEAT_SEM_ONE_SPIN" )) && (heat_sem_one_ns = heat_sem_one_parse( p )))
        mode = (mode & ~HEAT_SPIN_SEM) | HEAT_SEM_ONE_SPIN;
    if ((p = getenv( "WINE_HEAT_SPIN_PAUSE" )) && *p)
    {
        char *end;
        unsigned long n = strtoul( p, &end, 10 );
        if (!*end && n <= 1000000) heat_spin_pause = n;
    }
    /* for the tests, which would otherwise wait 5 s for each dump (jdrly/gw2-on-mac#222) */
    if ((p = getenv( "WINE_HEAT_DUMP_MS" )) && *p)
    {
        char *end;
        unsigned long n = strtoul( p, &end, 10 );
        if (!*end && n >= 100 && n <= 60000) heat_dump_ms = n;
    }
    /* jdrly/gw2-on-mac#43 */
    if ((p = getenv( "WINE_HEAT_PROF" )) && !strcmp( p, "1" )) mode |= HEAT_PROF;
    if ((hitch = (p = getenv( "WINE_HEAT_PROF_HITCH" )) && !strcmp( p, "1" ))) mode |= HEAT_PROF;
    /* jdrly/gw2-on-mac#453 */
    if ((p = getenv( "WINE_HEAT_GAME_PRIO" )) && !strcmp( p, "1" )) mode |= HEAT_GAME_PRIO;
    /* jdrly/gw2-on-mac#463 */
    if ((p = getenv( "WINE_HEAT_APFLG" )) && !strcmp( p, "1" )) mode |= HEAT_APFLG;
    if ((p = getenv( "WINE_HEAT_ALERT_PARK" )) && !strcmp( p, "1" )) mode |= HEAT_ALERT_PARK;
    if (!mode) return;
    if (!exe || !*exe) exe = "Gw2-64.exe";
    if (!peb || !peb->ProcessParameters || !heat_is_exe( exe )) return;

    /* a longer name than a thread can have names none */
    if ((mode & (HEAT_COUNT | HEAT_PROF)) && (p = getenv( "WINE_HEAT_PROF_GAME" )) && strlen( p ) < sizeof(heat_game_name))
        strcpy( heat_game_name, p );
    if (!(heat_handles = heat_map( HEAT_HANDLES ))) return;
    if ((mode & HEAT_WAKE_SKIP) && !(heat_waiters = heat_map( HEAT_SLOTS * sizeof(int) )))
        mode &= ~(HEAT_WAKE_SKIP | HEAT_WAKE_EVC);
    if ((mode & HEAT_WAKE_EVC) && !(heat_evc = heat_map( HEAT_EVC_SLOTS * sizeof(*heat_evc) )))
        mode &= ~HEAT_WAKE_EVC;
    if ((mode & HEAT_COUNT) && !(heat_rows = heat_map( HEAT_ROWS * sizeof(*heat_rows) )))
        mode &= ~(HEAT_COUNT | HEAT_COUNT_PRIO | HEAT_COUNT_DETAIL);
    if ((mode & HEAT_EVPOOL) && !(heat_pools = heat_map( 2 * sizeof(*heat_pools) )))
        mode &= ~(HEAT_EVPOOL | HEAT_EVPOOL_MASK);
    if (mode & (HEAT_EVPOOL | HEAT_SEM_ONE_SPIN)) mach_timebase_info( &heat_timebase );  /* heat_now() */
    /* jdrly/gw2-on-mac#60: the rows' requests, then the dumper's copy of them */
    if ((mode & HEAT_COUNT) && !(heat_reqs = heat_map( 2 * HEAT_ROWS * sizeof(*heat_reqs) )))
        mode &= ~(HEAT_COUNT | HEAT_COUNT_PRIO | HEAT_COUNT_DETAIL);
    if (mode & HEAT_COUNT)
    {
        heat_reqs_prev = heat_reqs + HEAT_ROWS;
        snprintf( heat_req_path, sizeof(heat_req_path), "%s/heat-requests-%d.log", dir && *dir ? dir : "/tmp", getpid() );
        /* jdrly/gw2-on-mac#111: FEX's own switch, which a rule's env= sets for FEX and this file alike */
        heat_req_fex = (p = getenv( "FEX_PROFILESTATS" )) && !strcmp( p, "1" );
    }
    /* jdrly/gw2-on-mac#365, #468: executable sections of the main exe, for call sites and game_prio */
    if (mode & (HEAT_COUNT | HEAT_GAME_PRIO)) heat_code_find();
    if (mode & (HEAT_COUNT | HEAT_PROF))
    {
        mach_timebase_info( &heat_timebase );
        heat_started = heat_now();
        heat_fex_clock_read( &heat_fex_started );
        snprintf( heat_exe, sizeof(heat_exe), "%s", exe );
        snprintf( heat_log_path, sizeof(heat_log_path), "%s/heat-%d.log", dir && *dir ? dir : "/tmp", getpid() );
        snprintf( heat_log_tmp, sizeof(heat_log_tmp), "%s.tmp", heat_log_path );
    }
    /* jdrly/gw2-on-mac#45: a spin reads the clock whether or not it counts */
    if (mode & HEAT_SPIN_ANY)
    {
        mach_timebase_info( &heat_timebase );
        heat_spin_describe( mode );
    }
#ifdef __aarch64__
    if ((mode & (HEAT_SPIN_ANY | HEAT_SEM_ONE_SPIN)) &&
        (p = getenv( "WINE_HEAT_SPIN_ISB" )) && !strcmp( p, "1" ))
    {
        unsigned int kind, freq = heat_counter_freq();  /* jdrly/gw2-on-mac#550: not Mach's timebase */
        if (freq)
        {
            for (kind = 0; kind < HEAT_SPIN_KINDS; kind++)
                heat_spin_ticks_budget[kind] = heat_ns_to_ticks( heat_spin_ns[kind], freq );
            heat_spin_wlock_ticks = heat_ns_to_ticks( heat_spin_wlock_ns, freq );
            heat_sem_one_ticks = heat_ns_to_ticks( heat_sem_one_ns, freq );
            heat_sem_warm_span = heat_ns_to_ticks( HEAT_SEM_WARM_NS, freq );
            heat_sem_back_span = heat_ns_to_ticks( HEAT_SEM_BACK_NS, freq );
            heat_sem_rest_span = heat_ns_to_ticks( HEAT_SEM_REST_NS, freq );
            mode |= HEAT_SPIN_ISB;
        }
    }
#endif
    /* jdrly/gw2-on-mac#43: the sampler's thread; its handler comes once FEX is loaded and checked */
    if ((mode & HEAT_PROF) && !heat_prof_init( dir && *dir ? dir : "/tmp", hitch )) mode &= ~HEAT_PROF;
    /* jdrly/gw2-on-mac#453, #468, #483: watcher thread that finds the active game thread
     * (for game_lock_site/game_wake_site under HEAT_COUNT, and Mach promotion under HEAT_GAME_PRIO) */
    heat_game_prio_boost = !!(mode & HEAT_GAME_PRIO);
    if ((mode & (HEAT_COUNT | HEAT_GAME_PRIO)) && !heat_game_prio_init())
    {
        heat_game_prio_boost = FALSE;
        mode &= ~HEAT_GAME_PRIO;
    }
    heat_mode = mode;
    /* the dumper prints the counters, and with the sampler FEX's counters */
    if (mode & (HEAT_COUNT | HEAT_PROF))
    {
        /* the dumper isn't a Wine thread: no signal of Wine's may land on it */
        sigfillset( &all );
        pthread_sigmask( SIG_SETMASK, &all, &old );
        if (!pthread_create( &thread, NULL, heat_dumper, NULL )) pthread_detach( thread );
        pthread_sigmask( SIG_SETMASK, &old, NULL );
        atexit( heat_dump_locked );
    }
}
