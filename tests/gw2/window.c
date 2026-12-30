/* gw2 (jdrly/gw2-on-mac#57): does the Mac driver start on this machine? The smallest program that
 * needs a graphics driver: it makes a window, shows it, takes its messages for a quarter second
 * and destroys it. win32u loads the driver for the first window. winemac.drv's DllMain fails when
 * the unix side's macdrv_init does, which it does without a graphics session
 * (dlls/winemac.drv/macdrv_main.c), and win32u then takes its null driver, which refuses a
 * top-level window (nodrv_CreateWindow). So after the first CreateWindowEx, winemac.drv is loaded
 * in this process only if the Mac driver started.
 *
 * Prints whether it did. Without the driver that is all, and it passes. With it, the window has to
 * be made, shown and destroyed. Prints "gw2 test window: passed", or names what failed and exits 1.
 * The answer decides whether the Mac driver's window tests run on GitHub's runner or on my Mac.
 *
 * With GW2_TEST_KEYBOARD=<layout>,<on or off> it also checks the keys of that Mac layout, Czech or
 * French, with the Mac driver's PhysicalKeyboard option on or unset (docs/gw2/adr/0034). The driver
 * has to have the layout from WINE_MACDRV_TEST_KEYBOARD_LAYOUT. on writes PhysicalKeyboard=y under
 * HKCU\Software\Wine\AppDefaults\window.exe\Mac Driver before anything loads the driver, which reads it
 * once. The tables below have each key's virtual-key code and name for both. What it types is the
 * layout's either way.
 *
 * With GW2_TEST_MOUSE=on or off it checks SetCursorPos and GetCursorPos around a hidden cursor, with the
 * driver's RawMouseWhenCursorHidden option on, written as above, or unset (docs/gw2/adr/0035). The
 * positions are the same either way. Relative mode begins only in the active application, so it first
 * runs GW2_TEST_ACTIVATE, tests/gw2/native/activate, as fullscreen.c does. Whether the mode began and
 * ended is in the driver's trace, which winemac.zsh reads.
 *
 * With GW2_TEST_MOUSE=look it has the option on and turns a camera as SWTOR does, while GW2_TEST_MOVES,
 * tests/gw2/native/mouse_moves, posts movement to macOS. It prints how far the camera turned, and
 * winemac.zsh compares that with what the driver sent. The time between SetCursorPos and the next read
 * changes from frame to frame, since a move could get lost there at some of them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int fail( const char *what )
{
    printf( "gw2 test window: %s failed (error %lu)\n", what, GetLastError() );
    return 1;
}

struct key
{
    UINT scan;
    UINT vkey[2];         /* with the option unset and on, 0 for one I don't check */
    const WCHAR *name[2]; /* the same */
    WCHAR plain, shifted; /* what it types, 0 for a dead key */
    WCHAR with_e;         /* a dead key's letter with an e after it, 0 for any other key */
};

/* Czech is QWERTZ, and its number row types digits only with Shift */
static const struct key czech[] =
{
    { 0x02, { '1', '1' }, { L"+", L"1" }, '+', '1' },
    { 0x03, { '2', '2' }, { L"\x011b", L"2" }, 0x011b, '2' },
    { 0x0b, { '0', '0' }, { L"\x00e9", L"0" }, 0x00e9, '0' },
    { 0x0d, { 0, VK_OEM_PLUS }, { NULL, L"=" }, 0, 0, 0x00e9 },
    { 0x10, { 'Q', 'Q' }, { L"Q", L"Q" }, 'q', 'Q' },
    { 0x15, { 'Z', 'Y' }, { L"Z", L"Y" }, 'z', 'Z' },
    { 0x2c, { 'Y', 'Z' }, { L"Y", L"Z" }, 'y', 'Y' },
    { 0 }
};

/* French is AZERTY, with M where a US keyboard has the semicolon */
static const struct key french[] =
{
    { 0x02, { '1', '1' }, { L"&", L"1" }, '&', '1' },
    { 0x03, { '2', '2' }, { L"\x00e9", L"2" }, 0x00e9, '2' },
    { 0x10, { 'A', 'Q' }, { L"A", L"Q" }, 'a', 'A' },
    { 0x11, { 'Z', 'W' }, { L"Z", L"W" }, 'z', 'Z' },
    { 0x1a, { 0, VK_OEM_4 }, { NULL, L"[" }, 0, 0, 0x00ea },
    { 0x1e, { 'Q', 'A' }, { L"Q", L"A" }, 'q', 'Q' },
    { 0x27, { 'M', VK_OEM_1 }, { L"M", L";" }, 'm', 'M' },
    { 0 }
};

/* what the key types, negative for a dead key */
static int type_key( UINT vkey, UINT scan, BOOL shift, WCHAR *typed )
{
    BYTE state[256] = { 0 };
    WCHAR buffer[8] = { 0 };
    int len;

    if (shift) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
    len = ToUnicode( vkey, scan, state, buffer, ARRAYSIZE(buffer), 0 );
    *typed = buffer[0];
    return len;
}

static int check( const char *what, UINT scan, UINT got, UINT want )
{
    if (got == want) return 0;
    printf( "gw2 test window: scan code %#x: %s is %#x, not %#x\n", scan, what, got, want );
    return 1;
}

static int check_name( UINT scan, const WCHAR *want )
{
    WCHAR name[32] = { 0 };
    int len = GetKeyNameTextW( scan << 16, name, ARRAYSIZE(name) );

    if (len == lstrlenW( want ) && !lstrcmpW( name, want )) return 0;
    printf( "gw2 test window: scan code %#x: the name has %d characters and starts with %#x, not %d and %#x\n",
            scan, len, name[0], lstrlenW( want ), want[0] );
    return 1;
}

/* Before the window is shown and takes messages: one of them could be the driver's own about the
   system's layout, which would replace the tests'. */
static int check_keys( const struct key *keys, BOOL on )
{
    const struct key *key;
    int bad = 0;

    for (key = keys; key->scan; key++)
    {
        UINT scan = key->scan, vkey = MapVirtualKeyW( scan, MAPVK_VSC_TO_VK ), label;
        WCHAR typed;
        int len;

        if (key->vkey[on]) bad += check( "the virtual-key code", scan, vkey, key->vkey[on] );
        bad += check( "the scan code back", scan, MapVirtualKeyW( vkey, MAPVK_VK_TO_VSC ), scan );
        if (key->name[on]) bad += check_name( scan, key->name[on] );

        label = MapVirtualKeyW( vkey, MAPVK_VK_TO_CHAR );
        if (on) bad += check( "the label", scan, label, key->name[1][0] );
        else if (!key->with_e)
            bad += check( "the label", scan, label, LOWORD(CharUpperW( (WCHAR *)(ULONG_PTR)key->plain )) );

        len = type_key( vkey, scan, FALSE, &typed );
        bad += check( "the typed length", scan, len, key->with_e ? -1 : 1 );
        if (key->with_e)
        {
            len = type_key( 'E', 0x12, FALSE, &typed );
            bad += check( "the typed length with an e", scan, len, 1 );
            bad += check( "the typed character with an e", scan, typed, key->with_e );
            continue;
        }
        bad += check( "the typed character", scan, typed, key->plain );
        len = type_key( vkey, scan, TRUE, &typed );
        bad += check( "the length with Shift", scan, len, 1 );
        bad += check( "the character with Shift", scan, typed, key->shifted );
        bad += check( "VkKeyScan", scan, (WORD)VkKeyScanW( key->plain ), vkey );
        bad += check( "VkKeyScan with Shift", scan, (WORD)VkKeyScanW( key->shifted ), vkey | 0x100 );
    }

    /* the same in any layout: two keys that aren't character keys, and with the option on the
       two keys whose Mac key codes an ISO keyboard swaps */
    bad += check( "Return", 0x1c, MapVirtualKeyW( 0x1c, MAPVK_VSC_TO_VK ), VK_RETURN );
    bad += check_name( 0x1c, L"Return" );
    bad += check( "F1", 0x3b, MapVirtualKeyW( 0x3b, MAPVK_VSC_TO_VK ), VK_F1 );
    bad += check_name( 0x3b, L"F1" );
    if (on)
    {
        bad += check( "the key left of 1", 0x29, MapVirtualKeyW( 0x29, MAPVK_VSC_TO_VK ), VK_OEM_3 );
        bad += check_name( 0x29, L"`" );
        bad += check( "the extra ISO key", 0x56, MapVirtualKeyW( 0x56, MAPVK_VSC_TO_VK ), VK_OEM_102 );
        bad += check_name( 0x56, L"\\" );
    }
    return bad;
}

/* turns on an option of the Mac driver for this program */
static int set_option( const WCHAR *name )
{
    HKEY key;
    LONG err = RegCreateKeyExW( HKEY_CURRENT_USER, L"Software\\Wine\\AppDefaults\\window.exe\\Mac Driver", 0,
                                NULL, 0, KEY_SET_VALUE, NULL, &key, NULL );

    if (!err)
    {
        err = RegSetValueExW( key, name, 0, REG_SZ, (const BYTE *)L"y", sizeof(L"y") );
        RegCloseKey( key );
    }
    if (!err) return 0;
    SetLastError( err );
    return fail( "writing the driver's option" );
}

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

/* runs the Mac program with the arguments <argv> and waits for it */
static DWORD WINAPI helper_thread( void *argv )
{
    LONG (WINAPI *spawnvp)( char * const argv[], int wait ) =
        (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "__wine_unix_spawnvp" );

    if (spawnvp) spawnvp( argv, 1 );
    return 0;
}

/* the same, while this thread goes on reading its messages, and for <ms> after it */
static int run_helper( char *argv[], DWORD ms )
{
    HANDLE thread = CreateThread( NULL, 0, helper_thread, argv, 0, NULL );

    if (!thread) return fail( "CreateThread" );
    while (WaitForSingleObject( thread, 0 ) == WAIT_TIMEOUT) pump( 20 );
    CloseHandle( thread );
    pump( ms );
    return 0;
}

/* The server answers GetCursorPos itself for 100 ms after a change, so I wait until it asks the driver. */
static int check_cursor( const char *when, int x, int y )
{
    POINT pt = { 0 };

    pump( 200 );
    if (!GetCursorPos( &pt )) return fail( "GetCursorPos" );
    if (pt.x == x && pt.y == y) return 0;
    printf( "gw2 test window: the cursor %s is at (%ld,%ld), not (%d,%d)\n", when, pt.x, pt.y, x, y );
    return 1;
}

/* puts the cursor on the window and makes this the active application. Returns the number of failures. */
static int come_forward( HWND hwnd, POINT *mid )
{
    char *activate[] = { getenv( "GW2_TEST_ACTIVATE" ), NULL };
    int bad;

    mid->x = 100;
    mid->y = 80;
    /* on top, so that the pointer is over this window when the application becomes active, and at even
       positions, which are whole points in Retina mode too */
    SetCursor( LoadCursorW( NULL, (const WCHAR *)IDC_ARROW ) ); /* without a cursor it counts as hidden */
    SetWindowPos( hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE );
    ClientToScreen( hwnd, mid );
    mid->x &= ~1;
    mid->y &= ~1;
    if (!SetCursorPos( mid->x, mid->y )) return fail( "SetCursorPos" );
    bad = check_cursor( "before it is hidden", mid->x, mid->y );
    if (activate[0]) bad += run_helper( activate, 500 );
    return bad;
}

static int check_mouse( HWND hwnd )
{
    POINT mid;
    int i, bad = come_forward( hwnd, &mid );

    ShowCursor( FALSE );
    pump( 200 );
    /* as a game re-centres it, each frame somewhere else since the server skips a call without a move */
    for (i = 0; i < 1000; i++)
        if (!SetCursorPos( mid.x + (i & 1) * 10, mid.y )) return fail( "SetCursorPos with a hidden cursor" );
    SetCursorPos( mid.x + 20, mid.y + 10 );
    bad += check_cursor( "while it is hidden", mid.x + 20, mid.y + 10 );
    ShowCursor( TRUE );
    bad += check_cursor( "shown again", mid.x + 20, mid.y + 10 );
    SetCursorPos( mid.x, mid.y );
    bad += check_cursor( "after it was shown", mid.x, mid.y );
    return bad;
}

/* adds each move's distance from <mid> to <camera>. Returns whether there was one. */
static BOOL read_moves( const POINT *mid, LONG *camera )
{
    BOOL moved = FALSE;
    MSG msg;

    while (PeekMessageW( &msg, NULL, 0, 0, PM_REMOVE ))
    {
        if (msg.message == WM_MOUSEMOVE)
        {
            *camera += msg.pt.x - mid->x;
            moved = TRUE;
        }
        DispatchMessageW( &msg );
    }
    return moved;
}

static int check_look( HWND hwnd )
{
    char *moves[] = { getenv( "GW2_TEST_MOVES" ), NULL };
    char *settle[] = { moves[0], (char *)"settle", NULL };
    LARGE_INTEGER freq, start, now;
    int frame, rest = 0, bad;
    LONG camera = 0;
    BOOL moved = FALSE;
    HANDLE thread;
    POINT mid;

    if (!moves[0]) return fail( "GW2_TEST_MOVES" );
    QueryPerformanceFrequency( &freq );
    bad = come_forward( hwnd, &mid );
    /* The driver takes the distance of come_forward's warp off the next move, as macOS adds it to a mouse's.
       Posted moves come without it, so one that goes nowhere uses it up before the look. */
    bad += run_helper( settle, 200 );
    ShowCursor( FALSE );
    pump( 200 );
    if (!(thread = CreateThread( NULL, 0, helper_thread, moves, 0, NULL ))) return fail( "CreateThread" );
    /* and some frames after the last move, for what the driver still holds */
    for (frame = 0; rest < 50; frame++)
    {
        if (!WaitForSingleObject( thread, 0 )) rest++;
        if (moved) SetCursorPos( mid.x, mid.y );
        QueryPerformanceCounter( &start );
        do QueryPerformanceCounter( &now );
        while ((now.QuadPart - start.QuadPart) * 1000000 < frame % 8 * 5 * freq.QuadPart);
        moved = read_moves( &mid, &camera );
        Sleep( 4 );
    }
    CloseHandle( thread );
    ShowCursor( TRUE );
    pump( 200 );
    printf( "gw2 test window: the camera turned %ld in %d frames\n", camera, frame );
    return bad;
}

int main( void )
{
    const char *keyboard = getenv( "GW2_TEST_KEYBOARD" );
    const char *mouse = getenv( "GW2_TEST_MOUSE" );
    const struct key *keys = NULL;
    BOOL on = FALSE;
    WNDCLASSW cls = { .lpfnWndProc = DefWindowProcW, .lpszClassName = L"gw2 test window" };
    HWND hwnd;

    if (keyboard)
    {
        if (!strncmp( keyboard, "Czech,", 6 )) keys = czech;
        else if (!strncmp( keyboard, "French,", 7 )) keys = french;
        on = keys && !strcmp( strchr( keyboard, ',' ), ",on" );
        if (!keys || (!on && strcmp( strchr( keyboard, ',' ), ",off" )))
        {
            printf( "gw2 test window: I don't know GW2_TEST_KEYBOARD=%s\n", keyboard );
            return 1;
        }
        if (on && set_option( L"PhysicalKeyboard" )) return 1;
    }
    if (mouse && strcmp( mouse, "off" ) && set_option( L"RawMouseWhenCursorHidden" )) return 1;

    cls.hInstance = GetModuleHandleW( NULL );
    if (!RegisterClassW( &cls )) return fail( "RegisterClass" );
    hwnd = CreateWindowExW( 0, cls.lpszClassName, L"gw2 test", WS_OVERLAPPEDWINDOW, 100, 100, 320, 240,
                            NULL, NULL, cls.hInstance, NULL );
    if (!GetModuleHandleW( L"winemac.drv" ))
    {
        printf( "gw2 test window: no Mac driver, the window was %s\n", hwnd ? "made by the null driver" : "refused" );
        if (hwnd) DestroyWindow( hwnd );
        printf( "gw2 test window: passed\n" );
        return 0;
    }
    printf( "gw2 test window: the Mac driver started\n" );
    if (!hwnd) return fail( "CreateWindowEx" );
    if (keys)
    {
        int bad = check_keys( keys, on );

        printf( "gw2 test window: keyboard %s: %d wrong\n", keyboard, bad );
        if (bad) return 1;
    }
    ShowWindow( hwnd, SW_SHOWNORMAL );
    if (!UpdateWindow( hwnd )) return fail( "UpdateWindow" );
    pump( 250 );
    if (mouse)
    {
        int bad = strcmp( mouse, "look" ) ? check_mouse( hwnd ) : check_look( hwnd );

        printf( "gw2 test window: mouse %s: %d wrong\n", mouse, bad );
        if (bad) return 1;
    }
    if (!DestroyWindow( hwnd )) return fail( "DestroyWindow" );
    printf( "gw2 test window: passed\n" );
    return 0;
}
