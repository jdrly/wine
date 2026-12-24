/*
 * Mac driver: keys by their position on a US keyboard
 *
 * Ported from SWTOR on Mac's winemac-physical-keys.patch (docs/gw2/adr/0034). The driver picks a
 * key's virtual-key code by what the key types in the current layout, and names the key by it. A
 * game with key bindings then sees another key on a Czech or a French layout than on a US one. With
 * the PhysicalKeyboard option on, a key has the virtual-key code and the name of its position on a
 * US keyboard. What it types still comes from the layout, since ToUnicodeEx, VkKeyScanEx and the
 * input method go from the virtual-key code back to the Mac key code through the same table.
 *
 * keyboard.c includes this once, after default_map, and cocoa_app.m once, after its debug channel,
 * for the tests' layout.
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

#ifndef __WINE_MACDRV_PHYSICAL_KEYBOARD_H
#define __WINE_MACDRV_PHYSICAL_KEYBOARD_H

/* (Declared here and not in macdrv_cocoa.h for the reason in nativefs.h.) Both are read once by
   setup_options (macdrv_main.c). */
extern bool physical_keyboard;            /* PhysicalKeyboard, off unless set */
extern const char *test_keyboard_layout;  /* WINE_MACDRV_TEST_KEYBOARD_LAYOUT, only the tests' */

#ifndef __OBJC__

/* What a virtual-key code's key has on it on a US keyboard, 0 for one that isn't a character key */
static WCHAR physical_key_char(UINT vkey)
{
    switch (vkey)
    {
        case VK_OEM_1:      return ';';
        case VK_OEM_PLUS:   return '=';
        case VK_OEM_COMMA:  return ',';
        case VK_OEM_MINUS:  return '-';
        case VK_OEM_PERIOD: return '.';
        case VK_OEM_2:      return '/';
        case VK_OEM_3:      return '`';
        case VK_OEM_4:      return '[';
        case VK_OEM_5:      return '\\';
        case VK_OEM_6:      return ']';
        case VK_OEM_7:      return '\'';
        case VK_OEM_102:    return '\\';
    }
    if (('0' <= vkey && vkey <= '9') || ('A' <= vkey && vkey <= 'Z')) return vkey;
    return 0;
}

/* GetKeyNameText's answer for a character key. Returns its length, or 0 for any other key. */
static INT physical_key_name(UINT vkey, WCHAR *buffer, INT size)
{
    if (size < 2 || !(buffer[0] = physical_key_char(vkey))) return 0;
    buffer[1] = 0;
    TRACE("vkey 0x%04x -> %s\n", vkey, debugstr_w(buffer));
    return 1;
}

/***********************************************************************
 *              physical_map_vkeys
 *
 * Fill keyc2vkey from default_map, which has a US keyboard's positions.
 * macdrv_compute_keyboard_layout has set keyc2scan already.
 */
static void physical_map_vkeys(struct macdrv_thread_data *thread_data)
{
    int keyc;

    for (keyc = 0; keyc < ARRAY_SIZE(default_map); keyc++)
        thread_data->keyc2vkey[keyc] = default_map[keyc].vkey;

    if (thread_data->iso_keyboard)
    {
        /* as the scan codes: the key left of the digits is VK_OEM_3 on any keyboard */
        thread_data->keyc2vkey[kVK_ANSI_Grave] = default_map[kVK_ISO_Section].vkey;
        thread_data->keyc2vkey[kVK_ISO_Section] = default_map[kVK_ANSI_Grave].vkey;
    }
}

#else  /* __OBJC__ */

/***********************************************************************
 *              physical_use_test_layout
 *
 * Put the installed layout WINE_MACDRV_TEST_KEYBOARD_LAYOUT names in the
 * place of the current one, whose reference this takes. The system's
 * input source stays as it is.
 */
static void physical_use_test_layout(TISInputSourceRef *source)
{
    NSString* identifier = [NSString stringWithUTF8String:test_keyboard_layout];
    CFArrayRef sources = NULL;

    if (identifier)
        sources = TISCreateInputSourceList((CFDictionaryRef)@{ (NSString*)kTISPropertyInputSourceID : identifier }, TRUE);
    if (sources && CFArrayGetCount(sources) &&
        TISGetInputSourceProperty((TISInputSourceRef)CFArrayGetValueAtIndex(sources, 0), kTISPropertyUnicodeKeyLayoutData))
    {
        if (*source) CFRelease(*source);
        *source = (TISInputSourceRef)CFRetain(CFArrayGetValueAtIndex(sources, 0));
    }
    else
        ERR("WINE_MACDRV_TEST_KEYBOARD_LAYOUT=%s is no installed keyboard layout\n", debugstr_a(test_keyboard_layout));
    if (sources) CFRelease(sources);
}

#endif /* __OBJC__ */

#endif /* __WINE_MACDRV_PHYSICAL_KEYBOARD_H */
