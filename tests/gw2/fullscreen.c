/* gw2 (jdrly/gw2-on-mac#422, #435): native fullscreen, the Mac driver's NativeFullscreen option.
 * A borderless window that covers the primary monitor, as GW2's Windowed Fullscreen makes it, or
 * is maximized there, as I take its DX11 Fullscreen to do, goes into a fullscreen Space of its own,
 * and comes out when it is windowed.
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
 * 3. GW2's DX11 Fullscreen as I take it (jdrly/gw2-on-mac#435): the style made WS_POPUP, then
 *    the window maximized, which puts a window without a title bar at the monitor's rect, for 6 s:
 *    the driver enters, and the window has to stay maximized
 * 4. the same window made layered and drawn with UpdateLayeredWindow, per-pixel alpha, for 4 s:
 *    see-through, it no longer qualifies and the driver leaves (reason other), and Wine has to keep
 *    it maximized at the rect it had in the Space, the monitor's on a screen without a notch
 * 5. windowed again, as GW2 leaves fullscreen: restored, not layered, then the title bar and the
 *    windowed rect, for 4 s
 * 6. destroyed
 * 7. three windows that must not qualify, 2 s each and destroyed: a maximized window with a title
 *    bar, a maximized borderless window on no screen, and a maximized layered window at 80%
 *    opacity, as a launcher's
 * It prints each window's handle, whether the window was the foreground window in step 1, and its
 * rect at the end of steps 1 to 5. At the end of steps 2 and 5 that has to be the rect it asked
 * for, and at the end of step 4 step 3's, maximized, with the option set and unset: leaving the
 * Space puts the window where Windows asked. The workflow reads the NATIVEFS lines from the
 * log (warn+nativefs): their facts lines say which windows qualified, and why the others didn't.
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
    printf( "gw2 test fullscreen: %s rect (%ld,%ld)-(%ld,%ld)%s\n", when, r->left, r->top, r->right, r->bottom,
            IsZoomed( hwnd ) ? ", maximized" : "" );
    return TRUE;
}

/* the handle as the driver's facts lines print it */
static unsigned long handle( HWND hwnd )
{
    return (unsigned long)(ULONG_PTR)hwnd;
}

/* goes windowed: the style first, then the rect, 5 ms apart, for 4 s; 0 when the window ends at
   the windowed rect, not maximized */
static int go_windowed( HWND hwnd, const RECT *windowed, const char *when )
{
    RECT rect;

    SetLastError( 0 );
    if (!SetWindowLongPtrW( hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE ) && GetLastError())
        return fail( "SetWindowLongPtr" );
    Sleep( 5 );
    if (!SetWindowPos( hwnd, NULL, windowed->left, windowed->top, windowed->right - windowed->left,
                       windowed->bottom - windowed->top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED ))
        return fail( "SetWindowPos" );
    pump( 4000 );
    /* 4 s of messages: a frame Cocoa changed has come back as WM_WINDOWPOSCHANGED by now */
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

/* a window that must not qualify, maximized and shown for 2 s, then destroyed; <style> may carry
   WS_MAXIMIZE already, for a window that has to stay where it was created */
static int must_not_qualify( const char *step, const char *what, DWORD ex_style, DWORD style, const RECT *r )
{
    HWND hwnd = CreateWindowExW( ex_style, L"gw2 test fullscreen", L"gw2 test fullscreen", style & ~WS_MAXIMIZE,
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
    pump( 2000 );
    if (!IsZoomed( hwnd ))
    {
        printf( "gw2 test fullscreen: %s isn't maximized\n", step );
        return 1;
    }
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    pump( 250 );
    return 0;
}

int main( void )
{
    WNDCLASSW cls = { .lpfnWndProc = DefWindowProcW, .lpszClassName = L"gw2 test fullscreen" };
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    const RECT windowed = { 100, 100, 740, 580 };
    RECT rect, in_space;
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

    printf( "gw2 test fullscreen: step 1, Windowed Fullscreen, a popup covering the monitor (%ld,%ld)-(%ld,%ld), hwnd %#lx\n",
            mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom, handle( hwnd ) );
    ShowWindow( hwnd, SW_SHOW );
    SetForegroundWindow( hwnd );
    if (!UpdateWindow( hwnd )) return fail( "UpdateWindow" );
    if (activate)
        printf( "gw2 test fullscreen: activate exited with %ld\n", run_activate( activate ) );
    pump( 6000 );
    printf( "gw2 test fullscreen: the window %s the foreground window\n", GetForegroundWindow() == hwnd ? "is" : "isn't" );
    if (!print_rect( hwnd, "fullscreen", &rect )) return fail( "GetWindowRect" );

    printf( "gw2 test fullscreen: step 2, windowed: the style, then the rect\n" );
    if (go_windowed( hwnd, &windowed, "windowed" )) return 1;

    printf( "gw2 test fullscreen: step 3, Fullscreen as I take GW2 to make it: borderless, then maximized\n" );
    SetLastError( 0 );
    if (!SetWindowLongPtrW( hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE ) && GetLastError())
        return fail( "SetWindowLongPtr" );
    if (!SetWindowPos( hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED ))
        return fail( "SetWindowPos" );
    ShowWindow( hwnd, SW_MAXIMIZE );
    pump( 6000 );
    /* in the Space the rect may be the Space's content, below a notch */
    if (!print_rect( hwnd, "in fullscreen", &in_space )) return fail( "GetWindowRect" );
    if (!IsZoomed( hwnd ))
    {
        printf( "gw2 test fullscreen: the window isn't maximized any more\n" );
        return 1;
    }

    printf( "gw2 test fullscreen: step 4, made layered with per-pixel alpha\n" );
    if (draw_layered( hwnd, &in_space )) return 1;
    pump( 4000 );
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

    if (must_not_qualify( "step 7a", "a maximized window with a title bar", 0, WS_OVERLAPPEDWINDOW, &windowed ) ||
        must_not_qualify( "step 7b", "a maximized borderless window on no screen", 0, WS_POPUP | WS_MAXIMIZE,
                          &(RECT){ -20000, -20000, -19360, -19520 } ) ||
        must_not_qualify( "step 7c", "a maximized layered window at 80% opacity", WS_EX_LAYERED, WS_POPUP, &windowed ))
        return 1;
    printf( "gw2 test fullscreen: passed\n" );
    return 0;
}
