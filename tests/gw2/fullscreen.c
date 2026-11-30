/* gw2 (jdrly/gw2-on-mac#422): native fullscreen, the Mac driver's NativeFullscreen option. A
 * borderless window that covers the primary monitor, as GW2's Windowed Fullscreen and DXMT's
 * Fullscreen make it, goes into a fullscreen Space of its own, and comes out when it is windowed.
 *
 * With GW2_TEST_NATIVEFS=on it first writes NativeFullscreen=y under
 * HKCU\Software\Wine\AppDefaults\fullscreen.exe\Mac Driver, before anything loads the driver,
 * which reads the option once, when it starts. With off it writes nothing, so the option is unset.
 * Then, where the Mac driver starts:
 * 1. a WS_POPUP window covering the primary monitor, shown and made the foreground window, for
 *    6 s: the driver enters after 300 ms of qualifying, and AppKit's animation takes about 1 s.
 *    The driver enters only while the application is the active one, which nothing makes a Wine
 *    process on GitHub's runner. With GW2_TEST_ACTIVATE, the path of tests/gw2/native/activate
 *    (built natively), it first runs that, which sends this process the activate Apple event and
 *    says whether it came to the front; the 6 s start after it
 * 2. windowed: the style first, then the rect, 5 ms apart, as DXMT's LeaveFullscreenMode does, for
 *    4 s: the driver leaves 150 ms after the last change
 * 3. destroyed
 * It prints whether the window was the foreground window in step 1, and the window's rect at the
 * end of steps 1 and 2. At the end of step 2 that has to be the rect it asked for, with the option
 * set and unset: leaving the Space puts the window where Windows asked. The workflow reads the
 * NATIVEFS lines from the log (warn+nativefs).
 *
 * Without GW2_TEST_NATIVEFS, or without the Mac driver, it says so and passes: the matrix runs
 * every program. Prints "gw2 test fullscreen: passed", or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static LONG (WINAPI *p__wine_unix_spawnvp)( char * const argv[], int wait );
static char *activate_argv[2];
static LONG activate_status;

static int fail( const char *what )
{
    printf( "gw2 test fullscreen: %s failed (error %lu)\n", what, GetLastError() );
    return 1;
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

static DWORD WINAPI activate_thread( void *arg )
{
    activate_status = p__wine_unix_spawnvp( activate_argv, 1 );
    return 0;
}

/* runs activate on a thread of its own and takes the window's messages until it exits: the
   activation reaches the window as messages. Returns its exit status, or -1 if it didn't run. */
static LONG run_activate( char *path )
{
    HANDLE thread;
    MSG msg;

    if (!(p__wine_unix_spawnvp = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "__wine_unix_spawnvp" )))
        return -1;
    activate_argv[0] = path;
    activate_argv[1] = NULL;
    if (!(thread = CreateThread( NULL, 0, activate_thread, NULL, 0, NULL ))) return -1;
    while (MsgWaitForMultipleObjects( 1, &thread, FALSE, INFINITE, QS_ALLINPUT ) != WAIT_OBJECT_0)
    {
        while (PeekMessageW( &msg, NULL, 0, 0, PM_REMOVE ))
        {
            TranslateMessage( &msg );
            DispatchMessageW( &msg );
        }
    }
    CloseHandle( thread );
    return activate_status;
}

/* prints the window's rect; FALSE when it can't be read */
static BOOL print_rect( HWND hwnd, const char *when, RECT *r )
{
    if (!GetWindowRect( hwnd, r )) return FALSE;
    printf( "gw2 test fullscreen: %s rect (%ld,%ld)-(%ld,%ld)\n", when, r->left, r->top, r->right, r->bottom );
    return TRUE;
}

int main( void )
{
    WNDCLASSW cls = { .lpfnWndProc = DefWindowProcW, .lpszClassName = L"gw2 test fullscreen" };
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    const RECT windowed = { 100, 100, 740, 580 };
    RECT rect;
    const char *mode = getenv( "GW2_TEST_NATIVEFS" );
    char *activate = getenv( "GW2_TEST_ACTIVATE" );
    HKEY key;
    LONG err;
    HWND hwnd;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (!mode)
    {
        printf( "gw2 test fullscreen: GW2_TEST_NATIVEFS isn't set, nothing to do\n" );
        printf( "gw2 test fullscreen: passed\n" );
        return 0;
    }
    if (strcmp( mode, "on" ) && strcmp( mode, "off" ))
    {
        printf( "gw2 test fullscreen: GW2_TEST_NATIVEFS is on or off, not %s\n", mode );
        return 1;
    }
    if (!strcmp( mode, "on" ))
    {
        err = RegCreateKeyExW( HKEY_CURRENT_USER, L"Software\\Wine\\AppDefaults\\fullscreen.exe\\Mac Driver", 0, NULL,
                               0, KEY_SET_VALUE, NULL, &key, NULL );
        if (err) { SetLastError( err ); return fail( "RegCreateKeyEx" ); }
        err = RegSetValueExW( key, L"NativeFullscreen", 0, REG_SZ, (const BYTE *)L"y", sizeof(L"y") );
        RegCloseKey( key );
        if (err) { SetLastError( err ); return fail( "RegSetValueEx" ); }
        printf( "gw2 test fullscreen: NativeFullscreen=y for fullscreen.exe\n" );
    }
    else printf( "gw2 test fullscreen: NativeFullscreen unset\n" );

    cls.hInstance = GetModuleHandleW( NULL );
    cls.hbrBackground = GetStockObject( DKGRAY_BRUSH );
    if (!RegisterClassW( &cls )) return fail( "RegisterClass" );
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

    printf( "gw2 test fullscreen: step 1, a popup covering the monitor (%ld,%ld)-(%ld,%ld)\n",
            mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom );
    ShowWindow( hwnd, SW_SHOW );
    SetForegroundWindow( hwnd );
    if (!UpdateWindow( hwnd )) return fail( "UpdateWindow" );
    if (activate)
        printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
    pump( 6000 );
    printf( "gw2 test fullscreen: the window %s the foreground window\n", GetForegroundWindow() == hwnd ? "is" : "isn't" );
    if (!print_rect( hwnd, "fullscreen", &rect )) return fail( "GetWindowRect" );

    printf( "gw2 test fullscreen: step 2, windowed: the style, then the rect\n" );
    SetLastError( 0 );
    if (!SetWindowLongPtrW( hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE ) && GetLastError())
        return fail( "SetWindowLongPtr" );
    Sleep( 5 );
    if (!SetWindowPos( hwnd, NULL, windowed.left, windowed.top, windowed.right - windowed.left,
                       windowed.bottom - windowed.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED ))
        return fail( "SetWindowPos" );
    pump( 4000 );
    /* 4 s of messages: a frame Cocoa changed has come back as WM_WINDOWPOSCHANGED by now */
    if (!print_rect( hwnd, "windowed", &rect )) return fail( "GetWindowRect" );
    if (!EqualRect( &rect, &windowed ))
    {
        printf( "gw2 test fullscreen: the windowed rect isn't the one asked for, (%ld,%ld)-(%ld,%ld)\n",
                windowed.left, windowed.top, windowed.right, windowed.bottom );
        return 1;
    }

    printf( "gw2 test fullscreen: step 3, destroyed\n" );
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );
    printf( "gw2 test fullscreen: passed\n" );
    return 0;
}
