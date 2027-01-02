#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#40): run test programs under an engine, in a scratch prefix, without a
# window or Wine's debug output, the way Mach9's smoke test runs its programs (athei/mach9 at
# v0.3.1, bin/bundle-wine.sh: smoke_test, run_limited, smoke_stop).
#
#   run.zsh <wine> <prefix> <exe>...
#
# <wine> is an unpacked engine (the release tarball's wine/). WINEDEBUG is -all, or
# $GW2_TEST_WINEDEBUG when set; each program's log stays in <prefix>/<name>.log. Each program has to print
# "gw2 test <name>: passed" and exit 0 within the time limit, $GW2_TEST_SECONDS (default 120). Afterwards the prefix's wineserver
# is stopped, and no process this script started may be left (jdrly/gw2-on-mac#128): none in the
# process groups of the commands it ran, and none with this run's variable in its environment.
# Each command leads a group of its own, which every process it starts stays in, unless Wine
# gives one a console or group of its own (setsid in ntdll's spawn_process, and the wineserver),
# and the wineserver ends those. The variable alone doesn't do: Wine rewrites what ps reads, and
# on GitHub's runner ps -E showed it for none of Wine's processes (jdrly/FEX run 43297396698).
# The groups also keep the runs matrix.zsh starts side by side under one engine apart. Ends what
# is left by pid. On the runner, when a command whose failure isn't expected hits the time limit,
# each live process in its group (and any with the mark on macOS) is sampled for 2 s before it is
# killed, and the sample is printed after its log (jdrly/gw2-on-mac#367). Prints one line per
# program, with the seconds it took on a line of its own, and the log of each that failed; exits 1
# if any did.
# $GW2_TEST_EXPECT_FAIL marks the failures the caller expects (jdrly/gw2-on-mac#324): "programs"
# for the programs' runs, "processes" for the check for processes left behind, or both. Such a
# failure prints "expected" where it would print "FAIL", and still counts: the exit status is the
# same, and the caller decides what it means. A green run then has no line that starts with FAIL.
# The prefix boot always prints FAIL.
# <prefix> has to be a test's own (jdrly/gw2-on-mac#688), since its wineserver is ended: inside
# $RUNNER_TEMP, $TMPDIR or /tmp, and new, empty or one an earlier run.zsh made, which its file
# .gw2-test-prefix says. With any other it exits 2 and starts nothing.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# >= 3 )) || { print -u2 "usage: run.zsh <wine> <prefix> <exe>..."; exit 2 }
expect=(${=GW2_TEST_EXPECT_FAIL:-})
for w in $expect; do
  [[ $w == (programs|processes) ]] || { print -u2 "run.zsh: GW2_TEST_EXPECT_FAIL takes programs and processes, not $w"; exit 2 }
done
# verdict <what>: "expected" when the caller expects <what> to fail, "FAIL" otherwise
verdict() { (( ${expect[(Ie)$1]} )) && print expected || print FAIL }
wine=${1:A} prefix=${2:A}
shift 2
integer failed=0
own_prefix() {
  local root
  for root in ${RUNNER_TEMP:-} ${TMPDIR:-} /tmp; do
    [[ $prefix == ${root:A}/* ]] || continue
    # (#qNF): a folder with something in it
    [[ ! -e $prefix || -f $prefix/.gw2-test-prefix || ( -d $prefix && -z $prefix(#qNF) ) ]]
    return
  done
  return 1
}
own_prefix || { print -u2 "run.zsh: $prefix isn't a test's own prefix in \$RUNNER_TEMP, \$TMPDIR or /tmp"; exit 2 }
export WINEPREFIX=$prefix WINEDEBUG=${GW2_TEST_WINEDEBUG:--all} WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d"
unset WINEARCH
# only in the environment of what run_limited starts, so ps, grep and this script don't carry it
mark=GW2_TEST_RUN=$$-${wine//[^A-Za-z0-9]/_}

# the process groups run_limited started, one per command (zsh's $groups is taken)
pgids=()

# run_limited <seconds> <log> <sample> <command>...: Mach9's, with perl since macOS has no timeout,
# and the command in a process group of its own, whose id is its pid. On the runner, when <sample>
# is 1 and the limit expires before the command exits, sample each live process in its group (and
# any with $mark on macOS) for 2 s into <log>.sample before ending the command (jdrly/gw2-on-mac#367).
run_limited() {
  local secs=$1 log=$2 want_sample=$3 rc=0 sample_log=${2}.sample
  shift 3
  rm -f "$sample_log"
  perl -MFcntl=:DEFAULT -MPOSIX=:sys_wait_h -MTime::HiRes -e '
    my ($secs, $sample_log, $want_sample, $mark, @cmd) = @ARGV;
    my $now = sub {
      my $t = eval { Time::HiRes::clock_gettime(Time::HiRes::CLOCK_MONOTONIC()) };
      defined $t ? $t : Time::HiRes::time();
    };
    setpgrp(0, 0) or die "setpgrp: $!\n";
    pipe(my $pr, my $pw) or die "pipe: $!\n";
    for my $fh ($pr, $pw) {
      my $fl = fcntl($fh, F_GETFL, 0);
      fcntl($fh, F_SETFL, $fl | O_NONBLOCK) if defined $fl;
    }
    $SIG{CHLD} = sub { syswrite($pw, "x", 1) };
    my $child = fork;
    die "fork: $!\n" unless defined $child;
    if ($child == 0) {
      close $pr;
      close $pw;
      $SIG{CHLD} = "DEFAULT";
      exec @cmd or die "exec: $!\n";
    }
    my $deadline = $now->() + $secs;
    my $w = 0;
    while (1) {
      $w = waitpid($child, WNOHANG);
      last if $w == $child || $w == -1;
      my $rem = $deadline - $now->();
      last if $rem <= 0;
      my $rin = "";
      vec($rin, fileno($pr), 1) = 1;
      if (select($rin, undef, undef, $rem) > 0) {
        sysread($pr, my $buf, 64);
      }
    }
    close $pr;
    close $pw;
    $SIG{CHLD} = "DEFAULT";
    $w = waitpid($child, WNOHANG) if $w != $child;
    if ($w != $child) {
      if ($want_sample && $ENV{GITHUB_ACTIONS}) {
        my (%pids, %dead);
        if (defined(my $ps_pid = open my $ps, "-|", "ps", "-ax", "-o", "pid=,pgid=,stat=")) {
          while (<$ps>) {
            my ($p, $g, $s) = /^\s*(\d+)\s+(\d+)\s+(\S+)/ or next;
            if ($s =~ /^Z|E/) { $dead{$p} = 1; next }
            $pids{$p} = 1 if $g == $$ && $p != $$ && $p != $ps_pid;
          }
          close $ps;
        }
        if ($^O eq "darwin") {
          if (defined(my $ps2_pid = open my $ps2, "-|", "ps", "-axEww", "-o", "pid=,command=")) {
            while (<$ps2>) {
              my ($p, $c) = /^\s*(\d+)\s+(.*)/ or next;
              next if $p == $$ || $p == $ps2_pid || $dead{$p};
              $pids{$p} = 1 if $c =~ / \Q$mark\E(?: |\z)/;
            }
            close $ps2;
          }
        }
        $pids{$child} = 1 unless $dead{$child};
        if (open my $out, ">", $sample_log) {
          for my $p (sort { $a <=> $b } keys %pids) {
            next unless kill 0, $p;
            my $tmp = "$sample_log.$p";
            unlink $tmp;
            my $cmd_line = "";
            if (open my $cp, "-|", "ps", "-ww", "-o", "command=", "-p", $p) {
              $cmd_line = <$cp> // "";
              chomp $cmd_line;
              close $cp;
            }
            print $out "=== sample pid $p ($cmd_line) ===\n";
            my $err = "";
            if (open my $sp, "-|", "sh", "-c", "sample \"\$1\" 2 -file \"\$2\" 2>&1", "sample", $p, $tmp) {
              local $/;
              $err = <$sp> // "";
              close $sp;
            }
            if (-s $tmp && open my $sf, "<", $tmp) {
              local $/;
              my $body = <$sf>;
              print $out $body if defined $body;
              close $sf;
            } elsif (length $err) {
              print $out $err;
              print $out "\n" unless $err =~ /\n\z/;
            } else {
              print $out "(no sample output)\n";
            }
            unlink $tmp;
          }
          close $out;
        }
      }
      kill "ALRM", $child;
      my $reaped = 0;
      for (1..20) {
        if (waitpid($child, WNOHANG) == $child) { $reaped = 1; last }
        select(undef, undef, undef, 0.1);
      }
      if (!$reaped) {
        kill "KILL", $child;
        waitpid($child, 0);
      }
      exit 142;
    }
    exit(($? & 127) ? 128 + ($? & 127) : ($? >> 8));
  ' "$secs" "$sample_log" "$want_sample" "$mark" env "$mark" "$@" >"$log" 2>&1 &
  pgids+=($!)
  wait $! || rc=$?
  return $rc
}

# the pids of this run's processes: the live ones in its groups, and the ones with the mark in
# their environment (macOS's ps -E prints it after the command). A zombie (Z) or a process on its
# way out (E) is ending already. Wine starts services.exe, what it runs, explorer and conhost
# detached, each in a session of its own, so in a run that leaves nothing the only process the
# wineserver knew that can still be in a group is a child a program waited for (wakes.c's). The
# wineserver waits until that child's pid is gone, unless the child stalls half a second between
# closing its socket and exit(): then the wineserver kills it and stops waiting, and the check would
# count it.
ours() {
  local line f
  for line in ${(f)"$(ps -ax -o pid=,pgid=,stat=)"}; do
    f=(${=line})
    if (( ${pgids[(Ie)$f[2]]} )) && [[ $f[3] != (Z*|*E*) ]]; then
      print -r -- $f[1]
    fi
  done
  print -l -- ${${${(M)${(f)"$(ps -axEww -o pid=,command=)"}:#* $mark( *|)}## #}%% *}
}

stop() {
  "$wine/bin/wineserver" -k 2>/dev/null || true
  "$wine/bin/wineserver" -w 2>/dev/null || true
}

# A prefix that isn't there yet starts as an APFS clone of the booted prefix that
# $GW2_TEST_TEMPLATES holds for this engine tree, when it holds one (jdrly/gw2-on-mac#239): on the
# runner the boot of a new prefix took 11 to 25 s more than the boot of one that exists. The boot
# below then runs in the clone. A tree's name is its folder's, <name>/wine.
template=${GW2_TEST_TEMPLATES:+$GW2_TEST_TEMPLATES/${wine:h:t}}
if [[ ! -e $prefix && -n $template && -d $template ]]; then
  cp -Rc "$template" "$prefix"
  rm -f "$prefix"/*.log(N)
  print "      the prefix is a clone of ${template:t}'s booted one"
fi
mkdir -p "$prefix"
: >"$prefix/.gw2-test-prefix"
rc=0
integer t0=$SECONDS
# the prefix boot runs wineboot, which took 16 s in Mach9's release run
run_limited 600 "$prefix/boot.log" 1 "$wine/bin/wine" cmd /c exit || rc=$?
if (( rc )); then
  print "FAIL  the prefix boot (exit $rc)"
  cat "$prefix/boot.log"
  [[ -s $prefix/boot.log.sample ]] && sed 's/^/      /' "$prefix/boot.log.sample"
  stop
  exit 1
fi
print "ok    the prefix boot"
print "      took $(( SECONDS - t0 )) s"

for exe in "$@"; do
  name=${exe:t:r} log=$prefix/${exe:t:r}.log rc=0
  t0=$SECONDS
  run_limited ${GW2_TEST_SECONDS:-120} "$log" $(( ! ${expect[(Ie)programs]} )) "$wine/bin/wine" "${exe:A}" || rc=$?
  # grep without -q, which would end the pipe early and fail it under pipe_fail
  if (( rc == 0 )) && tr -d '\r' <"$log" | grep -xF "gw2 test $name: passed" >/dev/null; then
    print "ok    $name"
    # what the program said on the way, the counters it read for instance
    tr -d '\r' <"$log" | grep "^gw2 test $name: " | grep -vxF "gw2 test $name: passed" | sed 's/^/      /' || true
  else
    print "$(verdict programs)  $name (exit $rc$( (( rc == 142 )) && print ', the time limit' ))"
    sed 's/^/      /' "$log"
    [[ -s $log.sample ]] && sed 's/^/      /' "$log.sample"
    failed+=1
  fi
  print "      took $(( SECONDS - t0 )) s"
done

stop
left=(${(u)${(f)"$(ours)"}})
if (( ${#left} )); then
  print "$(verdict processes)  processes of this run left behind:"
  ps -ww -o pid=,command= -p ${(j:,:)left} | sed 's/^/      /' || true
  kill -9 $left 2>/dev/null || true
  failed+=1
else
  print "ok    no process of this run left"
fi
(( failed == 0 ))
