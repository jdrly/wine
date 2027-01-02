#!/bin/bash
# gw2 (docs/gw2/adr/0036): d3dx9's prepared evaluation of shader constants, its batches of state
# manager calls and its x64 hot setters against the code they stand in for, on Linux x86_64 with gcc
# and without Wine. fixture.c says how. Lint runs it.
#
#   run.sh [<seeds>] [<source folder>]
#                     under ASan with UBSan, 24 seeds of 12,000 operations each (288,000 total) when
#                     not named, in four processes with the same number, rounded up. The source folder
#                     is dlls/d3dx9_36 unless named, for a copy with a deliberate bug. With few seeds
#                     something may not come up, which fails. Before the seeds each case below runs in
#                     a process of its own, and on the default source folder six negative break
#                     controls confirm deliberate setter faults are caught.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
seeds=$(((${1:-24} + 3) / 4)) # of each process
ops=12000
src=${2:-$root/dlls/d3dx9_36}
work=$(mktemp -d "${TMPDIR:-/tmp}/gw2-d3dx9-eval.XXXXXX")
trap 'rm -rf "$work"' EXIT

# No check is left out. A local variable starts as a pattern, so one that is sent unset isn't 0 by chance
flags=(-std=gnu2x -O1 -g -fshort-wchar -fno-strict-aliasing -ffunction-sections -fdata-sections -Wall -Werror
  -Wno-format -Wno-unused-variable -Wno-unused-but-set-variable
  "-fsanitize=address,undefined" -fno-sanitize-recover=all -ftrivial-auto-var-init=pattern
  -D__WINESRC__ -DWIN32_LEAN_AND_MEAN -DWINE_NO_TRACE_MSGS -DWINE_NO_DEBUG_MSGS -DD3DX_SDK_VERSION=43
  -DSWTOR_MANAGER_BATCH -DSWTOR_X64_SETTERS -DBATCH_MAX_CALLS=14
  "-DPRESHADER=\"$src/preshader.c\"" -I"$here/include" -I"$src" -I"$root/include")
pids=()
for f in "$src/effect.c" "$src/shader.c" "$here/fixture.c"; do
  "${CC:-gcc}" "${flags[@]}" -c -o "$work/$(basename "$f" .c).o" "$f" &
  pids+=($!)
done
# the x64 code, which Linux runs as it is
"${CC:-gcc}" "${flags[@]}" -D__arm64ec_x64__ -c -o "$work/swtor_batch_x64.o" "$src/swtor_batch_x64.c" &
pids+=($!)
for pid in "${pids[@]}"; do wait "$pid"; done
# what only effects from source would call
unused=()
for name in D3DCompile CreateFileA GetFileSize ReadFile CloseHandle; do
  unused+=("-Wl,--defsym=$name=not_here")
done
wraps=(
  "-Wl,--wrap=d3dx_create_param_eval"
  "-Wl,--wrap=d3dx_free_param_eval"
  "-Wl,--wrap=d3dx_run_manager_batch"
  "-Wl,--wrap=d3dx_effect_SetInt_x64"
  "-Wl,--wrap=d3dx_effect_SetFloat_x64"
  "-Wl,--wrap=d3dx_effect_SetVector_x64"
  "-Wl,--wrap=d3dx_effect_SetMatrix_x64"
  "-Wl,--wrap=d3dx_effect_SetInt"
  "-Wl,--wrap=d3dx_effect_SetFloat"
  "-Wl,--wrap=d3dx_effect_SetVector"
  "-Wl,--wrap=d3dx_effect_SetMatrix"
)
link_fixture() {
  "${CC:-gcc}" -fsanitize=address,undefined -Wl,--gc-sections "${unused[@]}" "${wraps[@]}" \
    -o "$1" "$work/effect.o" "$work/shader.o" "$2" "$work/fixture.o" -lm
}
link_fixture "$work/fixture" "$work/swtor_batch_x64.o"

export ASAN_OPTIONS=detect_leaks=1
bad=0
for name in bool-vector bool-matrix no-literals constant-state source-leak clone-without-pool parameter-block x64-setters-edges; do
  "$work/fixture" "$name" >"$work/case.log" 2>&1 || { bad=1; echo "FAILED $name"; }
  cat "$work/case.log"
done
D9MT_SCENE_SCALE=0.6666667 "$work/fixture" x64-setters-scene-scale >"$work/case.log" 2>&1 || { bad=1; echo "FAILED x64-setters-scene-scale"; }
cat "$work/case.log"

pids=()
for i in 0 1 2 3; do
  "$work/fixture" $((1 + i * seeds)) "$seeds" "$ops" >"$work/$i.log" 2>&1 &
  pids+=($!)
done
for i in 0 1 2 3; do
  wait "${pids[$i]}" || bad=1
  cat "$work/$i.log"
done

# Negative break controls on the real source tree: deliberate setter faults must fail immediately.
if [[ -z ${2:-} ]]; then
  neg_check() {
    local label=$1 sed_expr=$2 mode=$3 mut="$work/break-$1.c" obj="$work/break-$1.o" bin="$work/break-$1" rc=0
    sed -E "$sed_expr" "$src/swtor_batch_x64.c" >"$mut"
    if cmp -s "$src/swtor_batch_x64.c" "$mut"; then
      echo "FAILED negative control $label: mutation did not match swtor_batch_x64.c"
      bad=1
      return
    fi
    "${CC:-gcc}" "${flags[@]}" -D__arm64ec_x64__ -c -o "$obj" "$mut"
    link_fixture "$bin" "$obj"
    if [[ $mode == scene ]]; then
      D9MT_SCENE_SCALE=0.6666667 "$bin" x64-setters-scene-scale >"$work/neg.log" 2>&1 || rc=$?
    else
      "$bin" x64-setters-edges >"$work/neg.log" 2>&1 || rc=$?
    fi
    if (( rc == 0 )); then
      echo "FAILED negative control $label: deliberate bug was not caught"
      cat "$work/neg.log"
      bad=1
    else
      echo "ok negative-$label ($(head -n 1 "$work/neg.log"))"
    fi
  }
  neg_check offset 's/__builtin_memcpy\(data, matrix, sizeof\(D3DXMATRIX\)\);/__builtin_memcpy((char *)data + 4, matrix, sizeof(D3DXMATRIX) - 4);/' edges
  neg_check dirty 's/touch_parameter\(top\);/\/\* skipped \*\//' edges
  neg_check param-block 's/\|\| effect->current_parameter_block//g' edges
  neg_check shared 's/if \(top->shared_data\)/if (0 \&\& top->shared_data)/' edges
  neg_check scene-scale 's/if \(effect->scene\.scale != 0\.0f/if (0 \&\& effect->scene.scale != 0.0f/' scene
  neg_check vec3-size 's/__builtin_memcpy\(\(char \*\)data \+ 8, \(const char \*\)vector \+ 8, 4\);/\/\* truncated \*\//' edges
fi

exit $bad
