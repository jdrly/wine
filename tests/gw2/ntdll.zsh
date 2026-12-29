#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#569, docs/gw2/adr/0032): the tests of my ntdll.so, in two lanes that run one
# after the other in the build job (docs/gw2/adr/0039). A new test of it goes here or in matrix.zsh, and
# .github/workflows/gw2.yml stays as it is.
#
#   ntdll.zsh core <work>    rundll.exe, and matrix.zsh's blocks 1, 2, 3, 3b and 8
#   ntdll.zsh heat <work>    FEX's counters, the raw sampler's file, and matrix.zsh's blocks 1b, 4, 5
#                            and 6, the event pool, the spins, the sampler and the requests log
#
# <work> has the trees engine and mine (tests/gw2/lib.zsh). GW2_FULL=0 is a run with the scope
# ntdll: matrix.zsh's short runs. Anything else runs them at full length, and core tests
# run.zsh's check for processes left behind too. A new block of matrix.zsh goes into one
# lane's list below, or no lane runs it. In run 51459340820 core's blocks took 336 s and heat's
# 293 s at full length. Exits 1 when a test failed.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 2 )) && [[ $1 == (core|heat) ]] || { print -u2 "usage: ntdll.zsh core|heat <work>"; exit 2 }
lane=$1 work=${2:A}
source "${0:A:h}/lib.zsh"
full=${GW2_FULL:-1}
[[ $full == [01] ]] || { print -u2 "ntdll.zsh: GW2_FULL is 0 or 1, not $full"; exit 2 }

# jdrly/gw2-on-mac#111: the requests log's fex line, built natively from
# dlls/ntdll/unix/heatfex.h and run on stats objects of FEX's versions 2 and 3; and
# jdrly/gw2-on-mac#156: the rate of FEX's counter on this runner, which it prints, and a
# 100 ms sleep timed as FEX times a scope, read back within 10%
fexstats() {
  clang -std=gnu23 -O2 -Wall -Werror -o "$work/fexstats" "$gw2/native/fexstats.c"
  "$work/fexstats"
}

# WINE_HEAT_PROF_RAW's file and its look at FEX's block map, which Lint runs on Linux too
heat_raw() {
  clang -std=gnu23 -O2 -Wall -Werror -o "$work/heat_raw" "$gw2/native/heat_raw.c"
  "$work/heat_raw"
}

# jdrly/gw2-on-mac#128: run.zsh's check for processes left behind. leftover.exe starts a Unix
# process the wineserver doesn't know, without run.zsh's variable in its environment, and exits. The
# run has to fail, name the process, and kill it. If run.zsh didn't, I kill it and fail at once. The
# failure is marked as expected, so run.zsh has to print "expected" for it, not "FAIL"
# (jdrly/gw2-on-mac#324). kill -9 returns before the kernel has ended the process, so I then wait
# until it is gone, with no time limit of my own: SIGKILL can't be caught, and only a process stuck
# in the kernel would hold the job until its time limit.
leftover() {
  # a name of this run's own, so I never end or wait for another session's (jdrly/gw2-on-mac#688)
  local out=$work/leftover.txt why= name=gw2-test-leftover-$$-$RANDOM
  integer rc=0
  GW2_TEST_LEFTOVER=$name GW2_TEST_EXPECT_FAIL=processes "$run" "$work/engine/wine" "$work/leftover-prefix" "$exes/leftover.exe" >"$out" || rc=$?
  cat "$out"
  if ! grep -xF 'ok    leftover' "$out" >/dev/null; then
    why="leftover.exe itself failed"
  elif ! grep -E "^ +[0-9]+ .*perl.* $name\$" "$out" >/dev/null; then
    why="run.zsh didn't name the process leftover.exe left"
  elif (( rc != 1 )); then
    why="run.zsh exited $rc for a run that left a process, not 1"
  elif ! grep -xF 'expected  processes of this run left behind:' "$out" >/dev/null; then
    why="run.zsh didn't print \"expected\" for the process it was told to expect"
  fi
  if [[ -n $why ]]; then
    pkill -9 -f "$name" || true
    error "$why"
    return 1
  fi
  while pgrep -f "$name" >/dev/null; do sleep 0.2; done
  print "ok    the process is gone"
}

# jdrly/gw2-on-mac#155: arcdps's crash window. rundll.exe has rundll32 call c_exceptionerrormsg in a
# stand-in for arcdps's d3d11.dll, under the engine with my ntdll.so. Without a rule the run has to
# fail on the missing entry point, with rundll32's d3d11 Wine's own (loaddll: builtin), and is marked
# as expected (jdrly/gw2-on-mac#324). With the app's rule for rundll32.exe in WINE_COMPATDB_FILE it
# has to pass, with rundll32's d3d11 the stand-in (native). compatdb.so reads that variable with
# getenv, so each run sets it for all of Wine, as the app does.
rundll() {
  local prefix=$work/rundll-prefix rules=$work/rundll.rules mode expect loaded out log
  integer rc
  print 'exe=rundll32.exe;dll_overrides=d3d11,dxgi=n,b' >"$rules"
  for mode in without with; do
    out=$work/rundll-$mode.txt log=$work/rundll-$mode.log
    if [[ $mode == with ]]; then export WINE_COMPATDB_FILE=$rules; expect=; else unset WINE_COMPATDB_FILE; expect=programs; fi
    rc=0
    GW2_TEST_EXPECT_FAIL=$expect GW2_TEST_WINEDEBUG=-all,+loaddll,err+rundll32 "$run" "$work/mine/wine" "$prefix" \
      "$exes/rundll.exe" >"$out" || rc=$?
    tr -d '\r' <"$prefix/rundll.log" >"$log"
    # how rundll32 loaded d3d11.dll (builtin or native), from loaddll's lines
    loaded=$(sed -nE 's/.*loaddll:.*d3d11\.dll" at [0-9A-Fa-f]+: (builtin|native)$/\1/p' "$log" | sort -u | tr '\n' ' ')
    {
      print "### rundll.exe, $mode the rule for rundll32.exe"
      print '```'
      grep -v 'loaddll:' "$out" || true
      print "rundll32's d3d11.dll: ${loaded:-no loaddll line}"
      print '```'
    } | summary
    if [[ $mode == without ]]; then
      grep "^gw2 test rundll: the entry point didn't run (" "$log" >/dev/null ||
        { error "without the rule: rundll.exe didn't fail on the missing entry point"; return 1 }
      (( rc == 1 )) || { error "without the rule: run.zsh exited $rc, not 1"; return 1 }
      # the program's failure prints "expected"; a FAIL is the prefix boot's or a process left behind
      if grep '^FAIL' "$out" >/dev/null; then error "without the rule: run.zsh printed FAIL"; return 1; fi
      [[ $loaded == "builtin " ]] || { error "without the rule: rundll32's d3d11.dll was \"$loaded\", not Wine's own alone"; return 1 }
    else
      (( rc == 0 )) || { error "with the rule: rundll.exe failed"; return 1 }
      [[ $loaded == "native " ]] || { error "with the rule: rundll32's d3d11.dll was \"$loaded\", not the stand-in alone"; return 1 }
    fi
  done
}

case $lane in
  core)
    step rundll rundll
    if (( full )); then step leftover leftover; fi
    blocks=(1 2 3 3b 8) ;;
  heat)
    step fexstats fexstats
    step heat_raw heat_raw
    blocks=(1b 4 5 6) ;;
esac
# not through step: its lines show as they come, and a job that hits its time limit still has them
GW2_MATRIX_BLOCKS="$blocks" GW2_MATRIX_FULL=$full \
  "$gw2/matrix.zsh" "$work/engine/wine" "$work/mine/wine" "$exes" "$work/matrix" || failed+=1
# the disk left after the matrix's prefixes: #219's second run ran out of it
df -h "$work"

(( failed == 0 ))
