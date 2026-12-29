/* gw2: the raw sampler's file (dlls/ntdll/unix/heatraw.h) and its look at the head of FEX's block map
 * (heatfex.h), built natively and run without Wine or FEX. I lay the block map out by the offsets of the
 * format and read the samples back by theirs, so a field that moves in a struct shows here too.
 *
 * It needs no Mac: gcc -std=gnu2x builds it too. The signal handler itself needs one, and isn't here.
 *
 * Prints "gw2 test heat_raw: passed" and exits 0, or names each case that failed and exits 1. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#include "../../../dlls/ntdll/unix/heatfex.h"
#include "../../../dlls/ntdll/unix/heatraw.h"

#define PID 4242

static int failed;
static char dir[256], map_path[300], raw_path[300], other[300];

static void check( int ok, const char *what )
{
    if (ok) return;
    printf( "gw2 test heat_raw: %s\n", what );
    failed++;
}

static void put( unsigned char *p, unsigned int at, uint64_t v, unsigned int size )
{
    while (size--) { p[at++] = v; v >>= 8; }
}

static uint64_t get( const unsigned char *p, unsigned int at, unsigned int size )
{
    uint64_t v = 0;
    while (size--) v = v << 8 | p[at + size];
    return v;
}

/* the block map's file: a good head with one field changed, <size> bytes of it */
static void write_map( unsigned int at, uint64_t v, unsigned int bytes, size_t size )
{
    unsigned char head[256] = { 0 };
    FILE *f;

    memcpy( head, "FEXBMAP1", 8 );
    put( head, 0x08, 1, 4 );
    put( head, 0x0c, 256, 4 );
    put( head, 0x10, PID, 4 );
    put( head, 0x18, 64 << 20, 8 );
    put( head, 0x80, 0x1234567890, 8 );
    if (bytes) put( head, at, v, bytes );
    unlink( map_path );
    if (!(f = fopen( map_path, "wb" )) || fwrite( head, size, 1, f ) != 1 || fclose( f )) abort();
}

static int opens(void)
{
    const struct heat_fex_bmap *map = heat_fex_bmap_open( dir, PID );
    if (map) munmap( (void *)map, HEAT_FEX_BMAP_HEADER );
    return !!map;
}

static void block_map(void)
{
    const struct heat_fex_bmap *map;
    uint64_t next = 0x2000000000;
    int fd;

    check( !opens(), "a block map that isn't there" );
    write_map( 0, 0, 0, 256 );
    if (!(map = heat_fex_bmap_open( dir, PID ))) { check( 0, "a good block map doesn't open" ); return; }
    check( heat_fex_bmap_cursor( map ) == 0x1234567890, "the cursor" );
    if ((fd = open( map_path, O_WRONLY )) == -1 || pwrite( fd, &next, 8, 0x80 ) != 8) abort();
    close( fd );
    check( heat_fex_bmap_cursor( map ) == next, "the cursor after FEX moved it" );
    munmap( (void *)map, HEAT_FEX_BMAP_HEADER );
    check( !heat_fex_bmap_cursor( NULL ), "a cursor without a map" );

    write_map( 0x0c, 512, 4, 256 );
    check( opens(), "a longer header" );
    write_map( 0, 0, 0, 255 );
    check( !opens(), "a file shorter than the header" );
    write_map( 0x00, 0, 8, 256 );
    check( !opens(), "no magic yet" );
    write_map( 0x08, 2, 4, 256 );
    check( !opens(), "another version" );
    write_map( 0x0c, 255, 4, 256 );
    check( !opens(), "a short header_size" );
    write_map( 0x10, PID + 1, 4, 256 );
    check( !opens(), "another process's map" );
    write_map( 0x18, 255, 8, 256 );
    check( !opens(), "a capacity below the header" );
    write_map( 0x80, 0, 8, 256 );
    check( !opens(), "a cursor FEX hasn't set yet" );

    write_map( 0, 0, 0, 256 );
    if (rename( map_path, other ) || symlink( other, map_path )) abort();
    check( !opens(), "a symlink" );
    unlink( map_path );
    unlink( other );
    /* this would wait for a writer if I opened it like a file */
    if (mkfifo( map_path, 0600 )) abort();
    check( !opens(), "a pipe" );
    unlink( map_path );
}

/* the whole file, for the caller to free */
static unsigned char *read_raw( size_t *size )
{
    unsigned char *data = malloc( HEAT_RAW_CAP + 1 );
    FILE *f = fopen( raw_path, "rb" );

    if (!data || !f) abort();
    *size = fread( data, 1, HEAT_RAW_CAP + 1, f );
    fclose( f );
    return data;
}

static void samples(void)
{
    static const uint64_t want[12] = { 0x1111111111, 0, 7, 300, 400, 0x5555555555, 0x6666666666, 0x7777777777,
                                       0x8888888888, 0x9999999999, 0xaaaaaaaaaa, 0 };
    struct heat_raw_sample rec = { .ticks = want[0], .tid = 0x1a4, .flags = HEAT_RAW_SYSCALL | HEAT_RAW_GAMETHREAD,
                                   .seq = want[2], .lo_cursor = want[3], .pc = want[5], .lr = want[6], .sp = want[7],
                                   .x17 = want[8], .x23 = want[9], .x28 = want[10] };
    struct heat_raw_sample early = rec, none = rec;
    struct heat_raw_file f;
    unsigned char *data;
    struct stat st;
    unsigned int i;
    size_t size;

    heat_raw_watermark( &rec, want[4] );
    early.lo_cursor = 0;
    heat_raw_watermark( &early, 400 );
    check( !early.lo_cursor && !early.hi_cursor && !(early.flags & HEAT_RAW_WATERMARK), "a map that came during the sample" );
    heat_raw_watermark( &none, 0 );
    check( !none.lo_cursor && !none.hi_cursor && !(none.flags & HEAT_RAW_WATERMARK), "no map after the sample" );

    if (!heat_raw_open( &f, dir, PID, 125, 3, 0x123456789a )) { check( 0, "a new file doesn't open" ); return; }
    check( heat_raw_write( &f, &rec ) && heat_raw_write( &f, &early ), "two samples" );
    heat_raw_close( &f, 5 );
    heat_raw_close( &f, 9 );  /* closed already */
    check( !stat( raw_path, &st ) && (st.st_mode & 07777) == 0600, "the file's mode" );

    data = read_raw( &size );
    check( size == 64 + 2 * 96, "the size of two samples" );
    check( !memcmp( data, "HEATRAW1", 8 ), "the magic" );
    check( get( data, 0x08, 4 ) == 1 && get( data, 0x0c, 4 ) == 64 && get( data, 0x10, 4 ) == PID &&
           get( data, 0x14, 4 ) == 96, "version, header_size, pid, record_size" );
    check( get( data, 0x18, 4 ) == 125 && get( data, 0x1c, 4 ) == 3 && get( data, 0x20, 8 ) == 0x123456789a, "the clock" );
    check( get( data, 0x28, 8 ) == 5, "dropped_samples" );
    check( !get( data, 0x30, 8 ) && !get( data, 0x38, 8 ), "the header's reserved bytes" );
    for (i = 0; i < 12; i++) if (i != 1) check( get( data, 64 + i * 8, 8 ) == want[i], "a sample's field" );
    check( get( data, 64 + 0x08, 4 ) == 0x1a4 && get( data, 64 + 0x0c, 4 ) == 7, "tid and flags" );
    check( get( data, 64 + 96 + 0x0c, 4 ) == 6, "the flags without a watermark" );
    free( data );

    check( !heat_raw_open( &f, dir, PID, 1, 1, 0 ) && f.fd == -1, "a file that is there already" );
    check( !heat_raw_write( &f, &rec ) && f.dropped == 1, "a sample without a file" );
    heat_raw_close( &f, 0 );
    unlink( raw_path );
    if (symlink( other, raw_path )) abort();
    check( !heat_raw_open( &f, dir, PID, 1, 1, 0 ) && access( other, F_OK ), "a symlink in the file's place" );
    unlink( raw_path );
}

static void cap(void)
{
    const unsigned int most = (HEAT_RAW_CAP - 64) / 96;
    struct heat_raw_sample rec = { 0 };
    struct heat_raw_file f;
    unsigned char *data;
    size_t size;

    if (!heat_raw_open( &f, dir, PID, 1, 1, 0 )) { check( 0, "the cap's file doesn't open" ); return; }
    while (rec.seq <= most && heat_raw_write( &f, &rec )) rec.seq++;
    check( HEAT_RAW_CAP == 33554432 && rec.seq == most, "the samples that fit" );
    check( f.stopped && !heat_raw_write( &f, &rec ) && f.dropped == 2, "two samples past the cap" );
    heat_raw_close( &f, 0 );
    data = read_raw( &size );
    check( size == 64 + (size_t)most * 96, "the size at the cap" );
    check( get( data, 0x28, 8 ) == 2, "dropped_samples at the cap" );
    check( get( data, size - 96 + 0x10, 8 ) == most - 1, "the last sample that fits" );
    free( data );
    unlink( raw_path );
}

/* the disk takes one sample and part of the next */
static void short_write(void)
{
    struct rlimit old, small;
    struct heat_raw_sample rec = { .pc = 1 };
    struct heat_raw_file f;
    unsigned char *data;
    size_t size;
    int first, second, third;

    signal( SIGXFSZ, SIG_IGN );
    if (getrlimit( RLIMIT_FSIZE, &old )) abort();
    small = old;
    small.rlim_cur = 64 + 96 + 40;
    if (!heat_raw_open( &f, dir, PID, 1, 1, 0 )) { check( 0, "the short write's file doesn't open" ); return; }
    if (setrlimit( RLIMIT_FSIZE, &small )) abort();
    first = heat_raw_write( &f, &rec );
    second = heat_raw_write( &f, &rec );
    if (setrlimit( RLIMIT_FSIZE, &old )) abort();
    third = heat_raw_write( &f, &rec );
    check( first && !second && !third && f.stopped, "no sample after a failed write" );
    heat_raw_close( &f, 1 );
    data = read_raw( &size );
    check( size == 64 + 96, "part of a sample stays" );
    check( get( data, 0x28, 8 ) == 3, "dropped_samples after a failed write" );
    free( data );
    unlink( raw_path );
}

int main(void)
{
    const char *tmp = getenv( "TMPDIR" );

    snprintf( dir, sizeof(dir), "%s/gw2-heat-raw.XXXXXX", tmp && *tmp ? tmp : "/tmp" );
    if (!mkdtemp( dir )) { perror( "gw2 test heat_raw: mkdtemp" ); return 1; }
    snprintf( map_path, sizeof(map_path), "%s/fex-blockmap-%d.bin", dir, PID );
    snprintf( raw_path, sizeof(raw_path), "%s/heat-raw-%d.bin", dir, PID );
    snprintf( other, sizeof(other), "%s/other", dir );

    block_map();
    samples();
    cap();
    short_write();
    check( !rmdir( dir ), "a file left behind" );
    if (failed) return 1;
    printf( "gw2 test heat_raw: passed\n" );
    return 0;
}
