#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#40): the test programs under the engine's ntdll.so and mine, in each
# WINE_HEAT_WAKE mode, with tests/gw2/run.zsh.
#
#   matrix.zsh <engine-wine> <my-wine> <exe-dir> <work-dir>
#
# GW2_MATRIX_FULL=0 makes the runs short, for a run with the scope ntdll
# (jdrly/gw2-on-mac#569, docs/gw2/adr/0032). Each block says below what that leaves out. Unset or 1,
# every block runs at full length, as in a full run.
#
# 1. wakes.exe under mine, as WINE_HEAT_EXE with WINE_HEAT_COUNT=1, in each mode (off, one, skip,
#    one,skip, eventcount), one run each with test 13's minute of producing, 8 s of it when short. The modes run
#    side by side, each in a prefix of its own. Up to jdrly/gw2-on-mac#323 each mode had two more
#    runs of 20 s.
#    Blocks 1, 1b, 3 and 4 set WINE_HEAT_DUMP_MS=500, so their programs wait 1.5 s for the
#    counters, not 6. Block 6's requests runs set 1000: requests.exe makes its calls in about
#    0.1 s, which can still fall in two blocks.
# 1b. evpool.exe under mine, as WINE_HEAT_EXE with WINE_HEAT_COUNT=1, with WINE_HEAT_EVPOOL off, 1
#    and 1,mask, three runs each, side by side (jdrly/gw2-on-mac#42).
# 2. Every program once more, side by side: under the engine's ntdll.so; under mine with no
#    WINE_HEAT_* variable; under mine with the variables set but WINE_HEAT_EXE naming another
#    program. Neither of the last two may write a counters file. The engine skips the programs in
#    $engine_bugs, which show a bug of its file. When short, wakes.exe produces for 8 s and not 20,
#    dlsuspend stays out, which block 3b runs three times the same way, and so do fullscreen,
#    layered and window, which winemac.zsh runs with the engine's ntdll.so. mutexall stops at
#    20,000 wait-alls here, as in block 3, not after its 20 s. None runs leftover.exe, which fails its run on
#    purpose (ntdll.zsh runs it, jdrly/gw2-on-mac#128), rundll.exe, which needs a compatdb rule to
#    pass (ntdll.zsh runs it, jdrly/gw2-on-mac#155), or sessions.exe, d3dx9_effect.exe and gw2steam.exe,
#    which need my mmdevapi.dll, d3dx9_43.dll and gw2steamclient to pass (mmdevapi.zsh,
#    jdrly/gw2-on-mac#387, d3dx9.zsh, ADR 0036, and steamclient.zsh, ADR 0037, run them).
#    I check avx.exe with NO_AVX unset, 0 in the other-exe run and 1 in its own prefix (#509).
#    I run startup.exe once under mine with a 60 s limit for the whole burst (#513).
# 3. (jdrly/gw2-on-mac#44) mutexall three runs under the engine's ntdll.so, each of which has to
#    fail on the bug it shows, and three under mine, which have to pass 20,000 wait-alls each
#    (GW2_TEST_WAIT_ALLS; the engine's runs keep mutexall's 20 s). The engine's three run unless
#    GW2_MATRIX_ENGINE_BUGS is 0 (jdrly/gw2-on-mac#324). (#104) unreg three runs
#    under the engine's ntdll.so and three under mine with counting. No run sets
#    WINE_HEAT_MSYNC_UNREG, which the app may still write: .github/gw2/switches.zsh fails the
#    build when my file holds a WINE_HEAT_* name its sources don't read.
# 3b. (jdrly/gw2-on-mac#219) putback three runs under the engine's ntdll.so, each of which
#    has to fail on the lost wake, unless GW2_MATRIX_ENGINE_BUGS is 0, and three under mine in
#    each WINE_HEAT_WAKE mode. Then (jdrly/gw2-on-mac#304) dlsuspend once under the engine's
#    ntdll.so with a 30 s limit (jdrly/gw2-on-mac#322), which only reports how the run ended, and
#    three under mine, which have to pass.
# 4. (jdrly/gw2-on-mac#45) spin.exe under mine, as WINE_HEAT_EXE with WINE_HEAT_COUNT=1, with
#    WINE_HEAT_SPIN unset and in four settings, three runs each, one setting at a time: the app's string
#    (lock and event at :game), sem alone at its default scope with WINE_HEAT_WAKE=one,skip (the
#    spin against the wake skip's sleeper count), every kind on with a scope of its own, and
#    (jdrly/gw2-on-mac#368) the dev list's string, the lock at :game+halfworkers. When short, two
#    runs of each setting, with WINE_HEAT_SPIN_ISB 0 and 1, and not the one that leaves it unset.
#    Before them native/spin_clock.c times ISB spins against the system's clock (#550), and
#    native/sem_one.c and wakes.exe test WINE_HEAT_SEM_ONE_SPIN off, on and with ISB, and
#    native/sem_eventcount.c tests WINE_HEAT_WAKE=eventcount's private word. A late
#    thread can find two of the cold semaphore's 200 credits at once, so up to 20 claims pass.
# 5. (jdrly/gw2-on-mac#43) prof.exe under mine as WINE_HEAT_EXE with WINE_HEAT_PROF=1 and
#    FEX_PROFILESTATS=1, once, 8 seconds. Block 2 runs it for a second with the sampler unset and set
#    for another program, where no file of the sampler's may appear either. (jdrly/gw2-on-mac#111)
#    Then once more under a clone of my tree whose FEX has another build id (one byte of the engine's
#    changed), named in WINE_HEAT_PROF_FEX: the sampler has to take it. In between, prof.exe's named
#    game thread and planted slow frames, with WINE_HEAT_PROF_HITCH and WINE_HEAT_PROF_GAME, and with
#    neither (GW2_TEST_PROF_FRAMES in prof.c).
# 6. (jdrly/gw2-on-mac#60) requests three runs under mine with counting, the first two with
#    FEX_PROFILESTATS=1 (jdrly/gw2-on-mac#111). Beside it, (jdrly/gw2-on-mac#99) timers three runs
#    under mine with counting, (jdrly/gw2-on-mac#111) prof under that clone with the sampler and
#    no WINE_HEAT_PROF_FEX, where the sampler has to refuse the FEX, (jdrly/gw2-on-mac#453)
#    gameprio under mine with WINE_HEAT_GAME_PRIO=1 and unset, and (jdrly/gw2-on-mac#463) apflg
#    under mine with WINE_HEAT_APFLG=1, unset, an invalid value and another exe.
# 7. Gone with my win32u.so on 2026-11-27 (jdrly/gw2-on-mac#374, docs/gw2/adr/0024). It ran
#    setcursor, requests and peekyield under my win32u.so with its switches.
# 8. (jdrly/gw2-on-mac#101) timeout three runs under the engine's ntdll.so and three under mine.
# Prints each run's lines and exits 1 if any failed. A run under the engine's ntdll.so that has to
# fail, or only reports, passes GW2_TEST_EXPECT_FAIL=programs to run.zsh, which then prints
# "expected" for it, not "FAIL" (jdrly/gw2-on-mac#324).
# GW2_MATRIX_ENGINE_BUGS=0 leaves out mutexall's and putback's runs under the engine's ntdll.so,
# which have to lose a race to pass: the workflow sets it when the change leaves MACH9_VERSION,
# msync.c, both programs and this script and run.zsh alone (jdrly/gw2-on-mac#324,
# docs/gw2/adr/0009).
# GW2_MATRIX_BLOCKS picks the blocks: "ntdll" for 1 to 6 and 8, the default, or the blocks' own
# names, 1, 1b, 2, 3, 3b, 4, 5, 6 and 8, for ntdll.zsh's lanes. 6 needs 5 named with it: it runs
# under the clone block 5 makes.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 4 )) || { print -u2 "usage: matrix.zsh <engine-wine> <my-wine> <exe-dir> <work-dir>"; exit 2 }
engine=${1:A} mine=${2:A} exes=${3:A} work=${4:A}
run=${0:A:h}/run.zsh
mkdir -p "$work"
integer failed=0
# GW2_MATRIX_BLOCKS: which blocks run, "ntdll" (1 to 6 and 8, the default) or their own names.
# Each of ntdll.zsh's lanes names its own blocks.
blocks=(${=GW2_MATRIX_BLOCKS:-ntdll})
engine_bugs_run=${GW2_MATRIX_ENGINE_BUGS:-1}
[[ $engine_bugs_run == [01] ]] || { print -u2 "matrix.zsh: GW2_MATRIX_ENGINE_BUGS is 0 or 1, not $engine_bugs_run"; exit 2 }
# test 13's seconds of producing in block 1 and in block 2, and block 4's runs of each setting
case ${GW2_MATRIX_FULL:-1} in
  1) full=1 soak=60 quiet_soak=20 spins=(1 2 3) ;;
  0) full=0 soak=8 quiet_soak=8 spins=(2 3) ;;
  *) print -u2 "matrix.zsh: GW2_MATRIX_FULL is 0 or 1, not $GW2_MATRIX_FULL"; exit 2 ;;
esac
pids=() names=()

# want <block>: whether the ntdll block <block> runs: GW2_MATRIX_BLOCKS names it, or "ntdll"
want() { (( ${blocks[(Ie)ntdll]} || ${blocks[(Ie)$1]} )) }
# no name, or one of no block, would run nothing in its place, and no step would go red for it
(( $#blocks )) || { print -u2 "matrix.zsh: GW2_MATRIX_BLOCKS names no block"; exit 2 }
for b in $blocks; do
  [[ $b == (ntdll|1|1b|2|3|3b|4|5|6|8) ]] || { print -u2 "matrix.zsh: there is no block $b"; exit 2 }
done
if want 6 && ! want 5; then
  print -u2 "matrix.zsh: block 6 needs block 5 with it"
  exit 2
fi

# side <name> <command>...: start it in the background, its output in $work/<name>.txt
side() {
  local name=$1
  shift
  "$@" >"$work/$name.txt" 2>&1 &
  pids+=($!) names+=("$name")
}

# collect: wait for everything side started, print what each printed, and remove the prefixes they
# made. Each block's runs have prefixes of their own, which no later block reads, and keeping them
# all ran a runner out of disk (jdrly/gw2-on-mac#219). run.zsh has printed the log of each program
# that failed by then.
collect() {
  local i rc
  for i in {1..${#pids}}; do
    rc=0
    wait $pids[i] || rc=$?
    print "== $names[i]: $( (( rc )) && print FAIL || print ok)"
    cat "$work/$names[i].txt"
    (( rc == 0 )) || failed+=1
  done
  pids=() names=()
  rm -rf "$work"/prefix-*(N)
}

# mode <mode> [<count>]: one run of wakes.exe with counting and WINE_HEAT_WAKE=<mode>, with test 13's
# minute of producing on one semaphore (docs/gw2/adr/0009), or its 8 s
mode() {
  local m=$1 c=${2:-1}
  env WINE_HEAT_EXE=wakes.exe WINE_HEAT_COUNT=$c WINE_HEAT_DUMP_MS=500 WINE_HEAT_WAKE=$m WINE_HEAT_LOG=$work/log-$m \
    GW2_TEST_PRODUCER_SECONDS=$soak GW2_TEST_SECONDS=300 \
    "$run" "$mine" "$work/prefix-$m" "$exes/wakes.exe"
}

# programs that fail under the engine's ntdll.so, on a bug of its that mine fixes (blocks 3 and 3b)
engine_bugs=(mutexall putback dlsuspend)

# quiet <name> <wine> <log> [<variable>=<value>...]: every program, then no counters file in <log>
quiet() {
  local name=$1 wine=$2 log=$3 left
  local -a programs=("$exes"/*.exe)
  programs=(${programs:#*/(d3dx9_effect|gw2steam|leftover|rundll|sessions|startup).exe})
  (( full )) || programs=(${programs:#*/(dlsuspend|fullscreen|layered|window).exe})
  shift 3
  [[ $wine == "$engine" ]] && programs=(${programs:#*/(${(~j:|:)engine_bugs}).exe})
  mkdir -p "$log"
  env -u WINE_HEAT_SPIN_ISB -u WINE_HEAT_SEM_ONE_SPIN -u WINE_HEAT_ALERT_PARK -u WINE_HEAT_NO_AVX -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_PROF_HITCH -u WINE_HEAT_PROF_GAME -u WINE_HEAT_GAME_PRIO -u WINE_HEAT_APFLG -u WINE_HEAT_EXE -u WINE_HEAT_LOG -u WINE_HEAT_DUMP_MS "$@" \
    GW2_TEST_AVX=visible GW2_TEST_GAMEPRIO=smoke GW2_TEST_APFLG=off GW2_TEST_COMPAT_TRAP=$compat_trap GW2_TEST_PRODUCER_SECONDS=$quiet_soak GW2_TEST_WAIT_ALLS=20000 GW2_TEST_SECONDS=300 \
    "$run" "$wine" "$work/prefix-$name" $programs
  left=("$log"/*(N) /tmp/heat-*(N))
  if (( ${#left} )); then
    print "FAIL  a counters file was written: $left"
    return 1
  fi
  print "ok    no counters file"
}

# jdrly/gw2-on-mac#463: Mach trap number for thread_set_x86_64_compat(), needed by apflg.exe
# in blocks 2 and 6 so Apple hardware AF/PF (NZCV bits 27 and 26) are live on the runner.
compat_trap=
if want 2 || want 6; then
  clang -O2 -Wall -Werror -o "$work/compat_trap" "${0:A:h}/native/compat_trap.c"
  compat_trap=$("$work/compat_trap")
  print "apflg compat trap: $compat_trap"
fi

# blocks 1 to 6, my ntdll.so
if want 1; then
for m in off one skip one,skip eventcount; do
  mkdir -p "$work/log-$m"
  side "wake=$m" mode $m $([[ $m == one ]] && print detail || print 1)
done
collect
awk '
  /^producer / { for (i = 3; i < NF; i += 2) total[$i] += $(i+1) }
  /^release_gap_us |^wake_gap_us / { for (i = 3; i <= NF; i++) gaps[$1] += $i }
  END {
    if (!total["n_many"] || !total["would_skip_zero"] || !total["later"] ||
        !gaps["release_gap_us"] || !gaps["wake_gap_us"]) {
      print "FAIL  missing multi-credit, consumed credit, later wake or same-slot gaps under COUNT=detail (#484, #532)"
      exit 1
    }
  }
' "$work/log-one"/heat-requests-*.log
awk '
  /^producer / { for (i = 3; i < NF; i += 2) total[$i] += $(i+1) }
  /^release_gap_us |^wake_gap_us / { for (i = 3; i <= NF; i++) gaps[$1] += $i }
  END {
    if (total["would_skip_zero"] || gaps["release_gap_us"] || gaps["wake_gap_us"]) {
      print "FAIL  lean WINE_HEAT_COUNT=1 must skip gap recording and would_skip_zero (#532)"
      exit 1
    }
  }
' "$work/log-one,skip"/heat-requests-*.log
# evc_wake <mode>: the wake calls on eventcount's private word in that mode's logs
evc_wake() {
  awk '/^total / { for (i = 2; i < NF; i += 2) if ($i == "evc_wake") { n += $(i+1); seen = 1 } }
       END { if (!seen) exit 1; print n }' "$work/log-$1"/heat-[0-9]*.log
}
[[ $(evc_wake eventcount) -gt 0 && $(evc_wake one,skip) == 0 ]] ||
  { print "FAIL  evc_wake must count with WINE_HEAT_WAKE=eventcount, and only then"; exit 1 }
fi

if want 1b; then
# evpool <mode>: three runs of evpool.exe with counting and WINE_HEAT_EVPOOL=<mode>
evpool() {
  local m=$1 n
  for n in 1 2 3; do
    print -r -- "run $n"
    env WINE_HEAT_EXE=evpool.exe WINE_HEAT_COUNT=1 WINE_HEAT_DUMP_MS=500 WINE_HEAT_EVPOOL=$m WINE_HEAT_LOG=$work/log-evpool-$m-$n \
      GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-evpool-$m" "$exes/evpool.exe"
  done
}

for m in off 1 1,mask; do
  mkdir -p "$work"/log-evpool-$m-{1,2,3}
  side "evpool=$m" evpool $m
done
collect
fi

if want 2; then
side engine quiet engine "$engine" "$work/log-engine" WINE_HEAT_LOG=$work/log-engine
side unset quiet unset "$mine" "$work/log-unset"
side other quiet other "$mine" "$work/log-other" WINE_HEAT_EXE=other.exe WINE_HEAT_COUNT=1 \
  WINE_HEAT_SPIN_ISB=1 WINE_HEAT_SEM_ONE_SPIN=40 WINE_HEAT_ALERT_PARK=1 WINE_HEAT_WAKE=one,skip,eventcount WINE_HEAT_EVPOOL=1 WINE_HEAT_SPIN=lock=20,event=30,sem=5 WINE_HEAT_PROF=1 WINE_HEAT_PROF_HITCH=1 WINE_HEAT_PROF_GAME=gw2-game WINE_HEAT_GAME_PRIO=1 WINE_HEAT_APFLG=1 FEX_PROFILESTATS=1 \
  WINE_HEAT_LOG=$work/log-other WINE_HEAT_NO_AVX=0
side no-avx env WINE_HEAT_NO_AVX=1 GW2_TEST_AVX=hidden "$run" "$mine" "$work/prefix-no-avx" "$exes/avx.exe"
side startup env GW2_TEST_SECONDS=60 "$run" "$mine" "$work/prefix-startup" "$exes/startup.exe"
collect
fi

# 3. jdrly/gw2-on-mac#44

# unmarked <output>: how many lines of run.zsh's <output> start with FAIL. With the programs'
# failures marked as expected, those are the prefix boot and processes left behind, which fail
# the caller as well (jdrly/gw2-on-mac#324).
unmarked() { print ${#${(M)${(f)1}:#FAIL*}} }

# engine_bug <program> <line>: three runs under the engine's ntdll.so, each failing with <line>
# (blocks 3 and 3b)
engine_bug() {
  local exe=$exes/$1.exe line=$2 out rc=0
  integer n f
  out=$(env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_SECONDS=300 \
    GW2_TEST_EXPECT_FAIL=programs "$run" "$engine" "$work/prefix-bug-$1" "$exe" "$exe" "$exe") || rc=$?
  print -r -- "$out"
  n=${#${(M)${(f)out}:#*$line*}}
  f=$(unmarked "$out")
  if (( rc && n == 3 && f == 0 )); then
    print "ok    $1 failed 3 of 3 under the engine's ntdll.so, on its bug"
  else
    print "FAIL  $1 under the engine's ntdll.so: $n of 3 runs failed on its bug, run.zsh printed FAIL $f times, the run exited $rc"
    return 1
  fi
}

# unreg <name> <wine>: three runs of unreg. Under mine it counts, and each run's waiting thread has to
# show unreg above 0; the engine's ntdll.so has no counters.
unreg() {
  local name=$1 wine=$2 n log
  for n in 1 2 3; do
    print -r -- "run $n"
    log=$work/log-unreg-$name-$n
    mkdir -p "$log"
    if [[ $wine == "$engine" ]]; then
      env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_SECONDS=300 \
        "$run" "$wine" "$work/prefix-unreg-$name" "$exes/unreg.exe"
    else
      env -u WINE_HEAT_WAKE -u WINE_HEAT_MSYNC_UNREG WINE_HEAT_EXE=unreg.exe WINE_HEAT_COUNT=1 WINE_HEAT_DUMP_MS=500 WINE_HEAT_LOG=$log \
        GW2_TEST_SECONDS=300 "$run" "$wine" "$work/prefix-unreg-$name" "$exes/unreg.exe"
    fi
  done
}

# skipped <program>: the line for the engine's runs that GW2_MATRIX_ENGINE_BUGS=0 leaves out
skipped() { print "== $1-engine: not run, the change leaves the engine, msync.c and the test alone" }

if want 3; then
if (( engine_bugs_run )); then
  side mutexall-engine engine_bug mutexall "another thread took the mutex its owner held"
else
  skipped mutexall
fi
side mutexall-mine env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_WAIT_ALLS=20000 GW2_TEST_SECONDS=300 \
  "$run" "$mine" "$work/prefix-mutexall-mine" "$exes/mutexall.exe" "$exes/mutexall.exe" "$exes/mutexall.exe"
side unreg-engine unreg engine "$engine"
side unreg-mine unreg mine "$mine"
collect
fi

# 3b. jdrly/gw2-on-mac#219: putback three runs under the engine's ntdll.so, each of which has to
# fail on the wake its wait-all loses, and three under mine in each WINE_HEAT_WAKE mode, which
# have to pass. After block 3, not beside it: each run has two busy threads.
putback() {
  local m=$1
  env -u WINE_HEAT_COUNT -u WINE_HEAT_LOG WINE_HEAT_EXE=putback.exe WINE_HEAT_WAKE=$m GW2_TEST_SECONDS=300 \
    "$run" "$mine" "$work/prefix-putback-$m" "$exes/putback.exe" "$exes/putback.exe" "$exes/putback.exe"
}

# engine_report <program> <line>: one run under the engine's ntdll.so, and whether it passed,
# failed with <line> or failed otherwise. How the program's run ends is a report, never a
# failure: whether a run hits the race is up to the runner's timing. A FAIL from run.zsh, the
# prefix boot's or one for processes left behind, still fails it (jdrly/gw2-on-mac#324). 30 s at
# most, as a run that deadlocks and doesn't unwind is ended by run.zsh's time limit. A run that
# passes took 16 s under mine. One that finds the deadlock itself prints its line by about 26 s,
# then waits up to 10 s more for its threads, so the limit can end it after the line is in its
# log. jdrly/gw2-on-mac#322: three runs of 120 s each ended at the limit in run 44585227370 and set
# matrix-a's length.
engine_report() {
  local exe=$exes/$1.exe line=$2 out
  integer n p f
  out=$(env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_SECONDS=30 \
    GW2_TEST_EXPECT_FAIL=programs "$run" "$engine" "$work/prefix-report-$1" "$exe") || true
  print -r -- "$out"
  n=${#${(M)${(f)out}:#*$line*}}
  p=${#${(M)${(f)out}:#ok    $1}}
  print "report: $1 under the engine's ntdll.so: $p of 1 passed, $n failed with \"$line\", $(( 1 - p - n )) failed otherwise"
  f=$(unmarked "$out")
  if (( f )); then
    print "FAIL  $1 under the engine's ntdll.so: run.zsh printed FAIL $f times"
    return 1
  fi
}

if want 3b; then
if (( engine_bugs_run )); then
  side putback-engine engine_bug putback "the waiter slept on with the token put back"
else
  skipped putback
fi
for m in off one skip one,skip eventcount; do
  side "putback=$m" putback $m
done
collect
# jdrly/gw2-on-mac#304, after putback: each run has three busy threads
side dlsuspend-engine engine_report dlsuspend "failed: deadlock"
side dlsuspend-mine env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_SECONDS=120 \
  "$run" "$mine" "$work/prefix-dlsuspend-mine" "$exes/dlsuspend.exe" "$exes/dlsuspend.exe" "$exes/dlsuspend.exe"
collect
fi

# 4. jdrly/gw2-on-mac#45

# spin <name> <setting> [<wake>]: three runs of spin.exe with counting, or two, WINE_HEAT_SPIN=<setting>
# (unset if empty) and WINE_HEAT_WAKE=<wake> (unset if not given). Run 1 leaves WINE_HEAT_SPIN_ISB
# unset, 2 sets it to 0 and 3 to 1.
spin() {
  local name=$1 v=$2 w=${3:-} n park isb
  for n in $spins; do
    print -r -- "run $n"
    mkdir -p "$work/log-spin-$name-$n"
    isb=
    if [[ $n != 1 ]]; then isb=$(( n - 2 )); fi
    park=
    if [[ $n == 2 && $name == (off|app|wlock) ]]; then park=1; fi
    env -u WINE_HEAT_SPIN_ISB -u WINE_HEAT_ALERT_PARK -u WINE_HEAT_WAKE -u WINE_HEAT_SPIN ${park:+WINE_HEAT_ALERT_PARK=1} WINE_HEAT_EXE=spin.exe WINE_HEAT_COUNT=1 WINE_HEAT_DUMP_MS=500 \
      ${isb:+WINE_HEAT_SPIN_ISB=$isb} WINE_HEAT_LOG=$work/log-spin-$name-$n ${v:+WINE_HEAT_SPIN=$v} ${w:+WINE_HEAT_WAKE=$w} GW2_TEST_SECONDS=300 \
      "$run" "$mine" "$work/prefix-spin-$name" "$exes/spin.exe"
  done
}

# one mode at a time: a spin hits only when the thread it waits for runs during it, and four
# programs side by side, each with two busy threads, leave that to chance on 3 CPUs
sem_one() {
  local name=$1 log=$work/log-sem-one-$1
  shift
  mkdir -p "$log"
  env -u WINE_HEAT_SPIN_ISB -u WINE_HEAT_SEM_ONE_SPIN -u WINE_HEAT_SPIN "$@" WINE_HEAT_EXE=wakes.exe WINE_HEAT_COUNT=1 \
    WINE_HEAT_WAKE=one,skip WINE_HEAT_LOG=$log WINE_HEAT_DUMP_MS=200 GW2_TEST_SEM_ONE=1 \
    "$run" "$mine" "$work/prefix-sem-one-$name" "$exes/wakes.exe"
}
if want 4; then
clang -O2 -Wall -Werror -o "$work/spin_clock" "${0:A:h}/native/spin_clock.c"  # jdrly/gw2-on-mac#550
"$work/spin_clock"
clang -O2 -Wall -Werror -o "$work/sem_one" "${0:A:h}/native/sem_one.c"
"$work/sem_one"
clang -O2 -Wall -Werror -o "$work/sem_eventcount" "${0:A:h}/native/sem_eventcount.c"
"$work/sem_eventcount"
side sem-one-off sem_one off
collect
side sem-one-on sem_one on WINE_HEAT_SEM_ONE_SPIN=40 WINE_HEAT_SPIN_ISB=0
collect
side sem-one-isb sem_one isb WINE_HEAT_SEM_ONE_SPIN=40 WINE_HEAT_SPIN_ISB=1
collect
awk '
  /^heat pid / { isb = / spin_isb / }
  /^total |^thread / {
    for (i = ($1 == "total" ? 2 : 3); i < NF; i += 2) row[$i] = $(i+1)
    if ($1 == "thread" && row["release"] >= 20000) {
      print FILENAME, (++bursts[runs] == 1 ? 1 : 4), "workers wake_one", row["wake_one"], \
            "no sleeper", row["wake_skipped"], "direct skips", row["sem1_skip_wake"]
      wakes[runs] += row["wake_one"]
    }
    if ($1 == "thread" && row["name"] == "gw2-cold") {
      print FILENAME, "cold worker claims", row["sem1_claim"]
      colds++
      if (row["sem1_claim"] > 20) cold_spins++
    }
    if ($1 == "total" && row["release"] < 20000 && row["sem1_claim"]) exit 1
    if ($1 == "total" && row["release"] >= 20000) {
      print FILENAME, "claims", row["sem1_claim"], "hits", row["sem1_hit"], "misses", row["sem1_miss"], \
            "posted", row["sem1_posted"], "skips", row["sem1_skip_wake"], "spurious", row["spurious"]
      hits[++runs] = row["sem1_hit"]
      skips[runs] = row["sem1_skip_wake"]
      spurious[runs] = row["spurious"]
      if (isb != (runs == 3)) exit 1
      if (isb && (!row["sem1_miss"] || row["sem1_ms"] <= 0)) exit 1
      claims[runs] = row["sem1_claim"]
      posted[runs] = row["sem1_posted"]
      if (claims[runs] != row["sem1_hit"] + row["sem1_miss"] + posted[runs]) exit 1
    }
  }
  END {
    if (runs != 3 || bursts[1] != 2 || bursts[2] != 2 || bursts[3] != 2 ||
        claims[1] || !hits[2] || !hits[3] || skips[2] != hits[2] || skips[3] != hits[3] ||
        wakes[2] >= wakes[1] || wakes[3] >= wakes[1] ||
        spurious[2] > spurious[1] + 5000 || spurious[3] > spurious[1] + 5000 ||
        !posted[2] || !posted[3] || colds != 3 || cold_spins) {
      print "FAIL  I expected fewer burst wakes, 100% direct handoff skips and no spurious-wake regression (#519, #532),"
      print "      and spins that end when a release of two raises the count, and none on a cold semaphore (#550)"
      exit 1
    }
  }
' "$work/log-sem-one-off"/heat-<->.log "$work/log-sem-one-on"/heat-<->.log "$work/log-sem-one-isb"/heat-<->.log
clang -O2 -Wall -Werror -o "$work/alert" "${0:A:h}/native/alert.c"
"$work/alert"
side spin-off spin off ""
collect
side spin-app spin app "lock=20:game,event=30:game"
collect
side spin-wlock spin wlock "lock=20:game,wlock=10,event=30:game"  # jdrly/gw2-on-mac#532
collect
side spin-sem spin sem "sem=5" one,skip
collect
side spin-scopes spin scopes "lock=20:all,event=30:not=2,sem=20:game"
collect
side spin-halves spin halves "lock=20:game+halfworkers,event=30:game"  # jdrly/gw2-on-mac#368
collect
fi

# 5. jdrly/gw2-on-mac#43

if want 5; then
mkdir -p "$work/log-prof"
side prof env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN WINE_HEAT_EXE=prof.exe \
  WINE_HEAT_PROF=1 FEX_PROFILESTATS=1 WINE_HEAT_LOG=$work/log-prof GW2_TEST_SECONDS=300 \
  "$run" "$mine" "$work/prefix-prof" "$exes/prof.exe"
collect

# A named game thread and planted slow frames. The unix library stands in for a graphics bridge:
# prof.exe loads it by name after each frame, and Wine runs its __wine_unix_lib_init each time.
clang -O2 -Wall -Werror -dynamiclib -o "$work/prof_bridge.so" -x c - <<'EOF'
#include <dlfcn.h>
#include <stdint.h>
#include <time.h>
unsigned int __wine_unix_lib_init( void );
unsigned int __wine_unix_lib_init( void )
{
    static void (*frame)( uint64_t begin_ns, uint64_t end_ns, uint32_t flags );
    static uint64_t last;
    uint64_t now = clock_gettime_nsec_np( CLOCK_UPTIME_RAW );

    if (!frame && !(frame = dlsym( RTLD_DEFAULT, "heat_prof_frame" ))) return 0xc0000139; /* STATUS_ENTRYPOINT_NOT_FOUND */
    frame( last ? last : now, now, 1 );
    last = now;
    return 0;
}
EOF
# frames <hitch|off> <variable>=<value>...: one at a time, since they check whom the samples hit
frames() {
  local mode=$1 log=$work/log-prof-$1
  shift
  mkdir -p "$log"
  env -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_PROF_HITCH -u WINE_HEAT_PROF_GAME \
    "$@" WINE_HEAT_EXE=prof.exe WINE_HEAT_COUNT=1 WINE_HEAT_DUMP_MS=500 WINE_HEAT_LOG=$log \
    GW2_TEST_PROF_FRAMES=$mode GW2_TEST_PROF_BRIDGE=$work/prof_bridge.so GW2_TEST_SECONDS=300 \
    "$run" "$mine" "$work/prefix-prof-$mode" "$exes/prof.exe"
}
side prof-hitch frames hitch WINE_HEAT_PROF_HITCH=1 WINE_HEAT_PROF_GAME=gw2-game
collect
side prof-off frames off WINE_HEAT_PROF=1
collect

# jdrly/gw2-on-mac#111: a FEX the sampler doesn't know, in an APFS clone of my tree: the engine's,
# with the first byte of its build id (the CodeView GUID) flipped in both names Mach9 installs it
# under. Prints the value WINE_HEAT_PROF_FEX takes for it.
mkdir -p "$work/fexid"
cp -Rc "$mine" "$work/fexid/"
other_fex=$work/fexid/${mine:t}
named=$(python3 -I - "$other_fex/lib/wine/aarch64-windows" <<'EOF'
import os, struct, sys
d = os.path.realpath(sys.argv[1])
old = bytes.fromhex("bc548dc77900b1944c4c44205044422e")  # heatprof.h's HEAT_FEX_PIN_GUID
new = bytes([old[0] ^ 0xff]) + old[1:]
done, out = set(), None
for name in ("xtajit64.dll", "libarm64ecfex.dll"):
    path = os.path.realpath(os.path.join(d, name))
    if os.path.dirname(path) != d:
        sys.exit(f"{name} leads out of the clone: {path}")
    if path in done:
        continue
    done.add(path)
    data = bytearray(open(path, "rb").read())
    at = data.find(b"RSDS" + old)
    if at < 0 or data.find(b"RSDS" + old, at + 1) >= 0:
        sys.exit(f"{name}: the engine's build id isn't there exactly once")
    data[at + 4:at + 20] = new
    age = struct.unpack_from("<I", data, at + 20)[0]
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    image = struct.unpack_from("<I", data, pe + 24 + 56)[0]  # SizeOfImage
    with open(path + ".new", "wb") as f:
        f.write(data)
    os.replace(path + ".new", path)
    out = f"{new.hex()}:{age}:{image:#x}"
print(out)
EOF
)
print "WINE_HEAT_PROF_FEX=$named"

mkdir -p "$work/log-prof-named"
side prof-named env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN WINE_HEAT_EXE=prof.exe \
  WINE_HEAT_PROF=1 WINE_HEAT_PROF_FEX=$named FEX_PROFILESTATS=1 WINE_HEAT_LOG=$work/log-prof-named GW2_TEST_SECONDS=300 \
  "$run" "$other_fex" "$work/prefix-prof-named" "$exes/prof.exe"
collect
fi

# 6. jdrly/gw2-on-mac#60: requests three runs under mine with counting, each with a log folder of
# its own, so each finds its own heat-requests-<pid>.log. After block 5, not beside it: prof
# asserts a sample rate and an attribution ratio. Block 2 ran it without counting.
requests() {
  local n log
  local -a fex
  for n in 1 2 3; do
    print -r -- "run $n"
    log=$work/log-requests-$n
    mkdir -p "$log"
    # jdrly/gw2-on-mac#111: FEX's line in each block in runs 1 and 2, and none in run 3
    fex=()
    if (( n < 3 )); then fex=(FEX_PROFILESTATS=1); fi
    env -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF \
      -u FEX_PROFILESTATS WINE_HEAT_EXE=requests.exe WINE_HEAT_COUNT=1 WINE_HEAT_DUMP_MS=1000 WINE_HEAT_LOG=$log $fex \
      GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-requests" "$exes/requests.exe"
  done
}

# jdrly/gw2-on-mac#99: timers beside it. It checks counts only, no rates. Block 2 ran it without counting.
# timers <n>: one run, in a prefix of its own. The three run side by side: a run mostly waits for
# three of the dumper's blocks, which stay 5 s here, since its first case needs its three threads'
# requests in one block.
timers() {
  local n=$1 log=$work/log-timers-$1
  mkdir -p "$log"
  env -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_DUMP_MS \
    WINE_HEAT_EXE=timers.exe WINE_HEAT_COUNT=1 WINE_HEAT_LOG=$log \
    GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-timers-$n" "$exes/timers.exe"
}

# jdrly/gw2-on-mac#453, #468: WINE_HEAT_GAME_PRIO=1 raises the active game thread's Mach
# precedence above ABOVE_NORMAL workers (both single-thread main() and GW2-shaped spawned game
# thread) and keeps it there across priority changes; unset leaves it untouched; on without
# WINE_HEAT_COUNT writes no log.
gameprio() {
  local mode log
  local -a left
  for mode in on off gw2_on gw2_off count_only nocount; do
    print -r -- "mode $mode"
    log=$work/log-gameprio-$mode
    rm -rf "$log"
    mkdir -p "$log"
    case $mode in
      on|gw2_on)
        env -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF \
          GW2_TEST_GAMEPRIO=$mode \
          WINE_HEAT_EXE=gameprio.exe WINE_HEAT_COUNT=1,prio WINE_HEAT_DUMP_MS=300 WINE_HEAT_GAME_PRIO=1 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-gameprio-$mode" "$exes/gameprio.exe"
        ;;
      off|gw2_off)
        env -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_GAME_PRIO \
          GW2_TEST_GAMEPRIO=$mode \
          WINE_HEAT_EXE=gameprio.exe WINE_HEAT_COUNT=1,prio WINE_HEAT_DUMP_MS=300 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-gameprio-$mode" "$exes/gameprio.exe"
        ;;
      count_only)
        env -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_GAME_PRIO \
          GW2_TEST_GAMEPRIO=count_only \
          WINE_HEAT_EXE=gameprio.exe WINE_HEAT_COUNT=1 WINE_HEAT_DUMP_MS=300 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-gameprio-$mode" "$exes/gameprio.exe"
        ;;
      nocount)
        env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF \
          GW2_TEST_GAMEPRIO=nocount \
          WINE_HEAT_EXE=gameprio.exe WINE_HEAT_GAME_PRIO=1 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-gameprio-$mode" "$exes/gameprio.exe"
        left=("$log"/*(N))
        if (( ${#left} )); then
          print "FAIL  gameprio without count wrote a log: $left"
          return 1
        fi
        print "ok    no log without count"
        ;;
    esac
  done
}

# jdrly/gw2-on-mac#463: WINE_HEAT_APFLG=1 keeps NZCV bit 27 (Apple hardware AF) alongside bit 26
# (PF) in saved ARM64 flags; unset, invalid or set for another exe keeps Wine 12’s 0xf0200000 hardware mask.
apflg() {
  local mode log
  local -a left
  for mode in on off invalid other; do
    print -r -- "mode $mode"
    log=$work/log-apflg-$mode
    rm -rf "$log"
    mkdir -p "$log"
    case $mode in
      on)
        env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_GAME_PRIO \
          GW2_TEST_APFLG=on GW2_TEST_COMPAT_TRAP=$compat_trap WINE_HEAT_EXE=apflg.exe WINE_HEAT_APFLG=1 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-apflg-$mode" "$exes/apflg.exe"
        ;;
      off)
        env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_GAME_PRIO -u WINE_HEAT_APFLG \
          GW2_TEST_APFLG=off GW2_TEST_COMPAT_TRAP=$compat_trap WINE_HEAT_EXE=apflg.exe WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-apflg-$mode" "$exes/apflg.exe"
        ;;
      invalid)
        env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_GAME_PRIO \
          GW2_TEST_APFLG=off GW2_TEST_COMPAT_TRAP=$compat_trap WINE_HEAT_EXE=apflg.exe WINE_HEAT_APFLG=2 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-apflg-$mode" "$exes/apflg.exe"
        ;;
      other)
        env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF -u WINE_HEAT_GAME_PRIO \
          GW2_TEST_APFLG=off GW2_TEST_COMPAT_TRAP=$compat_trap WINE_HEAT_EXE=other.exe WINE_HEAT_APFLG=1 WINE_HEAT_LOG=$log \
          GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-apflg-$mode" "$exes/apflg.exe"
        ;;
    esac
    left=("$log"/*(N))
    if (( ${#left} )); then
      print "FAIL  apflg ($mode) without count wrote a log: $left"
      return 1
    fi
    print "ok    no log without count"
  done
}

if want 6; then
side requests requests
mkdir -p "$work/log-handoff"
side handoff env -u WINE_HEAT_GAME_PRIO -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF \
  WINE_HEAT_EXE=timers.exe WINE_HEAT_COUNT=1,prio WINE_HEAT_DUMP_MS=200 WINE_HEAT_LOG=$work/log-handoff \
  GW2_TEST_SECONDS=300 "$run" "$mine" "$work/prefix-handoff" "$exes/timers.exe"
for n in 1 2 3; do
  side timers-$n timers $n
done
side gameprio gameprio
side apflg apflg
mkdir -p "$work/log-prof-refused"
side prof-refused env -u WINE_HEAT_COUNT -u WINE_HEAT_WAKE -u WINE_HEAT_EVPOOL -u WINE_HEAT_SPIN -u WINE_HEAT_PROF_FEX \
  WINE_HEAT_EXE=prof.exe WINE_HEAT_PROF=1 GW2_TEST_PROF_REFUSED=1 WINE_HEAT_LOG=$work/log-prof-refused GW2_TEST_SECONDS=300 \
  "$run" "$other_fex" "$work/prefix-prof-refused" "$exes/prof.exe"
collect
fi
# no block after this one runs under the clone of block 5
rm -rf "$work/fexid"

# 8. jdrly/gw2-on-mac#101: timeout three runs under the engine's ntdll.so and three under mine, with
# no WINE_HEAT_* variable. The two side by side only: its waits have to end no earlier than 45 ms
# into 50, and the shortest of each 20 before 150.
if want 8; then
side timeout-engine env -u WINE_HEAT_COUNT -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_SECONDS=300 \
  "$run" "$engine" "$work/prefix-timeout-engine" "$exes/timeout.exe" "$exes/timeout.exe" "$exes/timeout.exe"
side timeout-mine env -u WINE_HEAT_COUNT -u WINE_HEAT_EXE -u WINE_HEAT_LOG GW2_TEST_SECONDS=300 \
  "$run" "$mine" "$work/prefix-timeout-mine" "$exes/timeout.exe" "$exes/timeout.exe" "$exes/timeout.exe"
collect
fi

(( failed == 0 ))
