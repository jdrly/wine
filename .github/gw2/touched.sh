#!/bin/bash
# gw2 (jdrly/gw2-on-mac#387): the objects of a PE module that a change may alter, for pe.zsh's objects gate.
#
#   touched.sh <source dir> <module dir> <changed path>...
#
# Prints the object of each changed .c file under <module dir>, and of each .c file there that includes
# a changed header of the module, one a line and named from <module dir> as the build names it
# (shapers/arabic.o). The module's tests are in none of its objects. Bash 3.2 runs it on the Mac.
set -euo pipefail

(( $# >= 2 )) || { echo "usage: touched.sh <source dir> <module dir> <changed path>..." >&2; exit 2; }
cd "$1/$2"
from=$2
shift 2
for f in "$@"; do
  [[ $f == "$from"/* && $f != "$from"/tests/* ]] || continue
  f=${f#"$from"/}
  case $f in
    *.c) echo "${f%.c}.o" ;;
    *.h)
      { grep -rlF --include='*.c' --exclude-dir=tests "#include \"${f##*/}\"" . || true; } |
        sed -e 's|^\./||' -e 's|\.c$|.o|' ;;
  esac
done
