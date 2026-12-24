#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#564): WINE_MAC_APP_NAME, WINE_MAC_APP_BUNDLE and WINE_MAC_APP_BUNDLE_ID,
# natively and without Wine.
#
#   app_identity.zsh <work dir>
#
# Cuts transformProcessToForeground: out of dlls/winemac.drv/cocoa_app.m and, on a Mac, builds
# tests/gw2/native/app_identity.m around it with $CC (clang unless set) and runs it: what
# LaunchServices gets, that it gets it before the activation policy, and the names in the menu. It
# leaves "Guild Wars 2.app", an empty folder, in the work dir. Elsewhere it checks only the cut.
# Exits 0 when all passed, 1 when a check failed, 70 when the cut or a build failed.
emulate -L zsh
setopt no_unset pipe_fail

(( $# == 1 )) || { print -u2 "usage: app_identity.zsh <work dir>"; exit 2 }
src=${0:A:h}
cc=${CC:-clang}
mkdir -p "$1" || exit 70
work=${1:A}

sed -n '/^    - (void) transformProcessToForeground:(BOOL)activateIfTransformed$/,/^    }$/p' \
  "$src/../../../dlls/winemac.drv/cocoa_app.m" >"$work/transform.m"
grep -q 'macdrv_set_app_identity()' "$work/transform.m" && grep -q 'setMainMenu:' "$work/transform.m" ||
  { print -u2 "gw2 test app_identity: transformProcessToForeground: isn't where I look for it in cocoa_app.m"; exit 70 }

if [[ $OSTYPE != darwin* ]]; then
  print "gw2 test app_identity: skipped but for the cut, it needs a Mac"
  exit 0
fi
"$cc" -Wall -Werror -Wno-error=deprecated-declarations -I"$work" -o "$work/app_identity" "$src/app_identity.m" \
  -framework AppKit -framework Foundation -framework CoreFoundation || exit 70
"$work/app_identity" "$work" || exit 1
print "gw2 test app_identity: passed"
