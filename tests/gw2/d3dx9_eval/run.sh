#!/bin/bash
# gw2 (docs/gw2/adr/0036): d3dx9's prepared evaluation of shader constants and its batches of state
# manager calls against the code they stand in for, on Linux x86_64 with gcc and without Wine. fixture.c says how. Lint runs it.
#
#   run.sh [<seeds>] [<source folder>]
#                     under ASan with UBSan, 96 seeds when not named, in four processes with the same
#                     number, rounded up. The source folder is dlls/d3dx9_36 unless named, for a copy
#                     with a deliberate bug. With few seeds something may not come up, which fails.
#                     Before the seeds each case below runs in a process of its own
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
seeds=$(((${1:-96} + 3) / 4)) # of each process
src=${2:-$root/dlls/d3dx9_36}
work=$(mktemp -d "${TMPDIR:-/tmp}/gw2-d3dx9-eval.XXXXXX")
trap 'rm -rf "$work"' EXIT

# No check is left out. A local variable starts as a pattern, so one that is sent unset isn't 0 by chance
flags=(-std=gnu2x -O1 -g -fshort-wchar -fno-strict-aliasing -ffunction-sections -fdata-sections -Wall -Werror
  -Wno-format -Wno-unused-variable -Wno-unused-but-set-variable
  "-fsanitize=address,undefined" -fno-sanitize-recover=all -ftrivial-auto-var-init=pattern
  -D__WINESRC__ -DWIN32_LEAN_AND_MEAN -DWINE_NO_TRACE_MSGS -DWINE_NO_DEBUG_MSGS -DD3DX_SDK_VERSION=43
  -DSWTOR_MANAGER_BATCH -DBATCH_MAX_CALLS=14 "-DPRESHADER=\"$src/preshader.c\"" -I"$here/include" -I"$src" -I"$root/include")
pids=()
for f in "$src/effect.c" "$src/shader.c" "$here/fixture.c"; do
  "${CC:-gcc}" "${flags[@]}" -c -o "$work/$(basename "$f" .c).o" "$f" &
  pids+=($!)
done
# the x64 code, which Linux runs as it is
"${CC:-gcc}" "${flags[@]}" -D__arm64ec_x64__ -c -o "$work/swtor_batch_x64.o" "$src/swtor_batch_x64.c" &
pids+=($!)
for pid in "${pids[@]}"; do wait "$pid"; done
# what only effects from source and D9MT_SCENE_SCALE would call
unused=()
for name in GetModuleHandleW GetProcAddress D3DCompile CreateFileA GetFileSize ReadFile CloseHandle; do
  unused+=("-Wl,--defsym=$name=not_here")
done
"${CC:-gcc}" -fsanitize=address,undefined -Wl,--gc-sections "${unused[@]}" \
  -Wl,--wrap=d3dx_create_param_eval,--wrap=d3dx_free_param_eval,--wrap=d3dx_run_manager_batch \
  -o "$work/fixture" "$work"/{effect,shader,swtor_batch_x64,fixture}.o -lm

export ASAN_OPTIONS=detect_leaks=1
bad=0
for name in bool-vector bool-matrix no-literals constant-state source-leak clone-without-pool parameter-block; do
  "$work/fixture" "$name" >"$work/case.log" 2>&1 || { bad=1; echo "FAILED $name"; }
  cat "$work/case.log"
done
pids=()
for i in 0 1 2 3; do
  "$work/fixture" $((1 + i * seeds)) "$seeds" 2500 >"$work/$i.log" 2>&1 &
  pids+=($!)
done
for i in 0 1 2 3; do
  wait "${pids[$i]}" || bad=1
  cat "$work/$i.log"
done
exit $bad
