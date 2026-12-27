/*
 * GW2 on Mac: counters and the semaphore wake policy for one process (WINE_HEAT_*), heat.c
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

#ifndef __NTDLL_UNIX_HEAT_H
#define __NTDLL_UNIX_HEAT_H

/* The bits of heat_mode, by number in one enum: a change that adds a switch adds its line at the
 * end, so two changes that each add one conflict in git instead of both taking the same value, as
 * two #defines of 0x10 once did. */
enum heat_mode_bit
{
    HEAT_BIT_COUNT,        /* 0x1    WINE_HEAT_COUNT=1 */
    HEAT_BIT_WAKE_ONE,     /* 0x2    WINE_HEAT_WAKE=one */
    HEAT_BIT_WAKE_SKIP,    /* 0x4    WINE_HEAT_WAKE=skip */
    HEAT_BIT_EVPOOL,       /* 0x8    WINE_HEAT_EVPOOL=1, jdrly/gw2-on-mac#42 */
    HEAT_BIT_EVPOOL_MASK,  /* 0x10   WINE_HEAT_EVPOOL=1,mask, jdrly/gw2-on-mac#42 */
    HEAT_BIT_SPIN_LOCK,    /* 0x20   WINE_HEAT_SPIN=lock=<us>, jdrly/gw2-on-mac#45 */
    HEAT_BIT_SPIN_EVENT,   /* 0x40   WINE_HEAT_SPIN=event=<us> */
    HEAT_BIT_SPIN_SEM,     /* 0x80   WINE_HEAT_SPIN=sem=<us> */
    HEAT_BIT_PROF,         /* 0x100  WINE_HEAT_PROF=1, jdrly/gw2-on-mac#43 */
    HEAT_BIT_GAME_PRIO,    /* 0x200  WINE_HEAT_GAME_PRIO=1, jdrly/gw2-on-mac#453 */
    HEAT_BIT_COUNT_PRIO,   /* 0x400  WINE_HEAT_COUNT=1,prio, jdrly/gw2-on-mac#453 */
    HEAT_BIT_APFLG,        /* 0x800  WINE_HEAT_APFLG=1, jdrly/gw2-on-mac#463 */
    HEAT_BIT_ALERT_PARK,
    HEAT_BIT_SEM_ONE_SPIN,
    HEAT_BIT_SPIN_ISB,
    HEAT_BIT_COUNT_DETAIL,
    HEAT_BIT_WAKE_EVC,     /* WINE_HEAT_WAKE=eventcount */
    HEAT_BITS
};
C_ASSERT( HEAT_BITS <= 32 );  /* heat_mode is an unsigned int */

#define HEAT_SEM_ONE_SPIN (1u << HEAT_BIT_SEM_ONE_SPIN)
/* jdrly/gw2-on-mac#519, #550: heatsem.h has the rules */
#define HEAT_SEM_WARM_NS 250000u   /* two takes of a slot at most this far apart make it warm */
#define HEAT_SEM_BACK_NS 100000u   /* a thread spins only this soon after its last take */
#define HEAT_SEM_REST_NS 1000000u  /* a bucket's rest after a miss */
extern unsigned int heat_sem_one_ns;
extern unsigned long long heat_sem_one_ticks;
/* the three in the spin clock's unit: ns, or cntvct_el0 ticks with WINE_HEAT_SPIN_ISB */
extern unsigned long long heat_sem_warm_span, heat_sem_back_span, heat_sem_rest_span;
extern unsigned int heat_sem_one_parse( const char *value );

#define HEAT_ALERT_PARK  (1u << HEAT_BIT_ALERT_PARK)
extern void heat_alert_reset( DWORD tid );

#define HEAT_COUNT        (1u << HEAT_BIT_COUNT)
#define HEAT_COUNT_DETAIL (1u << HEAT_BIT_COUNT_DETAIL)
#define HEAT_WAKE_ONE    (1u << HEAT_BIT_WAKE_ONE)
#define HEAT_WAKE_SKIP   (1u << HEAT_BIT_WAKE_SKIP)
#define HEAT_WAKE_EVC    (1u << HEAT_BIT_WAKE_EVC)  /* never without HEAT_WAKE_SKIP; heatevc.h has the rules */
#define HEAT_EVC_SLOTS   (1u << 22)  /* msync slots up to 4M */
extern unsigned int *heat_evc;

/* jdrly/gw2-on-mac#42 */
#define HEAT_EVPOOL      (1u << HEAT_BIT_EVPOOL)
#define HEAT_EVPOOL_MASK (1u << HEAT_BIT_EVPOOL_MASK)

/* jdrly/gw2-on-mac#45 */
#define HEAT_SPIN_ISB   (1u << HEAT_BIT_SPIN_ISB)
#define HEAT_SPIN_LOCK  (1u << HEAT_BIT_SPIN_LOCK)
#define HEAT_SPIN_EVENT (1u << HEAT_BIT_SPIN_EVENT)
#define HEAT_SPIN_SEM   (1u << HEAT_BIT_SPIN_SEM)
#define HEAT_SPIN_ANY   (HEAT_SPIN_LOCK | HEAT_SPIN_EVENT | HEAT_SPIN_SEM)

/* jdrly/gw2-on-mac#43 */
#define HEAT_PROF       (1u << HEAT_BIT_PROF)  /* heatprof.c */

/* jdrly/gw2-on-mac#453 */
#define HEAT_GAME_PRIO  (1u << HEAT_BIT_GAME_PRIO)
#define HEAT_COUNT_PRIO (1u << HEAT_BIT_COUNT_PRIO)

/* jdrly/gw2-on-mac#463 */
#define HEAT_APFLG      (1u << HEAT_BIT_APFLG)
#define HEAT_CPSR_APFLG 0x0c000000u  /* Apple hardware PF and AF, NZCV bits 26 and 27 */

/* The counters and the timers, each as one list: C(<enum name without its prefix>, <the name in
 * the log>). The enum and the names (heat_private.h) both come from it, so they can't fall out of
 * step. A new one goes at the end of its group. */
#define HEAT_COUNTERS(C) \
    C(RELEASE, release) /* semaphore releases */ \
    C(WAKE_SKIPPED, wake_skipped) /* releases of a semaphore only this process holds, with no waiter here: no wake call */ \
    C(WAKE_ONE, wake_one) /* wake-one calls of WINE_HEAT_WAKE=one that woke a thread */ \
    C(WAKE_NONE, wake_none) /* wake calls on a semaphore or mutex that found no waiter (events: HC_EVENT_WAKE_NONE) */ \
    C(WOKEN, woken) /* single waits woken */ \
    C(SPURIOUS, spurious) /* ... that found nothing to take and slept again */ \
    C(EVENT_CREATE, event_create) /* NtCreateEvent */ \
    C(EVENT_CLOSE, event_close) /* NtClose of a handle NtCreateEvent made */ \
    C(CLOSE, close) /* NtClose, of any object */ \
    C(SERVER, server) /* server calls, with HT_SERVER */ \
    C(LOCK_SLEEP, lock_sleep) /* sleeps in NtWaitForAlertByThreadId: contended locks, WaitOnAddress */ \
    C(QPC, qpc) /* NtQueryPerformanceCounter */ \
    C(YIELD, yield) /* NtYieldExecution, with HT_YIELD and by how long the yield took: */ \
    C(YIELD_5US, yield_5us) C(YIELD_20US, yield_20us) C(YIELD_100US, yield_100us) C(YIELD_1MS, yield_1ms) C(YIELD_LONG, yield_long) \
    /* jdrly/gw2-on-mac#44 */ \
    C(UNREG, unreg) /* multiple-object waits that unregistered after finding an object signaled */ \
    /* WINE_HEAT_EVPOOL */ \
    C(EVPOOL_HIT, evpool_hit) /* NtCreateEvent served by the pool */ \
    C(EVPOOL_PUT, evpool_put) /* NtClose that parked the handle */ \
    C(EVPOOL_EVICTED, evpool_evicted) /* parked handles closed for real because the pool was full */ \
    C(EVPOOL_FORGOTTEN, evpool_forgotten) /* handles that stopped being eligible: duplicated, handed to the server... */ \
    C(EVPOOL_BUSY, evpool_busy) /* parked handles a thread still used when their turn came: closed for real */ \
    C(EVPOOL_DOUBLE_CLOSE, evpool_double_close) /* a close or a duplicate of a parked handle: STATUS_INVALID_HANDLE */ \
    /* jdrly/gw2-on-mac#45, a spin ends in a hit when what it waits for came while it spun */ \
    C(LSPIN_HIT, lspin_hit) C(LSPIN_MISS, lspin_miss) /* WINE_HEAT_SPIN=lock */ \
    C(ESPIN_HIT, espin_hit) C(ESPIN_MISS, espin_miss) /* WINE_HEAT_SPIN=event */ \
    C(SSPIN_HIT, sspin_hit) C(SSPIN_MISS, sspin_miss) /* WINE_HEAT_SPIN=sem */ \
    C(SPIN_OFF, spin_off) /* waits that didn't spin: the thread's spins of that kind missed 4 times in a row */ \
    C(SPIN_SCOPED, spin_scoped) /* waits that didn't spin: the scope leaves out the thread's priority */ \
    /* jdrly/gw2-on-mac#99 */ \
    C(WAIT_SLEEP, wait_sleep) /* sleeps in msync_wait_single and msync_wait_multiple, with HT_WAIT */ \
    C(ALERT, alert) /* NtAlertThreadByThreadId */ \
    C(ALERT_WAKE, alert_wake) /* ... that made the wake call, with HT_ALERT */ \
    C(LOCK_5US, lock_5us) C(LOCK_20US, lock_20us) C(LOCK_100US, lock_100us) C(LOCK_1MS, lock_1ms) C(LOCK_LONG, lock_long) /* lock sleeps by length */ \
    C(WAIT_5US, wait_5us) C(WAIT_20US, wait_20us) C(WAIT_100US, wait_100us) C(WAIT_1MS, wait_1ms) C(WAIT_LONG, wait_long) /* wait sleeps by length */ \
    C(EVENT_SET, event_set) /* msync_set_event_obj */ \
    C(EVENT_WAKE, event_wake) /* wake calls on an event, a set's or a pulse's, that woke a thread */ \
    C(EVENT_WAKE_NONE, event_wake_none) /* ... that found none */ \
    C(WAIT, wait) /* msync_wait_objs */ \
    C(WAIT_TIMED, wait_timed) /* ... with a timeout that is neither infinite nor zero */ \
    C(WAIT_POLL, wait_poll) /* ... with a zero timeout */ \
    /* jdrly/gw2-on-mac#249 */ \
    C(WAKE_SHARED, wake_shared) /* releases the skip refused: msync counts another holder of the semaphore */ \
    /* jdrly/gw2-on-mac#365 */ \
    C(LOCK_WAIT, lock_wait) /* NtWaitForAlertByThreadId calls outside the emulator */ \
    C(ALERT_WAKE_NONE, alert_wake_none) /* alert wake calls that returned ENOENT: no thread waited */ \
    C(LOCK_SLEEP_GUEST, lock_sleep_guest) /* LOCK_WAIT calls that slept, with HT_LOCK_GUEST, and by their first sleep's length: */ \
    C(LOCK_GUEST_5US, lock_guest_5us) C(LOCK_GUEST_20US, lock_guest_20us) C(LOCK_GUEST_100US, lock_guest_100us) \
    C(LOCK_GUEST_1MS, lock_guest_1ms) C(LOCK_GUEST_LONG, lock_guest_long) \
    C(SEM1_CLAIM, sem1_claim) C(SEM1_HIT, sem1_hit) C(SEM1_MISS, sem1_miss) C(SEM1_SKIP_WAKE, sem1_skip_wake) \
    C(SEM1_POSTED, sem1_posted) /* jdrly/gw2-on-mac#550: claims that ended because sem->count rose */ \
    C(EVC_WAKE, evc_wake) /* wake calls of WINE_HEAT_WAKE=eventcount on its private word */

#define HEAT_TIMERS(C) \
    C(SERVER, server_ms) C(YIELD, yield_ms) \
    C(SPIN, spin_ms) /* jdrly/gw2-on-mac#45 */ \
    C(LOCK, lock_ms) C(WAIT, wait_ms) C(WAKE, wake_ms) C(ALERT, alert_ms) /* jdrly/gw2-on-mac#99 */ \
    /* jdrly/gw2-on-mac#365: the guest's lock sleeps, and the thread's CPU time, which the dumper reads */ \
    C(LOCK_GUEST, lock_guest_ms) C(CPU_USER, cpu_user_ms) C(CPU_SYS, cpu_sys_ms) C(SEM1, sem1_ms)

#define HEAT_COUNTER_ID(id, name) HC_##id,
enum heat_counter { HEAT_COUNTERS(HEAT_COUNTER_ID) HC_NB };
#define HEAT_TIMER_ID(id, name) HT_##id,
enum heat_timer { HEAT_TIMERS(HEAT_TIMER_ID) HT_NB };

/* Decided once per process by heat_init(), before any PE code runs, and never changed. In every
 * process that isn't WINE_HEAT_EXE it stays 0, and each probe below is that one load and a
 * branch. */
extern unsigned int heat_mode;

extern BOOL heat_hide_avx(void);
extern void heat_init(void);
extern void heat_add( enum heat_counter c );
extern unsigned long long heat_now(void);
extern void heat_time( enum heat_counter c, enum heat_timer t, unsigned long long start );
extern void heat_add_ns( enum heat_counter c, enum heat_timer t, unsigned long long ns );
extern void heat_yield_done( unsigned long long start );
/* jdrly/gw2-on-mac#99 */
extern void heat_lock_slept( unsigned long long start );
extern void heat_alert_woke( int error, unsigned long long start );  /* jdrly/gw2-on-mac#365 */
extern void heat_lock_called(void);
extern void heat_wait_slept( unsigned long long start );
extern void heat_wake_done( BOOL event, BOOL found, unsigned long long start );
extern void heat_sem_release( unsigned int slot, ULONG count, ULONG prior, int multi, unsigned int refs );
extern void heat_sem_woke( unsigned int slot, BOOL first, BOOL one, int remaining, int ret, unsigned long long start );
extern void heat_add_time( enum heat_timer t, unsigned long long start );
extern void heat_wait_counted( const LARGE_INTEGER *timeout );
extern void heat_named( const char *name );
extern void heat_mark( HANDLE handle, unsigned char flag );
extern void heat_unmark( HANDLE handle, unsigned char flags );
extern void heat_sleep_on( unsigned int obj );
extern void heat_woke_on( unsigned int obj );
extern BOOL heat_skip_wake_slow( unsigned int obj, const unsigned short *refcount );

/* jdrly/gw2-on-mac#60: a server call ended, <status> from the reply. Counts it as HC_SERVER with
 * HT_SERVER, and by its request code. <sent> is the request as it was before the reply overwrote it. */
union generic_request;
union generic_reply;
extern void heat_server_done( const union generic_request *sent, const union generic_reply *reply,
                              unsigned int status, unsigned long long start );

static inline void heat_count( enum heat_counter c )
{
    if (heat_mode & HEAT_COUNT) heat_add( c );
}

/* the start of a timed call; no clock read unless counting */
static inline unsigned long long heat_start(void)
{
    return (heat_mode & HEAT_COUNT) ? heat_now() : 0;
}

/* msync_wait_objs, on entry, with the caller's timeout (jdrly/gw2-on-mac#99) */
static inline void heat_wait_begun( const LARGE_INTEGER *timeout )
{
    if (heat_mode & HEAT_COUNT) heat_wait_counted( timeout );
}

/* NtWaitForAlertByThreadId, on entry: counts a call outside the emulator (jdrly/gw2-on-mac#365) */
static inline void heat_lock_waited(void)
{
    if (heat_mode & HEAT_COUNT) heat_lock_called();
}

/* set_native_thread_name named this thread <name> (jdrly/gw2-on-mac#99) */
static inline void heat_thread_named( const char *name )
{
    if (heat_mode & HEAT_COUNT) heat_named( name );
}

static inline void heat_event_created( HANDLE handle )
{
    if (!(heat_mode & HEAT_COUNT)) return;
    heat_add( HC_EVENT_CREATE );
    heat_mark( handle, 2 /* HEAT_H_EVENT */ );
}

/* before the server closes it, and can give its value to a new object */
static inline void heat_handle_closed( HANDLE handle )
{
    if (!heat_mode) return;
    heat_count( HC_CLOSE );
    heat_unmark( handle, 2 /* HEAT_H_EVENT */ );
}

/* signal_all, after the count changed: TRUE when the release may make no wake call. <refcount>
 * is the semaphore's reference count in msync's shared memory. */
static inline BOOL heat_skip_wake( unsigned int obj, const unsigned short *refcount )
{
    return (heat_mode & HEAT_WAKE_SKIP) && heat_skip_wake_slow( obj, refcount );
}

/***********************************************************************
 *  the event pool (WINE_HEAT_EVPOOL), heatpool.c has the rules
 */
extern BOOL heat_evpool_get_slow( HANDLE *handle, ACCESS_MASK access, const OBJECT_ATTRIBUTES *attr,
                                  EVENT_TYPE type, BOOLEAN state );
extern void heat_evpool_created_slow( HANDLE handle, ACCESS_MASK access, const OBJECT_ATTRIBUTES *attr,
                                      EVENT_TYPE type );
extern NTSTATUS heat_evpool_close_slow( HANDLE handle );
extern NTSTATUS heat_evpool_take_slow( HANDLE handle );
extern void heat_evpool_forget_slow( HANDLE handle );
extern BOOL heat_inproc_sync_idle( HANDLE handle );  /* sync.c */

/* NtCreateEvent, before the server: TRUE when a parked handle of that kind now is *handle */
static inline BOOL heat_evpool_get( HANDLE *handle, ACCESS_MASK access, const OBJECT_ATTRIBUTES *attr,
                                    EVENT_TYPE type, BOOLEAN state )
{
    return (heat_mode & HEAT_EVPOOL) && heat_evpool_get_slow( handle, access, attr, type, state );
}

/* NtCreateEvent, after the server made the event */
static inline void heat_evpool_created( HANDLE handle, ACCESS_MASK access, const OBJECT_ATTRIBUTES *attr,
                                        EVENT_TYPE type )
{
    if (heat_mode & HEAT_EVPOOL) heat_evpool_created_slow( handle, access, attr, type );
}

/* NtClose: STATUS_PENDING to close it for real, otherwise what NtClose returns */
static inline NTSTATUS heat_evpool_close( HANDLE handle )
{
    return (heat_mode & HEAT_EVPOOL) ? heat_evpool_close_slow( handle ) : STATUS_PENDING;
}

/* NtDuplicateObject: STATUS_PENDING to go on, STATUS_INVALID_HANDLE for a parked handle of this
 * process */
static inline NTSTATUS heat_evpool_dup( HANDLE process, HANDLE source )
{
    if (!(heat_mode & HEAT_EVPOOL)) return STATUS_PENDING;
    if (process == NtCurrentProcess()) return heat_evpool_take_slow( source );
    /* a real handle, maybe to this process: forgetting another process's value costs nothing */
    heat_evpool_forget_slow( source );
    return STATUS_PENDING;
}

/* the handle was given new flags, pulsed, or handed to the server, which may signal it later */
static inline void heat_evpool_forget( HANDLE handle )
{
    if ((heat_mode & HEAT_EVPOOL) && handle) heat_evpool_forget_slow( handle );
}

/***********************************************************************
 *  the spins (WINE_HEAT_SPIN, jdrly/gw2-on-mac#45), heatspin.c has the rules
 */
enum heat_spin_kind { HEAT_SPIN_KIND_LOCK, HEAT_SPIN_KIND_EVENT, HEAT_SPIN_KIND_SEM, HEAT_SPIN_KINDS };
/* a kind's switch is HEAT_SPIN_LOCK << kind */
C_ASSERT( HEAT_BIT_SPIN_EVENT == HEAT_BIT_SPIN_LOCK + HEAT_SPIN_KIND_EVENT );
C_ASSERT( HEAT_BIT_SPIN_SEM == HEAT_BIT_SPIN_LOCK + HEAT_SPIN_KIND_SEM );

extern __thread LONG heat_priority;
extern unsigned long long heat_spin_budget( enum heat_spin_kind kind, unsigned long long *ticks );
extern void heat_spin_done( enum heat_spin_kind kind, BOOL hit, BOOL isb, unsigned long long start );
extern BOOL heat_spin_lock_slow( LONG *futex, const ULONGLONG *end );
extern BOOL heat_spin_register( const int *objs, int count, BOOL begin );
extern unsigned long long heat_pulse_begin_slow( unsigned int obj );
extern BOOL heat_pulse_spinners_slow( unsigned int obj, unsigned long long before );

/* msync_pulse_event_obj, before it changes the pulse word */
static inline unsigned long long heat_pulse_begin( unsigned int obj )
{
    return (heat_mode & HEAT_SPIN_EVENT) ? heat_pulse_begin_slow( obj ) : 0;
}

/* msync_pulse_event_obj, after the wake call found no sleeper: TRUE to keep the pulse for a
 * thread that was spinning on the event while it pulsed. <before> is heat_pulse_begin()'s. */
static inline BOOL heat_pulse_spinners( unsigned int obj, unsigned long long before )
{
    return (heat_mode & HEAT_SPIN_EVENT) && heat_pulse_spinners_slow( obj, before );
}

/* NtSetInformationThread: the base priority this thread just set for itself */
static inline void heat_thread_priority( LONG priority )
{
    if (heat_mode & HEAT_SPIN_ANY) heat_priority = priority;
}

/* jdrly/gw2-on-mac#453, #468: keep the game thread's Mach precedence above ABOVE_NORMAL */
struct thread_data;
extern BOOL heat_game_prio_begin( HANDLE handle, sigset_t *sigset );
extern void heat_game_prio_end( NTSTATUS status, sigset_t *sigset );
extern void heat_game_prio_base_end( NTSTATUS status, sigset_t *sigset, HANDLE handle, LONG base_priority );
extern void heat_game_prio_init_done(void);
extern void heat_game_prio_abort(void);
extern void heat_game_prio_thread_lock(void);
extern void heat_game_prio_thread_add( struct thread_data *data, pthread_t thread );
extern void heat_game_prio_thread_gone( struct thread_data *data );

static inline BOOL heat_thread_priority_begin( HANDLE handle, sigset_t *sigset )
{
    return (heat_mode & HEAT_GAME_PRIO) && heat_game_prio_begin( handle, sigset );
}

static inline void heat_thread_priority_end( BOOL locked, NTSTATUS status, sigset_t *sigset )
{
    if (locked) heat_game_prio_end( status, sigset );
}

static inline void heat_thread_base_priority_end( BOOL locked, NTSTATUS status, sigset_t *sigset,
                                                  HANDLE handle, LONG base_priority )
{
    if (locked) heat_game_prio_base_end( status, sigset, handle, base_priority );
}

static inline void heat_thread_priority_init_done(void)
{
    if (heat_mode & HEAT_GAME_PRIO) heat_game_prio_init_done();
}

static inline void heat_thread_priority_abort(void)
{
    if (heat_mode & HEAT_GAME_PRIO) heat_game_prio_abort();
}

/* spawn_thread, before pthread_create: takes the watcher's list lock (jdrly/gw2-on-mac#468, #483) */
static inline void heat_game_prio_spawning(void)
{
    if (heat_mode & (HEAT_COUNT | HEAT_GAME_PRIO)) heat_game_prio_thread_lock();
}

/* spawn_thread, after pthread_create: adds the thread, 0 if it failed, and releases the lock */
static inline void heat_game_prio_spawned( struct thread_data *data, pthread_t thread )
{
    if (heat_mode & (HEAT_COUNT | HEAT_GAME_PRIO)) heat_game_prio_thread_add( data, thread );
}

/* pthread_exit_wrapper: remove exiting thread and release its Mach port if it held game_prio */
static inline void heat_game_prio_exiting( struct thread_data *data )
{
    if (heat_mode & (HEAT_COUNT | HEAT_GAME_PRIO)) heat_game_prio_thread_gone( data );
}

/* jdrly/gw2-on-mac#463: preserve Apple hardware PF and AF (NZCV bits 26 and 27) in saved ARM64 flags */
static inline ULONG heat_cpsr_user_mask( ULONG mask )
{
    return (heat_mode & HEAT_APFLG) ? (mask | HEAT_CPSR_APFLG) : mask;
}

static inline ULONG heat_restore_pstate( ULONG host, ULONG user, ULONG mask )
{
    mask = heat_cpsr_user_mask( mask );
    return (host & ~mask) | (user & mask);
}

/* NtWaitForAlertByThreadId, before its first sleep: TRUE when an alert came during the spin and
 * was taken. <end> is the wait's deadline in system time, NULL for none. */
static inline BOOL heat_spin_lock( LONG *futex, const ULONGLONG *end )
{
    return (heat_mode & HEAT_SPIN_LOCK) && !__atomic_load_n( futex, __ATOMIC_RELAXED ) &&
           heat_spin_lock_slow( futex, end );
}

#endif /* __NTDLL_UNIX_HEAT_H */
