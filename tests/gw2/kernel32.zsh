#!/bin/zsh
# gw2 (docs/gw2/adr/0045): the tests of my kernel32.dll. A new test of it goes here, and
# .github/workflows/gw2.yml stays as it is. Lint runs native/toolhelp_ownpid.c, which needs no engine.
#
#   kernel32.zsh <work>
#
# <work> has the trees engine and kernel32 (tests/gw2/lib.zsh). Exits 1 when a test failed.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 1 )) || { print -u2 "usage: kernel32.zsh <work>"; exit 2 }
work=${1:A}
source "${0:A:h}/lib.zsh"

# toolhelp.exe lists the modules of its own process, of a child, and of its own once nobody may open it.
# Under the engine with my kernel32.dll every check has to pass. Under the engine's own only the last has to
# fail, since it opens a handle first.
modules() {
  local tree=$1 expect= who="my kernel32.dll" log=$work/toolhelp-$1.txt
  integer rc=0
  if [[ $tree == engine ]]; then expect=programs who="the engine's kernel32.dll"; fi
  GW2_TEST_EXPECT_FAIL=$expect "$run" "$work/$tree/wine" "$work/toolhelp-$tree" "$exes/toolhelp.exe" >"$log" || rc=$?
  { print "### toolhelp.exe under $who"; print '```'; cat "$log"; print '```' } | summary
  if [[ $tree == kernel32 ]]; then
    (( rc == 0 )) || { error "toolhelp.exe failed under $who"; return 1 }
    return 0
  fi
  (( rc == 1 )) || { error "under $who: run.zsh exited $rc, not 1"; return 1 }
  # the program's failure prints "expected"; a FAIL is the prefix boot's or a process left behind
  if grep '^FAIL' "$log" >/dev/null; then error "under $who: run.zsh printed FAIL"; return 1; fi
  grep -F 'failed: our own pid, which nobody may open: no snapshot, error 5' "$log" >/dev/null ||
    { error "under $who: toolhelp.exe didn't fail on the process that nobody may open"; return 1 }
}
side toolhelp-kernel32 modules kernel32
side toolhelp-engine modules engine
collect || true

(( failed == 0 ))
