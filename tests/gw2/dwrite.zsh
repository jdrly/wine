#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#715, docs/gw2/adr/0043): the tests of my dwrite.dll. A new test of it goes
# here, and .github/workflows/gw2.yml stays as it is.
#
#   dwrite.zsh <work>
#
# <work> has the trees engine and dwrite (tests/gw2/lib.zsh). Exits 1 when a test failed.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 1 )) || { print -u2 "usage: dwrite.zsh <work>"; exit 2 }
work=${1:A}
source "${0:A:h}/lib.zsh"

# dwrite_fonts.exe looks for a family whose name starts with a dot in the system's collection, which
# leaves it out, and in one of its own, which has to have it. Under the engine with my dwrite.dll every
# check has to pass. Under the engine's own only the last has to fail, so the test sees it.
fonts() {
  local tree=$1 expect= who="my dwrite.dll" log=$work/fonts-$1.txt
  integer rc=0
  if [[ $tree == engine ]]; then expect=programs who="the engine's dwrite.dll"; fi
  GW2_TEST_EXPECT_FAIL=$expect "$run" "$work/$tree/wine" "$work/fonts-$tree" "$exes/dwrite_fonts.exe" >"$log" || rc=$?
  { print "### dwrite_fonts.exe under $who"; print '```'; cat "$log"; print '```' } | summary
  if [[ $tree == dwrite ]]; then
    (( rc == 0 )) || { error "dwrite_fonts.exe failed under $who"; return 1 }
    return 0
  fi
  (( rc == 1 )) || { error "under $who: run.zsh exited $rc, not 1"; return 1 }
  # the program's failure prints "expected"; a FAIL is the prefix boot's or a process left behind
  if grep '^FAIL' "$log" >/dev/null; then error "under $who: run.zsh printed FAIL"; return 1; fi
  grep -F 'failed: the custom collection has no .gw2dotfont' "$log" >/dev/null ||
    { error "under $who: dwrite_fonts.exe didn't fail on the custom collection's dot-named family"; return 1 }
}
side fonts-dwrite fonts dwrite
side fonts-engine fonts engine
collect || true

(( failed == 0 ))
