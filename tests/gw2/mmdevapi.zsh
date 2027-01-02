#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#387, #569): the tests of my mmdevapi.dll. A new test of it goes here, and
# .github/workflows/gw2.yml stays as it is.
#
#   mmdevapi.zsh <work>
#
# <work> has the trees engine and mmdevapi (tests/gw2/lib.zsh). Exits 1 when a test failed.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 1 )) || { print -u2 "usage: mmdevapi.zsh <work>"; exit 2 }
work=${1:A}
source "${0:A:h}/lib.zsh"

# sessions.exe registers a session notification and unregisters it from a second thread, as NAudio
# does for Blish HUD, then checks a second unregister and a manager released with one still
# registered. Under the engine with my mmdevapi.dll every check has to pass. Under the engine's own
# it has to fail the first on E_NOTIMPL, the stub, so the test sees it, and is marked as expected.
# Without an endpoint, not even the one it writes into the prefix, both runs fail, the second on the
# wrong line.
sessions() {
  local tree=$1 expect= who="my mmdevapi.dll" log=$work/sessions-$1.txt
  integer rc=0
  if [[ $tree == engine ]]; then expect=programs who="the engine's mmdevapi.dll"; fi
  GW2_TEST_EXPECT_FAIL=$expect "$run" "$work/$tree/wine" "$work/sessions-$tree" "$exes/sessions.exe" >"$log" || rc=$?
  { print "### sessions.exe under $who"; print '```'; cat "$log"; print '```' } | summary
  if [[ $tree == mmdevapi ]]; then
    (( rc == 0 )) || { error "sessions.exe failed under $who"; return 1 }
    return 0
  fi
  (( rc == 1 )) || { error "under $who: run.zsh exited $rc, not 1"; return 1 }
  # the program's failure prints "expected"; a FAIL is the prefix boot's or a process left behind
  if grep '^FAIL' "$log" >/dev/null; then error "under $who: run.zsh printed FAIL"; return 1; fi
  grep -F 'RegisterSessionNotification returned 0x80004001' "$log" >/dev/null ||
    { error "under $who: sessions.exe didn't fail on the stub's E_NOTIMPL"; return 1 }
}
side sessions-mmdevapi sessions mmdevapi
side sessions-engine sessions engine
collect || true

(( failed == 0 ))
