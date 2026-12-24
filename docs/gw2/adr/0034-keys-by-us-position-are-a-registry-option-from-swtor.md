# Keys by their US position are a registry option, ported from SWTOR on Mac

Decided 2026-12-24. Status: accepted.

Wine's Mac driver picks a key's virtual-key code by what the key types in the current layout, and
`GetKeyNameText` names the key by it. On a Czech layout the number row is still `VK_1` to `VK_0`,
which the driver finds through Shift, but its names are `+ ě š č ř ž ý á í é`. On QWERTZ and AZERTY
the letters are in other places than on a US keyboard. A game's default bindings are then in the
wrong place, and its settings show names a player doesn't expect.

SWTOR on Mac has had an answer since 0.0.4, the Mac driver option `PhysicalKeyboard`
(`patches/winemac-physical-keys.patch` in jdrly/swtor-on-mac). It comes over to this fork so that
SWTOR on Mac can use the same `winemac.so` as GW2 on Mac:

| | Option unset | Option on |
|---|---|---|
| Virtual-key code | by what the key types, as in athei's driver | by the key's position on a US keyboard |
| `GetKeyNameText`, and `MapVirtualKey`'s `MAPVK_VK_TO_CHAR` | what the key types | what the key has on it on a US keyboard |
| Scan code | by position | the same |
| Text | the layout's | the same, with dead keys, Shift and Option |

- **A registry value, as in SWTOR on Mac**, for the reason in ADR 0026: one option for both apps'
  drivers. I read it once in `setup_options()` from
  `HKCU\Software\Wine\AppDefaults\<exe>\Mac Driver` or `HKCU\Software\Wine\Mac Driver`. It is my
  third switch that is no variable (ADR 0004).
- **Off unless set, and GW2 on Mac doesn't set it.** Each hook tests the option first, so with it
  unset the driver takes the path it took before.
- **Text needs no code.** `ToUnicodeEx`, `VkKeyScanEx` and the input method look up the Mac key code
  for a virtual-key code in the table the option fills, and then ask the layout.
- **An ISO keyboard's two swapped Mac key codes** get their virtual-key codes swapped along with the
  scan codes. The key left of the digits is `VK_OEM_3` on every keyboard.

## Consequences

- With the option on, everything follows the position. On QWERTZ the key labelled Z is `VK_Y` and
  its name is Y, so a shortcut such as Ctrl+Z is on the key labelled Y.
- The code is in `physical_keyboard.h`, with hooks in `keyboard.c`, `cocoa_app.m` and
  `macdrv_main.c`, and those three objects change. I left `macdrv_cocoa.h` alone for the reason in
  ADR 0029. No object is new.
- On a US layout the option changes nothing a test could see, so the tests need another one.
  `WINE_MACDRV_TEST_KEYBOARD_LAYOUT`, which only the tests set, gives a new thread another installed
  layout. The system's input source stays, and when that changes the driver takes the real one again.
  SWTOR on Mac's patch calls it `WINEMAC_TEST_KEYBOARD_LAYOUT`. Here it has the prefix that Lint and
  the `switches:` line know.
- `tests/gw2/window.c` checks Czech and French keys with the option unset and on: the codes, the
  names, the labels and the text, with Shift and a dead key. It is in that program and not in a new
  one, since a new file needs a row in `scope.py`, and a change there runs everything (ADR 0032).
- The test asks Windows' functions and presses no key. The driver takes a real key press from the
  same table. Text with Option held depends on a real press, so that is a check on a Mac.

## Alternatives I rejected

- **A `WINE_MACDRV_*` variable**, as ADR 0004 has it. SWTOR on Mac already writes the registry value,
  and a variable would act in the launcher too.
- **Always on.** It would move the bindings of every GW2 player with another layout than the US one.
- **Only the names.** The number row would be right, but not the letters on QWERTZ and AZERTY.

## Evidence

- jdrly/swtor-on-mac `28795b5` (0.0.4) and `9b07e1d` (0.1.0-dev.1, the port to CrossOver 26.3), and
  the keyboard checks in its `scripts/test-sandbox.sh`.
