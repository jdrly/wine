/* gw2 (jdrly/gw2-on-mac#43): the sampler of WINE_HEAT_PROF on a program whose code it knows.
 *
 * A thread of this program, started in the exe and unnamed like GW2's game thread, loops over
 * four functions: hot_a and hot_b, the same loop at 600,000 and 400,000 turns (a 60 to 40 split),
 * sys_caller, 20 calls of ntdll's NtYieldExecution, and waiter, a 1 ms wait on an event nobody
 * sets. It runs GW2_TEST_PROF_SECONDS (default 8): at 1000 samples a second that is about 8,000
 * samples, 1% of them in the system call, enough for every count below.
 *
 * With WINE_HEAT_PROF=1 and WINE_HEAT_EXE=prof.exe, the program then reads the sampler's files in
 * WINE_HEAT_LOG (heatprof.h has their format) and checks what doesn't depend on the runner's load:
 *   - FEX is the pinned one, and samples of that thread arrived, at least 50 a second
 *   - none was lost: every signal sent made a sample, the ring dropped none, and the file holds
 *     each one
 *   - at least 90% of the samples in translated code name an x86 address inside this program's
 *     functions (their .pdata ranges), and hot_a has at least 1.2 times hot_b's samples: it has
 *     1.5 times the turns, and a sampler that mixed up the two functions would give it fewer. How
 *     FEX's code splits the time between them isn't the sampler's, so the share is only printed.
 *   - samples in Wine's unix side name sys_caller as the x86 caller (the call and return stack's
 *     last return address, or the first return address of this program on the guest stack), and
 *     others waiter: the system call under its caller, and the wait
 * With FEX_PROFILESTATS=1 as well, the heat log must get a line of FEX's counters for the thread
 * while it runs: heat.c's dumper writes every 5 s, and FEX frees the thread's slot when it ends,
 * so the thread runs on after its time until the line came, 10 s more at most.
 *
 * With GW2_TEST_PROF_REFUSED=1 (jdrly/gw2-on-mac#111) the sampler must refuse the FEX it finds:
 * the program runs its thread for a second, waits for the F line, and passes when it says refused
 * and the sample file holds no sample.
 *
 * With GW2_TEST_PROF_FRAMES=hitch or off, three other threads run (WINE_HEAT_PROF_GAME and
 * WINE_HEAT_PROF_HITCH): one named gw2-game, which also waits through a copy of this program loaded as
 * a DLL, a busier one without a name, and a presenter, also without one. The presenter calls ntdll.so's
 * heat_prof_frame() after each frame of about 10 ms, through GW2_TEST_PROF_BRIDGE, a unix library
 * that matrix.zsh builds. It plants three frames that spin for 80 ms, three that wait for 80 ms, and
 * one that waits for 700 ms.
 *   hitch: with WINE_HEAT_PROF_HITCH=1 (WINE_HEAT_PROF unset), WINE_HEAT_PROF_GAME=gw2-game and
 *          WINE_HEAT_COUNT=1, the game samples are all the named thread's and the render samples the
 *          presenter's. The dumps have at least two of the three planted spins and waits, each with
 *          most of the presenter's samples in the function that did it, samples from before and after
 *          the frame, and a stall window of the long wait besides its frame. At least 90% of the
 *          samples in the dumps are resolved and fewer than 1% were dropped. The counters' game thread
 *          is the named one, and one of its lock sites lies in the DLL.
 *   off:   with WINE_HEAT_PROF=1, WINE_HEAT_COUNT=1 and neither of the two, the game thread is the
 *          busier unnamed one for both, and heat_prof_frame() leaves no line, no render samples and no
 *          file.
 *
 * Without the sampler for it, the program runs its thread for a second and passes: matrix.zsh
 * runs it under the engine's ntdll.so and under mine with the variables unset or set for another
 * program, where no file may appear. Prints "gw2 test prof: passed" and exits 0, or names what
 * failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define HOT_A 600000
#define HOT_B 400000
#define YIELDS 20

/* heatprof.h's struct heat_prof_rec without stack[], and its flags */
struct rec
{
    unsigned long long t;
    unsigned int       tid;
    unsigned short     target, flags;
    unsigned long long regs[34];
    unsigned long long sys_sp, sys_pc, x86, block, stack_at;
    unsigned int       stack_len, to_tail;
    unsigned long long callret[2];
    unsigned char      tail[40];
    unsigned char      state[256];
};
#define HP_SIM     0x0001
#define HP_SYSCALL 0x0004
#define HP_CALLRET 0x0010
#define HP_X86     0x0100
#define HP_FEX     0x0200
#define HP_GONE    0x0400

#define FAIL(...) do { \
        printf( "gw2 test prof: failed, line %d: ", __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

static volatile unsigned int sink, calls;
static volatile LONG stop;
static HANDLE never;
static LONG (WINAPI *pNtYieldExecution)(void);

/* a leaf, without a .pdata entry */
static __attribute__((noinline)) void keep( unsigned int x )
{
    sink = x;
}

static __attribute__((noinline)) void hot_a(void)
{
    unsigned int x = 0x12345678, i;
    for (i = 0; i < HOT_A; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; }
    keep( x );
    calls++;  /* after the call, so it is no tail jump: a function that calls gets a frame and a .pdata entry */
}

static __attribute__((noinline)) void hot_b(void)
{
    unsigned int x = 0x87654321, i;
    for (i = 0; i < HOT_B; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; }
    keep( x );
    calls++;
}

static __attribute__((noinline)) void sys_caller(void)
{
    unsigned int i;
    for (i = 0; i < YIELDS; i++) pNtYieldExecution();
    keep( i );
    calls++;
}

static __attribute__((noinline)) void waiter(void)
{
    keep( WaitForSingleObject( never, 1 ) );
    calls++;
}

static DWORD WINAPI game( void *arg )
{
    while (!stop)
    {
        hot_a();
        hot_b();
        sys_caller();
        waiter();
    }
    return 0;
}

struct range { const char *name; ULONG_PTR lo, hi; };
enum { R_HOT_A, R_HOT_B, R_SYS, R_WAIT, R_GAME, R_SPIN_FRAME, R_WAIT_FRAME, R_WAIT_FROM, R_NB };
static struct range ranges[R_NB];

static void range( int i, const char *name, void *func )
{
    DWORD64 base;
    RUNTIME_FUNCTION *f = RtlLookupFunctionEntry( (DWORD64)(ULONG_PTR)func, &base, NULL );
    if (!f) FAIL( "no .pdata entry for %s", name );
    ranges[i].name = name;
    ranges[i].lo = base + f->BeginAddress;
    ranges[i].hi = base + f->EndAddress;
    printf( "gw2 test prof: %s %#llx-%#llx\n", name, (unsigned long long)ranges[i].lo, (unsigned long long)ranges[i].hi );
}

static int which( unsigned long long addr )
{
    int i;
    for (i = 0; i < R_NB; i++) if (addr >= ranges[i].lo && addr < ranges[i].hi) return i;
    return -1;
}

static BOOL env_is( const char *name, const char *value )
{
    char buf[256];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n && n < sizeof(buf) && !_stricmp( buf, value );
}

/* the one file matching <pattern> in WINE_HEAT_LOG, opened, or NULL if there is none. The requests
 * log, which counting writes beside the counters, doesn't count. */
static FILE *find_one( const char *pattern, const char *mode )
{
    char dir[MAX_PATH], path[MAX_PATH * 2];
    char name[MAX_PATH] = "";
    WIN32_FIND_DATAA fd;
    HANDLE find;
    FILE *f;

    if (!GetEnvironmentVariableA( "WINE_HEAT_LOG", dir, sizeof(dir) )) FAIL( "WINE_HEAT_LOG isn't set" );
    snprintf( path, sizeof(path), "Z:%s/%s", dir, pattern );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) return NULL;
    do
    {
        if (!strncmp( fd.cFileName, "heat-requests-", 14 )) continue;
        if (name[0]) FAIL( "more than one %s in %s", pattern, dir );
        strcpy( name, fd.cFileName );
    } while (FindNextFileA( find, &fd ));
    FindClose( find );
    if (!name[0]) return NULL;
    snprintf( path, sizeof(path), "Z:%s/%s", dir, name );
    if (!(f = fopen( path, mode ))) FAIL( "can't open %s", path );
    return f;
}

static FILE *open_one( const char *pattern, const char *mode )
{
    FILE *f = find_one( pattern, mode );
    if (!f) FAIL( "no %s in WINE_HEAT_LOG", pattern );
    return f;
}

/* FEX_PROFILESTATS=1: whether the heat log has the dumper's line of FEX's counters for the thread
 * yet; the dumper rewrites the file, so a read may find it empty */
static BOOL fex_stats_seen( DWORD tid )
{
    char want[32], line[4096];
    BOOL found = FALSE;
    FILE *f = find_one( "heat-*.log", "r" );

    if (!f) return FALSE;
    snprintf( want, sizeof(want), "fex thread %04lx ", tid );
    while (!found && fgets( line, sizeof(line), f ))
    {
        if (strncmp( line, want, strlen( want ) )) continue;
        found = TRUE;
        printf( "gw2 test prof: %s", line );
        if (strstr( line, "no slot" )) FAIL( "FEX keeps no counters for the thread" );
    }
    fclose( f );
    return found;
}

/* the first address on the guest's stack, or the last call's return address, in sys_caller or
 * waiter: the x86 code that called into native code */
static int caller( const struct rec *r, const unsigned char *stack )
{
    unsigned long long w;
    unsigned int i;
    int k;

    if ((r->flags & HP_CALLRET) && ((k = which( r->callret[0] )) == R_SYS || k == R_WAIT)) return k;
    for (i = 0; i + 8 <= r->stack_len; i += 8)
    {
        memcpy( &w, stack + i, 8 );
        if ((k = which( w )) == R_SYS || k == R_WAIT) return k;
    }
    return -1;
}

static void check_samples( DWORD tid, unsigned int seconds )
{
    unsigned long long sent = 0, recorded = 0, skipped = 0, dropped = 0, late = 0;
    unsigned long long n = 0, x86 = 0, known = 0, fex = 0, gone = 0, native = 0, with_stack = 0;
    unsigned long long hot[2] = { 0 }, sys = 0, wait = 0, wait_in_unix = 0;
    unsigned int version = 0, size = 0, max_stack = 0, hz = 0, numer, denom;
    unsigned char stack[4096];
    char line[4096], want[64], turns[256] = "";
    BOOL pinned = FALSE, counted = FALSE;
    struct rec r;
    double share;
    FILE *f;
    int k;

    /* heat-prof-<pid>.txt: FEX as found, and the last counts of this thread */
    f = open_one( "heat-prof-*.txt", "r" );
    snprintf( want, sizeof(want), " game %04lx ", tid );
    while (fgets( line, sizeof(line), f ))
    {
        if (line[0] == 'F')
        {
            printf( "gw2 test prof: %s", line );
            pinned = strstr( line, " pinned" ) != NULL;
        }
        else if (line[0] == 'T') snprintf( turns, sizeof(turns), "%s", line );
        else if (line[0] == 'C' && strstr( line, want ) &&
                 sscanf( strstr( line, " sent " ), " sent %llu recorded %llu skipped %llu dropped %llu late %llu",
                         &sent, &recorded, &skipped, &dropped, &late ) == 5)
            counted = TRUE;
    }
    fclose( f );
    /* the sampler's loop: whether a short sample count is its timer or its work */
    if (turns[0]) printf( "gw2 test prof: %s", turns );
    if (!pinned) FAIL( "the sampler didn't find the pinned FEX" );
    if (!counted) FAIL( "no counts for thread %04lx", tid );

    /* heat-prof-<pid>.bin */
    f = open_one( "heat-prof-*.bin", "rb" );
    if (!fgets( line, sizeof(line), f ) ||
        sscanf( line, "HEATPROF %u rec %u stack %u hz %u timebase %u/%u", &version, &size, &max_stack, &hz, &numer, &denom ) != 6)
        FAIL( "the sample file's first line: %s", line );
    if (version != 1 || size != sizeof(r) || max_stack > sizeof(stack))
        FAIL( "version %u, record %u bytes and stack %u, not 1, %u and at most %u", version, size, max_stack,
              (unsigned int)sizeof(r), (unsigned int)sizeof(stack) );
    while (fread( &r, sizeof(r), 1, f ) == 1)
    {
        if (r.stack_len > max_stack) FAIL( "a record with %u bytes of stack", r.stack_len );
        if (r.stack_len && fread( stack, r.stack_len, 1, f ) != 1) FAIL( "a record cut short" );
        if (r.tid != tid) continue;
        n++;
        if (r.stack_len) with_stack++;
        if (r.flags & HP_X86)
        {
            x86++;
            k = which( r.x86 );
            if (k != -1) known++;
            if (k == R_HOT_A || k == R_HOT_B) hot[k]++;
        }
        else if (r.flags & HP_FEX) fex++;
        else if (r.flags & HP_GONE) gone++;
        else if (!(r.flags & HP_SIM))
        {
            native++;
            k = caller( &r, stack );
            if (k == R_SYS && (r.flags & HP_SYSCALL)) sys++;
            if (k == R_WAIT)
            {
                wait++;
                if (r.flags & HP_SYSCALL) wait_in_unix++;
            }
        }
    }
    fclose( f );

    share = hot[0] + hot[1] ? (double)hot[0] / (hot[0] + hot[1]) : 0;
    printf( "gw2 test prof: thread %04lx, %u s at %u Hz: %llu samples, %llu with stack; %llu in translated code, %llu in "
            "these functions, hot_a %llu hot_b %llu (hot_a's share %.1f%%); %llu FEX, %llu gone; %llu native: the "
            "system call under sys_caller %llu, the wait under waiter %llu (%llu in the unix side)\n",
            tid, seconds, hz, n, with_stack, x86, known, hot[0], hot[1], share * 100, fex, gone, native, sys, wait,
            wait_in_unix );
    printf( "gw2 test prof: sent %llu recorded %llu skipped %llu dropped %llu late %llu\n", sent, recorded, skipped,
            dropped, late );

    if (n < 50ull * seconds) FAIL( "%llu samples in %u s, fewer than 50 a second", n, seconds );
    if (dropped || sent - recorded > 1 || n != recorded)
        FAIL( "samples lost: %llu sent, %llu recorded, %llu dropped, %llu in the file", sent, recorded, dropped, n );
    if (!with_stack) FAIL( "no sample holds the guest's stack" );
    if (!hot[0] || !hot[1]) FAIL( "a hot function has no sample" );
    if (known * 10 < x86 * 9) FAIL( "%llu of %llu translated samples outside this program's functions", x86 - known, x86 );
    if (hot[0] * 5 < hot[1] * 6) FAIL( "hot_a %llu samples, hot_b %llu: hot_a needs 1.2 times hot_b's", hot[0], hot[1] );
    if (sys < 5) FAIL( "%llu samples of the system call under sys_caller", sys );
    if (wait < 5) FAIL( "%llu samples of the wait under waiter", wait );
}

/* GW2_TEST_PROF_REFUSED=1: the F line says refused, once the sampler wrote it, and no sample came */
static void check_refused(void)
{
    char line[4096] = "";
    unsigned int waited;
    BOOL seen = FALSE;
    FILE *f;

    for (waited = 0; !seen; waited += 250)
    {
        if (waited >= 30000) FAIL( "no F line in heat-prof-*.txt in 30 s" );
        if ((f = find_one( "heat-prof-*.txt", "r" )))
        {
            while (!seen && fgets( line, sizeof(line), f )) seen = line[0] == 'F';
            fclose( f );
        }
        if (!seen) Sleep( 250 );
    }
    printf( "gw2 test prof: %s", line );
    if (!strstr( line, " refused" )) FAIL( "the sampler took a FEX it should have refused" );
    /* the sampler thread ends without flushing its first line, so the file may still be empty */
    f = open_one( "heat-prof-*.bin", "rb" );
    if (fgets( line, sizeof(line), f ) && (strncmp( line, "HEATPROF ", 9 ) || fgetc( f ) != EOF))
        FAIL( "samples after a refused FEX: %s", line );
    fclose( f );
}

/* GW2_TEST_PROF_FRAMES */
#define PLANTED 3
#define MAX_KEPT 20000
#define HP_NAMED 0x0800

static BOOL (WINAPI *pWaitOnAddress)( volatile void *, void *, SIZE_T, DWORD );
static LONG (WINAPI *pNtQueryVirtualMemory)( HANDLE, const void *, int, void *, SIZE_T, SIZE_T * );
static BOOL (*copy_wait)( BOOL (WINAPI *)( volatile void *, void *, SIZE_T, DWORD ), volatile void *, void *, SIZE_T, DWORD );
static DWORD plant_ms;

/* the named thread calls the DLL's copy of this one, so it uses nothing the DLL's loader would have
 * to fill in */
static __attribute__((noinline)) BOOL wait_from( BOOL (WINAPI *wait)( volatile void *, void *, SIZE_T, DWORD ),
                                                 volatile void *addr, void *cmp, SIZE_T size, DWORD ms )
{
    BOOL ret = wait( addr, cmp, size, ms );
    calls++;
    return ret;
}

static __attribute__((noinline)) void spin_frame(void)
{
    LARGE_INTEGER freq, start, now;
    unsigned int x = 0x12345678, i;

    QueryPerformanceFrequency( &freq );
    QueryPerformanceCounter( &start );
    do
    {
        for (i = 0; i < 100000; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; }
        QueryPerformanceCounter( &now );
    } while ((now.QuadPart - start.QuadPart) * 1000 < plant_ms * freq.QuadPart);
    keep( x );
    calls++;
}

static __attribute__((noinline)) void wait_frame(void)
{
    keep( WaitForSingleObject( never, plant_ms ) );
    calls++;
}

static DWORD WINAPI named_game( void *arg )
{
    HRESULT (WINAPI *describe)( HANDLE, const WCHAR * ) =
        (void *)GetProcAddress( GetModuleHandleA( "kernel32.dll" ), "SetThreadDescription" );
    LONG word = 0, zero = 0;

    if (!describe || FAILED( describe( GetCurrentThread(), L"gw2-game" ) )) FAIL( "SetThreadDescription" );
    while (!stop)
    {
        hot_a();
        copy_wait( pWaitOnAddress, &word, &zero, sizeof(word), 2 );
    }
    return 0;
}

static DWORD WINAPI busier( void *arg )
{
    while (!stop) hot_b();
    return 0;
}

/* a frame ends here: the bridge's __wine_unix_lib_init runs in Wine's unix side on this thread, at
 * each load, and calls heat_prof_frame() */
static void present(void)
{
    static WCHAR path[MAX_PATH] = L"\\??\\unix";
    static struct { USHORT len, max; WCHAR *buf; } name;
    UINT64 res[2];
    LONG status;

    if (!name.len)
    {
        if (!GetEnvironmentVariableW( L"GW2_TEST_PROF_BRIDGE", path + 8, MAX_PATH - 8 )) FAIL( "GW2_TEST_PROF_BRIDGE isn't set" );
        name.buf = path;
        name.len = wcslen( path ) * sizeof(WCHAR);
        name.max = name.len + sizeof(WCHAR);
    }
    status = pNtQueryVirtualMemory( GetCurrentProcess(), &name, 1002 /* MemoryWineLoadUnixLibByName */, res, sizeof(res), NULL );
    if (status) FAIL( "the bridge: status %#lx", (unsigned long)status );
}

static void frames( DWORD ms )
{
    ULONGLONG start = GetTickCount64();

    while (GetTickCount64() - start < ms)
    {
        Sleep( 10 );
        present();
    }
}

static DWORD WINAPI presenter( void *arg )
{
    int i;

    frames( 3000 );  /* the sampler looks for its threads each second */
    plant_ms = 80;
    for (i = 0; i < PLANTED; i++)
    {
        spin_frame();
        present();
        frames( 900 );
        wait_frame();
        present();
        frames( 900 );
    }
    plant_ms = 700;
    wait_frame();
    present();
    frames( 1000 );
    return 0;
}

/* whether the sample was taken in the system call under function <k> */
static BOOL waits_in( const struct rec *r, const unsigned char *stack, int k )
{
    unsigned long long w;
    unsigned int i;

    if (!(r->flags & HP_SYSCALL)) return FALSE;
    if ((r->flags & HP_CALLRET) && which( r->callret[0] ) == k) return TRUE;
    for (i = 0; i + 8 <= r->stack_len; i += 8)
    {
        memcpy( &w, stack + i, 8 );
        if (which( w ) == k) return TRUE;
    }
    return FALSE;
}

struct kept { double t; BOOL spin, wait; };

/* a dump: the presenter's samples into <kept>, whose number it returns, and how many are the game thread's */
static unsigned int read_dump( const char *file, DWORD game_tid, DWORD render_tid, unsigned int records,
                               struct kept *kept, unsigned int *of_game )
{
    unsigned int version, size, max_stack, hz, numer, denom, n = 0, all = 0;
    unsigned char stack[4096];
    char line[256];
    struct rec r;
    FILE *f = open_one( file, "rb" );

    if (!fgets( line, sizeof(line), f ) ||
        sscanf( line, "HEATPROF %u rec %u stack %u hz %u timebase %u/%u", &version, &size, &max_stack, &hz, &numer, &denom ) != 6)
        FAIL( "%s: the first line: %s", file, line );
    *of_game = 0;
    if (version != 1 || size != sizeof(r) || max_stack > sizeof(stack) || hz != 500) FAIL( "%s: %s", file, line );
    while (fread( &r, sizeof(r), 1, f ) == 1)
    {
        if (r.stack_len > max_stack || (r.stack_len && fread( stack, r.stack_len, 1, f ) != 1)) FAIL( "%s: a record cut short", file );
        if (r.tid != (r.target == 0 ? game_tid : r.target == 1 ? render_tid : 0))
            FAIL( "%s: target %u has a sample of thread %04x", file, r.target, r.tid );
        all++;
        if (!r.target) ++*of_game;
        else if (n < MAX_KEPT)
        {
            kept[n].t = (double)r.t * numer / denom / 1e9;
            kept[n].spin = (r.flags & HP_X86) && which( r.x86 ) == R_SPIN_FRAME;
            kept[n++].wait = waits_in( &r, stack, R_WAIT_FRAME );
        }
    }
    fclose( f );
    if (all != records) FAIL( "%s: %u records, its H line says %u", file, all, records );
    return n;
}

static void check_hitches( DWORD game_tid, DWORD render_tid )
{
    static struct kept kept[MAX_KEPT];
    unsigned long long records = 0, resolved = 0, rec[2] = { 0 }, drop[2] = { 0 }, recorded, dropped;
    unsigned int spins = 0, waits = 0, stalls = 0, long_waits = 0, wide = 0, windows = 0, n, r, res, cut, missed, i, k, of_game;
    char line[4096], file[MAX_PATH], kind[16], role[16];
    double from, to, begin, ms;
    unsigned int count, tid;
    FILE *f = open_one( "heat-prof-*.txt", "r" );

    while (fgets( line, sizeof(line), f ))
    {
        if (line[0] == 'F' && !strstr( line, " pinned" )) FAIL( "the sampler refused FEX: %s", line );
        if (sscanf( line, "C %*f %15s %x sent %*u recorded %llu skipped %*u dropped %llu", role, &tid, &recorded, &dropped ) == 4)
        {
            k = !strcmp( role, "render" );
            if (tid != (k ? render_tid : game_tid)) FAIL( "the wrong thread: %s", line );
            rec[k] = recorded;
            drop[k] = dropped;
        }
        if (line[0] != 'H') continue;
        printf( "gw2 test prof: %s", line );
        if (sscanf( line, "H %*f %259s %15s from %lf to %lf frames %u records %u resolved %u truncated %u missed %u",
                    file, kind, &from, &to, &count, &r, &res, &cut, &missed ) != 9 || !strcmp( file, "-" ) || missed)
            FAIL( "an H line without a dump: %s", line );
        windows++;
        records += r;
        resolved += res;
        n = read_dump( file, game_tid, render_tid, r, kept, &of_game );
        while (count--)
        {
            unsigned int in = 0, spin = 0, wait = 0, before = 0, after = 0;

            if (!fgets( line, sizeof(line), f ) || sscanf( line, "P %lf %lf 0x%x", &begin, &ms, &i ) < 2) FAIL( "no P line: %s", line );
            for (i = 0; i < n; i++)
            {
                if (kept[i].t < begin - 0.3) before++;
                if (kept[i].t > begin + ms / 1000 + 0.15) after++;
                if (kept[i].t < begin || kept[i].t > begin + ms / 1000) continue;
                in++;
                spin += kept[i].spin;
                wait += kept[i].wait;
            }
            printf( "gw2 test prof: %s of %.1f ms: %u samples, %u in the spin, %u in the wait, %u before, %u after\n",
                    kind, ms, in, spin, wait, before, after );
            if (in < 8 || ms < 79) continue;
            if (!strcmp( kind, "stall" )) { if (wait * 2 > in && ms >= 499) stalls++; continue; }
            if (spin * 2 > in) spins++;
            else if (wait * 2 > in && ms > 600) long_waits++;
            else if (wait * 2 > in) waits++;
            else continue;
            if (before && after && of_game) wide++;
        }
    }
    fclose( f );
    printf( "gw2 test prof: %u windows: %u spins, %u waits, %u stalls and %u long waits, %llu of %llu samples resolved; "
            "game recorded %llu dropped %llu, render recorded %llu dropped %llu\n",
            windows, spins, waits, stalls, long_waits, resolved, records, rec[0], drop[0], rec[1], drop[1] );
    if (spins < PLANTED - 1 || waits < PLANTED - 1) FAIL( "%u spins and %u waits of the %u planted", spins, waits, PLANTED );
    if (!stalls || !long_waits) FAIL( "%u stall windows and %u frames of the long wait", stalls, long_waits );
    if (wide < 2 * (PLANTED - 1)) FAIL( "%u windows have samples of both threads and from both sides of their frame", wide );
    if (resolved * 10 < records * 9) FAIL( "%llu of %llu samples resolved", resolved, records );
    for (k = 0; k < 2; k++) if (!rec[k] || drop[k] * 100 >= rec[k]) FAIL( "%llu dropped, %llu recorded", drop[k], rec[k] );
    if (find_one( "heat-prof-*.bin", "rb" )) FAIL( "a heat-prof-<pid>.bin beside the dumps" );
    if (find_one( "heat-hitch-*.tmp", "rb" )) FAIL( "a dump that wasn't renamed" );
}

static void check_no_hitches( DWORD busier_tid )
{
    char line[4096];
    unsigned int tid = 0;
    FILE *f = open_one( "heat-prof-*.txt", "r" );

    while (fgets( line, sizeof(line), f ))
    {
        if (line[0] == 'H' || line[0] == 'P' || strstr( line, " render " )) FAIL( "without WINE_HEAT_PROF_HITCH: %s", line );
        sscanf( line, "C %*f game %x", &tid );
    }
    fclose( f );
    if (tid != busier_tid) FAIL( "the sampler's game thread is %04x, not the busiest unnamed %04lx", tid, busier_tid );
    if (!(f = find_one( "heat-prof-*.bin", "rb" ))) FAIL( "no heat-prof-<pid>.bin" );
    fclose( f );
    if (find_one( "heat-hitch-*", "rb" )) FAIL( "a dump without WINE_HEAT_PROF_HITCH" );
}

/* the counters' game thread, and with <copy> one of its lock sites in the DLL's wait_from() */
static void check_count( BOOL hitch, DWORD named_tid, DWORD busier_tid, ULONG_PTR copy, ULONG_PTR lo, ULONG_PTR hi )
{
    unsigned long long addr, base;
    BOOL module = FALSE, site = FALSE;
    static char line[1 << 16];
    unsigned int tid = 0;
    FILE *f = open_one( "heat-*.log", "r" );

    while (fgets( line, sizeof(line), f ))
    {
        sscanf( line, "game tid %x", &tid );
        if (sscanf( line, "site_module %llx", &base ) == 1)
        {
            printf( "gw2 test prof: %s", line );
            if (base == copy && strstr( line, "gw2-prof-copy.dll" )) module = TRUE;
        }
        if (sscanf( line, "game_lock_site %llx", &addr ) == 1 && addr > lo && addr <= hi) site = TRUE;
    }
    fclose( f );
    if (tid != (hitch ? named_tid : busier_tid))
        FAIL( "the counters' game thread is %04x; the named one is %04lx, the busier %04lx", tid, named_tid, busier_tid );
    if (module != hitch || site != hitch) FAIL( "the DLL's line: %d, a lock site of the game thread in it: %d", module, site );
}

static void check_frames( BOOL hitch )
{
    char exe[MAX_PATH], dll[MAX_PATH];
    HANDLE thread[3];
    DWORD tid[3];
    HMODULE copy;
    ULONG_PTR off;
    int i;

    pWaitOnAddress = (void *)GetProcAddress( LoadLibraryA( "kernelbase.dll" ), "WaitOnAddress" );
    pNtQueryVirtualMemory = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtQueryVirtualMemory" );
    if (!pWaitOnAddress || !pNtQueryVirtualMemory) FAIL( "no WaitOnAddress or NtQueryVirtualMemory" );
    range( R_SPIN_FRAME, "spin_frame", spin_frame );
    range( R_WAIT_FRAME, "wait_frame", wait_frame );
    range( R_WAIT_FROM, "wait_from", wait_from );

    /* outside the windows folder, where the program's own DLLs are */
    GetModuleFileNameA( NULL, exe, sizeof(exe) );
    strcpy( dll, "C:\\gw2-prof-copy.dll" );
    if (!CopyFileA( exe, dll, FALSE )) FAIL( "CopyFile: error %lu", GetLastError() );
    if (!(copy = LoadLibraryExA( dll, NULL, DONT_RESOLVE_DLL_REFERENCES ))) FAIL( "LoadLibraryEx: error %lu", GetLastError() );
    off = (ULONG_PTR)copy - (ULONG_PTR)GetModuleHandleA( NULL );
    if (!off) FAIL( "the copy is the program itself" );
    copy_wait = (void *)((ULONG_PTR)wait_from + off);

    if (!(thread[0] = CreateThread( NULL, 0, named_game, NULL, 0, &tid[0] )) ||
        !(thread[1] = CreateThread( NULL, 0, busier, NULL, 0, &tid[1] )) ||
        !(thread[2] = CreateThread( NULL, 0, presenter, NULL, 0, &tid[2] )))
        FAIL( "CreateThread: error %lu", GetLastError() );
    printf( "gw2 test prof: named %04lx, busier %04lx, presenter %04lx\n", tid[0], tid[1], tid[2] );
    if (WaitForSingleObject( thread[2], 60000 )) FAIL( "the presenter didn't end" );
    Sleep( 1500 );  /* the last window's end, a line of counts, and two dumps of the counters */
    check_count( hitch, tid[0], tid[1], (ULONG_PTR)copy, ranges[R_WAIT_FROM].lo + off, ranges[R_WAIT_FROM].hi + off );
    InterlockedExchange( &stop, 1 );
    for (i = 0; i < 2; i++) if (WaitForSingleObject( thread[i], 60000 )) FAIL( "a thread didn't end" );
    Sleep( 1500 );
    if (hitch) check_hitches( tid[0], tid[2] );
    else check_no_hitches( tid[1] );
}

int main(void)
{
    BOOL on = env_is( "WINE_HEAT_PROF", "1" ) && env_is( "WINE_HEAT_EXE", "prof.exe" );
    BOOL refused = on && env_is( "GW2_TEST_PROF_REFUSED", "1" );
    unsigned int seconds = 1;
    ULONGLONG start;
    char buf[32];
    HANDLE thread;
    DWORD tid;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (on && !refused && GetEnvironmentVariableA( "GW2_TEST_PROF_SECONDS", buf, sizeof(buf) )) seconds = atoi( buf );
    else if (on && !refused) seconds = 8;
    if (!(pNtYieldExecution = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtYieldExecution" )))
        FAIL( "no NtYieldExecution" );
    if (!(never = CreateEventA( NULL, TRUE, FALSE, NULL ))) FAIL( "CreateEvent: error %lu", GetLastError() );
    range( R_HOT_A, "hot_a", hot_a );
    range( R_HOT_B, "hot_b", hot_b );
    range( R_SYS, "sys_caller", sys_caller );
    range( R_WAIT, "waiter", waiter );
    range( R_GAME, "game", game );

    if (env_is( "GW2_TEST_PROF_FRAMES", "hitch" ) || env_is( "GW2_TEST_PROF_FRAMES", "off" ))
    {
        check_frames( env_is( "GW2_TEST_PROF_FRAMES", "hitch" ) );
        printf( "gw2 test prof: passed\n" );
        return 0;
    }

    if (!(thread = CreateThread( NULL, 0, game, NULL, 0, &tid ))) FAIL( "CreateThread: error %lu", GetLastError() );
    start = GetTickCount64();
    Sleep( seconds * 1000 );
    if (on && !refused && env_is( "FEX_PROFILESTATS", "1" ))
    {
        /* the thread runs on until the line came, up to two of the dumper's 5 s more */
        unsigned int waited;
        for (waited = 0; !fex_stats_seen( tid ); waited += 250)
        {
            if (waited >= 10000) FAIL( "no line of FEX's counters for thread %04lx in the heat log while it ran", tid );
            Sleep( 250 );
        }
    }
    InterlockedExchange( &stop, 1 );
    seconds = (GetTickCount64() - start + 999) / 1000;  /* what the rate is checked over */
    if (WaitForSingleObject( thread, 60000 )) FAIL( "the thread didn't end" );
    CloseHandle( thread );

    if (refused) check_refused();
    else if (on)
    {
        Sleep( 2500 );  /* the sampler writes each second */
        check_samples( tid, seconds );
    }
    printf( "gw2 test prof: passed\n" );
    return 0;
}
