#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#627, docs/gw2/adr/0037): the tests of my gw2steamclient.dll and .so in the
# engine. A new test of them goes here, or into tests/gw2/steamclient when it needs a Steam, and
# .github/workflows/gw2.yml stays as it is.
#
#   steamclient.zsh <work>
#
# <work> has the tree steamclient (tests/gw2/lib.zsh). Exits 1 when a test failed. There is no Steam
# on the runner, so the DLL has to load and to refuse a session.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 1 )) || { print -u2 "usage: steamclient.zsh <work>"; exit 2 }
work=${1:A}
source "${0:A:h}/lib.zsh"

load() {
  local log=$work/gw2steam.txt
  integer rc=0
  "$run" "$work/steamclient/wine" "$work/gw2steam-prefix" "$exes/gw2steam.exe" >"$log" || rc=$?
  { print "### gw2steam.exe under my gw2steamclient"; print '```'; cat "$log"; print '```' } | summary
  (( rc == 0 )) || { error "gw2steam.exe failed"; return 1 }
}
side gw2steam load
collect || true

(( failed == 0 ))
