/* gw2 (jdrly/gw2-on-mac#463): WINE_HEAT_APFLG=1 keeps Apple hardware AF (NZCV bit 27,
 * 0x08000000) alongside PF (bit 26, 0x04000000) in the ARM64 user and host CPSR masks
 * across thread contexts, signals and exceptions. Unset, invalid, or set for another exe,
 * ntdll keeps the upstream mask 0xf620fc30 and strips bit 27.
 *
 * Built as a native ARM64 PE binary (aarch64-w64-mingw32-clang) so NtGetContextThread,
 * NtSetContextThread and exception records expose ARM64 CONTEXT.Cpsr directly rather than
 * going through ARM64EC's EFlags translation.
 *
 * GW2_TEST_APFLG must be set to "on" or "off".
 * Prints "gw2 test apflg: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#if !defined(__aarch64__) && !defined(_M_ARM64)
#error "apflg.c must be compiled for native ARM64"
#endif

#define BASE_USER_MASK  0xf620fc30UL
#define PFLG_BIT        0x04000000UL
#define APFLG_BIT       0x08000000UL
#define APFLG_USER_MASK (BASE_USER_MASK | APFLG_BIT)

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

static BOOL env_is( const char *name, const char *want )
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n > 0 && n < sizeof(buf) && !_stricmp( buf, want );
}

static DWORD WINAPI dummy_thread( void *arg )
{
    (void)arg;
    return 0;
}

struct wait_args
{
    HANDLE ready;
    HANDLE stop;
};

static DWORD WINAPI wait_thread( void *arg )
{
    struct wait_args *a = arg;
    DWORD r = SignalObjectAndWait( a->ready, a->stop, INFINITE, FALSE );
    return r == WAIT_OBJECT_0 ? 0 : 1;
}

struct spin_args
{
    HANDLE ready;
    volatile LONG entered;
    volatile LONG stop;
};

static DWORD WINAPI spin_thread( void *arg )
{
    struct spin_args *a = arg;
    SetEvent( a->ready );
    InterlockedExchange( &a->entered, 1 );
    while (!InterlockedCompareExchange( &a->stop, 0, 0 ))
        __asm__ volatile( "yield" ::: "memory" );
    return 0;
}

static void check_mask_roundtrip( HANDLE thread, ULONG want_mask, BOOL want_apflg )
{
    CONTEXT orig, ctx, got;
    ULONG changed;
    LONG status;

    memset( &orig, 0xcc, sizeof(orig) );
    orig.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtGetContextThread( thread, &orig )))
        FAIL( "NtGetContextThread(orig) failed: 0x%08lx", (unsigned long)status );

    ctx = orig;
    ctx.ContextFlags = CONTEXT_CONTROL;
    ctx.Cpsr = ~orig.Cpsr;
    if ((status = pNtSetContextThread( thread, &ctx )))
        FAIL( "NtSetContextThread(flip) failed: 0x%08lx", (unsigned long)status );

    memset( &got, 0xcc, sizeof(got) );
    got.ContextFlags = CONTEXT_CONTROL;
    if ((status = pNtGetContextThread( thread, &got )))
        FAIL( "NtGetContextThread(got) failed: 0x%08lx", (unsigned long)status );

    changed = orig.Cpsr ^ got.Cpsr;
    printf( "gw2 test apflg: %s: orig=0x%08lx flipped=0x%08lx mask=0x%08lx want=0x%08lx\n",
            phase, (unsigned long)orig.Cpsr, (unsigned long)got.Cpsr,
            (unsigned long)changed, (unsigned long)want_mask );
    if (changed != want_mask)
        FAIL( "cpsr mask 0x%08lx != expected 0x%08lx", (unsigned long)changed, (unsigned long)want_mask );
    if (!(changed & PFLG_BIT))
        FAIL( "bit 26 (PF) was not preserved in mask 0x%08lx", (unsigned long)changed );
    if (!!(changed & APFLG_BIT) != want_apflg)
        FAIL( "bit 27 (AF) mismatch: mask=0x%08lx want_apflg=%d", (unsigned long)changed, want_apflg );

    /* Restore original Cpsr and confirm bit 27 clears cleanly too. */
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
        ep->ContextRecord->Cpsr = (ep->ContextRecord->Cpsr & ~0xfc000000UL) | veh_set_flags;
        ep->ContextRecord->Pc += 4;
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
        : "x11", "cc", "memory"
    );
    return out_nzcv;
}

int main( void )
{
    char mode_buf[32] = "";
    DWORD mode_len, code;
    BOOL want_apflg;
    ULONG want_mask;
    HANDLE t;

    setvbuf( stdout, NULL, _IONBF, 0 );

    pNtGetContextThread = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtGetContextThread" );
    pNtSetContextThread = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtSetContextThread" );
    if (!pNtGetContextThread || !pNtSetContextThread)
        FAIL( "ntdll.dll lacks NtGetContextThread or NtSetContextThread" );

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

    /* 1. CREATE_SUSPENDED thread: context_to_server / context_from_server in thread.c */
    phase = "create_suspended";
    if (!(t = CreateThread( NULL, 0, dummy_thread, NULL, CREATE_SUSPENDED, NULL )))
        FAIL( "CreateThread(CREATE_SUSPENDED) failed (%lu)", GetLastError() );
    check_mask_roundtrip( t, want_mask, want_apflg );
    if (ResumeThread( t ) == (DWORD)-1)
        FAIL( "ResumeThread failed (%lu)", GetLastError() );
    if (WaitForSingleObject( t, 30000 ) != WAIT_OBJECT_0)
        FAIL( "dummy thread did not exit" );
    if (!GetExitCodeThread( t, &code ) || code)
        FAIL( "dummy thread exited with %lu", code );
    CloseHandle( t );

    /* 2. Thread suspended inside a syscall: exercises usr1_handler -> NtSetContextThread(self)
     *    -> frame->cpsr -> NtGetContextThread(self) in signal_arm64.c */
    phase = "syscall_suspend";
    {
        struct wait_args wa;
        CONTEXT orig, ctx, got;
        ULONG want_bits = want_apflg ? (PFLG_BIT | APFLG_BIT) : PFLG_BIT;
        LONG status;

        if (!(wa.ready = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
            !(wa.stop = CreateEventW( NULL, TRUE, FALSE, NULL )))
            FAIL( "CreateEventW failed (%lu)", GetLastError() );
        if (!(t = CreateThread( NULL, 0, wait_thread, &wa, 0, NULL )))
            FAIL( "CreateThread(wait_thread) failed (%lu)", GetLastError() );
        if (WaitForSingleObject( wa.ready, 30000 ) != WAIT_OBJECT_0)
            FAIL( "wait_thread did not signal ready" );

        if (SuspendThread( t ) == (DWORD)-1)
            FAIL( "SuspendThread(1) failed (%lu)", GetLastError() );
        memset( &orig, 0xcc, sizeof(orig) );
        orig.ContextFlags = CONTEXT_CONTROL;
        if ((status = pNtGetContextThread( t, &orig )))
            FAIL( "NtGetContextThread(orig) failed: 0x%08lx", (unsigned long)status );

        ctx = orig;
        ctx.ContextFlags = CONTEXT_CONTROL;
        ctx.Cpsr = orig.Cpsr | PFLG_BIT | APFLG_BIT;
        if ((status = pNtSetContextThread( t, &ctx )))
            FAIL( "NtSetContextThread(set bits) failed: 0x%08lx", (unsigned long)status );

        if (ResumeThread( t ) == (DWORD)-1)
            FAIL( "ResumeThread(1) failed (%lu)", GetLastError() );
        Sleep( 100 );

        if (SuspendThread( t ) == (DWORD)-1)
            FAIL( "SuspendThread(2) failed (%lu)", GetLastError() );
        memset( &got, 0xcc, sizeof(got) );
        got.ContextFlags = CONTEXT_CONTROL;
        if ((status = pNtGetContextThread( t, &got )))
            FAIL( "NtGetContextThread(after self set) failed: 0x%08lx", (unsigned long)status );
        printf( "gw2 test apflg: %s: frame Cpsr=0x%08lx bits27_26=0x%08lx want=0x%08lx\n",
                phase, (unsigned long)got.Cpsr,
                (unsigned long)(got.Cpsr & (PFLG_BIT | APFLG_BIT)),
                (unsigned long)want_bits );
        if ((got.Cpsr & (PFLG_BIT | APFLG_BIT)) != want_bits)
            FAIL( "frame Cpsr bits 27:26 = 0x%08lx, expected 0x%08lx",
                  (unsigned long)(got.Cpsr & (PFLG_BIT | APFLG_BIT)), (unsigned long)want_bits );

        /* Clear bits 27 and 26 and verify the clear sticks through NtSetContextThread(self) too. */
        ctx = got;
        ctx.ContextFlags = CONTEXT_CONTROL;
        ctx.Cpsr = got.Cpsr & ~(PFLG_BIT | APFLG_BIT);
        if ((status = pNtSetContextThread( t, &ctx )))
            FAIL( "NtSetContextThread(clear bits) failed: 0x%08lx", (unsigned long)status );
        if (ResumeThread( t ) == (DWORD)-1)
            FAIL( "ResumeThread(2) failed (%lu)", GetLastError() );
        Sleep( 100 );
        if (SuspendThread( t ) == (DWORD)-1)
            FAIL( "SuspendThread(3) failed (%lu)", GetLastError() );
        memset( &got, 0xcc, sizeof(got) );
        got.ContextFlags = CONTEXT_CONTROL;
        if ((status = pNtGetContextThread( t, &got )))
            FAIL( "NtGetContextThread(after clear) failed: 0x%08lx", (unsigned long)status );
        if ((got.Cpsr & (PFLG_BIT | APFLG_BIT)) != 0)
            FAIL( "cleared frame Cpsr still has bits 27:26 = 0x%08lx",
                  (unsigned long)(got.Cpsr & (PFLG_BIT | APFLG_BIT)) );

        orig.ContextFlags = CONTEXT_CONTROL;
        if ((status = pNtSetContextThread( t, &orig )))
            FAIL( "NtSetContextThread(restore) failed: 0x%08lx", (unsigned long)status );
        if (ResumeThread( t ) == (DWORD)-1)
            FAIL( "ResumeThread(3) failed (%lu)", GetLastError() );
        SetEvent( wa.stop );
        if (WaitForSingleObject( t, 30000 ) != WAIT_OBJECT_0)
            FAIL( "wait_thread did not exit" );
        if (!GetExitCodeThread( t, &code ) || code)
            FAIL( "wait_thread exited with %lu", code );
        CloseHandle( t );
        CloseHandle( wa.ready );
        CloseHandle( wa.stop );
    }

    /* 3. Thread suspended in user mode: exercises usr1_handler -> save_context -> wait_suspend
     *    -> restore_context in signal_arm64.c */
    phase = "usermode_suspend";
    {
        struct spin_args sa = { 0 };

        if (!(sa.ready = CreateEventW( NULL, TRUE, FALSE, NULL )))
            FAIL( "CreateEventW failed (%lu)", GetLastError() );
        if (!(t = CreateThread( NULL, 0, spin_thread, &sa, 0, NULL )))
            FAIL( "CreateThread(spin_thread) failed (%lu)", GetLastError() );
        if (WaitForSingleObject( sa.ready, 30000 ) != WAIT_OBJECT_0)
            FAIL( "spin_thread did not signal ready" );
        while (!InterlockedCompareExchange( &sa.entered, 0, 0 ))
            SwitchToThread();

        if (SuspendThread( t ) == (DWORD)-1)
            FAIL( "SuspendThread failed (%lu)", GetLastError() );
        check_mask_roundtrip( t, want_mask, want_apflg );
        InterlockedExchange( &sa.stop, 1 );
        if (ResumeThread( t ) == (DWORD)-1)
            FAIL( "ResumeThread failed (%lu)", GetLastError() );
        if (WaitForSingleObject( t, 30000 ) != WAIT_OBJECT_0)
            FAIL( "spin_thread did not exit" );
        if (!GetExitCodeThread( t, &code ) || code)
            FAIL( "spin_thread exited with %lu", code );
        CloseHandle( t );
        CloseHandle( sa.ready );
    }

    /* 4. Exception + VEH + NtContinue: exercises segv_handler -> save_context ->
     *    setup_raise_exception -> NtSetContextThread(self) -> usr2_handler */
    phase = "exception_continue";
    {
        void *page, *veh;
        unsigned long long out;

        if (!(page = VirtualAlloc( NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS )))
            FAIL( "VirtualAlloc(PAGE_NOACCESS) failed (%lu)", GetLastError() );
        veh_fault_addr = page;
        if (!(veh = AddVectoredExceptionHandler( 1, veh_handler )))
            FAIL( "AddVectoredExceptionHandler failed" );

        veh_hits = 0;
        veh_seen_cpsr = 0;
        veh_set_flags = 0xa0000000UL | APFLG_BIT | PFLG_BIT;
        out = fault_and_read_nzcv( page, 0x50000000ULL );
        if (veh_hits != 1)
            FAIL( "expected 1 VEH hit, got %ld", (long)veh_hits );
        if ((veh_seen_cpsr & 0xf0000000UL) != 0x50000000UL)
            FAIL( "VEH saw NZCV 0x%08lx, expected 0x50000000", (unsigned long)(veh_seen_cpsr & 0xf0000000UL) );
        if ((out & 0xf0000000ULL) != 0xa0000000ULL)
            FAIL( "post-continue NZCV 0x%08llx, expected 0xa0000000", out & 0xf0000000ULL );

        veh_seen_cpsr = 0;
        veh_set_flags = 0x00000000UL;
        out = fault_and_read_nzcv( page, 0xa0000000ULL );
        if (veh_hits != 2)
            FAIL( "expected 2 VEH hits, got %ld", (long)veh_hits );
        if ((veh_seen_cpsr & 0xf0000000UL) != 0xa0000000UL)
            FAIL( "second VEH saw NZCV 0x%08lx, expected 0xa0000000", (unsigned long)(veh_seen_cpsr & 0xf0000000UL) );
        if ((out & 0xf0000000ULL) != 0x00000000ULL)
            FAIL( "second post-continue NZCV 0x%08llx, expected 0x00000000", out & 0xf0000000ULL );

        RemoveVectoredExceptionHandler( veh );
        VirtualFree( page, 0, MEM_RELEASE );
    }

    printf( "gw2 test apflg: passed\n" );
    return 0;
}
