/* gw2 (jdrly/gw2-on-mac#715): font families whose name starts with a dot, in the system's DirectWrite
 * collection and in one a program makes. macOS hides its own system fonts behind such names (.SFNS),
 * so Wine leaves them out of the system's collection. A web page's font can have one too, and Chromium
 * looks it up in a collection of its own, where the engine's dwrite.dll leaves it out as well.
 *
 * The program writes two fonts that differ only in the family name, "gw2dotfont" and ".gw2dotfont",
 * into the prefix's fonts folder and registry, so both are system fonts, and puts the same two files
 * into a custom collection. The checks, in order:
 * 1. The system's collection has gw2dotfont, so it took such a file, and not .gw2dotfont.
 * 2. The custom collection has gw2dotfont.
 * 3. The custom collection has .gw2dotfont.
 *
 * Prints "gw2 test dwrite_fonts: passed" and exits 0, or names what failed and exits 1. Under the
 * engine's dwrite.dll only the last check fails. */
#define COBJMACROS
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <initguid.h>
#include <dwrite_3.h>

#define FAIL(...) do { \
        printf( "gw2 test dwrite_fonts: failed: " ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        exit( 1 ); \
    } while (0)
#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) FAIL( "%s returned 0x%08lx", #call, hr_ ); } while (0)

static BYTE *put16( BYTE *p, UINT v )
{
    *p++ = v >> 8;
    *p++ = v;
    return p;
}

static BYTE *put32( BYTE *p, UINT v )
{
    return put16( put16( p, v >> 16 ), v );
}

/* A TrueType file with the two tables dwrite needs to name a font: head, for the units, and name, with
 * the family (1) and the face (2) for Windows in US English. It has no glyphs. */
static UINT make_font( BYTE *font, const char *family )
{
    static const char face[] = "Regular";
    enum { HEAD = 12 + 2 * 16, NAME = HEAD + 56, STRINGS = 6 + 2 * 12 };
    UINT i, family_size = strlen( family ) * 2, face_size = strlen( face ) * 2;
    UINT name_size = STRINGS + family_size + face_size;
    BYTE *p = font;

    memset( font, 0, NAME );
    p = put32( p, 0x00010000 );
    p = put16( p, 2 );             /* tables */
    p = put16( p, 32 );            /* searchRange, entrySelector, rangeShift */
    p = put16( p, 1 );
    p = put16( p, 0 );
    memcpy( p, "head", 4 );        /* tag, checksum, offset, length */
    p = put32( put32( put32( p + 4, 0 ), HEAD ), 54 );
    memcpy( p, "name", 4 );
    put32( put32( put32( p + 4, 0 ), NAME ), name_size );

    put32( font + HEAD, 0x00010000 );
    put32( font + HEAD + 12, 0x5f0f3cf5 );
    put16( font + HEAD + 18, 1000 );  /* unitsPerEm */

    p = put16( font + NAME, 0 );
    p = put16( p, 2 );
    p = put16( p, STRINGS );
    for (i = 0; i < 2; i++)        /* platform, encoding, language, name, length, offset */
    {
        p = put16( put16( put16( p, 3 ), 1 ), 0x409 );
        p = put16( p, i + 1 );
        p = put16( p, i ? face_size : family_size );
        p = put16( p, i ? family_size : 0 );
    }
    while (*family) p = put16( p, *family++ );
    for (i = 0; face[i]; i++) p = put16( p, face[i] );
    return p - font;
}

/* write the font into the fonts folder and register it, and give its path back */
static void install_font( const char *family, const WCHAR *file, WCHAR *path )
{
    BYTE font[512];
    UINT size = make_font( font, family );
    HANDLE handle;
    DWORD written;
    HKEY key;
    LONG ret;

    GetWindowsDirectoryW( path, MAX_PATH );
    wcscat( path, L"\\Fonts\\" );
    wcscat( path, file );
    handle = CreateFileW( path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL );
    if (handle == INVALID_HANDLE_VALUE) FAIL( "CreateFile of %ls, error %lu", path, GetLastError() );
    if (!WriteFile( handle, font, size, &written, NULL ) || written != size) FAIL( "WriteFile, error %lu", GetLastError() );
    CloseHandle( handle );

    ret = RegCreateKeyExW( HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, NULL, 0,
                           KEY_WRITE, NULL, &key, NULL );
    if (ret) FAIL( "RegCreateKeyEx of the fonts key returned %ld", ret );
    ret = RegSetValueExW( key, file, 0, REG_SZ, (const BYTE *)file, (wcslen( file ) + 1) * sizeof(WCHAR) );
    if (ret) FAIL( "RegSetValueEx in the fonts key returned %ld", ret );
    RegCloseKey( key );
}

static BOOL has_family( IDWriteFontCollection *collection, const WCHAR *name )
{
    BOOL exists = FALSE;
    UINT32 index;

    CHECK( IDWriteFontCollection_FindFamilyName( collection, name, &index, &exists ) );
    return exists;
}

int main( void )
{
    HRESULT (WINAPI *create)( DWRITE_FACTORY_TYPE, REFIID, IUnknown ** );
    IDWriteFontCollection1 *custom;
    IDWriteFontCollection *system;
    IDWriteFontSetBuilder1 *builder;
    WCHAR paths[2][MAX_PATH];
    IDWriteFactory5 *factory;
    IDWriteFontFile *file;
    IDWriteFontSet *set;
    BOOL plain, dotted;
    int i;

    setvbuf( stdout, NULL, _IONBF, 0 );
    /* before the factory, which reads the registry's list when it makes the collection */
    install_font( "gw2dotfont", L"gw2plain.ttf", paths[0] );
    install_font( ".gw2dotfont", L"gw2dotted.ttf", paths[1] );

    create = (void *)GetProcAddress( LoadLibraryW( L"dwrite.dll" ), "DWriteCreateFactory" );
    if (!create) FAIL( "no DWriteCreateFactory, error %lu", GetLastError() );
    CHECK( create( DWRITE_FACTORY_TYPE_ISOLATED, &IID_IDWriteFactory5, (IUnknown **)&factory ) );

    /* 1 */
    CHECK( IDWriteFactory_GetSystemFontCollection( (IDWriteFactory *)factory, &system, FALSE ) );
    plain = has_family( system, L"gw2dotfont" );
    dotted = has_family( system, L".gw2dotfont" );
    printf( "gw2 test dwrite_fonts: the system's collection: gw2dotfont %d, .gw2dotfont %d\n", plain, dotted );
    if (!plain) FAIL( "the system's collection has no gw2dotfont" );
    if (dotted) FAIL( "the system's collection has .gw2dotfont" );

    CHECK( IDWriteFactory5_CreateFontSetBuilder( factory, &builder ) );
    for (i = 0; i < 2; i++)
    {
        CHECK( IDWriteFactory5_CreateFontFileReference( factory, paths[i], NULL, &file ) );
        CHECK( IDWriteFontSetBuilder1_AddFontFile( builder, file ) );
        IDWriteFontFile_Release( file );
    }
    CHECK( IDWriteFontSetBuilder1_CreateFontSet( builder, &set ) );
    CHECK( IDWriteFactory5_CreateFontCollectionFromFontSet( factory, set, &custom ) );
    plain = has_family( (IDWriteFontCollection *)custom, L"gw2dotfont" );
    dotted = has_family( (IDWriteFontCollection *)custom, L".gw2dotfont" );
    printf( "gw2 test dwrite_fonts: the custom collection: gw2dotfont %d, .gw2dotfont %d\n", plain, dotted );
    /* 2 */
    if (!plain) FAIL( "the custom collection has no gw2dotfont" );
    /* 3 */
    if (!dotted) FAIL( "the custom collection has no .gw2dotfont" );

    IDWriteFontCollection1_Release( custom );
    IDWriteFontSet_Release( set );
    IDWriteFontSetBuilder1_Release( builder );
    IDWriteFontCollection_Release( system );
    IDWriteFactory5_Release( factory );
    printf( "gw2 test dwrite_fonts: passed\n" );
    return 0;
}
