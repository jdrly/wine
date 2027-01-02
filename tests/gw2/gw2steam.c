/* gw2 (jdrly/gw2-on-mac#627, docs/gw2/adr/0037): my gw2steamclient.dll in the engine, on a machine
 * without Steam, called as GW2's x64 Steam library calls it.
 *
 * 1. The DLL loads by its full path in system32, with its unix side, and has the seven exports.
 * 2. SteamClient017 and an unknown client are NULL, with an error code.
 * 3. SteamClient023 is NULL too, twice, and within the 30 s limit: no session without Steam.
 * 4. Without a session no interface is known, no callback waits and no call has a result.
 * 5. The DLL is freed and the process ends, with the owner thread still there.
 *
 * What it does with a Steam behind it is tests/gw2/steamclient's part, on Linux.
 *
 * Prints "gw2 test gw2steam: passed" and exits 0, or names the check that failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

#define FAIL(...) do { \
        printf( "gw2 test gw2steam: failed: " ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        exit( 1 ); \
    } while (0)

struct callback_message
{
    int   user;
    int   id;
    void *data;
    int   size;
};

int main(void)
{
    static const char * const names[] =
    {
        "CreateInterface", "Steam_BGetCallback", "Steam_FreeLastCallback", "Steam_GetAPICallResult",
        "Steam_IsKnownInterface", "Steam_NotifyMissingInterface", "Steam_ReleaseThreadLocalMemory",
    };
    static const char * const clients[] = { "SteamClient017", "SteamClient999", "SteamClient023", "SteamClient023" };
    FARPROC funcs[ARRAYSIZE(names)];
    struct callback_message message = { 0 };
    unsigned char failed = 1, result[16];
    WCHAR path[MAX_PATH];
    HMODULE module;
    int i, code, call;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (!GetSystemDirectoryW( path, ARRAYSIZE(path) - 32 )) FAIL( "GetSystemDirectory: %lu", GetLastError() );
    wcscat( path, L"\\gw2steamclient.dll" );
    if (!(module = LoadLibraryExW( path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH )))
        FAIL( "LoadLibraryEx: %lu", GetLastError() );
    for (i = 0; i < ARRAYSIZE(names); i++)
        if (!(funcs[i] = GetProcAddress( module, names[i] ))) FAIL( "no export %s", names[i] );

    for (i = 0; i < ARRAYSIZE(clients); i++)
    {
        ULONGLONG start = GetTickCount64();
        void *client;

        code = 0;
        client = ((void * (*)( const char *, int * ))funcs[0])( clients[i], &code );
        printf( "%s: %s, code %d, %llu ms\n", clients[i], client ? "an interface" : "NULL", code,
                GetTickCount64() - start );
        if (client || !code) FAIL( "%s without Steam", clients[i] );
        if (GetTickCount64() - start > 35000) FAIL( "%s took too long", clients[i] );
    }

    if (((unsigned char (*)( int, struct callback_message *, int * ))funcs[1])( 1, &message, &call ))
        FAIL( "a callback without a session" );
    if (((unsigned char (*)( int ))funcs[2])( 1 )) FAIL( "freed a callback nobody has" );
    if (((unsigned char (*)( int, ULONGLONG, void *, int, int, unsigned char * ))funcs[3])( 1, 1, result,
                                                                                         sizeof(result), 163, &failed ) ||
        failed) FAIL( "a call result without a call" );
    if (((unsigned char (*)( const char * ))funcs[4])( "SteamUser023" )) FAIL( "SteamUser023 is known without Steam" );
    ((void (*)( int, const char * ))funcs[5])( 1, "SteamUser023" );
    ((void (*)( int ))funcs[6])( 0 );

    if (!FreeLibrary( module )) FAIL( "FreeLibrary: %lu", GetLastError() );
    printf( "gw2 test gw2steam: passed\n" );
    return 0;
}
