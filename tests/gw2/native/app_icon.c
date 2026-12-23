/* gw2 (jdrly/gw2-on-mac#559): which icon WINE_MAC_APP_ICON gives a process, without Wine or AppKit.
 * It runs the driver's own set_app_icon(), which app_icon.zsh cuts out of
 * dlls/winemac.drv/window.c into set_app_icon.c, on dlls/winemac.drv/app_icon.h. The exe's icons
 * and the Cocoa side are stand-ins that count their calls.
 *
 * Prints one line per failed check, then "<n> checks, <m> failed", and exits 1 if any failed. */
#define _DEFAULT_SOURCE
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const int *CFArrayRef;

static int errors, exe_reads, exe_sets, file_sets;
static const char *file_asked;
static bool file_good;

#define ERR(...) (errors++, printf("  the driver says: " __VA_ARGS__))
#define debugstr_a(str) (str)

static const int exe_images = 1;

static CFArrayRef create_app_icon_images(void) { exe_reads++; return &exe_images; }
static void macdrv_set_application_icon(CFArrayRef images) { exe_sets += images == &exe_images; }
static void CFRelease(CFArrayRef images) { (void)images; }

#include "../../../dlls/winemac.drv/app_icon.h"

bool macdrv_set_application_icon_file(const char *path)
{
    file_asked = path;
    file_sets += file_good;
    return file_good;
}

#include "set_app_icon.c"

static int failures, checks;

/* <exe>: the exe's icon is read and set, <file>: the file's is set, <err>: the driver complains */
static void check(const char *what, const char *value, bool good, int exe, int file, int err)
{
    errors = exe_reads = exe_sets = file_sets = 0;
    file_asked = NULL;
    file_good = good;
    if (value) setenv("WINE_MAC_APP_ICON", value, 1);
    else unsetenv("WINE_MAC_APP_ICON");
    set_app_icon();
    checks++;
    if (exe_reads == exe && exe_sets == exe && file_sets == file && errors == err &&
        (file_asked != NULL) == (value && *value == '/') && (!file_asked || !strcmp(file_asked, value)))
        return;
    failures++;
    printf("FAIL %s: exe read %d set %d, file %s set %d, errors %d\n", what, exe_reads, exe_sets,
           file_asked ? file_asked : "not asked", file_sets, errors);
}

int main(void)
{
    check("unset: the exe's icon", NULL, true, 1, 0, 0);
    check("empty: the exe's icon", "", true, 1, 0, 0);
    check("bundle: neither", "bundle", true, 0, 0, 0);
    check("a good file: the file's icon", "/Applications/GW2 on Mac.app/icon.icns", true, 0, 1, 0);
    check("a missing or broken file: the exe's icon", "/nowhere/icon.icns", false, 1, 0, 1);
    check("a relative path: the exe's icon", "icon.icns", true, 1, 0, 1);
    check("another word: the exe's icon", "Bundle", true, 1, 0, 1);
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
