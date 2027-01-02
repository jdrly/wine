/*
 * Mac driver: the name and the bundle macOS shows for a process
 *
 * GW2 on Mac (jdrly/gw2-on-mac#564). The Dock labels a process after the .app folder it runs from,
 * which is "wine" here. It takes another bundle's name only when LaunchServices has that bundle as
 * the process's LSBundlePath before the activation policy becomes regular. cocoa_app.m includes
 * this once, after its debug channel, and transformProcessToForeground: calls
 * macdrv_set_app_identity() right before it sets the policy. tests/gw2/native/app_identity.m builds
 * both into a native test.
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

#ifndef __WINE_MACDRV_APP_IDENTITY_H
#define __WINE_MACDRV_APP_IDENTITY_H

#include <dlfcn.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

/* LaunchServices' private calls, as WebKit's LaunchServicesSPI.h declares them */
typedef CFTypeRef (*app_identity_get_asn)(void);
typedef OSStatus (*app_identity_set_item)(int session, CFTypeRef asn, CFStringRef key, CFTypeRef value,
                                          CFDictionaryRef *new_info);

/* A variable's value as an autoreleased string, nil when it is unset, empty or not UTF-8 */
static NSString* app_identity_string(const char *variable, const char *value)
{
    NSString* string;

    if (!value || !*value) return nil;
    string = [NSString stringWithUTF8String:value];
    if (!string) ERR("%s=%s isn't UTF-8, ignoring it\n", variable, debugstr_a(value));
    return string;
}

/* The value of WINE_MAC_APP_BUNDLE, nil when it is unset, empty or no folder I can use */
static NSString* app_identity_bundle(const char *path)
{
    struct stat st;

    if (!path || !*path) return nil;
    if (*path != '/')
    {
        ERR("WINE_MAC_APP_BUNDLE=%s isn't an absolute path, ignoring it\n", debugstr_a(path));
        return nil;
    }
    if (access(path, R_OK | X_OK) || stat(path, &st) || !S_ISDIR(st.st_mode))
    {
        ERR("WINE_MAC_APP_BUNDLE=%s isn't a folder I can read, ignoring it\n", debugstr_a(path));
        return nil;
    }
    return app_identity_string("WINE_MAC_APP_BUNDLE", path);
}

/***********************************************************************
 *              macdrv_set_app_identity
 *
 * Give LaunchServices the name, the bundle and the bundle identifier from
 * WINE_MAC_APP_NAME, WINE_MAC_APP_BUNDLE and WINE_MAC_APP_BUNDLE_ID.
 * Returns the name for the application menu, autoreleased, or nil when
 * there is none.  With neither a name nor a usable bundle it doesn't touch
 * LaunchServices.  The menu's name doesn't depend on LaunchServices, so it
 * is returned also when a call fails.
 */
static NSString* macdrv_set_app_identity(void)
{
    /* the install name: AppKit has it loaded already */
    static const char library[] = "/System/Library/Frameworks/CoreServices.framework/Versions/A/Frameworks/"
                                  "LaunchServices.framework/Versions/A/LaunchServices";
    static const int current_session = -2;  /* kLSDefaultSessionID */
    NSString* name = app_identity_string("WINE_MAC_APP_NAME", getenv("WINE_MAC_APP_NAME"));
    NSString* bundle = app_identity_bundle(getenv("WINE_MAC_APP_BUNDLE"));
    const char *identifier = getenv("WINE_MAC_APP_BUNDLE_ID");
    NSString* bundleID = nil;
    app_identity_get_asn get_asn;
    app_identity_set_item set_item;
    CFStringRef *name_key;
    CFTypeRef asn;
    OSStatus status;
    void *handle;

    if (bundle)
        bundleID = app_identity_string("WINE_MAC_APP_BUNDLE_ID", identifier);
    else if (identifier && *identifier)
        ERR("WINE_MAC_APP_BUNDLE_ID=%s needs a usable WINE_MAC_APP_BUNDLE, ignoring it\n", debugstr_a(identifier));
    if (!name && !bundle) return nil;

    handle = dlopen(library, RTLD_LAZY | RTLD_NOLOAD);
    if (!handle) handle = dlopen(library, RTLD_LAZY);
    if (!handle)
    {
        ERR("can't open LaunchServices, leaving the process's identity alone\n");
        return name;
    }

    get_asn = (app_identity_get_asn)dlsym(handle, "_LSGetCurrentApplicationASN");
    set_item = (app_identity_set_item)dlsym(handle, "_LSSetApplicationInformationItem");
    name_key = (CFStringRef *)dlsym(handle, "_kLSDisplayNameKey");

    if (!get_asn || !set_item || !name_key || !*name_key)
        ERR("LaunchServices lacks a symbol I need, leaving the process's identity alone\n");
    else if (!(asn = get_asn()))  /* not mine to release */
        ERR("LaunchServices doesn't know this process, leaving its identity alone\n");
    else
    {
        if (name && (status = set_item(current_session, asn, *name_key, (CFStringRef)name, NULL)))
            ERR("LaunchServices refused the display name: %d\n", (int)status);
        if (bundle && (status = set_item(current_session, asn, CFSTR("LSBundlePath"), (CFStringRef)bundle, NULL)))
            ERR("LaunchServices refused the bundle path: %d\n", (int)status);
        if (bundleID && (status = set_item(current_session, asn, CFSTR("CFBundleIdentifier"), (CFStringRef)bundleID, NULL)))
            ERR("LaunchServices refused the bundle identifier: %d\n", (int)status);
    }

    dlclose(handle);
    return name;
}

#endif /* __WINE_MACDRV_APP_IDENTITY_H */
