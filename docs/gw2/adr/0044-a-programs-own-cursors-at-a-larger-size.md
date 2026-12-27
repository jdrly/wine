# A program's own cursors can be larger, a registry option from SWTOR on Mac

Decided 2026-12-28. Status: accepted.

In Retina mode the Mac driver shows a Windows pixel as half a point. SWTOR's cursor is 32x32 pixels, so
on a 4K display at 2x it is 16x16 points, and the game's own UI scale doesn't change it
(jdrly/swtor-on-mac#20). SWTOR on Mac has had a prototype since October, the Mac driver options
`CursorScale` and `CursorScaleFilter`. They come over to this fork so that SWTOR on Mac can use the same
`winemac.so` as GW2 on Mac:

| Option | Values | Unset |
|---|---|---|
| `CursorScale` | a decimal number above 0 and up to 100, kept between 1 and 4 | 1 |
| `CursorScaleFilter` | `nearest`, `smooth` or `xbr` | `xbr` |

- **Registry values, as in SWTOR on Mac's prototype**, for the reason in ADR 0026. I read them once in
  `setup_options()` from `HKCU\Software\Wine\AppDefaults\<exe>\Mac Driver` or
  `HKCU\Software\Wine\Mac Driver`. A value I don't know counts as unset, and the driver logs it.
- **Off unless set, and GW2 on Mac doesn't set it.** At 1 `macdrv_SetCursor` makes one comparison when it
  first sees a cursor, and nothing else runs.
- **Only the cursors a program draws itself.** The ones the driver takes from macOS, such as the arrow and
  the I-beam, keep the size macOS gives them.
- **Scaled once per cursor.** The driver's cache keeps the scaled frames. The factor of a window that isn't
  DPI-aware, which athei's driver applies in Cocoa, comes on top.
- **`xbr` is 2xBR**, an upscaler for pixel art that smooths an edge along its direction and leaves flat
  areas sharp. For a size between its steps it goes one step above and comes down with Lanczos-3. At 1.5 it
  looked best in the game, where `nearest` was blocky and `smooth` blurry.
- **The hot spot is a whole pixel**, the first one of what the hot pixel became, by the two images' sizes.
  A size is rounded, so the factor alone could miss by a pixel.
- **A cursor keeps its size when it can't be scaled**: when a side would get longer than 256 pixels, or when
  memory runs out.

## Consequences

- The options and the pixels are in `cursor_scale.h`, without a Wine or Cocoa type, and the CoreGraphics side
  is in `cursor_scale_frames.h`. The hooks are in `mouse.c` and `macdrv_main.c`, and those two objects change.
  No object is new, and the PE side stays as it is.
- `tests/gw2/native/cursor_scale.c` checks the options, the sizes, the hot spots and the pixels. Lint runs it on
  Linux with AddressSanitizer and UBSan, and `tests/gw2/winemac.zsh` runs it on a Mac. How the cursor looks in
  the game, and that a click lands at its tip, are checks on a Mac.
- 2xBR rounds a tip that is one pixel wide, so at 4 the hot spot's own pixels are partly clear.

## Alternatives I rejected

- **A `WINE_MACDRV_*` variable**, as ADR 0004 has it, for the reasons in ADR 0034.
- **The factor in Cocoa**, through the scale `macdrv_set_cursor` takes. macOS would interpolate the 32 pixels
  itself, and that is the blurry one.
- **CoreGraphics for `xbr`'s way down.** Lanczos-3 came out a little crisper, and I can test it on Linux.
- **The prototype's check of each scaled image.** It came from a system freeze in October that turned out to be
  macOS's own. The pixels are now tested instead.

## Evidence

- jdrly/swtor-on-mac#20: the comparison of the filters and the prototype's tests.
- The xbr output against the prototype's code, for its two test cursors and 200 random images: the same bytes at
  64x64, and at 33x33 to 63x63 no channel more than one step apart.
