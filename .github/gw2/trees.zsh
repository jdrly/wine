#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#239, #387, #569): the engine trees the tests run under, and their prefixes.
#
#   trees.zsh unpack <tarball> <work> [<tree>=<my file>...]
#       check Mach9's tarball against $MACH9_SHA256 and unpack it into <work>/engine, once. Then each
#       <tree> is a copy of it with <my file>, an ntdll.so, winemac.so, mmdevapi.dll,
#       d3dx9_43.dll, dwrite.dll or kernel32.dll, in the place of the engine's, or gw2steamclient.dll or
#       .so, which the engine doesn't have (docs/gw2/adr/0037). A <tree> named twice gets both files. The copies are APFS
#       clones, so they are free.
#   trees.zsh boot <work> <exe> <tree>...
#       boot one prefix for each tree, side by side, into <work>/templates/<tree>, and run <exe> in
#       it. tests/gw2/run.zsh starts every later prefix as a clone of its tree's
#       (GW2_TEST_TEMPLATES), so a lane boots a new prefix once per tree and not once per run.
emulate -L zsh
setopt err_exit pipe_fail no_unset

run=${0:A:h:h:h}/tests/gw2/run.zsh

unpack() {
  local tarball=$1 work=$2 spec tree file dest
  shift 2
  if [[ ! -d $work/engine ]]; then
    : ${MACH9_SHA256:?the tarball}
    print "$MACH9_SHA256  $tarball" | shasum -a 256 -c
    mkdir -p "$work/engine.part"
    tar -xf "$tarball" -C "$work/engine.part"
    mv "$work/engine.part" "$work/engine"
    xattr -drs com.apple.quarantine "$work/engine"
  fi
  for spec in "$@"; do
    tree=${spec%%=*} file=${spec#*=}
    dest=wine/lib/wine/aarch64-unix
    [[ $file == *.dll ]] && dest=wine/lib/wine/aarch64-windows
    [[ ${file:t} == gw2steamclient.* || -f $work/engine/$dest/${file:t} ]] || { print -u2 "trees.zsh: the engine has no $dest/${file:t}"; exit 1 }
    [[ -d $work/$tree ]] || cp -Rc "$work/engine" "$work/$tree"
    # a PE file is 644 in the engine, a unix one 755
    install -m "$([[ $file == *.dll ]] && print 644 || print 755)" "$file" "$work/$tree/$dest/${file:t}"
    xattr -drs com.apple.quarantine "$work/$tree"
    shasum -a 256 "$work"/{engine,$tree}/$dest/${file:t}(N)
  done
}

boot() {
  local work=$1 exe=$2 tree i pids=()
  integer rc=0
  shift 2
  mkdir -p "$work/templates"
  for tree in "$@"; do
    env -u GW2_TEST_TEMPLATES "$run" "$work/$tree/wine" "$work/templates/$tree" "$exe" \
      >"$work/template-$tree.txt" 2>&1 &
    pids+=($!)
  done
  for i in {1..${#argv}}; do
    wait $pids[i] || rc=1
    print "== $argv[i]"
    cat "$work/template-$argv[i].txt"
  done
  return $rc
}

case ${1:-}:$# in
  unpack:<3->) "$@" ;;
  boot:<4->) "$@" ;;
  *) print -u2 "usage: trees.zsh unpack <tarball> <work> [<tree>=<my file>...] | boot <work> <exe> <tree>..."; exit 2 ;;
esac
