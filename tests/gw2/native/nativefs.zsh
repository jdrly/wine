#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#422): the Mac driver's native fullscreen decision, without AppKit or Wine.
# SWTOR on Mac's scripts/test-nativefs-decide.sh, for my fork: the decision is a header of its
# own here (dlls/winemac.drv/nativefs.h), so nothing is cut out of a patch.
#
#   nativefs.zsh <work dir>
#
# Builds tests/gw2/native/nativefs.c with $CC (clang unless set) and runs it, then builds it
# against seven broken stubs, each of which has to fail it: one that never enters, one that forgets
# the player's exit, #422's, which never takes a maximized window (jdrly/gw2-on-mac#435), and since
# jdrly/gw2-on-mac#548 one that forgets that the game refused the Space's size, and one that takes a
# camera housing's safe area alone for the strip above the Space, one that ignores that the display
# has the user's mode while the application is inactive, and one that ignores a mode stored until it is
# active (both docs/gw2/adr/0026). A stub that passes shows that the test can't see that bug.
# Needs only a C compiler, so it runs on any machine.
# Exits 0 when all passed, 1 when a check failed or a stub passed, 70 when a build failed.
emulate -L zsh
setopt no_unset pipe_fail

(( $# == 1 )) || { print -u2 "usage: nativefs.zsh <work dir>"; exit 2 }
work=${1:A}
src=${0:A:h}/nativefs.c
cc=${CC:-clang}
mkdir -p "$work" || exit 70

integer rc=0
# run <name> <pass|fail> [<cflag>...]
run() {
  local name=$1 expect=$2 out
  shift 2
  "$cc" -std=c99 -Wall -Wextra -Werror "$@" -o "$work/$name" "$src" ||
    { print -u2 "gw2 test nativefs: $name: the build failed"; exit 70 }
  if out=$("$work/$name"); then
    if [[ $expect == pass ]]; then
      print "gw2 test nativefs: the decision: ${out##*$'\n'}"
    else
      print "gw2 test nativefs: the stub $name passed, but has to fail"
      rc=1
    fi
  else
    if [[ $expect == fail ]]; then
      print "gw2 test nativefs: the stub $name fails, as it has to (${out##*$'\n'})"
    else
      print -r -- "$out"
      rc=1
    fi
  fi
}
run decide pass
run never-enter fail -DSTUB_NEVER_ENTER
run ignore-declined fail -DSTUB_IGNORE_DECLINED
run no-maximized fail -DSTUB_NO_MAXIMIZED
run forget-refusal fail -DSTUB_FORGET_REFUSAL
run safe-area-alone fail -DSTUB_SAFE_AREA_ALONE
run ignore-given-back fail -DSTUB_IGNORE_GIVEN_BACK
run ignore-stored-mode fail -DSTUB_IGNORE_STORED_MODE
(( rc == 0 )) && print "gw2 test nativefs: passed"
exit $rc
