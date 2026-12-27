# dwrite.dll is a fifth file of mine, and the engine's dwrite.so stays

Decided 2026-12-27. Status: accepted.

Chromium gives DirectWrite a web page's fonts in a collection of its own. When such a font's family name
starts with a dot, Wine's `dwrite.dll` leaves the family out, and the page falls back to Times New Roman
(jdrly/gw2-on-mac#715). Wine skips those names to hide macOS's own system fonts, such as `.SFNS`, but
`collection_add_font_entry()` in `dlls/dwrite/font.c` did it for every collection.

So the fork builds a fifth file, my `dwrite.dll`: the engine's commit plus one condition. Only the
system's collection leaves the dot-named families out now.

- **It has no switch** (ADR 0006). The system's collection stays as it is, and a program that puts a
  font into a collection of its own asks for it by that name.
- **Only the PE file is mine.** `dwrite` has a unix side too, `dwrite.so`, which draws glyphs with
  FreeType. The fix doesn't touch it or the calls between the two, and both come from the same commit,
  so the engine's own `dwrite.so` stays, and I don't build one.

## Consequences

- `wine.zsh build dwrite` makes `dlls/dwrite/aarch64-windows/dwrite.dll`. The scope `dwrite` checks,
  strips, tests and publishes it as `mmdevapi.dll` is (ADR 0025), as `dwrite-arm64-<commit>.tar.xz` in
  `arm64-builds`. A full run builds it too, and its lane `full-window` runs `tests/gw2/dwrite.zsh`.
- Two of its objects are in a subdirectory, `shapers/`. `pe.zsh objects` compares those as well now.
- `tests/gw2/dwrite_fonts.c` puts two fonts that differ only in the name into the system's collection and
  into one of its own. Under the engine with my file every check has to pass. Under the engine's own only
  the last has to fail, the dot-named family in the program's collection.
- A change to the unix side, or to the calls between the two, needs a decision of its own: `dwrite.so`
  would have to come along.
- An app that wants the file pins it. I build the ARM64X file alone, so a 32-bit program keeps the
  engine's i386 `dwrite.dll` and its old behaviour.
