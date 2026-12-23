#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#559): WINE_MAC_APP_ICON, natively and without Wine.
#
#   app_icon.zsh <work dir>
#
# Cuts set_app_icon() out of dlls/winemac.drv/window.c, builds tests/gw2/native/app_icon.c around it
# with $CC (clang unless set) and runs it: which values take the exe's icon, a file's or none. That
# needs only a C compiler. On a Mac it then builds and runs app_icon.m, the Cocoa side with AppKit,
# which leaves app_icon.icns in the work dir.
# Exits 0 when all passed, 1 when a check failed, 70 when the cut or a build failed.
emulate -L zsh
setopt no_unset pipe_fail

(( $# == 1 )) || { print -u2 "usage: app_icon.zsh <work dir>"; exit 2 }
src=${0:A:h}
cc=${CC:-clang}
mkdir -p "$1" || exit 70
work=${1:A}

sed -n '/^static void set_app_icon(void)$/,/^}$/p' "$src/../../../dlls/winemac.drv/window.c" >"$work/set_app_icon.c"
grep -q 'app_icon_settled()' "$work/set_app_icon.c" ||
  { print -u2 "gw2 test app_icon: set_app_icon() isn't where I look for it in window.c"; exit 70 }

integer rc=0
"$cc" -std=c99 -Wall -Wextra -Werror -I"$work" -o "$work/app_icon_choice" "$src/app_icon.c" || exit 70
print "gw2 test app_icon: the choice"
"$work/app_icon_choice" || rc=1
if [[ $OSTYPE == darwin* ]]; then
  "$cc" -Wall -Werror -Wno-error=deprecated-declarations -o "$work/app_icon_file" "$src/app_icon.m" \
    -framework AppKit -framework ImageIO -framework CoreGraphics -framework CoreFoundation || exit 70
  print "gw2 test app_icon: the file"
  "$work/app_icon_file" "$work" || rc=1
else
  print "gw2 test app_icon: the file: skipped, it needs a Mac"
fi
(( rc == 0 )) && print "gw2 test app_icon: passed"
exit $rc
