#!/bin/sh
# gw2 (jdrly/gw2-on-mac#627): stands in for macOS's codesign in the Linux fixtures. The file "tree"
# next to it says what is wrong with the made-up Steam. The reports have codesign's own words.
root=${0%/*}
tree=$(cat "$root/tree")
: >"$root/asked"
strict="" code_only="" all="" arch="" requirement="" display=""
while [ $# -gt 1 ]; do
  case $1 in
    --verify | --verbose=4) ;;
    --display) display=1 ;;
    --strict) strict=1 ;;
    --ignore-resources) code_only=1 ;;
    --all-architectures) all=1 ;;
    --architecture) shift; arch=$1 ;;
    -R=*) requirement=${1#-R=} ;;
    *) exit 2 ;;
  esac
  shift
done
file=$1 name=${1##*/}
if [ -n "$display" ]; then
  [ "$name" = steam_osx ] || exit 2
  case $tree in
    steam_swapped) cp "$file" "$file.new"; mv "$file.new" "$file" ;;
    steam_thin) [ "$arch" = x86_64 ] || { echo "$file: no such architecture" >&2; exit 1; } ;;
    steam_long) head -c 20000 /dev/zero | tr '\0' x >&2 ;;
  esac
  case $arch in
    arm64) hash=f00441696227f29a118c6678a6a2cae47d69a8b6 ;;
    x86_64) hash=e37d6bedd952727ede8cece12ef9b4906859b4ae ;;
    *) exit 2 ;;
  esac
  printf 'Executable=%s\nCandidateCDHash sha256=%s\nPage size=16384\nCDHash=%s\nSignature size=9074\n' \
    "$file" "$hash" "$hash" >&2
  exit
fi
case $name in
  Breakpad) id=com.googlecode.google-breakpad ;;
  breakpadUtilities.dylib) id=breakpadUtilities ;;
  *) id=com.valvesoftware.steam ;;
esac
want="anchor apple generic and identifier \"$id\" and certificate leaf[subject.OU] = \"MXGJJ98X76\""
# Steam's updater leaves an attribute on its folder that --strict refuses
if [ "$name" = steam_osx ]; then [ -z "$strict" ] && strict=1 || strict=""; fi
if [ -z "$strict" ] || [ "$requirement" != "$want" ]; then
  echo "$file: test-requirement: code failed to satisfy specified code requirement(s)" >&2
  exit 3
fi
if [ "$name" = steam_osx ]; then
  [ -n "$code_only" ] && [ -n "$all" ] || exit 2
  [ "$tree" != steam_bad ]
  exit
fi
if [ "$name" = Steam.app ]; then
  # a line or more for each part of the app, also when all is well
  for part in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    printf -- '--prepared:%s/Contents/Frameworks/%s\n--validated:%s/Contents/Frameworks/%s\n' "$file" "$part" "$file" "$part" >&2
  done
  [ -n "$all" ] && [ "$tree" != app_bad ]
  exit
fi
[ "$arch" = arm64 ] || exit 2
if [ "$name" = libaudio.dylib ] && [ "$tree" = sibling_bad ]; then
  printf '%s: invalid signature (code or signature have been modified)\nIn architecture: arm64\n' "$file" >&2
  exit 1
fi
if [ "$name" = gameoverlayrenderer.dylib ] && [ "$tree" = renderer_bad ]; then
  printf '%s: invalid signature (code or signature have been modified)\nIn architecture: arm64\n' "$file" >&2
  exit 1
fi
if [ "$name" = libaudio.dylib ] && [ "$tree" = changing ]; then
  echo more >>"$root/header"
  cat "$root/header" >"${file%/*}/Frameworks/Breakpad.framework/Versions/A/Headers/Breakpad.h"
fi
[ "$name" = Breakpad ] && [ "$tree" != signed_header ] || exit 0
if [ -n "$code_only" ]; then
  [ "$tree" != binary_bad ]
  exit
fi
folder=${file%/*}
printf -- '--prepared:%s\n%s: a sealed resource is missing or invalid\nfile modified: %s\n' \
  "$file" "$file" "$folder/Headers/Breakpad.h" >&2
case $tree in
  second_resource) echo "file modified: $folder/Resources/breakpadUtilities.dylib" >&2 ;;
  added_resource) echo "file added: $folder/Resources/extra" >&2 ;;
  new_words) echo "something codesign has never said" >&2 ;;
  other_arch) echo "In architecture: x86_64" >&2 ;;
esac
exit 1
