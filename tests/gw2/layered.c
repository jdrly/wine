/* gw2 (jdrly/gw2-on-mac#57): a layered window drawn the way the GW2 launcher draws its own. It is
 * shown, then UpdateLayeredWindow gives it 600 frames, every third with new pixels and the two
 * after it equal to it. Each call flushes the window surface once, so with WINEDEBUG=+macsurface
 * the Mac driver prints its line at the 600th: "600 flushes, 400 skipped" under
 * WINE_MACDRV_SURFACE=copy,skip, "0 skipped" without it. The workflow reads that line in the log.
 * Without the Mac driver, win32u's null driver refuses the window (window.c says why): then it
 * says so and passes, as the matrix runs every program under the engine's driver too.
 *
 * With GW2_TEST_OVERLAY, a Unix path to native/app_overlay, it is an overlay such as Blish HUD's
 * instead (jdrly/gw2-on-mac#592): a layered and transparent window with a Metal view, over a green
 * window of a second process of this program. It changes the styles step by step. In each step
 * app_overlay looks at the screen from outside Wine and clicks once, and the program prints how
 * many clicks each window got. The second process is the frontmost application, brought there by
 * GW2_TEST_ACTIVATE, a Unix path to native/activate. In between Finder is, and the overlay must not
 * float (jdrly/gw2-on-mac#610). tests/gw2/winemac.zsh compares all that with the driver's trace.
 *
 * Prints "gw2 test layered: passed" and exits 0 when every call succeeded, or names what failed
 * and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define FRAMES 600
#define WIDTH 256
#define HEIGHT 128

static int fail( const char *what )
{
    printf( "gw2 test layered: %s failed (error %lu)\n", what, GetLastError() );
    return 1;
}

static void pump( void )
{
    MSG msg;

    while (PeekMessageW( &msg, NULL, 0, 0, PM_REMOVE ))
    {
        TranslateMessage( &msg );
        DispatchMessageW( &msg );
    }
}

/* DXMT's calls for a window's Metal view, from the engine's winemetal.dll. Neither needs a GPU, and
   Vulkan does: the engine's has no device on GitHub's runner. */
static UINT64 (*p_CreateMetalViewFromHWND)( INT_PTR hwnd, UINT64 device, UINT64 *layer );
static void (*p_ReleaseMetalView)( UINT64 view );

#define LOWER_CLASS L"gw2 test lower"
#define LOWER_WIDTH 333 /* app_overlay knows the lower window by it */
#define WM_CLICKS (WM_APP + 1)
#define WM_ACTIVATE_APP (WM_APP + 2)
#define OVERLAY_STYLE (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)

static LONG (WINAPI *p__wine_unix_spawnvp)( char *const argv[], int wait );
static char *look_argv[5];
static LONG spawn_status;
static int clicks;

static BOOL run_native( char **argv );

static BOOL find_spawnvp( void )
{
    p__wine_unix_spawnvp = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "__wine_unix_spawnvp" );
    return p__wine_unix_spawnvp != NULL;
}

/* both processes' windows: counts the clicks, and never comes to the front for one */
static LRESULT CALLBACK click_proc( HWND hwnd, UINT msg, WPARAM wp, LPARAM lp )
{
    switch (msg)
    {
    case WM_LBUTTONDOWN: return ++clicks;
    case WM_CLICKS: return clicks;
    case WM_ACTIVATE_APP:
    {
        char *argv[] = { getenv( "GW2_TEST_ACTIVATE" ), NULL };

        return argv[0] && run_native( argv );
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW( hwnd, msg, wp, lp );
}

static void pump_for( DWORD ms )
{
    DWORD start = GetTickCount();

    while (GetTickCount() - start < ms)
    {
        pump();
        Sleep( 10 );
    }
}

static BOOL register_class( const WCHAR *name, COLORREF color )
{
    WNDCLASSW cls = { .lpfnWndProc = click_proc, .lpszClassName = name, .hInstance = GetModuleHandleW( NULL ),
                      .hbrBackground = CreateSolidBrush( color ) };

    return RegisterClassW( &cls ) != 0;
}

/* the second process: a green window until it gets WM_CLOSE */
static int lower( void )
{
    HWND hwnd;
    MSG msg;

    if (!find_spawnvp()) return fail( "finding __wine_unix_spawnvp" );
    if (!register_class( LOWER_CLASS, RGB( 0, 255, 0 ) )) return fail( "RegisterClass for the lower window" );
    if (!(hwnd = CreateWindowExW( WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, LOWER_CLASS, L"gw2 test lower",
                                  WS_POPUP, 300, 300, LOWER_WIDTH, 240, NULL, NULL, GetModuleHandleW( NULL ), NULL )))
        return fail( "CreateWindowEx for the lower window" );
    ShowWindow( hwnd, SW_SHOWNOACTIVATE );
    while (IsWindow( hwnd ) && GetMessageW( &msg, NULL, 0, 0 ) > 0) DispatchMessageW( &msg );
    return 0;
}

static DWORD WINAPI spawn_thread( void *arg )
{
    spawn_status = p__wine_unix_spawnvp( arg, 1 );
    return 0;
}

/* runs a program outside Wine while this thread takes the window's messages, and returns whether it
   exited with 0 */
static BOOL run_native( char **argv )
{
    HANDLE thread = CreateThread( NULL, 0, spawn_thread, argv, 0, NULL );

    if (!thread) return FALSE;
    while (WaitForSingleObject( thread, 0 ) == WAIT_TIMEOUT) pump_for( 10 );
    CloseHandle( thread );
    return !spawn_status;
}

/* ends a step: app_overlay looks and clicks while this thread takes the window's messages, then the
   clicks each window got since the last step */
static BOOL look( HWND lower_hwnd )
{
    static int before, lower_before;
    int now;

    pump_for( 700 );
    if (!run_native( look_argv )) return FALSE;
    pump_for( 500 );
    now = SendMessageW( lower_hwnd, WM_CLICKS, 0, 0 );
    printf( "gw2 test layered: overlay: clicks own=%d lower=%d\n", clicks - before, now - lower_before );
    before = clicks;
    lower_before = now;
    return TRUE;
}

static void step( const char *name )
{
    printf( "gw2 test layered: overlay: step %s\n", name );
}

/* orders the window in again, above the lower one: a click may have brought that up, and the driver
   puts a new topmost window behind the other topmost ones */
static void raise_window( HWND hwnd )
{
    step( "raise" );
    ShowWindow( hwnd, SW_HIDE );
    ShowWindow( hwnd, SW_SHOWNOACTIVATE );
    pump_for( 300 );
}

static BOOL set_ex_style( HWND hwnd, DWORD style )
{
    return SetWindowLongW( hwnd, GWL_EXSTYLE, style ) != 0;
}

/* what the Metal view shows stays clear, as nothing presents to it */
static UINT64 create_metal_view( HWND hwnd )
{
    UINT64 layer = 0, view = p_CreateMetalViewFromHWND( (INT_PTR)hwnd, 0, &layer );

    return layer ? view : 0;
}

static int overlay_steps( HWND lower_hwnd )
{
    char *native_argv[] = { look_argv[0], look_argv[1], look_argv[2], (char *)"native", NULL };
    HMODULE winemetal = LoadLibraryW( L"winemetal.dll" );
    UINT64 view;
    HWND hwnd;

    if (!winemetal || !(p_CreateMetalViewFromHWND = (void *)GetProcAddress( winemetal, "CreateMetalViewFromHWND" )) ||
        !(p_ReleaseMetalView = (void *)GetProcAddress( winemetal, "ReleaseMetalView" )))
        return fail( "loading winemetal.dll" );
    if (!register_class( L"gw2 test overlay", RGB( 0, 0, 255 ) )) return fail( "RegisterClass for the overlay" );

    if (!SendMessageW( lower_hwnd, WM_ACTIVATE_APP, 0, 0 )) return fail( "bringing the lower window's process to the front" );
    step( "lower" );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    /* on a fresh system macOS answers the first look with a dialog, which takes the front (ADR 0040) */
    if (!SendMessageW( lower_hwnd, WM_ACTIVATE_APP, 0, 0 )) return fail( "keeping the lower window's process in front" );

    step( "overlay" );
    if (!(hwnd = CreateWindowExW( OVERLAY_STYLE, L"gw2 test overlay", L"gw2 test overlay", WS_POPUP, 320, 320, 293, 200,
                                  NULL, NULL, GetModuleHandleW( NULL ), NULL )))
        return fail( "CreateWindowEx for the overlay" );
    ShowWindow( hwnd, SW_SHOWNOACTIVATE );
    if (!SetLayeredWindowAttributes( hwnd, 0, 255, LWA_ALPHA )) return fail( "SetLayeredWindowAttributes" );
    pump_for( 300 );
    if (!(view = create_metal_view( hwnd ))) return fail( "the overlay's Metal view" );
    raise_window( hwnd );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd );

    step( "native" );
    if (!run_native( native_argv )) return fail( "app_overlay with a native window" );
    step( "back" );
    if (!SendMessageW( lower_hwnd, WM_ACTIVATE_APP, 0, 0 )) return fail( "bringing the lower window's process back" );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd );

    step( "transparent-off" );
    if (!set_ex_style( hwnd, OVERLAY_STYLE & ~WS_EX_TRANSPARENT )) return fail( "clearing WS_EX_TRANSPARENT" );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd );

    step( "transparent-on" );
    if (!set_ex_style( hwnd, OVERLAY_STYLE )) return fail( "setting WS_EX_TRANSPARENT" );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd );

    step( "layered-off" );
    if (!set_ex_style( hwnd, OVERLAY_STYLE & ~WS_EX_LAYERED )) return fail( "clearing WS_EX_LAYERED" );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd );

    /* clearing WS_EX_LAYERED took the attributes away */
    step( "layered-on" );
    if (!set_ex_style( hwnd, OVERLAY_STYLE )) return fail( "setting WS_EX_LAYERED" );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd ); /* hides it: without attributes a layered window isn't shown */

    step( "attributes" );
    if (!SetLayeredWindowAttributes( hwnd, 0, 255, LWA_ALPHA )) return fail( "SetLayeredWindowAttributes again" );
    raise_window( hwnd );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    raise_window( hwnd );

    step( "metal-off" );
    p_ReleaseMetalView( view );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow for the overlay" );

    step( "normal" );
    if (!(hwnd = CreateWindowExW( WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"gw2 test overlay", L"gw2 test normal",
                                  WS_POPUP, 320, 320, 293, 200, NULL, NULL, GetModuleHandleW( NULL ), NULL )))
        return fail( "CreateWindowEx for the normal window" );
    ShowWindow( hwnd, SW_SHOWNOACTIVATE );
    pump_for( 300 );
    if (!(view = create_metal_view( hwnd ))) return fail( "the normal window's Metal view" );
    raise_window( hwnd );
    if (!look( lower_hwnd )) return fail( "app_overlay" );
    p_ReleaseMetalView( view );
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow for the normal window" );
    return 0;
}

static int overlay( char *path )
{
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    WCHAR command[MAX_PATH + 16];
    PROCESS_INFORMATION process;
    HWND lower_hwnd = NULL;
    int i, ret;

    setvbuf( stdout, NULL, _IONBF, 0 ); /* the driver's trace goes to the same log */
    if (!find_spawnvp()) return fail( "finding __wine_unix_spawnvp" );
    look_argv[0] = path;
    look_argv[1] = (char *)"450"; /* a point in both windows */
    look_argv[2] = (char *)"400";
    look_argv[3] = (char *)"333"; /* LOWER_WIDTH */

    command[0] = '"';
    if (!GetModuleFileNameW( NULL, command + 1, MAX_PATH )) return fail( "GetModuleFileName" );
    lstrcatW( command, L"\" lower" );
    if (!CreateProcessW( NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process ))
        return fail( "starting the lower window's process" );
    for (i = 0; i < 200 && !((lower_hwnd = FindWindowW( LOWER_CLASS, NULL )) && IsWindowVisible( lower_hwnd )); i++)
        pump_for( 100 );
    ret = i < 200 ? overlay_steps( lower_hwnd ) : fail( "waiting for the lower window" );
    if (lower_hwnd) PostMessageW( lower_hwnd, WM_CLOSE, 0, 0 );
    if (WaitForSingleObject( process.hProcess, 10000 ) != WAIT_OBJECT_0)
    {
        TerminateProcess( process.hProcess, 1 );
        if (!ret) ret = fail( "ending the lower window's process" );
    }
    return ret;
}

int main( int argc, char **argv )
{
    /* no background brush: nothing but UpdateLayeredWindow draws into the surface */
    WNDCLASSW cls = { .lpfnWndProc = DefWindowProcW, .lpszClassName = L"gw2 test layered" };
    BITMAPINFO info = { .bmiHeader = { .biSize = sizeof(info.bmiHeader), .biWidth = WIDTH, .biHeight = -HEIGHT,
                                       .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB } };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    POINT pos = { 100, 100 }, src = { 0, 0 };
    SIZE size = { WIDTH, HEIGHT };
    DWORD *bits;
    HBITMAP dib;
    HDC mem;
    HWND hwnd;
    char *helper;
    int i, p;

    if (argc > 1 && !strcmp( argv[1], "lower" )) return lower();
    if ((helper = getenv( "GW2_TEST_OVERLAY" )))
    {
        if ((i = overlay( helper ))) return i;
        printf( "gw2 test layered: passed\n" );
        return 0;
    }

    cls.hInstance = GetModuleHandleW( NULL );
    if (!RegisterClassW( &cls )) return fail( "RegisterClass" );
    hwnd = CreateWindowExW( WS_EX_LAYERED | WS_EX_TOOLWINDOW, cls.lpszClassName, L"gw2 test", WS_POPUP,
                            pos.x, pos.y, WIDTH, HEIGHT, NULL, NULL, cls.hInstance, NULL );
    if (!GetModuleHandleW( L"winemac.drv" ))
    {
        printf( "gw2 test layered: no Mac driver, nothing to count\n" );
        if (hwnd) DestroyWindow( hwnd );
        printf( "gw2 test layered: passed\n" );
        return 0;
    }
    if (!hwnd) return fail( "CreateWindowEx" );
    if (!(mem = CreateCompatibleDC( NULL ))) return fail( "CreateCompatibleDC" );
    if (!(dib = CreateDIBSection( mem, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0 ))) return fail( "CreateDIBSection" );
    SelectObject( mem, dib );
    ShowWindow( hwnd, SW_SHOWNOACTIVATE );
    pump();

    for (i = 0; i < FRAMES; i++)
    {
        if (!(i % 3))  /* new pixels: an opaque gradient whose colour moves with the frame, premultiplied */
            for (p = 0; p < WIDTH * HEIGHT; p++)
                bits[p] = 0xff000000 | ((p + i) & 0xff) << 16 | ((p / WIDTH + i / 3) & 0xff) << 8 | (i & 0xff);
        GdiFlush();
        if (!UpdateLayeredWindow( hwnd, NULL, &pos, &size, mem, &src, 0, &blend, ULW_ALPHA ))
        {
            printf( "gw2 test layered: frame %d\n", i );
            return fail( "UpdateLayeredWindow" );
        }
        pump();
    }

    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    DeleteDC( mem );
    DeleteObject( dib );
    printf( "gw2 test layered: passed\n" );
    return 0;
}
