/* gw2 (jdrly/gw2-on-mac#422, #435, #548): native fullscreen, the Mac driver's NativeFullscreen option.
 * A borderless window that covers the primary monitor, as GW2's Windowed Fullscreen makes it, or
 * is maximized there, as I take its DX11 Fullscreen to do, goes into a fullscreen Space of its own,
 * and comes out when it is windowed.
 *
 * With GW2_TEST_NATIVEFS=on it first writes NativeFullscreen=y under
 * HKCU\Software\Wine\AppDefaults\fullscreen.exe\Mac Driver, before anything loads the driver,
 * which reads the option once, when it starts. With off it writes nothing, so the option is unset.
 * Then, where the Mac driver starts:
 * 1. a WS_POPUP window covering the primary monitor, shown and made the foreground window: the
 *    driver enters after 300 ms of qualifying, and AppKit's animation takes about 1 s.
 *    The driver enters only while the application is the active one, which nothing makes a Wine
 *    process on GitHub's runner. With GW2_TEST_ACTIVATE, the path of tests/gw2/native/activate
 *    (built natively), it first runs that, which sends this process the activate Apple event and
 *    says whether it came to the front
 * 2. windowed: the style first, then the rect, 5 ms apart, as DXMT's LeaveFullscreenMode does: the
 *    driver leaves 150 ms after the last change
 * 3. GW2's DX11 Fullscreen as I take it (jdrly/gw2-on-mac#435): the style made WS_POPUP, then
 *    the window maximized, which puts a window without a title bar at the monitor's rect: the
 *    driver enters, and the window has to stay maximized
 * 4. the same window made layered and drawn with UpdateLayeredWindow, per-pixel alpha: see-through,
 *    it no longer qualifies and the driver leaves (reason other), and Wine has to keep it
 *    maximized at the rect it had in the Space, the monitor's on a screen without a notch
 * 5. windowed again, as GW2 leaves fullscreen: restored, not layered, then the title bar and the
 *    windowed rect
 * 6. destroyed
 * 7. three windows that must not qualify, each destroyed: a maximized window with a title
 *    bar, a maximized borderless window on no screen, and a maximized layered window at 80%
 *    opacity, as a launcher's
 * It prints each window's handle, whether the window was the foreground window in step 1, and its
 * rect at the end of steps 1 to 5. At the end of steps 2 and 5 that has to be the rect it asked
 * for, and at the end of step 4 step 3's, maximized, with the option set and unset: leaving the
 * Space puts the window where Windows asked. The workflow reads the NATIVEFS lines from the
 * log (warn+nativefs): their facts lines say which windows qualified, and why the others didn't.
 *
 * With every mode but off and the two prepare ones GW2_TEST_NATIVEFS_LOG is this program's own log. A
 * step ends once the driver has said there what the step is for, or after a limit, and then a settle
 * time that is longer than the driver's own 1 s delays, so what comes late still shows. With off the
 * driver says nothing, and each step is the settle time alone.
 *
 * With WINE_MACDRV_FAKE_HOUSING set, on and off first check that the primary monitor still starts at
 * 0: without MonitorBelowHousing it does nothing.
 *
 * GW2_TEST_NATIVEFS=prepare and housing are jdrly/gw2-on-mac#548's, the monitor below a camera
 * housing. explorer.exe loads the driver before this program runs, so prepare only writes
 * MonitorBelowHousing=y under HKCU\Software\Wine\Mac Driver and passes, and housing runs in the
 * same prefix after its wineserver has ended. The runner has no housing, so housing needs
 * WINE_MACDRV_FAKE_HOUSING, a safe area inset of that many points. The Space on the runner still
 * covers the whole screen, so its content isn't the monitor the program sees. That tests what the
 * driver does with a game that insists on the monitor's rect, and can't test that such a game stays
 * in the Space of a Mac with a housing. Both need a compatdb rule with emulate_modeset=false, as my
 * app has it: Mach9's own is true, and win32u then answers mode sets without the driver and puts
 * the monitor at 0. With NativeFullscreen=y as well:
 * 1. the monitor starts at least a point below the inset, the current mode is where the monitor is
 *    and as large, the list of modes has it and not the display's whole height, the work area is
 *    inside the monitor, and setting the current mode and the default one changes none of it
 * 2. a popup covering the monitor that sets the monitor's rect again from inside
 *    WM_WINDOWPOSCHANGED whenever it gets another one: the driver enters, tells it the Space's
 *    content, and leaves on the answer (reason fight). Then 1x1 and the monitor's rect again: it
 *    stays out
 * 3. windowed, which ends the refusal, then the popup again, taking what it is told: the driver
 *    enters. Then 1x1 and the monitor's rect again: the driver leaves
 * 4. windowed and destroyed
 * At the end of 2 and 3 the window has to be at the monitor's rect.
 *
 * GW2_TEST_NATIVEFS=givenback, with NativeFullscreen=y and the same compatdb rule, is a game at a mode
 * of its own that loses the focus. It sets the largest smaller mode and goes into the Space with a popup
 * covering the monitor. Then Finder is activated, which gives the user's mode back, and later this
 * program again, which sets the game's. The client rect has to stay, with no WM_SIZE, and the driver may
 * neither tell the Space's size nor leave it. Then windowed, the user's mode, and destroyed. Where the
 * window never entered or no smaller mode exists it says so and passes, and winemac.zsh decides.
 *
 * GW2_TEST_NATIVEFS=latent, with NativeFullscreen=y and the same compatdb rule, is a game that starts in the
 * background (docs/gw2/adr/0026). With Finder in front it sets a smaller mode, which the driver stores until the
 * activation, and shows a popup covering the monitor. The window has to stay there, although the screen
 * is still larger. Activated, it has to qualify and enter the Space, with the monitor at the mode's size.
 * latent-retina is the same with RetinaMode=y, where the activation also ends the Retina scale. That
 * option is the prefix's, so prepare-retina writes it first, as prepare does for housing. Where the
 * program was in front already it says so and passes, and winemac.zsh warns.
 *
 * Without GW2_TEST_NATIVEFS, or without the Mac driver, it says so and passes: the matrix runs
 * every program. Prints "gw2 test fullscreen: passed", or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static LONG (WINAPI *p__wine_unix_spawnvp)( char * const argv[], int wait );
static LONG unix_status;
static int sizes; /* the WM_SIZE messages window_proc got */
static const RECT *insist; /* the rect window_proc sets again when the window gets another one */

#define SETTLE_MS 1250  /* longer than the driver's 1 s for a frame after an exit (nfsKeepFrameUntil) */
#define QUIET_MS 500    /* longer than NFS_ENTER_STABLE, for a window that must not enter */
#define FIGHT_MS 2250   /* longer than NFS_FIGHT_WINDOW */

static const char *driver_log; /* GW2_TEST_NATIVEFS_LOG, NULL when the driver has nothing to say */
/* the driver's lines without their NATIVEFS:, since this program prints them into the log it reads */
#define ENTERED "entered content="
#define EXITED "exited frame="
static long step_at;           /* where in it the current step began */
static BOOL in_space;          /* the driver said it entered, and hasn't said it left */

static int fail( const char *what )
{
    printf( "gw2 test fullscreen: %s failed (error %lu)\n", what, GetLastError() );
    return 1;
}

static LRESULT CALLBACK window_proc( HWND hwnd, UINT msg, WPARAM wp, LPARAM lp )
{
    RECT r;

    if (msg == WM_SIZE) sizes++;
    if (msg == WM_WINDOWPOSCHANGED && insist && GetWindowRect( hwnd, &r ) && !EqualRect( &r, insist ))
        SetWindowPos( hwnd, NULL, insist->left, insist->top, insist->right - insist->left,
                      insist->bottom - insist->top, SWP_NOZORDER | SWP_NOACTIVATE );
    return DefWindowProcW( hwnd, msg, wp, lp );
}

/* the handle as the driver's facts lines print it */
static unsigned long handle( HWND hwnd )
{
    return (unsigned long)(ULONG_PTR)hwnd;
}

/* takes the window's messages for <ms> milliseconds */
static void pump( DWORD ms )
{
    DWORD start = GetTickCount();
    MSG msg;

    while (GetTickCount() - start < ms)
    {
        while (PeekMessageW( &msg, NULL, 0, 0, PM_REMOVE ))
        {
            TranslateMessage( &msg );
            DispatchMessageW( &msg );
        }
        Sleep( 10 );
    }
}

/* what the log has from <from> on, up to its last whole line; the size of the whole log */
static long read_log( long from, char *text, size_t size )
{
    char path[1024];
    long end;
    size_t len;
    FILE *f;

    snprintf( path, sizeof(path), "Z:%s", driver_log );
    if (!(f = fopen( path, "rb" )) || fseek( f, 0, SEEK_END ) || (end = ftell( f )) < 0 || fseek( f, from, SEEK_SET ))
    {
        printf( "gw2 test fullscreen: can't read the log %s\n", path );
        exit( 1 );
    }
    len = fread( text, 1, size - 1, f );
    fclose( f );
    while (len && text[len - 1] != '\n') len--;
    text[len] = 0;
    return end;
}

/* only what the driver says from here on is the step's */
static void begin_step(void)
{
    char none[1];

    if (driver_log) step_at = read_log( 0, none, sizeof(none) );
}

/* whether the driver has said, since the step began, a line with <event>, and a facts line of
   <hwnd> with each of the words <facts>, and without those that begin with a ! */
static BOOL driver_said( HWND hwnd, const char *facts, const char *event )
{
    static char text[262144];
    char *line, *next, word[64], want[80];
    const char *p;
    BOOL ok;
    int n;

    read_log( step_at, text, sizeof(text) );
    snprintf( want, sizeof(want), "NATIVEFS: %s", event ? event : "" );
    if (event && !strstr( text, want )) return FALSE;
    if (!facts) return TRUE;
    snprintf( want, sizeof(want), "NATIVEFS: facts hwnd=%#lx ", handle( hwnd ) );
    for (line = text; (next = strchr( line, '\n' )); line = next + 1)
    {
        *next = 0;
        if (!strstr( line, want )) continue;
        for (p = facts, ok = TRUE; ok && sscanf( p, " %63s%n", word, &n ) == 1; p += n)
        {
            char key[80];

            snprintf( key, sizeof(key), " %s ", word + (word[0] == '!') );
            ok = !strstr( line, key ) == (word[0] == '!');
        }
        if (ok) return TRUE;
    }
    return FALSE;
}

/* takes messages until driver_said() so, <limit> ms at most, and then for <settle> ms. Past the limit
   the test goes on: winemac.zsh reads the log and knows whether the line had to come. */
static void pump_until( DWORD limit, DWORD settle, HWND hwnd, const char *facts, const char *event )
{
    DWORD start = GetTickCount();
    BOOL said = FALSE;

    if (driver_log && (facts || event))
    {
        while (!(said = driver_said( hwnd, facts, event )) && GetTickCount() - start < limit) pump( 50 );
        printf( "gw2 test fullscreen: %s %s after %lu ms\n", event ? event : facts, said ? "came" : "didn't come",
                GetTickCount() - start );
    }
    pump( settle );
}

/* the driver takes the window into its Space */
static void pump_enter( DWORD settle, HWND hwnd, const char *facts )
{
    pump_until( 6000, settle, hwnd, facts, ENTERED );
    in_space = driver_log && driver_said( hwnd, NULL, ENTERED );
}

/* the driver lets it out, where it had it in */
static void pump_exit( HWND hwnd, const char *facts )
{
    pump_until( 4000, SETTLE_MS, hwnd, facts, in_space ? EXITED : NULL );
    in_space = FALSE;
}

static DWORD WINAPI unix_thread( void *arg )
{
    unix_status = p__wine_unix_spawnvp( arg, 1 );
    return 0;
}

/* runs a macOS program on a thread of its own and takes the window's messages until it exits: an
   activation reaches the window as messages. Returns its exit status, or -1 if it didn't run. */
static LONG run_unix( char **argv )
{
    HANDLE thread;
    MSG msg;

    if (!(p__wine_unix_spawnvp = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "__wine_unix_spawnvp" )))
        return -1;
    if (!(thread = CreateThread( NULL, 0, unix_thread, argv, 0, NULL ))) return -1;
    while (MsgWaitForMultipleObjects( 1, &thread, FALSE, INFINITE, QS_ALLINPUT ) != WAIT_OBJECT_0)
    {
        while (PeekMessageW( &msg, NULL, 0, 0, PM_REMOVE ))
        {
            TranslateMessage( &msg );
            DispatchMessageW( &msg );
        }
    }
    CloseHandle( thread );
    return unix_status;
}

static LONG run_activate( char *path )
{
    return run_unix( (char *[]){ path, NULL } );
}

/* prints the window's rect; FALSE when it can't be read */
static BOOL print_rect( HWND hwnd, const char *when, RECT *r )
{
    if (!GetWindowRect( hwnd, r )) return FALSE;
    printf( "gw2 test fullscreen: %s rect (%ld,%ld)-(%ld,%ld)%s\n", when, r->left, r->top, r->right, r->bottom,
            IsZoomed( hwnd ) ? ", maximized" : "" );
    return TRUE;
}

/* goes windowed: the style first, then the rect, 5 ms apart; 0 when the window ends at the
   windowed rect, not maximized */
static int go_windowed( HWND hwnd, const RECT *windowed, const char *when )
{
    RECT rect;

    begin_step();
    SetLastError( 0 );
    if (!SetWindowLongPtrW( hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE ) && GetLastError())
        return fail( "SetWindowLongPtr" );
    Sleep( 5 );
    if (!SetWindowPos( hwnd, NULL, windowed->left, windowed->top, windowed->right - windowed->left,
                       windowed->bottom - windowed->top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED ))
        return fail( "SetWindowPos" );
    pump_exit( hwnd, "borderless=0" );
    /* a frame Cocoa changed has come back as WM_WINDOWPOSCHANGED by now */
    if (!print_rect( hwnd, when, &rect )) return fail( "GetWindowRect" );
    if (!EqualRect( &rect, windowed ) || IsZoomed( hwnd ))
    {
        printf( "gw2 test fullscreen: the %s rect isn't the one asked for, (%ld,%ld)-(%ld,%ld)\n", when,
                windowed->left, windowed->top, windowed->right, windowed->bottom );
        return 1;
    }
    return 0;
}

/* sets the window's extended style; SetWindowLongPtr's 0 for an old style of 0 can come with a
   stale last error, so the style is read back */
static int set_ex_style( HWND hwnd, LONG_PTR ex_style )
{
    SetWindowLongPtrW( hwnd, GWL_EXSTYLE, ex_style );
    if ((GetWindowLongPtrW( hwnd, GWL_EXSTYLE ) & WS_EX_LAYERED) == (ex_style & WS_EX_LAYERED)) return 0;
    return fail( "SetWindowLongPtr" );
}

/* makes the window layered and draws it with per-pixel alpha, 80% everywhere */
static int draw_layered( HWND hwnd, const RECT *r )
{
    BITMAPINFO info = { .bmiHeader = { .biSize = sizeof(info.bmiHeader), .biWidth = r->right - r->left,
                                       .biHeight = -(r->bottom - r->top), .biPlanes = 1, .biBitCount = 32,
                                       .biCompression = BI_RGB } };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    SIZE size = { r->right - r->left, r->bottom - r->top };
    POINT origin = { 0, 0 };
    HDC hdc = CreateCompatibleDC( NULL );
    UINT32 *bits;
    HBITMAP dib;
    LONG i;
    BOOL ok;

    if (set_ex_style( hwnd, WS_EX_LAYERED )) return 1;
    if (!hdc || !(dib = CreateDIBSection( hdc, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0 )))
        return fail( "CreateDIBSection" );
    for (i = 0; i < size.cx * size.cy; i++) bits[i] = 0xcc333333; /* premultiplied grey, alpha 204 */
    SelectObject( hdc, dib );
    ok = UpdateLayeredWindow( hwnd, NULL, NULL, &size, hdc, &origin, 0, &blend, ULW_ALPHA );
    DeleteDC( hdc );
    DeleteObject( dib );
    return ok ? 0 : fail( "UpdateLayeredWindow" );
}

/* a window that must not qualify for the reason in <facts>, maximized and shown, then destroyed;
   <style> may carry WS_MAXIMIZE already, for a window that has to stay where it was created */
static int must_not_qualify( const char *step, const char *what, const char *facts, DWORD ex_style, DWORD style,
                             const RECT *r )
{
    HWND hwnd;

    begin_step();
    hwnd = CreateWindowExW( ex_style, L"gw2 test fullscreen", L"gw2 test fullscreen", style & ~WS_MAXIMIZE,
                                 r->left, r->top, r->right - r->left, r->bottom - r->top, NULL, NULL,
                                 GetModuleHandleW( NULL ), NULL );

    if (!hwnd) return fail( "CreateWindowEx" );
    printf( "gw2 test fullscreen: %s, %s, hwnd %#lx\n", step, what, handle( hwnd ) );
    if ((ex_style & WS_EX_LAYERED) && !SetLayeredWindowAttributes( hwnd, 0, 204, LWA_ALPHA ))
        return fail( "SetLayeredWindowAttributes" );
    if (style & WS_MAXIMIZE)
    {
        /* the style alone: the window keeps its rect */
        SetLastError( 0 );
        if (!SetWindowLongPtrW( hwnd, GWL_STYLE, style ) && GetLastError()) return fail( "SetWindowLongPtr" );
        ShowWindow( hwnd, SW_SHOWNA );
    }
    else ShowWindow( hwnd, SW_MAXIMIZE );
    pump_until( 2000, QUIET_MS, hwnd, facts, NULL );
    if (!IsZoomed( hwnd ))
    {
        printf( "gw2 test fullscreen: %s isn't maximized\n", step );
        return 1;
    }
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );
    return 0;
}

/* sets a Mac driver option to y under HKCU\<path> */
static int set_option( const WCHAR *path, const WCHAR *name )
{
    HKEY key;
    LONG err = RegCreateKeyExW( HKEY_CURRENT_USER, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL );

    if (err) { SetLastError( err ); return fail( "RegCreateKeyEx" ); }
    err = RegSetValueExW( key, name, 0, REG_SZ, (const BYTE *)L"y", sizeof(L"y") );
    RegCloseKey( key );
    if (err) { SetLastError( err ); return fail( "RegSetValueEx" ); }
    return 0;
}

/* the monitor, the current mode and the list of modes agree on the part below the housing */
static int check_monitor( const char *when, int housing, RECT *monitor )
{
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    DEVMODEW dm = { .dmSize = sizeof(dm) }, listed = { .dmSize = sizeof(listed) };
    RECT mode, both;
    DWORD i, width, height;
    BOOL found = FALSE;

    if (!GetMonitorInfoW( MonitorFromPoint( (POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY ), &mi ))
        return fail( "GetMonitorInfo" );
    if (!EnumDisplaySettingsW( NULL, ENUM_CURRENT_SETTINGS, &dm )) return fail( "EnumDisplaySettings" );
    *monitor = mi.rcMonitor;
    SetRect( &mode, dm.dmPosition.x, dm.dmPosition.y, dm.dmPosition.x + dm.dmPelsWidth, dm.dmPosition.y + dm.dmPelsHeight );
    printf( "gw2 test fullscreen: %s: monitor (%ld,%ld)-(%ld,%ld), work area (%ld,%ld)-(%ld,%ld), mode (%ld,%ld)-(%ld,%ld)\n",
            when, monitor->left, monitor->top, monitor->right, monitor->bottom, mi.rcWork.left, mi.rcWork.top,
            mi.rcWork.right, mi.rcWork.bottom, mode.left, mode.top, mode.right, mode.bottom );
    if (monitor->top <= housing)
    {
        printf( "gw2 test fullscreen: the monitor doesn't start below a housing of %d\n", housing );
        return 1;
    }
    if (!EqualRect( &mode, monitor ))
    {
        printf( "gw2 test fullscreen: the current mode isn't the monitor\n" );
        return 1;
    }
    if (!IntersectRect( &both, &mi.rcWork, monitor ) || !EqualRect( &both, &mi.rcWork ))
    {
        printf( "gw2 test fullscreen: the work area isn't inside the monitor\n" );
        return 1;
    }
    width = dm.dmPelsWidth;
    height = dm.dmPelsHeight;
    for (i = 0; EnumDisplaySettingsW( NULL, i, &listed ); i++)
    {
        if (listed.dmPelsWidth != width) continue;
        if (listed.dmPelsHeight == height) found = TRUE;
        if (listed.dmPelsHeight == height + monitor->top)
        {
            printf( "gw2 test fullscreen: mode %lu has the display's whole height\n", i );
            return 1;
        }
    }
    if (!found)
    {
        printf( "gw2 test fullscreen: none of the %lu modes is %lux%lu\n", i, width, height );
        return 1;
    }
    return 0;
}

/* changes the mode, to the one the monitor has: it has to work and leave the monitor alone */
static int change_mode( const char *when, DEVMODEW *dm, int housing, const RECT *monitor )
{
    LONG ret = ChangeDisplaySettingsW( dm, dm ? CDS_FULLSCREEN : 0 );
    RECT now;

    if (ret != DISP_CHANGE_SUCCESSFUL)
    {
        printf( "gw2 test fullscreen: %s: ChangeDisplaySettings returned %ld\n", when, ret );
        return 1;
    }
    pump( 1500 );
    if (check_monitor( when, housing, &now )) return 1;
    if (EqualRect( &now, monitor )) return 0;
    printf( "gw2 test fullscreen: %s: the monitor changed\n", when );
    return 1;
}

/* 1x1, then the monitor's rect again, as a game resets its device, which takes the window out of the
   Space it is in; checks that the window ends at the rect */
static int through_1x1( HWND hwnd, const RECT *monitor, const char *when )
{
    RECT rect;

    begin_step();
    if (!SetWindowPos( hwnd, NULL, monitor->left, monitor->top, 1, 1, SWP_NOZORDER | SWP_NOACTIVATE ) ||
        !SetWindowPos( hwnd, NULL, monitor->left, monitor->top, monitor->right - monitor->left,
                       monitor->bottom - monitor->top, SWP_NOZORDER | SWP_NOACTIVATE ))
        return fail( "SetWindowPos" );
    pump_exit( hwnd, NULL );
    if (!print_rect( hwnd, when, &rect )) return fail( "GetWindowRect" );
    if (EqualRect( &rect, monitor )) return 0;
    printf( "gw2 test fullscreen: the %s rect isn't the monitor's\n", when );
    return 1;
}

/* GW2_TEST_NATIVEFS=housing, see the top */
static int test_housing( const WNDCLASSW *cls, const RECT *windowed, char *activate )
{
    const char *fake = getenv( "WINE_MACDRV_FAKE_HOUSING" );
    int housing = fake ? atoi( fake ) : 0;
    DEVMODEW dm = { .dmSize = sizeof(dm) };
    RECT monitor, rect;
    HWND hwnd;

    if (housing <= 0)
    {
        printf( "gw2 test fullscreen: housing needs WINE_MACDRV_FAKE_HOUSING\n" );
        return 1;
    }
    /* a window of the desktop's loads the driver */
    hwnd = CreateWindowExW( 0, cls->lpszClassName, L"gw2 test fullscreen", WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                            cls->hInstance, NULL );
    if (!hwnd) return fail( "CreateWindowEx" );
    if (!GetModuleHandleW( L"winemac.drv" ))
    {
        printf( "gw2 test fullscreen: housing needs the Mac driver\n" );
        return 1;
    }
    printf( "gw2 test fullscreen: step 1, the monitor below a housing of %d\n", housing );
    if (check_monitor( "at start", housing, &monitor )) return 1;
    if (!EnumDisplaySettingsW( NULL, ENUM_CURRENT_SETTINGS, &dm )) return fail( "EnumDisplaySettings" );
    if (change_mode( "the current mode set", &dm, housing, &monitor )) return 1;
    if (change_mode( "the default mode set", NULL, housing, &monitor )) return 1;

    printf( "gw2 test fullscreen: step 2, a popup that insists on the monitor's rect, hwnd %#lx\n", handle( hwnd ) );
    insist = &monitor;
    begin_step();
    if (!SetWindowPos( hwnd, NULL, monitor.left, monitor.top, monitor.right - monitor.left,
                       monitor.bottom - monitor.top, SWP_NOZORDER | SWP_NOACTIVATE ))
        return fail( "SetWindowPos" );
    ShowWindow( hwnd, SW_SHOW );
    SetForegroundWindow( hwnd );
    if (!UpdateWindow( hwnd )) return fail( "UpdateWindow" );
    if (activate)
        printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
    pump_until( 10000, SETTLE_MS, hwnd, NULL, EXITED );
    insist = NULL;
    if (!print_rect( hwnd, "insisted", &rect )) return fail( "GetWindowRect" );
    if (!EqualRect( &rect, &monitor ))
    {
        printf( "gw2 test fullscreen: the insisted rect isn't the monitor's\n" );
        return 1;
    }
    if (through_1x1( hwnd, &monitor, "refused" )) return 1;

    printf( "gw2 test fullscreen: step 3, windowed, then the popup again\n" );
    if (go_windowed( hwnd, windowed, "windowed" )) return 1;
    begin_step();
    SetLastError( 0 );
    if (!SetWindowLongPtrW( hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE ) && GetLastError())
        return fail( "SetWindowLongPtr" );
    if (!SetWindowPos( hwnd, NULL, monitor.left, monitor.top, monitor.right - monitor.left,
                       monitor.bottom - monitor.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED ))
        return fail( "SetWindowPos" );
    /* past the window of a fight, so the 1x1 below has to make one of its own */
    pump_enter( FIGHT_MS, hwnd, NULL );
    if (!print_rect( hwnd, "taken", &rect )) return fail( "GetWindowRect" );
    if (through_1x1( hwnd, &monitor, "set again" )) return 1;

    printf( "gw2 test fullscreen: step 4, windowed and destroyed\n" );
    if (go_windowed( hwnd, windowed, "windowed again" )) return 1;
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );
    printf( "gw2 test fullscreen: passed\n" );
    return 0;
}

/* the largest mode smaller than the current one both ways that has room for <windowed> */
static BOOL smaller_mode( const RECT *windowed, DEVMODEW *found )
{
    DEVMODEW now = { .dmSize = sizeof(now) }, dm = { .dmSize = sizeof(dm) };
    DWORD i, best = 0;

    if (!EnumDisplaySettingsW( NULL, ENUM_CURRENT_SETTINGS, &now )) return FALSE;
    for (i = 0; EnumDisplaySettingsW( NULL, i, &dm ); i++)
    {
        if (dm.dmPelsWidth >= now.dmPelsWidth || dm.dmPelsHeight >= now.dmPelsHeight) continue;
        if (dm.dmPelsWidth < windowed->right + 100 || dm.dmPelsHeight < windowed->bottom + 100) continue;
        if (dm.dmPelsWidth * dm.dmPelsHeight <= best) continue;
        best = dm.dmPelsWidth * dm.dmPelsHeight;
        *found = dm;
    }
    return best != 0;
}

/* since the step began the game's window kept its client rect, and the driver kept it in the Space.
   <told>: it may tell the Space's frame again, the one the window has */
static int check_kept( HWND hwnd, const RECT *client, BOOL told, const char *when )
{
    static const char *said[] = { "fight", "exit reason=", "resize told" };
    RECT rect;
    int i, bad = 0;

    if (!GetClientRect( hwnd, &rect )) return fail( "GetClientRect" );
    printf( "gw2 test fullscreen: %s: client %ldx%ld, %d WM_SIZE\n", when, rect.right, rect.bottom, sizes );
    if (!EqualRect( &rect, client ) || sizes)
    {
        printf( "gw2 test fullscreen: %s: the window was resized from %ldx%ld\n", when, client->right, client->bottom );
        bad = 1;
    }
    for (i = 0; i < ARRAYSIZE(said) - (told ? 1 : 0); i++)
    {
        if (!driver_said( hwnd, NULL, said[i] )) continue;
        printf( "gw2 test fullscreen: %s: the driver said \"%s\"\n", when, said[i] );
        bad = 1;
    }
    return bad;
}

static char *finder[] = { (char *)"/usr/bin/open", (char *)"-a", (char *)"Finder", NULL };

/* GW2_TEST_NATIVEFS=latent and latent-retina, see the top */
static int test_latent( const WNDCLASSW *cls, const RECT *windowed, char *activate, BOOL retina )
{
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    DEVMODEW dm = { .dmSize = sizeof(dm) };
    char request[64];
    RECT rect;
    HWND hwnd;
    LONG ret;
    BOOL told;
    int bad = 0, scale = retina ? 2 : 1;

    hwnd = CreateWindowExW( 0, cls->lpszClassName, L"gw2 test fullscreen", WS_POPUP, windowed->left, windowed->top,
                            windowed->right - windowed->left, windowed->bottom - windowed->top, NULL, NULL,
                            cls->hInstance, NULL );
    if (!hwnd) return fail( "CreateWindowEx" );
    if (!GetModuleHandleW( L"winemac.drv" ) || !activate)
    {
        printf( "gw2 test fullscreen: latent needs the Mac driver and GW2_TEST_ACTIVATE\n" );
        return 1;
    }
    printf( "gw2 test fullscreen: step 1, a small popup and Finder in front, hwnd %#lx\n", handle( hwnd ) );
    begin_step();
    /* the first window shown makes the process a regular application, which also asks to be active */
    ShowWindow( hwnd, SW_SHOWNOACTIVATE );
    pump( 1500 );
    snprintf( request, sizeof(request), "request=(%ld,%ld)-(%ld,%ld)pt", windowed->left / scale, windowed->top / scale,
              windowed->right / scale, windowed->bottom / scale );
    if (!driver_said( hwnd, request, NULL ))
    {
        printf( "gw2 test fullscreen: the driver has no %s, so the Retina scale isn't %d\n", request, scale );
        bad = 1;
    }
    /* the line from before that activation doesn't say that Finder took the front */
    if (driver_said( hwnd, "active=1", NULL )) begin_step();
    printf( "gw2 test fullscreen: open exited with %ld\n", run_unix( finder ) );
    pump_until( 4000, SETTLE_MS, hwnd, "shown=1 active=0", NULL );
    if (!smaller_mode( windowed, &dm ))
    {
        printf( "gw2 test fullscreen: no smaller mode here\n" );
        if (!bad) printf( "gw2 test fullscreen: passed\n" );
        return bad;
    }
    if (!driver_said( hwnd, "shown=1 active=0", NULL ))
    {
        printf( "gw2 test fullscreen: not in the background\n" );
        if (!bad) printf( "gw2 test fullscreen: passed\n" );
        return bad;
    }

    printf( "gw2 test fullscreen: step 2, in the background, the mode %lux%lu and a popup covering the monitor\n",
            dm.dmPelsWidth, dm.dmPelsHeight );
    begin_step();
    if ((ret = ChangeDisplaySettingsW( &dm, CDS_FULLSCREEN )) != DISP_CHANGE_SUCCESSFUL)
    {
        printf( "gw2 test fullscreen: ChangeDisplaySettings returned %ld\n", ret );
        return 1;
    }
    if (!GetMonitorInfoW( MonitorFromPoint( (POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY ), &mi ))
        return fail( "GetMonitorInfo" );
    if (!SetWindowPos( hwnd, NULL, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                       mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOZORDER | SWP_NOACTIVATE ))
        return fail( "SetWindowPos" );
    pump( 1500 );
    if (driver_said( hwnd, "active=1", NULL ))
        printf( "gw2 test fullscreen: not in the background\n" );
    else
    {
        if (!print_rect( hwnd, "background", &rect )) return fail( "GetWindowRect" );
        if (!EqualRect( &rect, &mi.rcMonitor ))
        {
            printf( "gw2 test fullscreen: the window was moved off the monitor's rect in the background\n" );
            bad = 1;
        }

        printf( "gw2 test fullscreen: step 3, in front\n" );
        begin_step();
        printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
        pump_until( 8000, FIGHT_MS, hwnd, "active=1 qualifies=1", ENTERED );
        in_space = driver_said( hwnd, NULL, ENTERED );
        /* where nothing brought it to the front winemac.zsh warns */
        if (driver_said( hwnd, "active=1", NULL ))
        {
            if (!in_space || !driver_said( hwnd, "active=1 qualifies=1", NULL ))
            {
                printf( "gw2 test fullscreen: in front, but the window didn't qualify and enter\n" );
                bad = 1;
            }
            if (!GetMonitorInfoW( MonitorFromPoint( (POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY ), &mi ))
                return fail( "GetMonitorInfo" );
            if (mi.rcMonitor.right - mi.rcMonitor.left != dm.dmPelsWidth ||
                mi.rcMonitor.bottom - mi.rcMonitor.top != dm.dmPelsHeight)
            {
                printf( "gw2 test fullscreen: the monitor is %ldx%ld, not the mode\n",
                        mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top );
                bad = 1;
            }
            if (!print_rect( hwnd, "in front", &rect )) return fail( "GetWindowRect" );
            /* below a camera housing the Space is shorter than the monitor, and the driver tells that */
            told = driver_said( hwnd, NULL, "resize told" );
            if (told && rect.top > mi.rcMonitor.top) rect.top = mi.rcMonitor.top;
            if (!EqualRect( &rect, &mi.rcMonitor ))
            {
                printf( "gw2 test fullscreen: the window isn't at the monitor's rect\n" );
                bad = 1;
            }
        }
    }

    printf( "gw2 test fullscreen: step 4, windowed, the user's mode and destroyed\n" );
    bad |= go_windowed( hwnd, windowed, "windowed" );
    ChangeDisplaySettingsW( NULL, 0 );
    pump( 1500 );
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );
    if (!bad) printf( "gw2 test fullscreen: passed\n" );
    return bad;
}

/* GW2_TEST_NATIVEFS=givenback, see the top */
static int test_given_back( const WNDCLASSW *cls, const RECT *windowed, char *activate )
{
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    DEVMODEW dm = { .dmSize = sizeof(dm) };
    RECT client;
    HWND hwnd;
    LONG ret;
    BOOL told;
    int bad = 0;

    /* a window of the desktop's loads the driver */
    hwnd = CreateWindowExW( 0, cls->lpszClassName, L"gw2 test fullscreen", WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                            cls->hInstance, NULL );
    if (!hwnd) return fail( "CreateWindowEx" );
    if (!GetModuleHandleW( L"winemac.drv" ) || !activate)
    {
        printf( "gw2 test fullscreen: givenback needs the Mac driver and GW2_TEST_ACTIVATE\n" );
        return 1;
    }
    ShowWindow( hwnd, SW_SHOW );
    SetForegroundWindow( hwnd );
    /* a mode set while inactive would wait for the activation */
    printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
    if (!smaller_mode( windowed, &dm ))
    {
        printf( "gw2 test fullscreen: no smaller mode here\n" );
        printf( "gw2 test fullscreen: passed\n" );
        return 0;
    }
    if ((ret = ChangeDisplaySettingsW( &dm, CDS_FULLSCREEN )) != DISP_CHANGE_SUCCESSFUL)
    {
        printf( "gw2 test fullscreen: ChangeDisplaySettings returned %ld\n", ret );
        return 1;
    }
    pump( 1500 );
    if (!GetMonitorInfoW( MonitorFromPoint( (POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY ), &mi ))
        return fail( "GetMonitorInfo" );
    printf( "gw2 test fullscreen: step 1, a popup covering the monitor at the mode %lux%lu, hwnd %#lx\n",
            dm.dmPelsWidth, dm.dmPelsHeight, handle( hwnd ) );
    begin_step();
    if (!SetWindowPos( hwnd, NULL, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                       mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOZORDER | SWP_NOACTIVATE ))
        return fail( "SetWindowPos" );
    pump_enter( FIGHT_MS, hwnd, NULL );
    if (in_space)
    {
        if (!GetClientRect( hwnd, &client )) return fail( "GetClientRect" );
        /* below a camera housing the Space is shorter than the monitor: a display change has it told again */
        told = driver_said( hwnd, NULL, "resize told" );

        printf( "gw2 test fullscreen: step 2, Finder in front\n" );
        begin_step();
        sizes = 0;
        ret = run_unix( finder );
        printf( "gw2 test fullscreen: open exited with %ld\n", ret );
        pump_until( 6000, FIGHT_MS, hwnd, "active=0 space=1 givenback=1", NULL );
        if (!driver_said( hwnd, "active=0 space=1 givenback=1", NULL ))
        {
            printf( "gw2 test fullscreen: the display's mode wasn't given back\n" );
            bad = 1;
        }
        bad |= check_kept( hwnd, &client, FALSE, "inactive" );

        printf( "gw2 test fullscreen: step 3, in front again\n" );
        begin_step();
        sizes = 0;
        printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
        pump_until( 8000, FIGHT_MS, hwnd, "active=1 activespace=1 space=1 givenback=0", NULL );
        if (!driver_said( hwnd, "active=1 activespace=1 space=1 givenback=0", NULL ))
        {
            printf( "gw2 test fullscreen: the hold didn't end\n" );
            bad = 1;
        }
        bad |= check_kept( hwnd, &client, told, "active again" );
    }

    printf( "gw2 test fullscreen: step 4, windowed, the user's mode and destroyed\n" );
    bad |= go_windowed( hwnd, windowed, "windowed" );
    ChangeDisplaySettingsW( NULL, 0 );
    pump( 1500 );
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );
    if (!bad) printf( "gw2 test fullscreen: passed\n" );
    return bad;
}

int main( void )
{
    WNDCLASSW cls = { .lpfnWndProc = window_proc, .lpszClassName = L"gw2 test fullscreen" };
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    const RECT windowed = { 100, 100, 740, 580 };
    RECT rect, in_space;
    const char *mode = getenv( "GW2_TEST_NATIVEFS" );
    char *activate = getenv( "GW2_TEST_ACTIVATE" );
    HWND hwnd;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (!mode)
    {
        printf( "gw2 test fullscreen: GW2_TEST_NATIVEFS isn't set, nothing to do\n" );
        printf( "gw2 test fullscreen: passed\n" );
        return 0;
    }
    if (!strcmp( mode, "prepare" ))
    {
        if (set_option( L"Software\\Wine\\Mac Driver", L"MonitorBelowHousing" )) return 1;
        printf( "gw2 test fullscreen: MonitorBelowHousing=y for the prefix\n" );
        printf( "gw2 test fullscreen: passed\n" );
        return 0;
    }
    if (!strcmp( mode, "prepare-retina" ))
    {
        if (set_option( L"Software\\Wine\\Mac Driver", L"RetinaMode" )) return 1;
        printf( "gw2 test fullscreen: RetinaMode=y for the prefix\n" );
        printf( "gw2 test fullscreen: passed\n" );
        return 0;
    }
    if (strcmp( mode, "on" ) && strcmp( mode, "off" ) && strcmp( mode, "housing" ) &&
        strcmp( mode, "givenback" ) && strcmp( mode, "latent" ) && strcmp( mode, "latent-retina" ))
    {
        printf( "gw2 test fullscreen: GW2_TEST_NATIVEFS is on, off, prepare, housing, givenback, prepare-retina, "
                "latent-retina or latent, not %s\n", mode );
        return 1;
    }
    if (strcmp( mode, "off" ))
    {
        if (set_option( L"Software\\Wine\\AppDefaults\\fullscreen.exe\\Mac Driver", L"NativeFullscreen" )) return 1;
        printf( "gw2 test fullscreen: NativeFullscreen=y for fullscreen.exe\n" );
    }
    else printf( "gw2 test fullscreen: NativeFullscreen unset\n" );
    if (strcmp( mode, "off" ) && !(driver_log = getenv( "GW2_TEST_NATIVEFS_LOG" )))
    {
        printf( "gw2 test fullscreen: %s needs GW2_TEST_NATIVEFS_LOG\n", mode );
        return 1;
    }

    cls.hInstance = GetModuleHandleW( NULL );
    cls.hbrBackground = GetStockObject( DKGRAY_BRUSH );
    if (!RegisterClassW( &cls )) return fail( "RegisterClass" );
    if (!strcmp( mode, "housing" )) return test_housing( &cls, &windowed, activate );
    if (!strcmp( mode, "givenback" )) return test_given_back( &cls, &windowed, activate );
    if (!strcmp( mode, "latent" )) return test_latent( &cls, &windowed, activate, FALSE );
    if (!strcmp( mode, "latent-retina" )) return test_latent( &cls, &windowed, activate, TRUE );
    if (!GetMonitorInfoW( MonitorFromPoint( (POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY ), &mi ))
        return fail( "GetMonitorInfo" );
    hwnd = CreateWindowExW( 0, cls.lpszClassName, L"gw2 test fullscreen", WS_POPUP, mi.rcMonitor.left,
                            mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                            mi.rcMonitor.bottom - mi.rcMonitor.top, NULL, NULL, cls.hInstance, NULL );
    if (!GetModuleHandleW( L"winemac.drv" ))
    {
        printf( "gw2 test fullscreen: no Mac driver, the window was %s\n", hwnd ? "made by the null driver" : "refused" );
        if (hwnd) DestroyWindow( hwnd );
        printf( "gw2 test fullscreen: passed\n" );
        return 0;
    }
    printf( "gw2 test fullscreen: the Mac driver started\n" );
    if (!hwnd) return fail( "CreateWindowEx" );
    if (getenv( "WINE_MACDRV_FAKE_HOUSING" ) && mi.rcMonitor.top)
    {
        printf( "gw2 test fullscreen: MonitorBelowHousing unset, but the monitor starts at %ld\n", mi.rcMonitor.top );
        return 1;
    }

    printf( "gw2 test fullscreen: step 1, Windowed Fullscreen, a popup covering the monitor (%ld,%ld)-(%ld,%ld), hwnd %#lx\n",
            mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom, handle( hwnd ) );
    begin_step();
    ShowWindow( hwnd, SW_SHOW );
    SetForegroundWindow( hwnd );
    if (!UpdateWindow( hwnd )) return fail( "UpdateWindow" );
    if (activate)
        printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
    pump_enter( SETTLE_MS, hwnd, "qualifies=1 maximized=0" );
    printf( "gw2 test fullscreen: the window %s the foreground window\n", GetForegroundWindow() == hwnd ? "is" : "isn't" );
    if (!print_rect( hwnd, "fullscreen", &rect )) return fail( "GetWindowRect" );

    printf( "gw2 test fullscreen: step 2, windowed: the style, then the rect\n" );
    if (go_windowed( hwnd, &windowed, "windowed" )) return 1;

    printf( "gw2 test fullscreen: step 3, Fullscreen as I take GW2 to make it: borderless, then maximized\n" );
    begin_step();
    SetLastError( 0 );
    if (!SetWindowLongPtrW( hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE ) && GetLastError())
        return fail( "SetWindowLongPtr" );
    if (!SetWindowPos( hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED ))
        return fail( "SetWindowPos" );
    ShowWindow( hwnd, SW_MAXIMIZE );
    pump_enter( SETTLE_MS, hwnd, "qualifies=1 maximized=1" );
    /* in the Space the rect may be the Space's content, below a notch */
    if (!print_rect( hwnd, "in fullscreen", &in_space )) return fail( "GetWindowRect" );
    if (!IsZoomed( hwnd ))
    {
        printf( "gw2 test fullscreen: the window isn't maximized any more\n" );
        return 1;
    }

    printf( "gw2 test fullscreen: step 4, made layered with per-pixel alpha\n" );
    begin_step();
    if (draw_layered( hwnd, &in_space )) return 1;
    pump_exit( hwnd, "qualifies=0 shown=1 maximized=1 seethrough=1" );
    if (!print_rect( hwnd, "maximized", &rect )) return fail( "GetWindowRect" );
    if (!EqualRect( &rect, &in_space ) || !IsZoomed( hwnd ))
    {
        printf( "gw2 test fullscreen: the window isn't maximized at step 3's rect\n" );
        return 1;
    }

    printf( "gw2 test fullscreen: step 5, windowed again: restored, not layered, then the title bar and the rect\n" );
    ShowWindow( hwnd, SW_RESTORE );
    if (set_ex_style( hwnd, 0 )) return 1;
    if (go_windowed( hwnd, &windowed, "windowed again" )) return 1;

    printf( "gw2 test fullscreen: step 6, destroyed\n" );
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );

    if (must_not_qualify( "step 7a", "a maximized window with a title bar",
                          "qualifies=0 shown=1 maximized=1 seethrough=0 borderless=0", 0, WS_OVERLAPPEDWINDOW, &windowed ) ||
        must_not_qualify( "step 7b", "a maximized borderless window on no screen",
                          "qualifies=0 shown=1 maximized=1 seethrough=0 borderless=1 screen=0 offscreens=1", 0, WS_POPUP | WS_MAXIMIZE,
                          &(RECT){ -20000, -20000, -19360, -19520 } ) ||
        must_not_qualify( "step 7c", "a maximized layered window at 80% opacity",
                          "qualifies=0 shown=1 maximized=1 seethrough=1 borderless=1 !screen=0", WS_EX_LAYERED, WS_POPUP, &windowed ))
        return 1;
    printf( "gw2 test fullscreen: passed\n" );
    return 0;
}
