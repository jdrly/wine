/* gw2 (jdrly/gw2-on-mac#695): the WINE_HEAT_* variables and logs, as the ntdll tests read them. A test
 * includes <windows.h> and defines its FAIL first. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline BOOL env_is( const char *name, const char *value )
{
    char buf[256];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n && n < sizeof(buf) && !_stricmp( buf, value );
}

/* until the dumper has written once more: its period (WINE_HEAT_DUMP_MS, 5 s unless set) and a
 * second */
static inline DWORD dump_wait(void)
{
    char buf[16];
    DWORD n = GetEnvironmentVariableA( "WINE_HEAT_DUMP_MS", buf, sizeof(buf) );

    return (n && n < sizeof(buf) && atoi( buf ) >= 100 ? atoi( buf ) : 5000) + 1000;
}

/* the number after " <name> " in <line>, or <missing> */
static inline long long log_number( const char *line, const char *name, long long missing )
{
    char key[64];
    const char *p;
    snprintf( key, sizeof(key), " %s ", name );
    return (p = strstr( line, key )) ? _atoi64( p + strlen( key ) ) : missing;
}

static inline DWORD log_size( const char *path )
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExA( path, GetFileExInfoStandard, &data )) FAIL( "can't read %s: error %lu", path, GetLastError() );
    return data.nFileSizeLow;
}

/* The one heat-<pid>.log in <dir>, besides heat-requests-*.log, into <text>. Returns the "seconds" of
 * its header, or -1 if there is no whole dump yet. */
static inline double load_log( const char *dir, char *text, size_t size )
{
    char path[MAX_PATH * 2], found_path[MAX_PATH * 2];
    const char *p;
    WIN32_FIND_DATAA fd;
    HANDLE find;
    int matches = 0;
    size_t len;
    FILE *f;

    snprintf( path, sizeof(path), "Z:%s/heat-*.log", dir );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) return -1;
    do
    {
        if (!strncmp( fd.cFileName, "heat-requests-", 14 )) continue;
        if (!matches++) snprintf( found_path, sizeof(found_path), "Z:%s/%s", dir, fd.cFileName );
    } while (FindNextFileA( find, &fd ));
    FindClose( find );

    if (!matches) return -1;
    if (matches > 1) FAIL( "expected 1 heat-*.log in %s, found %d", dir, matches );
    if (!(f = fopen( found_path, "r" ))) return -1;
    len = fread( text, 1, size - 1, f );
    fclose( f );
    text[len] = 0;
    /* heat.c renames each whole dump over the file (jdrly/gw2-on-mac#222), so a read never finds
     * half of one. This check came before that and stays as a second guard. */
    if (!len || text[len - 1] != '\n') return -1;
    return (p = strstr( text, " seconds " )) && strstr( text, "\ntotal " ) ? atof( p + 9 ) : -1;
}
