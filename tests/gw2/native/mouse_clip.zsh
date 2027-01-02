#!/bin/zsh
# gw2: Stage Manager fullscreen level (cb522920b4) and covering-window display-change state
# preservation (b9015e39cc), plus regression checks for Mach9 0.9.2's Retina cursor clipping edge
# (3e88ef0012) and inactive minimize order-out (abe9c7c788), natively and without Wine.
#
#   mouse_clip.zsh <work dir>
#
# Cuts clip_cursor_location() out of dlls/winemac.drv/cocoa_cursorclipping.m, builds mouse_clip.c
# around it with $CC (clang unless set) and runs it on any machine. Cuts the window methods out of
# dlls/winemac.drv/cocoa_window.m, checks the Stage Manager and display-change guards on every
# machine, and on a Mac builds and runs mouse_clip.m around them with AppKit.
# Exits 0 when all passed, 1 when a check failed, 70 when a cut or build failed.
emulate -L zsh
setopt no_unset pipe_fail

(( $# == 1 )) || { print -u2 "usage: mouse_clip.zsh <work dir>"; exit 2 }
src=${0:A:h}
cc=${CC:-clang}
mkdir -p "$1" || exit 70
work=${1:A}

drv=$src/../../../dlls/winemac.drv

sed -n '/^static void clip_cursor_location(CGRect cursorClipRect, CGPoint \*location)$/,/^}$/p' \
  "$drv/cocoa_cursorclipping.m" >"$work/clip_cursor_location.c"
grep -q 'clip_cursor_location' "$work/clip_cursor_location.c" ||
  { print -u2 "gw2 test mouse_clip: clip_cursor_location() isn't where I look for it in cocoa_cursorclipping.m"; exit 70 }

cut_method() {
  local sig=$1 out=$2
  sed -n "/^    ${sig}$/,/^    }$/p" "$drv/cocoa_window.m" >>"$out"
}

: >"$work/min_level.m"
cut_method '- (NSInteger) minimumLevelForActive:(BOOL)active' "$work/min_level.m"

: >"$work/window_methods.m"
for sig in \
  '- (NSInteger) minimumLevelForActive:(BOOL)active' \
  '- (BOOL) coversMenuBarScreen' \
  '- (NSRect) contentRectForCovering' \
  '- (void) updateFullscreen' \
  '- (id) _displayChanged' \
  '- (NSArray\*) windowsMovingAlong' \
  '- (void) willAdjustToScreen' \
  '- (void) didAdjustToScreen' \
  '- (void) orderOutForMinimize' \
  '- (void) miniaturizeForWin32' \
  '- (void)windowDidMiniaturize:(NSNotification \*)notification'; do
  cut_method "$sig" "$work/window_methods.m"
done

integer rc=0
"$cc" -std=c99 -Wall -Wextra -Werror -I"$work" -o "$work/mouse_clip" "$src/mouse_clip.c" || exit 70
print "gw2 test mouse_clip: retina clip"
"$work/mouse_clip" || rc=1

if ! grep -qF 'stage_manager_enabled()' "$work/min_level.m" ||
   ! grep -qF 'NSNormalWindowLevel + 1' "$work/min_level.m"; then
  print -u2 "gw2 test mouse_clip: missing Stage Manager level guard in minimumLevelForActive:"
  rc=1
fi

for sym in 'minimumLevelForActive:' 'contentRectForCovering' 'windowsMovingAlong' 'willAdjustToScreen' \
           'didAdjustToScreen' 'miniaturizeForWin32'; do
  if ! grep -qF "$sym" "$work/window_methods.m"; then
    print -u2 "gw2 test mouse_clip: missing $sym in window_methods.m cut from cocoa_window.m"
    rc=1
  fi
done

if [[ $OSTYPE == darwin* ]]; then
  "$cc" -Wall -Werror -Wno-error=deprecated-declarations -I"$work" -o "$work/mouse_window" \
    "$src/mouse_clip.m" -framework AppKit -framework Foundation || exit 70
  print "gw2 test mouse_clip: window methods"
  "$work/mouse_window" || rc=1
else
  print "gw2 test mouse_clip: window methods: skipped execution, needs a Mac"
fi

(( rc == 0 )) && print "gw2 test mouse_clip: passed"
exit $rc
