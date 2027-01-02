#!/bin/zsh
# gw2 (docs/gw2/adr/0036): the tests of my d3dx9_43.dll. A new test of it goes here, and
# .github/workflows/gw2.yml stays as it is.
#
#   d3dx9.zsh <work>
#
# <work> has the trees engine and d3dx9 (tests/gw2/lib.zsh). Exits 1 when a test failed.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 1 )) || { print -u2 "usage: d3dx9.zsh <work>"; exit 2 }
work=${1:A}
source "${0:A:h}/lib.zsh"

# d3dx9_effect.exe counts what an effect uploads for the values set in it. Under the engine with my
# d3dx9_43.dll every check has to pass. Under the engine's own only the last has to fail, since that
# file uploads a value again that the parameter held already, so the test sees it. With a scale my file
# has to give three parameters the size of d9mt's scene instead.
#   effect <tree> [<scale>]
effect() {
  local tree=$1 scale=${2:-} expect= who="my d3dx9_43.dll" run_name=effect-$1${2:+-scaled}
  local log=$work/$run_name.txt
  integer rc=0
  unset GW2_D3DX9_FUZZ
  if [[ -n $scale ]]; then export D9MT_SCENE_SCALE=$scale; who+=" with D9MT_SCENE_SCALE=$scale"; else unset D9MT_SCENE_SCALE; fi
  if [[ $tree == engine ]]; then expect=programs who="the engine's d3dx9_43.dll"; fi
  GW2_TEST_EXPECT_FAIL=$expect "$run" "$work/$tree/wine" "$work/$run_name" "$exes/d3dx9_effect.exe" >"$log" || rc=$?
  { print "### d3dx9_effect.exe under $who"; print '```'; cat "$log"; print '```' } | summary
  if [[ $tree == d3dx9 ]]; then
    (( rc == 0 )) || { error "d3dx9_effect.exe failed under $who"; return 1 }
    return 0
  fi
  (( rc == 1 )) || { error "under $who: run.zsh exited $rc, not 1"; return 1 }
  # the program's failure prints "expected"; a FAIL is the prefix boot's or a process left behind
  if grep '^FAIL' "$log" >/dev/null; then error "under $who: run.zsh printed FAIL"; return 1; fi
  grep -F 'SetBool of the value held uploaded 1 registers' "$log" >/dev/null ||
    { error "under $who: d3dx9_effect.exe didn't fail on the value the parameter held"; return 1 }
}

# 288,000-op differential fuzz (24 seeds x 12,000 ops): run identically on my d3dx9_43.dll and the
# engine's own, then require all 24 per-seed digests to match byte-for-byte.
#   fuzz <tree>
fuzz() {
  local tree=$1 who="my d3dx9_43.dll" run_name=fuzz-$1
  local log=$work/$run_name.txt
  integer rc=0
  unset D9MT_SCENE_SCALE
  if [[ $tree == engine ]]; then who="the engine's d3dx9_43.dll"; fi
  GW2_D3DX9_FUZZ=24:12000 "$run" "$work/$tree/wine" "$work/$run_name" "$exes/d3dx9_effect.exe" >"$log" || rc=$?
  { print "### d3dx9_effect.exe 288k fuzz under $who"; print '```'; cat "$log"; print '```' } | summary
  (( rc == 0 )) || { error "d3dx9_effect.exe 288k fuzz failed under $who"; return 1 }
  grep -E 'fuzz seed [0-9]+:' "$log" >"$work/$run_name.hashes"
  (( $(wc -l <"$work/$run_name.hashes") == 24 )) || { error "d3dx9_effect.exe fuzz produced fewer than 24 seeds under $who"; return 1 }
}

side effect-d3dx9 effect d3dx9
side effect-scaled effect d3dx9 0.6666667
side effect-engine effect engine
side fuzz-d3dx9 fuzz d3dx9
side fuzz-engine fuzz engine
collect || true

if [[ -f $work/fuzz-d3dx9.hashes && -f $work/fuzz-engine.hashes ]]; then
  if ! diff -u "$work/fuzz-engine.hashes" "$work/fuzz-d3dx9.hashes" >"$work/fuzz-diff.txt"; then
    { print "### 288k differential fuzz mismatch (engine vs my d3dx9_43.dll)"; print '```'; cat "$work/fuzz-diff.txt"; print '```' } | summary
    error "288k differential fuzz differed between my d3dx9_43.dll and the engine's"
    failed+=1
  else
    print "ok    288k differential fuzz matched across all 24 seeds (288,000 ops)"
  fi
fi

(( failed == 0 ))
