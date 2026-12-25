#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#229, #569): the test programs, built once for every lane of a run. Every
# tests/gw2/*.c is found here, so a new one needs no line in the workflow.
#
#   programs.zsh <source dir> <out dir>
#
# tests/gw2/*.c for Win64 x86_64 and tests/gw2/arm64/*.c for ARM64, with $MINGW_DIR's llvm-mingw, all
# of them side by side. <out dir> gets the .exe files and addon/d3d11.dll.
emulate -L zsh
setopt err_exit pipe_fail no_unset

(( $# == 2 )) || { print -u2 "usage: programs.zsh <source dir> <out dir>"; exit 2 }
: ${MINGW_DIR:?the llvm-mingw directory}
src=${1:A}/tests/gw2 unix=${1:A}/dlls/ntdll/unix
mkdir -p "$2/addon"
out=${2:A}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/gw2-programs.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
pids=()

# gdi32 for layered.exe's bitmap, ole32 and uuid for sessions.exe's COM; mingw's default libraries
# don't have them
for c in "$src"/*.c; do
  "$MINGW_DIR/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Werror -o "$out/${c:t:r}.exe" "$c" -lgdi32 -lole32 -luuid &
  pids+=($!)
done

# native ARM64 test programs (jdrly/gw2-on-mac#463), which inspect ARM64 CONTEXT.Cpsr directly
sed -n -e '/^enum heat_mode_bit$/,/^};$/p' -e '/^#define HEAT_APFLG /p' -e '/^#define HEAT_CPSR_APFLG /p' \
  -e '/^static inline ULONG heat_cpsr_user_mask(/,/^}/p' -e '/^static inline ULONG heat_restore_pstate(/,/^}/p' \
  "$unix/heat.h" >"$tmp/heat_pstate.h"
for c in "$src"/arm64/*.c; do
  "$MINGW_DIR/bin/aarch64-w64-mingw32-clang" -O2 -Wall -Werror -iquote "$tmp" -o "$out/${c:t:r}.exe" "$c" &
  pids+=($!)
done

# rundll.exe's stand-in for arcdps, in a folder of its own next to it (jdrly/gw2-on-mac#155)
"$MINGW_DIR/bin/x86_64-w64-mingw32-windres" -O coff -o "$tmp/addon.res" "$src/addon/d3d11.rc"
"$MINGW_DIR/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Werror -shared -o "$out/addon/d3d11.dll" \
  "$src/addon/d3d11.c" "$tmp/addon.res"

integer failed=0
for pid in $pids; do wait $pid || failed+=1; done
(( failed == 0 )) || { print -u2 "$failed of the test programs didn't build"; exit 1 }
ls "$out" "$out/addon"
