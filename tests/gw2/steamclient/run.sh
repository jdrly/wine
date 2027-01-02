#!/bin/sh
# gw2 (jdrly/gw2-on-mac#627): gw2steamclient's fixtures on Linux x86_64, with gcc and without Wine.
# They build the module's own four files and the Mac driver's steam_overlay.c
# (jdrly/gw2-on-mac#636), and use a made-up Steam library. No Valve file is needed.
#
#   run.sh            every case under ASan with UBSan and under TSan, with short times, and that the
#                     module's own ticket limit is the 30 s ADR 0037 gives it
#   run.sh <name>...  only these: asan, tsan, limit
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gw2-steamclient.XXXXXX")
trap 'rm -rf "$work"' EXIT
cc=${CC:-gcc}
[ $# -gt 0 ] || set -- asan tsan limit
short="-DSTEAM_TICKET_MS=600 -DSTEAM_CALL_MS=1500"

one() {
  kind=$1 out=$work/$1
  case $kind in
    asan) san="-fsanitize=address,undefined -fno-sanitize-recover=all $short" ;;
    tsan) san="-fsanitize=thread $short" ;;
    limit)
      $cc -std=gnu11 -DSTEAM_FIXTURE -E -dM "$src/dlls/gw2steamclient/session.c" | grep -x '#define STEAM_TICKET_MS 30000'
      return ;;
  esac
  mkdir "$out"
  : >"$out/config.h"
  flags="-std=gnu11 -O1 -g -fno-omit-frame-pointer -Wall -Werror -DSTEAM_FIXTURE $san"
  built=''
  # shellcheck disable=SC2086 # $flags and $built are lists
  {
    $cc $flags -D__WINESRC__ -I"$src/include" -c -o "$out/main.o" "$src/dlls/gw2steamclient/main.c" & built="$built $!"
    $cc $flags -D__WINESRC__ -DWINE_UNIX_LIB -I"$out" -I"$src/include" -c -o "$out/unixlib.o" "$src/dlls/gw2steamclient/unixlib.c" & built="$built $!"
    $cc $flags -c -o "$out/session.o" "$src/dlls/gw2steamclient/session.c" & built="$built $!"
    $cc $flags -shared -fPIC -o "$out/libfake.so" "$here/fake_steamclient.c" & built="$built $!"
    $cc $flags -DFAKE_NO_FREE -shared -fPIC -o "$out/libfake_nofree.so" "$here/fake_steamclient.c" & built="$built $!"
    $cc $flags -I"$src/dlls/gw2steamclient" -c -o "$out/fixture.o" "$here/fixture.c"
    for pid in $built; do wait "$pid"; done
    $cc $flags -o "$out/fixture" "$out/main.o" "$out/unixlib.o" "$out/session.o" "$out/fixture.o" -ldl -pthread
  }
  cp "$here/codesign.sh" "$out/"
  # TSan can't map its memory under some kernels' address randomization
  TSAN_OPTIONS=halt_on_error=1 setarch -R "$out/fixture" "$out"
}

for kind in "$@"; do
  case $kind in asan | tsan | limit) ;; *) echo "usage: run.sh [asan] [tsan] [limit]" >&2; exit 2 ;; esac
done
# side by side: they mostly wait
pids=''
for kind in "$@"; do
  (one "$kind") >"$work/$kind.log" 2>&1 &
  pids="$pids $!"
done
bad=0
for pid in $pids; do
  kind=$1
  shift
  if wait "$pid"; then verdict=ok; else verdict=FAIL bad=1; fi
  echo "== $kind: $verdict"
  cat "$work/$kind.log"
done
exit $bad
