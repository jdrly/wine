/* gw2 (jdrly/gw2-on-mac#463, #503): WINE_HEAT_APFLG=1 preserves Apple hardware
 * PF and AF in NZCV bits 26 and 27. Wine 12 also carries x64-only bits in the
 * server context, separate from hardware PSTATE.
 *
 * Built as a native ARM64 PE binary (aarch64-w64-mingw32-clang) so NtGetContextThread,
 * NtSetContextThread and exception records expose ARM64 CONTEXT.Cpsr directly rather than
 * going through ARM64EC's EFlags translation. Enables macOS x86_64 compat mode on each thread
 * via the trap number in GW2_TEST_COMPAT_TRAP (from tests/gw2/native/compat_trap.c) so hardware
 * AF and PF are live in NZCV on the runner.
 *
 * GW2_TEST_APFLG must be set to "on" or "off".
 * Prints "gw2 test apflg: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static unsigned int heat_mode;
#include "heat_pstate.h"

#if !defined(__aarch64__) && !defined(_M_ARM64)
#error "apflg.c must be compiled for native ARM64"
#endif

#define BASE_USER_MASK  0xf0200000UL
#define X64_ONLY_MASK   0x0000c020UL
#define PFLG_BIT        0x04000000UL
#define APFLG_BIT       0x08000000UL
#define APFLG_USER_MASK (BASE_USER_MASK | PFLG_BIT | APFLG_BIT)
#define NZCV_AP_MASK    0xfc000000UL
#define NZCV_MASK       0xf0000000UL

static const struct
{
    const char *name;
    ULONG init_nzcv;
    ULONG set_flags;
} rounds[] = {
    { "both_to_none", 0x5c000000UL, 0xa0000000UL },
    { "pf_to_af",     0x24000000UL, 0x88000000UL },
    { "af_to_pf",     0x88000000UL, 0x24000000UL },
    { "none_to_both", 0x50000000UL, 0xac000000UL },
};

static const char *phase = "startup";

#define FAIL(...) do { \
        printf( "gw2 test apflg: %s failed, line %d: ", phase, __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

static LONG (WINAPI *pNtGetContextThread)( HANDLE, CONTEXT * );
static LONG (WINAPI *pNtSetContextThread)( HANDLE, const CONTEXT * );
static void *pNtSignalAndWaitForSingleObject;
static long long compat_trap;

static void check_pstate_helpers( BOOL enabled )
{
    ULONG expected_mask = enabled ? APFLG_USER_MASK : BASE_USER_MASK;
    ULONG h, u;

    heat_mode = enabled ? HEAT_APFLG : 0;
    if (heat_cpsr_user_mask( BASE_USER_MASK ) != expected_mask)
        FAIL( "enabled=%d: expected mask 0x%08lx", enabled, expected_mask );
    for (h = 0; h < 4; h++)
        for (u = 0; u < 4; u++)
        {
            ULONG host = 0x50000000UL | X64_ONLY_MASK | (h << 26);
            ULONG user = 0xa0200010UL | (u << 26);
            ULONG want = 0xa0200000UL | X64_ONLY_MASK | ((enabled ? u : h) << 26);
            ULONG got = heat_restore_pstate( host, user, BASE_USER_MASK );
            if (got != want)
                FAIL( "enabled=%d host=0x%08lx user=0x%08lx got=0x%08lx want=0x%08lx",
                      enabled, host, user, got, want );
        }
    printf( "gw2 test apflg: %s: enabled=%d, 16 host/user pairs passed\n", phase, enabled );
}

static BOOL env_is( const char *name, const char *want )
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n > 0 && n < sizeof(buf) && !_stricmp( buf, want );
}

static long long call_compat_trap( long long trap, unsigned int enable )
{
    register long long x0 __asm__("x0") = enable;
    register long long x16 __asm__("x16") = trap;
    __asm__ volatile(
        "svc #0x80"
        : "+r"(x0), "+r"(x16)
        :
        : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10",
          "x11", "x12", "x13", "x14", "x15", "x17", "cc", "memory"
    );
    return x0;
}

static unsigned long long adds_nzcv_32( unsigned int a, unsigned int b )
{
    unsigned int r;
    unsigned long long nzcv;
    __asm__ volatile(
        "msr nzcv, xzr\n\t"
        "adds %w0, %w2, %w3\n\t"
        "mrs %1, nzcv\n\t"
        : "=&r"(r), "=&r"(nzcv)
        : "r"(a), "r"(b)
        : "cc"
    );
    (void)r;
    return nzcv;
}

static unsigned long long msr_mrs_nzcv( unsigned long long val )
{
    unsigned long long out;
    __asm__ volatile(
        "msr nzcv, %1\n\t"
        "mrs %0, nzcv\n\t"
        : "=&r"(out)
        : "r"(val)
        : "cc"
    );
    return out;
}

static void probe_hardware_apflg( void )
{
    static const struct { unsigned int a, b; unsigned long want; } cases[] = {
        { 0x0f, 0x02, PFLG_BIT | APFLG_BIT }, /* 0x11: PF=1, AF=1 */
        { 0x0f, 0x01, APFLG_BIT },            /* 0x10: PF=0, AF=1 */
        { 0x03, 0x00, PFLG_BIT },             /* 0x03: PF=1, AF=0 */
        { 0x01, 0x00, 0 },                    /* 0x01: PF=0, AF=0 */
    };
    unsigned long long nzcv;
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        nzcv = adds_nzcv_32( cases[i].a, cases[i].b );
        if ((nzcv & (PFLG_BIT | APFLG_BIT)) != cases[i].want)
            FAIL( "adds 0x%x+0x%x gave nzcv=0x%08llx, expected bits 27:26 = 0x%08lx",
                  cases[i].a, cases[i].b, nzcv, cases[i].want );
    }
    nzcv = msr_mrs_nzcv( 0x5c000000ULL );
    if ((nzcv & NZCV_AP_MASK) != 0x5c000000ULL)
        FAIL( "msr/mrs nzcv 0x5c000000 read back 0x%08llx", nzcv );
    nzcv = msr_mrs_nzcv( 0x24000000ULL );
    if ((nzcv & NZCV_AP_MASK) != 0x24000000ULL)
        FAIL( "msr/mrs nzcv 0x24000000 read back 0x%08llx", nzcv );
    printf( "gw2 test apflg: hardware_probe: trap=%lld bits 27:26 live in NZCV\n", compat_trap );
}

static DWORD WINAPI dummy_thread( void *arg )
{
    (void)arg;
    return 0;
}

static void check_mask_roundtrip( HANDLE thread, ULONG want_mask )
{
    CONTEXT orig, ctx, got;
    size_t i;
    LONG status;

    memset( &orig, 0xcc, sizeof(orig) );
    orig.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtGetContextThread( thread, &orig )))
        FAIL( "NtGetContextThread(orig) failed: 0x%08lx", (unsigned long)status );

    ctx = orig;
    ctx.ContextFlags = CONTEXT_CONTROL;
    for (i = 0; i < sizeof(rounds) / sizeof(rounds[0]); i++)
    {
        ctx.Cpsr = rounds[i].set_flags | ~NZCV_AP_MASK;
        if ((status = pNtSetContextThread( thread, &ctx )))
            FAIL( "%s: NtSetContextThread failed: 0x%08lx", rounds[i].name, (unsigned long)status );
        got.ContextFlags = CONTEXT_CONTROL;
        if ((status = pNtGetContextThread( thread, &got )))
            FAIL( "%s: NtGetContextThread failed: 0x%08lx", rounds[i].name, (unsigned long)status );
        if (got.Cpsr != (ctx.Cpsr & want_mask))
            FAIL( "%s: server Cpsr=0x%08lx, expected 0x%08lx", rounds[i].name,
                  (unsigned long)got.Cpsr, (unsigned long)(ctx.Cpsr & want_mask) );
    }

    orig.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtSetContextThread( thread, &orig )))
        FAIL( "NtSetContextThread(restore) failed: 0x%08lx", (unsigned long)status );
    memset( &got, 0xcc, sizeof(got) );
    got.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtGetContextThread( thread, &got )))
        FAIL( "NtGetContextThread(restored) failed: 0x%08lx", (unsigned long)status );
    if (got.Cpsr != orig.Cpsr)
        FAIL( "restored Cpsr 0x%08lx != orig 0x%08lx", (unsigned long)got.Cpsr, (unsigned long)orig.Cpsr );
}

/* Direct syscall wait with NZCV pinned at entry and read right on return.
 * __wine_syscall_dispatcher saves NZCV into frame->cpsr; after resume from
 * usr1_handler (NtSetContextThread(self)), __wine_syscall_dispatcher_return
 * restores frame->cpsr with msr NZCV before returning to our mrs. */
struct syscall_args
{
    HANDLE ready;
    HANDLE stop;
    unsigned long long init_nzcv;
    unsigned long long out_nzcv;
    LONG status;
    long long trap_kr;
};

static DWORD WINAPI syscall_thread( void *arg )
{
    struct syscall_args *a = arg;
    unsigned long long out_nzcv;

    a->trap_kr = call_compat_trap( compat_trap, 1 );
    if (a->trap_kr != 0) return 2;

    {
        register void *x0 __asm__("x0") = a->ready;
        register void *x1 __asm__("x1") = a->stop;
        register unsigned long long x2 __asm__("x2") = 0; /* alertable = FALSE */
        register void *x3 __asm__("x3") = NULL;           /* timeout = NULL */
        register void *x12 __asm__("x12") = pNtSignalAndWaitForSingleObject;

        __asm__ volatile(
            "msr nzcv, %[init]\n\t"
            "blr %[fn]\n\t"
            "mrs %[out], nzcv\n\t"
            : [out] "=&r"(out_nzcv), "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), [fn] "+r"(x12)
            : [init] "r"(a->init_nzcv)
            : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x13", "x14", "x15", "x16", "x17", "x30",
              "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21",
              "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory"
        );
        a->status = (LONG)(ULONG_PTR)x0;
    }

    a->out_nzcv = out_nzcv;
    call_compat_trap( compat_trap, 0 );
    return a->status == 0 ? 0 : 1;
}

static void run_syscall_round( const char *label, unsigned long long init_nzcv,
                               ULONG set_nzcv, ULONG want_orig, ULONG want_out )
{
    struct syscall_args sa;
    CONTEXT orig, ctx;
    HANDLE t;
    DWORD code;
    LONG status;

    memset( &sa, 0, sizeof(sa) );
    sa.init_nzcv = init_nzcv;
    if (!(sa.ready = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(sa.stop = CreateEventW( NULL, TRUE, FALSE, NULL )))
        FAIL( "%s: CreateEventW failed (%lu)", label, GetLastError() );
    if (!(t = CreateThread( NULL, 0, syscall_thread, &sa, 0, NULL )))
        FAIL( "%s: CreateThread failed (%lu)", label, GetLastError() );
    if (WaitForSingleObject( sa.ready, 30000 ) != WAIT_OBJECT_0)
        FAIL( "%s: worker did not signal ready", label );

    if (SuspendThread( t ) == (DWORD)-1)
        FAIL( "%s: SuspendThread failed (%lu)", label, GetLastError() );
    memset( &orig, 0xcc, sizeof(orig) );
    orig.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtGetContextThread( t, &orig )))
        FAIL( "%s: NtGetContextThread failed: 0x%08lx", label, (unsigned long)status );
    if ((orig.Cpsr & NZCV_AP_MASK) != want_orig)
        FAIL( "%s: saved syscall Cpsr=0x%08lx (bits 31:26=0x%08lx), expected 0x%08lx",
              label, (unsigned long)orig.Cpsr, (unsigned long)(orig.Cpsr & NZCV_AP_MASK),
              (unsigned long)want_orig );

    ctx = orig;
    ctx.ContextFlags = CONTEXT_CONTROL;
    ctx.Cpsr = (orig.Cpsr & ~NZCV_AP_MASK) | set_nzcv;
    if ((status = pNtSetContextThread( t, &ctx )))
        FAIL( "%s: NtSetContextThread failed: 0x%08lx", label, (unsigned long)status );

    if (ResumeThread( t ) == (DWORD)-1)
        FAIL( "%s: ResumeThread failed (%lu)", label, GetLastError() );
    /* Unblock the wait; worker exits only after usr1_handler runs NtSetContextThread(self)
     * and __wine_syscall_dispatcher_return loads frame->cpsr via msr NZCV. */
    SetEvent( sa.stop );
    if (WaitForSingleObject( t, 30000 ) != WAIT_OBJECT_0)
        FAIL( "%s: worker did not exit", label );
    if (!GetExitCodeThread( t, &code ) || code)
        FAIL( "%s: worker exited with %lu (trap_kr=%lld status=0x%08lx)",
              label, code, sa.trap_kr, (unsigned long)sa.status );

    printf( "gw2 test apflg: %s/%s: orig=0x%08lx set=0x%08lx out=0x%08llx want=0x%08lx\n",
            phase, label, (unsigned long)(orig.Cpsr & NZCV_AP_MASK), (unsigned long)set_nzcv,
            sa.out_nzcv & NZCV_AP_MASK, (unsigned long)want_out );
    if ((sa.out_nzcv & NZCV_AP_MASK) != want_out)
        FAIL( "%s: post-syscall NZCV=0x%08llx, expected 0x%08lx",
              label, sa.out_nzcv & NZCV_AP_MASK, (unsigned long)want_out );

    CloseHandle( t );
    CloseHandle( sa.ready );
    CloseHandle( sa.stop );
}

/* I pin NZCV until SIGUSR1, sample it in X11 and resume at the mrs in X12. */
struct spin_args
{
    volatile unsigned int entered;
    unsigned long long init_nzcv;
    unsigned long long out_nzcv;
    long long trap_kr;
};

static DWORD WINAPI spin_thread( void *arg )
{
    struct spin_args *a = arg;
    unsigned long long out_nzcv;

    a->trap_kr = call_compat_trap( compat_trap, 1 );
    if (a->trap_kr != 0) return 2;

    __asm__ volatile(
        "adr x12, 2f\n\t"
        "1:\n\t"
        "msr nzcv, %[init]\n\t"
        "mrs x11, nzcv\n\t"
        "stlr %w[one], [%[entered]]\n\t"
        "b 1b\n\t"
        "2:\n\t"
        "mrs %[out], nzcv\n\t"
        : [out] "=&r"(out_nzcv)
        : [init] "r"(a->init_nzcv), [one] "r"(1u), [entered] "r"(&a->entered)
        : "x11", "x12", "cc", "memory"
    );

    a->out_nzcv = out_nzcv;
    call_compat_trap( compat_trap, 0 );
    return 0;
}

static void run_usermode_round( const char *label, unsigned long long init_nzcv,
                                ULONG set_nzcv, ULONG want_mask )
{
    struct spin_args sa;
    CONTEXT orig, ctx, got;
    ULONG want_orig = init_nzcv & want_mask;
    ULONG want_set = set_nzcv & want_mask;
    ULONG out_mask = want_mask & NZCV_AP_MASK;
    HANDLE t;
    DWORD code;
    LONG status;

    memset( &sa, 0, sizeof(sa) );
    sa.init_nzcv = init_nzcv;
    if (!(t = CreateThread( NULL, 0, spin_thread, &sa, 0, NULL )))
        FAIL( "%s: CreateThread failed (%lu)", label, GetLastError() );
    while (!__atomic_load_n( &sa.entered, __ATOMIC_ACQUIRE ))
    {
        if (WaitForSingleObject( t, 0 ) == WAIT_OBJECT_0)
            FAIL( "%s: spin_thread exited early (trap_kr=%lld)", label, sa.trap_kr );
        SwitchToThread();
    }

    if (SuspendThread( t ) == (DWORD)-1)
        FAIL( "%s: SuspendThread failed (%lu)", label, GetLastError() );
    memset( &orig, 0xcc, sizeof(orig) );
    orig.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if ((status = pNtGetContextThread( t, &orig )))
        FAIL( "%s: NtGetContextThread failed: 0x%08lx", label, (unsigned long)status );
    if ((orig.X11 & NZCV_AP_MASK) != init_nzcv)
        FAIL( "%s: raw NZCV=0x%08llx, expected 0x%08llx", label, orig.X11 & NZCV_AP_MASK, init_nzcv );
    if ((orig.Cpsr & NZCV_AP_MASK) != want_orig)
        FAIL( "%s: save_context Cpsr=0x%08lx (bits 31:26=0x%08lx), expected 0x%08lx",
              label, (unsigned long)orig.Cpsr, (unsigned long)(orig.Cpsr & NZCV_AP_MASK),
              (unsigned long)want_orig );

    ctx = orig;
    ctx.ContextFlags = CONTEXT_CONTROL;
    ctx.Pc = orig.X12;
    ctx.Cpsr = (orig.Cpsr & ~NZCV_AP_MASK) | set_nzcv;
    if ((status = pNtSetContextThread( t, &ctx )))
        FAIL( "%s: NtSetContextThread failed: 0x%08lx", label, (unsigned long)status );

    got.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtGetContextThread( t, &got )))
        FAIL( "%s: NtGetContextThread after set failed: 0x%08lx", label, (unsigned long)status );
    if (got.Pc != ctx.Pc || (got.Cpsr & NZCV_AP_MASK) != want_set)
        FAIL( "%s: suspended PC match=%d, Cpsr=0x%08lx, expected 0x%08lx", label,
              got.Pc == ctx.Pc, got.Cpsr & NZCV_AP_MASK, want_set );
    if (ResumeThread( t ) == (DWORD)-1)
        FAIL( "%s: ResumeThread failed (%lu)", label, GetLastError() );
    if (WaitForSingleObject( t, 30000 ) != WAIT_OBJECT_0)
        FAIL( "%s: spin_thread did not exit", label );
    if (!GetExitCodeThread( t, &code ) || code)
        FAIL( "%s: spin_thread exited with %lu (trap_kr=%lld)", label, code, sa.trap_kr );

    printf( "gw2 test apflg: %s/%s: raw=0x%08llx orig=0x%08lx set=0x%08lx server=0x%08lx out=0x%08llx mask=0x%08lx want=0x%08lx\n",
            phase, label, orig.X11 & NZCV_AP_MASK, orig.Cpsr & NZCV_AP_MASK, set_nzcv, got.Cpsr & NZCV_AP_MASK,
            sa.out_nzcv & NZCV_AP_MASK, out_mask, want_set );
    if ((sa.out_nzcv & out_mask) != want_set)
        FAIL( "%s: restore_context NZCV=0x%08llx (mask 0x%08lx), expected 0x%08lx",
              label, sa.out_nzcv & NZCV_AP_MASK, out_mask, want_set );

    CloseHandle( t );
}

static volatile void *veh_fault_addr;
static volatile ULONG veh_seen_cpsr;
static volatile ULONG veh_set_flags;
static volatile LONG veh_hits;

static LONG CALLBACK veh_handler( EXCEPTION_POINTERS *ep )
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        ep->ExceptionRecord->NumberParameters >= 2 &&
        ep->ExceptionRecord->ExceptionInformation[1] == (ULONG_PTR)veh_fault_addr)
    {
        veh_seen_cpsr = ep->ContextRecord->Cpsr;
        ep->ContextRecord->Cpsr = (ep->ContextRecord->Cpsr & ~NZCV_AP_MASK) | veh_set_flags;
        ep->ContextRecord->Pc += 4;
        /* Keep X16 != Pc so __wine_syscall_dispatcher_return always takes usr2_handler. */
        ep->ContextRecord->X16 = 0;
        InterlockedIncrement( &veh_hits );
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static unsigned long long fault_and_read_nzcv( const volatile unsigned int *bad_ptr,
                                               unsigned long long init_nzcv )
{
    unsigned long long out_nzcv;
    __asm__ volatile(
        "msr nzcv, %1\n\t"
        "ldr w11, [%2]\n\t"
        "mrs %0, nzcv\n\t"
        : "=&r"(out_nzcv)
        : "r"(init_nzcv), "r"(bad_ptr)
        : "x11", "x16", "cc", "memory"
    );
    return out_nzcv;
}

int main( void )
{
    char mode_buf[32] = "", trap_buf[32] = "", *end = NULL;
    DWORD mode_len, trap_len, code;
    BOOL want_apflg;
    ULONG want_mask;
    size_t i;
    long long kr;
    HANDLE t;

    setvbuf( stdout, NULL, _IONBF, 0 );

    phase = "pstate_helpers";
    check_pstate_helpers( FALSE );
    check_pstate_helpers( TRUE );

    pNtGetContextThread = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtGetContextThread" );
    pNtSetContextThread = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtSetContextThread" );
    pNtSignalAndWaitForSingleObject = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ),
                                                              "NtSignalAndWaitForSingleObject" );
    if (!pNtGetContextThread || !pNtSetContextThread || !pNtSignalAndWaitForSingleObject)
        FAIL( "ntdll.dll lacks required Nt* context or wait exports" );

    mode_len = GetEnvironmentVariableA( "GW2_TEST_APFLG", mode_buf, sizeof(mode_buf) );
    if (!mode_len || mode_len >= sizeof(mode_buf))
        FAIL( "GW2_TEST_APFLG must be set to on or off" );
    if (!strcmp( mode_buf, "on" ))
    {
        if (!env_is( "WINE_HEAT_APFLG", "1" ) || !env_is( "WINE_HEAT_EXE", "apflg.exe" ))
            FAIL( "GW2_TEST_APFLG=on requires WINE_HEAT_APFLG=1 and WINE_HEAT_EXE=apflg.exe" );
        want_apflg = TRUE;
        want_mask = APFLG_USER_MASK;
    }
    else if (!strcmp( mode_buf, "off" ))
    {
        want_apflg = FALSE;
        want_mask = BASE_USER_MASK;
    }
    else
    {
        FAIL( "unknown GW2_TEST_APFLG=%s", mode_buf );
    }

    trap_len = GetEnvironmentVariableA( "GW2_TEST_COMPAT_TRAP", trap_buf, sizeof(trap_buf) );
    if (!trap_len || trap_len >= sizeof(trap_buf))
        FAIL( "GW2_TEST_COMPAT_TRAP must be set" );
    compat_trap = strtoll( trap_buf, &end, 10 );
    if (!end || *end || compat_trap >= 0)
        FAIL( "invalid GW2_TEST_COMPAT_TRAP=%s", trap_buf );

    /* 0. Enable x86_64 compat mode and prove hardware AF/PF (bits 27 and 26) move on this runner. */
    phase = "hardware_probe";
    kr = call_compat_trap( compat_trap, 1 );
    if (kr != 0)
        FAIL( "thread_set_x86_64_compat(1) via trap %lld failed: kr=%lld", compat_trap, kr );
    probe_hardware_apflg();

    /* 1. CREATE_SUSPENDED thread: context_to_server / context_from_server in thread.c */
    phase = "create_suspended";
    if (!(t = CreateThread( NULL, 0, dummy_thread, NULL, CREATE_SUSPENDED, NULL )))
        FAIL( "CreateThread(CREATE_SUSPENDED) failed (%lu)", GetLastError() );
    check_mask_roundtrip( t, want_mask | X64_ONLY_MASK );
    if (ResumeThread( t ) == (DWORD)-1)
        FAIL( "ResumeThread failed (%lu)", GetLastError() );
    if (WaitForSingleObject( t, 30000 ) != WAIT_OBJECT_0)
        FAIL( "dummy thread did not exit" );
    if (!GetExitCodeThread( t, &code ) || code)
        FAIL( "dummy thread exited with %lu", code );
    CloseHandle( t );

    for (i = 0; i < sizeof(rounds) / sizeof(rounds[0]); i++)
    {
        ULONG init = rounds[i].init_nzcv, set = rounds[i].set_flags;
        ULONG saved = init & want_mask, restored = set & want_mask;

        phase = "syscall_suspend";
        run_syscall_round( rounds[i].name, init, set, saved, restored );
        phase = "usermode_suspend";
        run_usermode_round( rounds[i].name, init, set, want_mask );
    }

    phase = "exception_continue";
    {
        void *page, *veh;

        if (!(page = VirtualAlloc( NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS )))
            FAIL( "VirtualAlloc(PAGE_NOACCESS) failed (%lu)", GetLastError() );
        veh_fault_addr = page;
        if (!(veh = AddVectoredExceptionHandler( 1, veh_handler )))
            FAIL( "AddVectoredExceptionHandler failed" );

        veh_hits = 0;
        for (i = 0; i < sizeof(rounds) / sizeof(rounds[0]); i++)
        {
            ULONG want_seen = (ULONG)(rounds[i].init_nzcv & (want_apflg ? NZCV_AP_MASK : NZCV_MASK));
            ULONG out_mask = want_apflg ? NZCV_AP_MASK : NZCV_MASK;
            ULONG want_out = rounds[i].set_flags & out_mask;
            unsigned long long out;

            veh_seen_cpsr = 0;
            veh_set_flags = rounds[i].set_flags;
            out = fault_and_read_nzcv( page, rounds[i].init_nzcv );
            if (veh_hits != (LONG)(i + 1))
                FAIL( "%s: expected %lu VEH hits, got %ld",
                      rounds[i].name, (unsigned long)(i + 1), (long)veh_hits );
            printf( "gw2 test apflg: %s/%s: init=0x%08llx seen=0x%08lx set=0x%08lx out=0x%08llx\n",
                    phase, rounds[i].name, (unsigned long long)rounds[i].init_nzcv,
                    (unsigned long)(veh_seen_cpsr & NZCV_AP_MASK),
                    (unsigned long)rounds[i].set_flags, out & NZCV_AP_MASK );
            if ((veh_seen_cpsr & NZCV_AP_MASK) != want_seen)
                FAIL( "%s: save_context saw 0x%08lx, expected 0x%08lx",
                      rounds[i].name, (unsigned long)(veh_seen_cpsr & NZCV_AP_MASK),
                      (unsigned long)want_seen );
            if ((out & out_mask) != want_out)
                FAIL( "%s: post-continue NZCV 0x%08llx (mask 0x%08lx), expected 0x%08lx",
                      rounds[i].name, out & out_mask, (unsigned long)out_mask,
                      (unsigned long)want_out );
        }

        RemoveVectoredExceptionHandler( veh );
        VirtualFree( page, 0, MEM_RELEASE );
    }

    call_compat_trap( compat_trap, 0 );
    printf( "gw2 test apflg: passed\n" );
    return 0;
}
