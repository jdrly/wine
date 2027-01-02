/*
 * GW2 on Mac: whether the player's Steam may be loaded into the game (jdrly/gw2-on-mac#627)
 *
 * The Mac driver compiles this file as well, for Steam's overlay (winemac.drv/steam_overlay.c).
 *
 * steamclient.dylib and everything it loads have to be Valve's, as macOS's codesign sees it, before
 * a byte of them runs. There is one exception, for one text file that is never loaded: Valve ships
 * Breakpad.framework's Headers/Breakpad.h with Windows line endings but signed it with Unix ones, so
 * the framework fails the strict check on every Mac. It passes here only when that header is the
 * framework's one failure and nothing else in the chain fails, when it matches the signed hash with
 * its line endings changed back, and when the framework's binary passes on its own under Valve's
 * team. Once Valve fixes the file, the strict check passes and the exception isn't reached.
 *
 * A line of codesign's report I don't know refuses the exception, so another format closes the
 * door and doesn't open it. Nothing here is logged, and no path leaves this file.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#if 0
#pragma makedep unix
#endif

#ifndef _GNU_SOURCE
#define _GNU_SOURCE  /* dl_iterate_phdr */
#endif
#ifdef __APPLE__
#include <libproc.h>
#include <mach-o/dyld.h>
#include <sys/proc_info.h>
#else
#include <link.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "session.h"

#if defined(__APPLE__) && defined(STEAM_FIXTURE)
#error "STEAM_FIXTURE replaces Steam's places with made-up ones. It must never be in a Mac build."
#endif

#define VALVE_TEAM "MXGJJ98X76"
#define VALVE_REQUIREMENT(id) \
    "anchor apple generic and identifier \"" id "\" and certificate leaf[subject.OU] = \"" VALVE_TEAM "\""

/* Breakpad.h's SHA-256 in the framework's signature */
#ifndef STEAM_SEALED_SHA256
#define STEAM_SEALED_SHA256 "32f36cb177477b3ef278371edabb6e7d0f4dace07cb8ac42e2e6db1391ad8b4c"
#endif

#define CODESIGN_MS   10000
#define CPU_ARM64     0x0100000c
#define LIBRARY_DIR   "/Library/Application Support/Steam/Steam.AppBundle/Steam/Contents/MacOS"
#define BREAKPAD_DIR  "Frameworks/Breakpad.framework/Versions/A/"

enum { OBJECT_CLIENT = 0, OBJECT_BREAKPAD = 6, OBJECT_RENDERER = 7 };
static const struct
{
    const char *file;
    const char *requirement;
} objects[] =
{
    { "steamclient.dylib",                              "-R=" VALVE_REQUIREMENT("com.valvesoftware.steam") },
    { "libtier0_s.dylib",                               "-R=" VALVE_REQUIREMENT("com.valvesoftware.steam") },
    { "libvstdlib_s.dylib",                             "-R=" VALVE_REQUIREMENT("com.valvesoftware.steam") },
    { "libaudio.dylib",                                 "-R=" VALVE_REQUIREMENT("com.valvesoftware.steam") },
    { "crashhandler.dylib",                             "-R=" VALVE_REQUIREMENT("com.valvesoftware.steam") },
    { BREAKPAD_DIR "Resources/breakpadUtilities.dylib", "-R=" VALVE_REQUIREMENT("breakpadUtilities") },
    { BREAKPAD_DIR "Breakpad",                          "-R=" VALVE_REQUIREMENT("com.googlecode.google-breakpad") },
    /* checked only for a process that has the overlay */
    { "gameoverlayrenderer.dylib",                      "-R=" VALVE_REQUIREMENT("com.valvesoftware.steam") },
};
#define OBJECT_COUNT (sizeof(objects) / sizeof(objects[0]))

struct buffer
{
    uint8_t *data;
    size_t   size;
};

static bool format( char *out, size_t size, const char *fmt, ... )
{
    va_list args;
    int len;

    va_start( args, fmt );
    len = vsnprintf( out, size, fmt, args );
    va_end( args );
    return len >= 0 && (size_t)len < size;
}

static bool starts_with( const char *str, const char *prefix )
{
    return !strncmp( str, prefix, strlen( prefix ));
}

static bool ends_with( const char *str, const char *suffix )
{
    size_t len = strlen( str ), n = strlen( suffix );

    return len >= n && !strcmp( str + len - n, suffix );
}

/* Whether <path> has no link and no .. in it */
static bool is_canonical( const char *path )
{
    char *real = realpath( path, NULL );
    bool ret = real && !strcmp( real, path );

    free( real );
    return ret;
}

static bool read_file( const char *path, size_t limit, struct buffer *out )
{
    int fd = open( path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW );
    struct stat st;
    size_t pos = 0;
    ssize_t len;

    out->data = NULL;
    out->size = 0;
    if (fd < 0) return false;
    if (!fstat( fd, &st ) && S_ISREG(st.st_mode) && st.st_size > 0 && (uint64_t)st.st_size <= limit &&
        (out->data = malloc( st.st_size )))
    {
        out->size = st.st_size;
        while (pos < out->size)
        {
            len = read( fd, out->data + pos, out->size - pos );
            if (len < 0 && errno == EINTR) continue;
            if (len <= 0) break;
            pos += len;
        }
    }
    close( fd );
    if (out->data && pos == out->size) return true;
    free( out->data );
    out->data = NULL;
    return false;
}

/***********************************************************************
 * SHA-256
 */

static uint32_t ror( uint32_t v, int n )
{
    return (v >> n) | (v << (32 - n));
}

static void sha256_block( uint32_t h[8], const uint8_t *p )
{
    static const uint32_t k[64] =
    {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    uint32_t w[64], a[8], t1, t2;
    int i;

    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (; i < 64; i++)
        w[i] = w[i - 16] + (ror( w[i - 15], 7 ) ^ ror( w[i - 15], 18 ) ^ (w[i - 15] >> 3)) +
               w[i - 7] + (ror( w[i - 2], 17 ) ^ ror( w[i - 2], 19 ) ^ (w[i - 2] >> 10));
    memcpy( a, h, sizeof(a) );
    for (i = 0; i < 64; i++)
    {
        t1 = a[7] + (ror( a[4], 6 ) ^ ror( a[4], 11 ) ^ ror( a[4], 25 )) +
             ((a[4] & a[5]) ^ (~a[4] & a[6])) + k[i] + w[i];
        t2 = (ror( a[0], 2 ) ^ ror( a[0], 13 ) ^ ror( a[0], 22 )) +
             ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
        memmove( a + 1, a, 7 * sizeof(a[0]) );
        a[4] += t1;
        a[0] = t1 + t2;
    }
    for (i = 0; i < 8; i++) h[i] += a[i];
}

static void sha256_hex( const uint8_t *data, size_t size, char out[65] )
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    uint8_t last[128] = { 0 };
    uint64_t bits = (uint64_t)size * 8;
    size_t rest = size % 64, total = rest < 56 ? 64 : 128, i;

    for (i = 0; i + 64 <= size; i += 64) sha256_block( h, data + i );
    if (rest) memcpy( last, data + i, rest );
    last[rest] = 0x80;
    for (i = 0; i < 8; i++) last[total - 1 - i] = bits >> (i * 8);
    for (i = 0; i < total; i += 64) sha256_block( h, last + i );
    for (i = 0; i < 8; i++) snprintf( out + i * 8, 9, "%08x", h[i] );
}

/* Whether <path> has the signed header's hash once each CR LF is an LF */
static bool header_is_sealed( const char *path )
{
    struct buffer file;
    char hash[65];
    size_t i, len = 0;

    if (!read_file( path, 1 << 20, &file )) return false;
    for (i = 0; i < file.size; i++)
        if (file.data[i] != '\r' || i + 1 == file.size || file.data[i + 1] != '\n')
            file.data[len++] = file.data[i];
    sha256_hex( file.data, len, hash );
    free( file.data );
    return !strcmp( hash, STEAM_SEALED_SHA256 );
}

/***********************************************************************
 * What an arm64 library loads
 */

static uint32_t le32( const uint8_t *p )
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t be32( const uint8_t *p )
{
    return p[3] | p[2] << 8 | p[1] << 16 | (uint32_t)p[0] << 24;
}

/* Finds the arm64 code of a universal file, or takes a file that has nothing else */
static bool find_arm64( struct buffer *file )
{
    const uint8_t *p = file->data;
    uint32_t i, count;

    if (file->size < 32) return false;
    if (be32( p ) != 0xcafebabe) return true;
    if ((count = be32( p + 4 )) > 16 || 8 + count * 20 > file->size) return false;
    for (i = 0, p += 8; i < count; i++, p += 20)
    {
        uint32_t offset = be32( p + 8 ), size = be32( p + 12 );

        if (be32( p ) != CPU_ARM64 || (be32( p + 4 ) & 0xffffff)) continue;  /* subtype 2 is arm64e */
        if (offset > file->size || size > file->size - offset) return false;
        file->data += offset;
        file->size = size;
        return size >= 32;
    }
    return false;
}

/* Whether <name>, which <file> of the Steam folder loads, is the system's or one of objects[], the
 * overlay's library aside */
static bool dependency_allowed( const char *file, const char *name )
{
    const char *slash = strrchr( file, '/' );
    char target[512];
    unsigned int i;

    if (strstr( name, "/../" )) return false;
    if (starts_with( name, "/usr/lib/" ) || starts_with( name, "/System/Library/" )) return true;
    if (!starts_with( name, "@loader_path/" )) return false;
    if (!format( target, sizeof(target), "%.*s%s", slash ? (int)(slash + 1 - file) : 0, file,
                 name + strlen( "@loader_path/" ))) return false;
    for (i = 0; i < OBJECT_RENDERER; i++) if (!strcmp( target, objects[i].file )) return true;
    return false;
}

static bool dependencies_allowed( const char *file, struct buffer image )
{
    uint32_t i, count, cmd, size, offset;
    size_t pos = 32;

    if (!find_arm64( &image )) return false;
    if (le32( image.data ) != 0xfeedfacf || le32( image.data + 4 ) != CPU_ARM64) return false;
    count = le32( image.data + 16 );
    for (i = 0; i < count; i++, pos += size)
    {
        const uint8_t *p = image.data + pos;

        if (image.size - pos < 8) return false;
        cmd = le32( p ) & 0x7fffffff;
        size = le32( p + 4 );
        if (size < 8 || size > image.size - pos) return false;
        switch (cmd)
        {
        case 0x0c:  /* LC_LOAD_DYLIB */
        case 0x18:  /* LC_LOAD_WEAK_DYLIB */
        case 0x1f:  /* LC_REEXPORT_DYLIB */
        case 0x20:  /* LC_LAZY_LOAD_DYLIB */
        case 0x23:  /* LC_LOAD_UPWARD_DYLIB */
            if (size < 24 || (offset = le32( p + 8 )) >= size) return false;
            if (!memchr( p + offset, 0, size - offset )) return false;
            if (!dependency_allowed( file, (const char *)p + offset )) return false;
            break;
        case 0x27:  /* LC_DYLD_ENVIRONMENT */
            return false;
        }
    }
    return true;
}

/***********************************************************************
 * codesign
 */

/* Runs codesign and returns its exit status, or -1. <out> gets both of its streams. A report that
 * doesn't fit turns a failure into -1. A success stays one, with an empty report. */
static int run_codesign( const char * const *argv, char *out, size_t size )
{
    static char path[] = "PATH=/usr/bin:/bin", lang[] = "LC_ALL=C";
    char *env[] = { path, lang, NULL };
    int64_t deadline = steam_now_ms() + CODESIGN_MS;
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attr;
    short flags = POSIX_SPAWN_SETSIGMASK;
    size_t len = 0;
    sigset_t none;
    bool cut = false, eof = false;
    int fds[2], status = 0, err;
    pid_t pid, ret;

    if (pipe( fds )) return -1;
    fcntl( fds[0], F_SETFD, FD_CLOEXEC );
    fcntl( fds[1], F_SETFD, FD_CLOEXEC );
#ifdef __APPLE__
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;  /* none of Wine's files */
#endif
    sigemptyset( &none );
    posix_spawnattr_init( &attr );
    posix_spawnattr_setsigmask( &attr, &none );
    posix_spawnattr_setflags( &attr, flags );
    posix_spawn_file_actions_init( &actions );
    posix_spawn_file_actions_addopen( &actions, 0, "/dev/null", O_RDONLY, 0 );
    posix_spawn_file_actions_adddup2( &actions, fds[1], 1 );
    posix_spawn_file_actions_adddup2( &actions, fds[1], 2 );
    err = posix_spawn( &pid, argv[0], &actions, &attr, (char * const *)argv, env );
    posix_spawn_file_actions_destroy( &actions );
    posix_spawnattr_destroy( &attr );
    close( fds[1] );
    if (err)
    {
        close( fds[0] );
        return -1;
    }

    while (!eof && steam_now_ms() < deadline)
    {
        struct pollfd pfd = { fds[0], POLLIN, 0 };
        char tmp[1024];
        ssize_t n;

        if (poll( &pfd, 1, 50 ) <= 0) continue;
        n = read( fds[0], tmp, sizeof(tmp) );
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) eof = true;
        else if ((size_t)n < size - len)
        {
            memcpy( out + len, tmp, n );
            len += n;
        }
        else cut = true;
    }
    out[len] = 0;
    close( fds[0] );
    if (!eof) kill( pid, SIGKILL );
    while ((ret = waitpid( pid, &status, 0 )) < 0 && errno == EINTR) {}
    if (!eof || ret != pid || !WIFEXITED(status)) return -1;
    if (cut || strlen( out ) != len)
    {
        if (WEXITSTATUS(status)) return -1;
        out[0] = 0;
    }
    return WEXITSTATUS(status);
}

static int verify( const struct steam_trust *trust, const char *requirement, const char *path,
                   bool all_archs, bool code_only, char *out, size_t size )
{
    const char *argv[10];
    int n = 0;

    argv[n++] = trust->codesign;
    argv[n++] = "--verify";
    argv[n++] = "--strict";
    argv[n++] = "--verbose=4";
    if (code_only) argv[n++] = "--ignore-resources";
    if (all_archs) argv[n++] = "--all-architectures";
    else
    {
        argv[n++] = "--architecture";
        argv[n++] = "arm64";
    }
    argv[n++] = requirement;
    argv[n++] = path;
    argv[n] = NULL;
    return run_codesign( argv, out, size );
}

/* Whether codesign's report names <header> as modified and nothing else */
static bool only_header_failed( char *report, const char *header )
{
    char *line, *save = NULL;
    bool sealed = false, found = false;

    for (line = strtok_r( report, "\n", &save ); line; line = strtok_r( NULL, "\n", &save ))
    {
        if (starts_with( line, "--prepared:" ) || starts_with( line, "--validated:" ) ||
            !strcmp( line, "In architecture: arm64" )) continue;
        if (ends_with( line, ": a sealed resource is missing or invalid" )) sealed = true;
        else if (starts_with( line, "file modified: " ))
        {
            char *real = realpath( line + strlen( "file modified: " ), NULL );
            bool same = real && !strcmp( real, header );

            free( real );
            if (!same) return false;
            found = true;
        }
        else return false;
    }
    return sealed && found;
}

/***********************************************************************
 * The check
 */

static bool set_places( struct steam_trust *trust )
{
#ifdef STEAM_FIXTURE
    const char *root = getenv( "STEAM_FIXTURE_ROOT" );

    return root && format( trust->app, sizeof(trust->app), "%s/Applications/Steam.app", root ) &&
           format( trust->dir, sizeof(trust->dir), "%s/home" LIBRARY_DIR, root ) &&
           format( trust->codesign, sizeof(trust->codesign), "%s/codesign", root );
#else
    /* from the system and not from HOME, which anyone who starts the game can set */
    struct passwd pwd, *result = NULL;
    char buffer[4096];

    if (getpwuid_r( getuid(), &pwd, buffer, sizeof(buffer), &result ) || !result || !pwd.pw_dir) return false;
    return format( trust->app, sizeof(trust->app), "/Applications/Steam.app" ) &&
           format( trust->dir, sizeof(trust->dir), "%s" LIBRARY_DIR, pwd.pw_dir ) &&
           format( trust->codesign, sizeof(trust->codesign), "/usr/bin/codesign" );
#endif
}

/* Remembers the file <name> of the Steam folder as it is now */
static bool mark( struct steam_trust *trust, const char *name )
{
    unsigned int i = trust->count;

    if (i == sizeof(trust->marks) / sizeof(trust->marks[0])) return false;
    if (!format( trust->marks[i].path, sizeof(trust->marks[i].path), "%s/%s", trust->dir, name )) return false;
    if (lstat( trust->marks[i].path, &trust->marks[i].st ) || !S_ISREG(trust->marks[i].st.st_mode)) return false;
    trust->count++;
    return is_canonical( trust->marks[i].path );
}

/* Every folder from Steam's own down to <path> and the file are mine, and not everyone's to write */
static bool owner_and_mode( const struct steam_trust *trust, const char *path )
{
    size_t root = strstr( trust->dir, "/Steam.AppBundle" ) - trust->dir;
    char tmp[1024];
    struct stat st;

    if (!format( tmp, sizeof(tmp), "%s", path )) return false;
    while (strlen( tmp ) >= root)
    {
        if (lstat( tmp, &st ) || st.st_uid != getuid() || (st.st_mode & S_IWOTH)) return false;
        *strrchr( tmp, '/' ) = 0;
    }
    return true;
}

static bool same_file( const struct stat *a, const struct stat *b )
{
#ifdef __APPLE__
#define st_mtim st_mtimespec
#define st_ctim st_ctimespec
#endif
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_size == b->st_size &&
           a->st_mode == b->st_mode && a->st_uid == b->st_uid &&
           a->st_mtim.tv_sec == b->st_mtim.tv_sec && a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
           a->st_ctim.tv_sec == b->st_ctim.tv_sec && a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

/* Whether every file I checked is still the one I checked */
bool steam_trust_unchanged( const struct steam_trust *trust )
{
    struct stat st;
    unsigned int i;

    for (i = 0; i < trust->count; i++)
        if (lstat( trust->marks[i].path, &st ) || !same_file( &trust->marks[i].st, &st )) return false;
    return trust->count > 0;
}

/* Calls <func> with the path of each loaded image, until it returns false */
#ifdef __APPLE__
static bool for_each_image( bool (*func)( const char *path, const struct steam_trust *trust ),
                            const struct steam_trust *trust )
{
    const char *name;
    uint32_t i;

    for (i = 0; i < _dyld_image_count(); i++)
        if ((name = _dyld_get_image_name( i )) && !func( name, trust )) return false;
    return true;
}
#else
struct image_call
{
    bool (*func)( const char *path, const struct steam_trust *trust );
    const struct steam_trust *trust;
};

static int call_for_image( struct dl_phdr_info *info, size_t size, void *arg )
{
    const struct image_call *call = arg;

    return info->dlpi_name && !call->func( info->dlpi_name, call->trust );
}

static bool for_each_image( bool (*func)( const char *path, const struct steam_trust *trust ),
                            const struct steam_trust *trust )
{
    struct image_call call = { func, trust };

    return !dl_iterate_phdr( call_for_image, &call );
}
#endif

static bool is_renderer( const char *path )
{
    return ends_with( path, "/gameoverlayrenderer.dylib" );
}

static bool image_allowed( const char *path, const struct steam_trust *trust )
{
    size_t len = strlen( trust->dir );
    unsigned int i;

    if (strncmp( path, trust->dir, len ) || path[len] != '/') return !is_renderer( path );
    for (i = 0; i < trust->objects; i++) if (!strcmp( path + len + 1, objects[i].file )) return true;
    return false;
}

/* Whether nothing is loaded from the Steam folder but the files I checked, and no overlay from
 * anywhere else */
bool steam_trust_images( const struct steam_trust *trust )
{
    return for_each_image( image_allowed, trust );
}

static bool is_no_renderer( const char *path, const struct steam_trust *trust )
{
    (void)trust;
    return !is_renderer( path );
}

/* Whether an overlay is in the process, Steam's own or another file of that name */
bool steam_overlay_loaded(void)
{
    return !for_each_image( is_no_renderer, NULL );
}

static enum steam_reason check_object( const struct steam_trust *trust, unsigned int index, const char *header )
{
    const char *path = trust->marks[index].path;
    char image_path[1040], report[16384];
    struct buffer image;
    bool allowed;
    int status;

#ifdef STEAM_FIXTURE
    /* the library the fixtures load is an ELF one, with the Mach-O file to check beside it */
    if (!format( image_path, sizeof(image_path), "%s.macho", path )) return REASON_library_missing;
#else
    if (!format( image_path, sizeof(image_path), "%s", path )) return REASON_library_missing;
#endif
    if (!read_file( image_path, 512 << 20, &image )) return REASON_library_missing;
    allowed = dependencies_allowed( objects[index].file, image );
    free( image.data );
    if (!allowed) return REASON_dependency;

    status = verify( trust, objects[index].requirement, path, false, false, report, sizeof(report) );
    if (!status) return REASON_ok;
    if (index != OBJECT_BREAKPAD || status < 0) return REASON_library_signature;

    /* the one exception, see the top of this file */
    if (!only_header_failed( report, header ) || !header_is_sealed( header )) return REASON_library_signature;
    if (verify( trust, objects[index].requirement, path, false, true, report, sizeof(report) ))
        return REASON_library_signature;
    return REASON_ok;
}

/* <overlay>: also check the overlay's library */
enum steam_reason steam_trust_check( struct steam_trust *trust, bool overlay )
{
    enum steam_reason reason;
    char report[1024];
    unsigned int i;

    trust->count = 0;
    trust->objects = overlay ? OBJECT_COUNT : OBJECT_RENDERER;
    if (!set_places( trust )) return REASON_library_folder;
    if (!is_canonical( trust->app ) ||
        verify( trust, objects[OBJECT_CLIENT].requirement, trust->app, true, false, report, sizeof(report) ))
        return REASON_app_signature;
    if (!is_canonical( trust->dir )) return REASON_library_folder;

    /* marks[i] is objects[i]'s file, and the header follows them */
    for (i = 0; i < trust->objects; i++) if (!mark( trust, objects[i].file )) return REASON_library_missing;
    if (!mark( trust, BREAKPAD_DIR "Headers/Breakpad.h" )) return REASON_library_missing;
    if (!mark( trust, BREAKPAD_DIR "_CodeSignature/CodeResources" )) return REASON_library_missing;
    for (i = 0; i < trust->count; i++)
        if (!owner_and_mode( trust, trust->marks[i].path )) return REASON_owner_or_mode;

    for (i = 0; i < trust->objects; i++)
        if ((reason = check_object( trust, i, trust->marks[trust->objects].path ))) return reason;
    if (!steam_trust_unchanged( trust )) return REASON_changed_during_check;
    if (!format( trust->client, sizeof(trust->client), "%s", trust->marks[OBJECT_CLIENT].path ))
        return REASON_library_missing;
    if (!format( trust->renderer, sizeof(trust->renderer), "%s", overlay ? trust->marks[OBJECT_RENDERER].path : "" ))
        return REASON_library_missing;
    return REASON_ok;
}

/***********************************************************************
 * The running Steam. This never starts it.
 */

/* <sys/codesign.h>, which the SDK doesn't have */
#define CS_VALID          0x00000001
#define CS_ADHOC          0x00000002
#define CS_LINKER_SIGNED  0x00020000
#define CS_DEBUGGED       0x10000000
#define CS_OPS_STATUS     0
#define CS_OPS_CDHASH     5
#define CDHASH_SIZE       20

struct process
{
    char     path[4096];
    uint64_t start_sec, start_usec;
    uint32_t flags;                 /* the kernel's CS_ flags, 0 when it doesn't tell */
    uint8_t  cdhash[CDHASH_SIZE];
};

#ifdef __APPLE__

extern int csops( pid_t pid, unsigned int ops, void *data, size_t size );

static int list_processes( pid_t *pids, int size )
{
    return proc_listpids( PROC_UID_ONLY, getuid(), pids, size );
}

static bool read_process( pid_t pid, struct process *process )
{
    struct proc_bsdinfo info;

    memset( process, 0, sizeof(*process) );
    if (proc_pidinfo( pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info) ) != sizeof(info)) return false;
    if (proc_pidpath( pid, process->path, sizeof(process->path) ) <= 0) return false;
    process->start_sec = info.pbi_start_tvsec;
    process->start_usec = info.pbi_start_tvusec;
    if (csops( pid, CS_OPS_CDHASH, process->cdhash, sizeof(process->cdhash) ) ||
        csops( pid, CS_OPS_STATUS, &process->flags, sizeof(process->flags) )) process->flags = 0;
    return true;
}

#elif defined(STEAM_FIXTURE)

static int list_processes( pid_t *pids, int size );  /* the fixture's */
static bool read_process( pid_t pid, struct process *process );

#else

static int list_processes( pid_t *pids, int size )
{
    (void)pids; (void)size;
    return 0;
}

static bool read_process( pid_t pid, struct process *process )
{
    (void)pid; (void)process;
    return false;
}

#endif

static bool code_flags_allowed( uint32_t flags )
{
    return (flags & (CS_VALID | CS_ADHOC | CS_LINKER_SIGNED | CS_DEBUGGED)) == CS_VALID;
}

/* Whether codesign's report has one CDHash line, a well-formed one, and it is <cdhash> */
static bool report_has_cdhash( const char *report, const uint8_t cdhash[CDHASH_SIZE] )
{
    const char *line = report, *value = NULL;
    char hex[CDHASH_SIZE * 2 + 1];
    int i;

    for (;;)
    {
        if (starts_with( line, "CDHash=" ))
        {
            if (value) return false;
            value = line + strlen( "CDHash=" );
        }
        if (!(line = strchr( line, '\n' ))) break;
        line++;
    }
    if (!value || strspn( value, "0123456789abcdef" ) != sizeof(hex) - 1 || value[sizeof(hex) - 1] != '\n')
        return false;
    for (i = 0; i < CDHASH_SIZE; i++) snprintf( hex + i * 2, 3, "%02x", cdhash[i] );
    return !memcmp( value, hex, sizeof(hex) - 1 );
}

/* Whether the running <pid>, which <process> describes, is Valve's.
 *
 * SecCodeCheckValidity would say so in one call, but it fails with -108 in a process that has
 * Mach9's winerealloc.dylib (jdrly/gw2-on-mac#686). So codesign checks the file, and the kernel
 * says that this file's code is what runs. The file is checked without --strict: Steam's updater
 * leaves a com.apple.FinderInfo attribute on its folder, which --strict refuses. */
static bool process_is_valves( const struct steam_trust *trust, pid_t pid, const struct process *process )
{
    static const char * const archs[] = { "arm64", "x86_64" };
    const char *path = process->path;
    const char *verify_argv[] = { trust->codesign, "--verify", "--verbose=4", "--ignore-resources",
                                  "--all-architectures", objects[OBJECT_CLIENT].requirement, path, NULL };
    struct stat before, after;
    struct process now;
    char report[16384];
    bool found = false;
    unsigned int i;

    if (!code_flags_allowed( process->flags )) return false;
    if (!is_canonical( path ) || lstat( path, &before ) || !S_ISREG(before.st_mode)) return false;
    if (run_codesign( verify_argv, report, sizeof(report) )) return false;
    for (i = 0; !found && i < sizeof(archs) / sizeof(archs[0]); i++)
    {
        const char *display_argv[] = { trust->codesign, "--display", "--verbose=4", "--architecture",
                                       archs[i], path, NULL };

        found = !run_codesign( display_argv, report, sizeof(report) ) &&
                report_has_cdhash( report, process->cdhash );
    }
    if (!found || lstat( path, &after ) || !same_file( &before, &after )) return false;

    /* still the same process with the same code: the pid may have gone to another one, or run another file */
    return read_process( pid, &now ) && code_flags_allowed( now.flags ) &&
           now.start_sec == process->start_sec && now.start_usec == process->start_usec &&
           !strcmp( now.path, path ) && !memcmp( now.cdhash, process->cdhash, CDHASH_SIZE );
}

enum steam_reason steam_running_check( const struct steam_trust *trust )
{
    enum steam_reason reason = REASON_steam_not_running;
    char app[1100], library[1100];
    struct process process;
    pid_t pids[8192];
    int i, size;

    if (!format( app, sizeof(app), "%s/Contents/MacOS/steam_osx", trust->app )) return reason;
    if (!format( library, sizeof(library), "%s/steam_osx", trust->dir )) return reason;
    size = list_processes( pids, sizeof(pids) );
    for (i = 0; i < size / (int)sizeof(pids[0]); i++)
    {
        if (pids[i] <= 0 || !read_process( pids[i], &process )) continue;
        if (strcmp( process.path, app ) && strcmp( process.path, library )) continue;
        if (process_is_valves( trust, pids[i], &process )) return REASON_ok;
        reason = REASON_steam_process_untrusted;
    }
    return reason;
}
