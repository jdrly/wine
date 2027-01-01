#!/bin/bash
# gw2 (jdrly/gw2-on-mac#688, docs/gw2/adr/0041): every check of this fork that needs neither a Mac nor
# Wine. .github/workflows/lint.yml runs it on GitHub's free Linux runner for each pull request and push,
# and the lint job of .depot/workflows/gw2.yml before anything is published. It runs on my server too.
#
#   lint.sh <dir> [<check>...]
#                     every check, or only those named (the list is at the end). <dir> keeps what it
#                     downloads: actionlint, and Mach9's tarball for compare.py's self-test. A
#                     wine-<version>-macos-arm64.tar.xz that is there already is used
#
# It wants bash, zsh, gcc, git, python3 and shellcheck, and a checkout with the history back to
# BASE_COMMIT and origin/gw2-on-mac. The checks run side by side, and it exits 1 when one failed.
set -euo pipefail

(( $# )) || { echo "usage: lint.sh <dir> [<check>...]" >&2; exit 2; }
mkdir -p "$1"
dir=$(cd "$1" && pwd)
shift
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/gw2-lint.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# pin <name>: the value in the workflow's env
pin() { sed -nE "s/^  $1: ([^ ]+)\$/\\1/p" .depot/workflows/gw2.yml | grep .; }
# fetch <file> <url> <sha256>
fetch() {
  [[ -f $dir/$1 ]] || curl -fsSL --retry 3 -o "$dir/$1" "$2"
  echo "$3  $dir/$1" | sha256sum -c
}

actionlint() {
  local version=1.7.12 file
  file=actionlint_${version}_linux_amd64.tar.gz
  fetch "$file" "https://github.com/rhysd/actionlint/releases/download/v$version/$file" \
    8aca8db96f1b94770f1b0d72b6dddcb1ebb8123cb3712530b08cc387b349a3d8
  tar -xzf "$dir/$file" -C "$tmp" actionlint
  "$tmp/actionlint" -color .depot/workflows/*.yml .github/workflows/*.yml
}

# docs/gw2/adr/0040: from name: on, GitHub's fallback is Depot's workflow but for the runners' names
workflows_agree() {
  body() { sed -n '/^name: GW2$/,$p' "$1/workflows/gw2.yml"; }
  [[ $(body .depot | wc -l) -gt 500 ]]
  diff <(body .depot | sed -E 's/^(  RUNNER: &runner )depot-macos-27$/\1xcode-27/; s/^(    runs-on: )depot-/\1/') <(body .github)
  # both run this script, so a folder one of its checks needs has to be in both checkouts
  folders() { sed -n '/^  lint:$/,/persist-credentials:/p' "$1" | sed -n '/sparse-checkout: |/,/persist-credentials:/p'; }
  [[ $(folders .github/workflows/lint.yml | wc -l) -gt 5 ]]
  diff <(folders .github/workflows/lint.yml) <(folders .depot/workflows/gw2.yml)
}

# docs/gw2/adr/0041: what costs money starts by hand only
no_paid_trigger() {
  local f
  for f in .depot/workflows/*.yml .github/workflows/gw2.yml; do
    diff <(echo '  workflow_dispatch:') <(sed -n '/^on:/,/^[a-z]*:$/p' "$f" | grep -E '^on: *[^ ]|^  [^ #]') ||
      { echo "$f has another trigger than workflow_dispatch"; return 1; }
  done
}

scripts() {
  local f
  for f in .github/gw2/*.zsh tests/gw2/*.zsh tests/gw2/native/*.zsh; do zsh -n "$f"; done
  shellcheck .github/gw2/*.sh tests/gw2/steamclient/*.sh tests/gw2/d3dx9_eval/*.sh
  PYTHONPYCACHEPREFIX=$tmp python3 -m py_compile .github/gw2/*.py
  for f in scope tested prune series; do python3 -I ".github/gw2/$f.py" --self-test; done
}

# .github/gw2/SWITCHES.md names every switch the sources read, and no other. The sources are the Stage
# step's, so the index covers what VERSION's "switches:" line can name.
switches() {
  # shellcheck disable=SC2016 # the backticks are the table's, not a command
  diff <(grep -ohE 'getenv\( *"WINE_(HEAT|MAC|MACDRV)_[A-Z0-9_]+" *\)' dlls/ntdll/unix/*.[ch] dlls/winemac.drv/*.[chm] | grep -oE 'WINE_[A-Z0-9_]+' | sort -u) \
       <(grep -oE '^\| `WINE_[A-Z0-9_]+`' .github/gw2/SWITCHES.md | grep -oE 'WINE_[A-Z0-9_]+' | sort -u)
}

# my ntdll.so's list of the server's requests is the enum's (jdrly/gw2-on-mac#218)
heatreq() { python3 -I .github/gw2/heatreq.py check include/wine/server_protocol.h dlls/ntdll/unix/heatreq.h; }

series() { python3 -I .github/gw2/series.py check "$(pin BASE_COMMIT)"; }

# touched.sh names the objects the build makes of a module's changed files, those of a subfolder too
touched() {
  local module=$tmp/pe/dlls/dwrite
  mkdir -p "$module"/{shapers,tests}
  echo '#include "dwrite_private.h"' | tee "$module"/{font.c,shapers/arabic.c,tests/font.c} >"$module/scripts.h"
  echo '#include "scripts.h"' >"$module/analyzer.c"
  names() { .github/gw2/touched.sh "$tmp/pe" dlls/dwrite "$@" | sort | tr '\n' ' '; }
  diff <(printf '%s\n' 'font.o shapers/arabic.o ' 'font.o shapers/arabic.o ' 'analyzer.o ' '' '') \
    <(names dlls/dwrite/font.c dlls/dwrite/shapers/arabic.c dlls/dwrite/tests/font.c dlls/dwrite2/x.c; echo
      names dlls/dwrite/dwrite_private.h; echo
      names dlls/dwrite/scripts.h; echo
      names dlls/ntdll/unix/heat.c dlls/dwrite/tests/x.h; echo
      names; echo)
}

# run.zsh ends a prefix's wineserver only when the prefix is a test's own. A shell script stands in for
# Wine and writes down each call.
prefix_guard() {
  local wine=$tmp/tree/wine calls=$tmp/calls out=$tmp/run.txt old=$tmp/old rc
  mkdir -p "$wine/bin" "$old"
  # shellcheck disable=SC2016 # for the stand-in to expand
  printf '#!/bin/sh\necho "${0##*/} $* $WINEPREFIX" >>"%s"\n' "$calls" >"$wine/bin/wine"
  cp "$wine/bin/wine" "$wine/bin/wineserver"
  chmod +x "$wine"/bin/*
  touch "$old/system.reg"
  ln -s "$PWD" "$tmp/link"
  for prefix in "$PWD/gw2-guard" "$old" "$tmp/link/gw2-guard" /tmp; do
    rc=0
    TMPDIR=$tmp RUNNER_TEMP='' tests/gw2/run.zsh "$wine" "$prefix" "$tmp/x.exe" >"$out" 2>&1 || rc=$?
    [[ $rc == 2 && ! -e $calls && ! -e $PWD/gw2-guard ]] || { echo "run.zsh took the prefix $prefix ($rc)"; cat "$out"; return 1; }
  done
  # its own, twice: the program fails, since nothing prints its line
  for _ in 1 2; do
    rc=0
    TMPDIR=$tmp RUNNER_TEMP='' tests/gw2/run.zsh "$wine" "$tmp/new" "$tmp/x.exe" >"$out" 2>&1 || rc=$?
    if [[ $rc != 1 ]] || ! grep -qxF 'ok    the prefix boot' "$out" || ! grep -qxF "wineserver -k $tmp/new" "$calls"; then
      echo "run.zsh didn't take a prefix of its own ($rc)"
      cat "$out"
      return 1
    fi
    rm "$calls"
  done
}

# docs/gw2/adr/0037: gw2steamclient's own sources against a made-up Steam library, under ASan with
# UBSan and under TSan
steamclient() { tests/gw2/steamclient/run.sh; }

# docs/gw2/adr/0036: d3dx9's prepared evaluation of shader constants and its batches of state manager calls
# against the code they stand in for, under ASan with UBSan
d3dx9_eval() { tests/gw2/d3dx9_eval/run.sh; }

# docs/gw2/adr/0044: CursorScale's options, sizes, hot spots and pixels, under ASan with UBSan
cursor_scale() {
  gcc -std=gnu2x -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -o "$tmp/cursor_scale" tests/gw2/native/cursor_scale.c -lm
  "$tmp/cursor_scale"
}

# docs/gw2/adr/0045: kernel32's module snapshots, their handles and allocations, under ASan with UBSan
toolhelp_ownpid() {
  gcc -std=gnu2x -O2 -g -Wall -Wextra -Werror -fshort-wchar -fno-strict-aliasing \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -D__WINESRC__ -DWINE_NO_TRACE_MSGS -DWINE_NO_DEBUG_MSGS -Iinclude -Idlls/kernel32 \
    -o "$tmp/toolhelp_ownpid" tests/gw2/native/toolhelp_ownpid.c
  "$tmp/toolhelp_ownpid"
}

# docs/gw2/adr/0035: the mouse's speed factor and mouse-look's moves, under ASan with UBSan
mouse_scale() {
  gcc -std=gnu2x -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -o "$tmp/mouse_scale" tests/gw2/native/mouse_scale.c
  "$tmp/mouse_scale"
}

# docs/gw2/adr/0035 and 0026: whole mouse-looks and the pointer above the game's Space, under ASan with
# UBSan and, for its threads, under TSan. The replay can't see cocoa_app.m, so I also check there that the warp comes before the cursor shows.
mouse_replay() {
  gcc -std=gnu2x -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -o "$tmp/mouse_replay" tests/gw2/native/mouse_replay.c -lm
  "$tmp/mouse_replay"
  gcc -std=gnu2x -g -O1 -Wall -Werror -fsanitize=thread -o "$tmp/mouse_replay_tsan" tests/gw2/native/mouse_replay.c -lm
  # TSan can't map its memory under some kernels' address randomization
  TSAN_OPTIONS=halt_on_error=1 setarch -R "$tmp/mouse_replay_tsan"
  sed -n '/^    - (void) unhideCursor$/,/^    }$/p' dlls/winemac.drv/cocoa_app.m | tr '\n' ' ' |
    grep -q 'swtorMouseUpdate\].*updateCursor:FALSE\]' ||
    { echo "unhideCursor shows the cursor before relative mode has ended"; return 1; }
}

# WINE_HEAT_PROF_RAW's file and its look at FEX's block map, under ASan with UBSan
heat_raw() {
  gcc -std=gnu2x -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -o "$tmp/heat_raw" tests/gw2/native/heat_raw.c
  "$tmp/heat_raw"
}

# compare.py's self-test: every address-bearing instruction of the engine's file changed in turn has to
# show
compare() {
  local version file
  version=$(pin MACH9_VERSION)
  file=wine-$version-macos-arm64.tar.xz
  fetch "$file" "https://github.com/athei/mach9/releases/download/$version/$file" "$(pin MACH9_SHA256)"
  mkdir "$tmp/engine"
  tar -xf "$dir/$file" -C "$tmp/engine" --strip-components 5 \
    wine/wine.app/Contents/SharedSupport/wine/lib/wine/aarch64-unix
  python3 -I .github/gw2/compare.py selftest "$tmp/engine/lib/wine/aarch64-unix"
}

all=(actionlint workflows_agree no_paid_trigger scripts switches heatreq series touched prefix_guard steamclient d3dx9_eval toolhelp_ownpid cursor_scale mouse_scale mouse_replay heat_raw compare)
(( $# )) || set -- "${all[@]}"
for check in "$@"; do
  [[ " ${all[*]} " == *" $check "* ]] || { echo "lint.sh: the checks are ${all[*]}, not $check" >&2; exit 2; }
done
pids=()
for check in "$@"; do
  "$check" >"$tmp/$check.log" 2>&1 &
  pids+=($!)
done
failed=()
for check in "$@"; do
  rc=0
  wait "${pids[0]}" || rc=$?
  pids=("${pids[@]:1}")
  echo "== $check"
  cat "$tmp/$check.log"
  (( rc == 0 )) || { failed+=("$check"); echo "::error::lint.sh: $check failed"; }
done
(( ${#failed[@]} == 0 )) || { echo "failed: ${failed[*]}"; exit 1; }
echo "ok    $*"
