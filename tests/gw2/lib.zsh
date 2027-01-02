# gw2 (jdrly/gw2-on-mac#569): what winemac.zsh, mmdevapi.zsh, d3dx9.zsh, dwrite.zsh,
# kernel32.zsh, steamclient.zsh and ntdll.zsh share. They source it with the work folder in $work, as
# .github/gw2/trees.zsh and programs.zsh leave it: a folder for each engine tree (engine/, mine/,
# macdrv/, mmdevapi/, d3dx9/, dwrite/, kernel32/, steamclient/, each with its wine/), the test programs in
# tests/, and the booted prefixes in templates/, which run.zsh clones.
gw2=${${(%):-%x}:A:h}
src=${gw2:h:h} run=$gw2/run.zsh exes=$work/tests
export GW2_TEST_TEMPLATES=$work/templates
integer failed=0
pids=() names=()

[[ -d $exes ]] || { print -u2 "${0:t}: $work has no tests/, which .github/gw2/programs.zsh builds"; exit 2 }

# error <text>: the line GitHub shows on the run's page
error() { print -r -- "::error::$*" }

# summary: stdin, and a copy of it on the run's page
summary() { tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}" }

# side <name> <command>...: start it in the background. A function runs with err_exit in a shell
# of its own there, so its exports and its working folder stay its own.
side() {
  local name=$1
  shift
  mkdir -p "$work/out"
  "$@" >"$work/out/$name.txt" 2>&1 &
  pids+=($!) names+=("$name")
}

# collect: wait for everything side started and print what each printed. Returns 1 when one failed.
collect() {
  local i rc
  integer bad=0
  for i in {1..${#pids}}; do
    rc=0
    wait $pids[i] || rc=$?
    print "== $names[i]: $( (( rc )) && print FAIL || print ok)"
    cat "$work/out/$names[i].txt"
    (( rc == 0 )) || bad+=1
  done
  pids=() names=()
  failed+=$bad
  (( bad == 0 ))
}

# step <name> <command>...: the same, one at a time
step() { side "$@"; collect || true }
