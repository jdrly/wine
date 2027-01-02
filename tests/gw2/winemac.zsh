#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#569): the tests of my winemac.so. A new test of the Mac driver goes here, and
# .github/workflows/gw2.yml stays as it is.
#
#   winemac.zsh <work>
#
# <work> has the tree macdrv, the engine with my winemac.so, and its booted prefix (tests/gw2/lib.zsh).
# Lint runs native/mouse_scale.c, mouse_replay.c and cursor_scale.c on Linux.
# First the native tests, without Wine, then window.exe, which says whether the driver starts on this
# machine at all, then the other programs. Where the driver doesn't start the run ends there and
# fails. Each test runs even when an earlier one failed. Exits 1 when any did.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

(( $# == 1 )) || { print -u2 "usage: winemac.zsh <work>"; exit 2 }
work=${1:A}
source "${0:A:h}/lib.zsh"
wine=$work/macdrv/wine
native=$gw2/native

# test 11 of jdrly/gw2-on-mac#57: the driver's "is this frame the one Cocoa has", built natively from
# dlls/winemac.drv/surface_frame.h
frames() {
  clang -std=gnu23 -O2 -Wall -Werror -o "$work/frames" "$native/frames.c"
  "$work/frames"
}

# whether the Mac driver starts here, with my winemac.so in the engine
window() {
  "$run" "$wine" "$work/macdrv-prefix" "$exes/window.exe" | tee "$work/window.txt"
}

# jdrly/gw2-on-mac#559: window.exe with WINE_MAC_APP_ICON unset, bundle, the file app_icon.zsh left
# and a missing one. create_app_icon_images(), which reads the exe's icon, traces its call on the
# image channel, so it has to show when the variable is unset or the file is missing, and only
# then; and the driver complains only about the missing file. How the icon looks in the Dock and in
# Cmd+Tab is a check on my Mac.
app_icon() {
  local mode prefix log
  integer exe err reads errors bad=0
  for mode in unset bundle file missing; do
    exe=0 err=0
    unset WINE_MAC_APP_ICON
    case $mode in
      unset) exe=1 ;;
      bundle) export WINE_MAC_APP_ICON=bundle ;;
      file) export WINE_MAC_APP_ICON=$work/app-icon/app_icon.icns ;;
      missing) export WINE_MAC_APP_ICON=$work/app-icon/missing.icns; exe=1 err=1 ;;
    esac
    prefix=$work/app-icon-$mode log=$work/app-icon-$mode.log
    GW2_TEST_WINEDEBUG=-all,trace+image,err+macdrv "$run" "$wine" "$prefix" "$exes/window.exe"
    tr -d '\r' <"$prefix/window.log" >"$log"
    reads=$(grep -cE 'trace:image:create_app_icon_images' "$log" || true)
    errors=$(grep -cE 'err:macdrv:.*WINE_MAC_APP_ICON=' "$log" || true)
    print "WINE_MAC_APP_ICON $mode: the exe's icon read $reads times, $errors complaints" | summary
    if (( (reads > 0) != exe || (errors > 0) != err )); then
      error "WINE_MAC_APP_ICON $mode: the exe's icon has to be $( (( exe )) && print read || print "left alone"), with $( (( err )) && print a || print no) complaint"
      cat "$log"
      bad=1
    fi
  done
  return $bad
}

# jdrly/gw2-on-mac#564: window.exe with WINE_MAC_APP_NAME, _BUNDLE and _BUNDLE_ID all set, where the
# driver has nothing to complain about, and with a missing bundle, which it has to name. What the
# Dock, Cmd+Tab and the menu bar show is a check on my Mac.
app_identity() {
  local mode prefix log
  integer err errors named bad=0
  export WINE_MAC_APP_NAME="Guild Wars 2" WINE_MAC_APP_BUNDLE_ID=org.example.gw2-test
  for mode in good missing; do
    case $mode in
      good) export WINE_MAC_APP_BUNDLE="$work/app-identity/Guild Wars 2.app"; err=0 ;;
      missing) export WINE_MAC_APP_BUNDLE=$work/app-identity/missing.app; err=1 ;;
    esac
    prefix=$work/app-identity-$mode log=$work/app-identity-$mode.log
    GW2_TEST_WINEDEBUG=-all,err+macdrv "$run" "$wine" "$prefix" "$exes/window.exe"
    tr -d '\r' <"$prefix/window.log" >"$log"
    errors=$(grep -cE 'err:macdrv:(macdrv_set_)?app_identity' "$log" || true)
    named=$(grep -cE 'err:macdrv:.*WINE_MAC_APP_BUNDLE=' "$log" || true)
    print "WINE_MAC_APP_BUNDLE $mode: $errors complaints, $named about the bundle" | summary
    if (( (errors > 0) != err || (named > 0) != err )); then
      error "WINE_MAC_APP_BUNDLE $mode: the driver has to $( (( err )) && print "complain about the bundle" || print "have no complaint")"
      cat "$log"
      bad=1
    fi
  done
  return $bad
}

# jdrly/gw2-on-mac#636: window.exe with WINE_MAC_STEAM_OVERLAY unset and 1. The runner has no Steam,
# so with 1 the driver has to say that Steam.app fails the check and start all the same. Unset it says
# nothing. The rest of the check is in tests/gw2/steamclient, and the overlay itself a check on my Mac.
steam_overlay() {
  local mode prefix log
  integer want lines bad=0
  [[ ! -e /Applications/Steam.app ]] || { print "Steam is installed here, so this test has nothing to say"; return 0 }
  for mode in unset on; do
    want=0
    unset WINE_MAC_STEAM_OVERLAY
    if [[ $mode == on ]]; then export WINE_MAC_STEAM_OVERLAY=1; want=1; fi
    prefix=$work/steam-overlay-$mode log=$work/steam-overlay-$mode.log
    GW2_TEST_WINEDEBUG=-all,err+macdrv "$run" "$wine" "$prefix" "$exes/window.exe"
    tr -d '\r' <"$prefix/window.log" >"$log"
    lines=$(grep -cE 'err:macdrv:steam_overlay_check no Steam overlay: app_signature' "$log" || true)
    print "WINE_MAC_STEAM_OVERLAY $mode: refused $lines times" | summary
    if (( (lines > 0) != want )) || ! grep -F 'gw2 test window: the Mac driver started' "$log" >/dev/null; then
      error "WINE_MAC_STEAM_OVERLAY $mode: the driver has to start and $( (( want )) && print "say why there is no overlay" || print "say nothing of one")"
      cat "$log"
      bad=1
    fi
  done
  return $bad
}

# docs/gw2/adr/0034: window.exe checks the keys of the Czech and the French layout, with
# PhysicalKeyboard unset, where they are athei's, and on, where they are a US keyboard's by position
# but type the same. The runner's own input source stays. The line it prints has to be there, since
# window.exe passes without a look at the keys when it doesn't get the variable.
physical_keyboard() {
  local layout mode prefix
  integer bad=0
  for layout in Czech French; do
    export WINE_MACDRV_TEST_KEYBOARD_LAYOUT=com.apple.keylayout.$layout
    for mode in off on; do
      prefix=$work/keyboard-$layout-$mode
      GW2_TEST_KEYBOARD=$layout,$mode GW2_TEST_WINEDEBUG=-all,err+macdrv \
        "$run" "$wine" "$prefix" "$exes/window.exe" || bad=1
      tr -d '\r' <"$prefix/window.log" | grep -xF "gw2 test window: keyboard $layout,$mode: 0 wrong" | summary ||
        { error "PhysicalKeyboard $mode: the keys of the $layout layout are wrong"; bad=1 }
    done
  done
  return $bad
}

# native/activate.m, which brings its parent to the front, as <work>/activate
build_activate() {
  clang -O2 -Wall -Werror -Wno-error=deprecated-declarations -o "$work/activate" "$native/activate.m" \
    -framework AppKit -framework CoreServices
}

# docs/gw2/adr/0035: window.exe checks where the cursor is around a hidden one, with
# RawMouseWhenCursorHidden unset and on. Unset, the driver's trace has nothing of mine. On, relative
# mode has to begin once, when window.exe hides the cursor, and end once, when it shows it. It begins
# only in the active application, so where the runner keeps window.exe in the background I warn, and
# that is a check on my Mac. So is the camera itself: nothing moves a real mouse here.
mouse() {
  local mode prefix log
  integer on begun ended bad=0
  build_activate
  for mode in off on; do
    prefix=$work/mouse-$mode log=$work/mouse-$mode.log
    GW2_TEST_MOUSE=$mode GW2_TEST_ACTIVATE=$work/activate GW2_TEST_WINEDEBUG=-all,trace+macdrv \
      "$run" "$wine" "$prefix" "$exes/window.exe" >"$work/mouse-$mode.txt" 2>&1 || bad=1
    tr -d '\r' <"$prefix/window.log" >"$log"
    grep -F 'gw2 test ' "$log" | summary || true
    grep -xF "gw2 test window: mouse $mode: 0 wrong" "$log" >/dev/null ||
      { error "RawMouseWhenCursorHidden $mode: the cursor isn't where window.exe put it"; bad=1 }
    on=$(grep -cE 'swtorMouseObserve.* is on' "$log" || true)
    begun=$(grep -cF 'relative mode begins' "$log" || true)
    ended=$(grep -cF 'relative mode ends' "$log" || true)
    print "RawMouseWhenCursorHidden $mode: relative mode began $begun times and ended $ended times" | summary
    if [[ $mode == off ]]; then
      (( on == 0 && begun == 0 && ended == 0 )) ||
        { error "RawMouseWhenCursorHidden unset: the driver went into relative mode"; bad=1 }
    elif (( on != 1 )); then
      error "RawMouseWhenCursorHidden on: the driver didn't take the option"; bad=1
    elif (( begun == 0 )) && [[ -n $(background_reason "$log") ]]; then
      print "::warning::window.exe didn't come to the front here, so relative mode is a check on my Mac" | summary
    elif (( begun != 1 || ended != 1 )); then
      error "RawMouseWhenCursorHidden on: relative mode has to begin once and end once"; bad=1
    fi
  done
  return $bad
}

# docs/gw2/adr/0035: a whole mouse-look through the driver. window.exe turns a camera while
# native/mouse_moves.c posts movement, and at the end the driver says what it sent. The camera has to have
# turned by that, but for the first moves, which count twice until the program re-centres. A move that
# the server merges into a message on its way out is missing from the camera.
look() {
  local prefix=$work/look log=$work/look.log
  integer camera sent
  build_activate
  clang -O2 -Wall -Werror -o "$work/mouse_moves" "$native/mouse_moves.c" -framework ApplicationServices
  GW2_TEST_MOUSE=look GW2_TEST_MOVES=$work/mouse_moves GW2_TEST_ACTIVATE=$work/activate \
    GW2_TEST_WINEDEBUG=-all,warn+rawmouse "$run" "$wine" "$prefix" "$exes/window.exe" >"$work/look.txt" 2>&1 ||
    { error "window.exe failed in a mouse-look"; cat "$work/look.txt"; return 1 }
  tr -d '\r' <"$prefix/window.log" >"$log"
  grep -E 'gw2 test window:|look ends:|no relative mode:' "$log" | summary || true
  camera=$(sed -n 's/^gw2 test window: the camera turned \(-\{0,1\}[0-9]*\) .*/\1/p' "$log")
  sent=$(sed -n 's/.*look ends: .* sent \(-\{0,1\}[0-9]*\),.*/\1/p' "$log" | tail -n 1)
  if (( sent < 1000 )); then
    print "::warning::posted movement doesn't reach the driver's mouse-look here, so it is a check on my Mac" | summary
    return 0
  fi
  (( camera * 100 >= sent * 97 && camera * 100 <= sent * 103 )) ||
    { error "a mouse-look: the driver sent $sent pixels and the camera turned $camera"; return 1 }
}

# test 12 of jdrly/gw2-on-mac#57: layered.exe's 600 frames, every third new, with the macsurface
# channel on. The driver's line at the 600th flush has to say 400 skipped with
# WINE_MACDRV_SURFACE=copy,skip, and 0 with copy and unset.
layered() {
  local mode want prefix line
  integer bad=0
  for mode in copy,skip copy unset; do
    want="600 flushes, 0 skipped,"
    if [[ $mode == unset ]]; then unset WINE_MACDRV_SURFACE; else export WINE_MACDRV_SURFACE=$mode; fi
    if [[ $mode == copy,skip ]]; then want="600 flushes, 400 skipped,"; fi
    prefix=$work/layered-${mode/,/-}
    GW2_TEST_WINEDEBUG=-all,+macsurface "$run" "$wine" "$prefix" "$exes/layered.exe"
    line=$(tr -d '\r' <"$prefix/layered.log" | grep -E 'macsurface:.*: 600 flushes' || true)
    print -r -- "WINE_MACDRV_SURFACE=$mode: ${line:-no macsurface line at the 600th flush}" | summary
    [[ $line == *"$want"* ]] || { error "WINE_MACDRV_SURFACE=$mode: expected \"$want\""; bad=1 }
  done
  return $bad
}

# jdrly/gw2-on-mac#592: layered.exe as an overlay such as Blish HUD's, over another process's window
# (tests/gw2/layered.c). For each step the table has the driver's last overlay line, where a ? takes
# any value and "none" means no line, the window a mouse-down hits, and whether the color there is the
# lower window's green or another, the overlay's own content or its Metal view's black. In every step
# but the first the overlay's window has to be on top, or a hit on the lower one says nothing. The
# line has what Cocoa answers after the change: click_through, clear, ignoresMouseEvents, the window's
# isOpaque and the Metal view's, -1 without one. native/app_overlay gets the hit from macOS, since the
# wineserver hands a click on to the window below even without the driver. The overlay's process must
# not have a Dock tile (activation policy 0) or be active until its window is an ordinary one, which
# gives it the tile. Without a tile its policy is 1, or 2, which it has on GitHub's runner. The lower
# window's process is the frontmost application, brought there by native/activate, or the overlay
# wouldn't float (jdrly/gw2-on-mac#610). In step native Finder is, and the overlay has to be at the
# normal level below a Mac window. In step back it has to float again, behind the lower window, which
# has the same level. The first step has nothing over the lower window. Where its click or its color
# can't be had at all, the runner doesn't allow it, and I warn and leave that column out.
overlay() {
  local log=$work/overlay.log name line_want hit_want pixel_want top_want line seen clicks clicks_want
  integer bad=0 clicked=0 colored=0
  clang -O2 -Wall -Werror -Wno-error=deprecated-declarations -o "$work/app_overlay" "$native/app_overlay.m" -framework AppKit
  build_activate
  GW2_TEST_OVERLAY=$work/app_overlay GW2_TEST_ACTIVATE=$work/activate GW2_TEST_WINEDEBUG=-all,trace+macdrv \
    "$run" "$wine" "$work/overlay" "$exes/layered.exe" || bad=1
  tr -d '\r' <"$work/overlay/layered.log" | grep -E 'gw2 test layered:|gw2 test fullscreen: activate:|overlay (win 0x|front )' >"$log" || true
  { print '### the overlay (#592)'; print '```'; cat "$log"; print '```' } | summary
  (( bad == 0 )) || { error "layered.exe failed as an overlay"; return 1 }

  # part <step>: the step's lines
  part() { sed -n "/overlay: step $1\$/,/overlay: clicks /p" "$log" }
  clicks=$(part lower | sed -n 's/.*overlay: clicks //p')
  if [[ $clicks != 'own=0 lower=0' ]]; then clicked=1; else
    print "::warning::the overlay: a synthesized click doesn't reach a Wine window here, so clicks are a check on my Mac" | summary
  fi
  if ! part lower | grep -F 'pixel=unknown' >/dev/null; then colored=1; else
    print "::warning::the overlay: the screen's colors can't be read here, so they are a check on my Mac" | summary
  fi
  for name line_want hit_want pixel_want in \
    lower none lower lower \
    overlay '1 1 1 0 0' lower lower \
    back none lower lower \
    transparent-off '0 0 0 1 1' own other \
    transparent-on '1 1 1 0 0' lower lower \
    layered-off '0 0 0 1 1' own other \
    layered-on '1 0 1 ? 1' lower other \
    attributes '1 1 1 0 0' lower lower \
    metal-off '1 0 1 1 -1' lower other \
    normal none own other; do
    line=$(part $name | sed -nE 's/.*overlay win .* click_through=(.*) clear=(.*) ignores_mouse=(.*) opaque=(.*) metal_opaque=(.*)$/\1 \2 \3 \4 \5/p' | tail -n 1)
    seen=$(part $name | grep -F 'overlay: hit=' || true)
    clicks=$(part $name | sed -n 's/.*overlay: clicks //p')
    [[ ${line:-none} == ${~line_want} ]] ||
      { error "the overlay, step $name: the driver has \"${line:-none}\", not \"$line_want\""; bad=1 }
    [[ $seen == *" hit=$hit_want "* ]] ||
      { error "the overlay, step $name: a mouse-down there has to hit the $hit_want window: ${seen:-nothing seen}"; bad=1 }
    top_want=own
    if [[ $name == (lower|back) ]]; then top_want=lower; fi
    [[ $seen == *" top=$top_want "* ]] ||
      { error "the overlay, step $name: the $top_want window has to be on top there: ${seen:-nothing seen}"; bad=1 }
    if (( colored )) && [[ $seen != *" pixel=$pixel_want "* ]]; then
      error "the overlay, step $name: the color has to be the $pixel_want window's: $seen"; bad=1
    fi
    clicks_want='own=0 lower=1'
    if [[ $hit_want == own ]]; then clicks_want='own=1 lower=0'; fi
    if (( clicked )) && [[ $clicks != $clicks_want ]]; then
      error "the overlay, step $name: clicks $clicks, not $clicks_want"; bad=1
    fi
  done
  part overlay | grep -E ' policy=[12] front=0 ' >/dev/null ||
    { error "the overlay: showing it gave its process a Dock tile or made it active"; bad=1 }
  for name in overlay back; do
    [[ $(part $name) == *' level='<3->' '* ]] ||
      { error "the overlay, step $name: it doesn't float while a Wine process is frontmost"; bad=1 }
  done
  part native | grep -F 'overlay: native: front=finder own=below level=0' >/dev/null ||
    { error "the overlay: it has to be at level 0 below a Mac window while Finder is frontmost"; bad=1 }
  part transparent-off | grep -F ' policy=0 ' >/dev/null ||
    { error "the overlay: its process has no Dock tile once the window takes clicks"; bad=1 }
  return $bad
}

# jdrly/gw2-on-mac#422: fullscreen.exe's popup covering the monitor (GW2's Windowed Fullscreen)
# and, since #435, the same window borderless and maximized (GW2's Fullscreen as I take it), then
# made see-through with UpdateLayeredWindow, then three maximized windows that must not qualify,
# with the nativefs channel on, with NativeFullscreen set for it and unset. Set, the log has to have
# the driver's "on" line, a facts line with qualifies=1 for the window in each of GW2's two modes and
# one with qualifies=0 once it is see-through, and for each of the other three one with qualifies=0
# while it is shown and maximized that names its reason, and none with qualifies=1; unset, no
# NATIVEFS line. fullscreen.exe itself checks the rects: windowed where it asked, and maximized
# where it was in the Space once the see-through window has left it. I check that both runs end at
# the same rects. The Mac driver and the Dock, which owns Spaces, have to run, as they do on
# GitHub's runner since #160's test. The driver enters only while fullscreen.exe is the active
# application, which nothing makes a Wine process there, so native/activate sends it the activate
# Apple event first. When that brings it to the front, the set run's log has to have two "enter",
# two "entered", one "exit reason=windowed", one "exit reason=other" and two "exited" lines too. When
# it doesn't, I warn, and those lines are a check on my Mac. The frontmost application after activate is
# printed.
# jdrly/gw2-on-mac#548: WINE_MACDRV_FAKE_HOUSING gives this machine's screen a camera housing of 59
# points. Both runs have it and check that it moves nothing without MonitorBelowHousing. Then a third
# prefix gets that option in one run (prepare), and the next one there (housing) checks the
# monitor, its modes and its work area. Both runs have the app's compatdb rule
# emulate_modeset=false: Mach9's own is true, and with it win32u answers mode sets without the
# driver and puts the monitor back at 0 (docs/gw2/adr/0029). The Space on the runner still covers the
# whole screen, so the window isn't at the monitor's rect in it. A window that sets that rect again
# has to be out of the Space with it both times: in front, the log has to have two "enter", two
# "entered", two "fight", two "exit reason=fight" and two "exited" lines. That the game stays in the
# Space of a Mac with a housing is a check on such a Mac.
# docs/gw2/adr/0026: a fourth prefix, with the same rule, has a game at a mode of its own lose the focus
# to Finder and get it back (givenback). fullscreen.exe checks its rect, its WM_SIZE and what the driver
# said in between. In front, the log has to have one way in and one out, for windowed.
# The same ADR: in two more prefixes, one of them with RetinaMode=y, a game starts in the background and sets
# a smaller mode, which waits for its activation (latent). fullscreen.exe checks that its window stays at the
# monitor's rect before and after, and in front the log has to have the same one way in and out.

# background_reason <log>: why activate couldn't bring fullscreen.exe to the front, or nothing
background_reason() {
  sed -nE 's/^gw2 test fullscreen: activate: ((still in the background|the system refused).*)$/\1/p' "$1"
}

# spaces <log> <what the warning leaves to my Mac> <count and line>...: once the process came to the
# front or the driver entered at all, each line that many times. The warning is only for the runner
# keeping it in the background or refusing the Apple event.
spaces() {
  local log=$1 left=$2 want line why
  integer n bad=0
  shift 2
  if grep -F -e 'gw2 test fullscreen: activate: frontmost' -e 'NATIVEFS: enter screen=' "$log" >/dev/null; then
    for want in "$@"; do
      line=${want#* }
      n=$(grep -cF "$line" "$log" || true)
      (( n == ${want%% *} )) || { error "${log:t:r}: $n \"$line\" lines, not ${want%% *}"; bad=1 }
    done
  elif why=$(background_reason "$log") && [[ -n $why ]]; then
    print -r -- "::warning::${log:t:r}: fullscreen.exe didn't come to the front here (${why//$'\n'/ }), so $left is a check on my Mac" | summary
  else
    error "${log:t:r}: activate didn't run or failed: $(grep -F 'gw2 test fullscreen: activate' "$log" | tr '\n' ' ')"
    bad=1
  fi
  return $bad
}

# fullscreen_run <mode> <prefix>: one run, in <work>/fullscreen-<mode>.log without its \r
fullscreen_run() {
  local mode=$1 prefix=$2 front pid
  integer rc=0
  GW2_TEST_NATIVEFS=$mode GW2_TEST_NATIVEFS_LOG=$prefix/fullscreen.log GW2_TEST_ACTIVATE=$work/activate \
    GW2_TEST_WINEDEBUG=-all,warn+nativefs WINE_MACDRV_FAKE_HOUSING=59 \
    "$run" "$wine" "$prefix" "$exes/fullscreen.exe" >"$work/fullscreen-$mode.txt" 2>&1 &
  pid=$!
  if [[ $mode == (on|off) ]]; then
    # which application is frontmost once activate has run in step 1
    for _ in {1..600}; do
      if grep -F 'activate exited with' "$prefix/fullscreen.log" >/dev/null 2>&1; then break; fi
      kill -0 $pid 2>/dev/null || break
      sleep 0.1
    done
    front=$(lsappinfo info -only name "$(lsappinfo front 2>/dev/null)" 2>/dev/null || true)
    front="frontmost after activate: ${front:-unknown}"
  fi
  wait $pid || rc=$?
  tr -d '\r' <"$prefix/fullscreen.log" >"$work/fullscreen-$mode.log" || true
  {
    print "### fullscreen.exe, $mode"
    print '```'
    cat "$work/fullscreen-$mode.txt"
    if [[ -n ${front:-} ]]; then print -r -- "$front"; fi
    grep -E 'gw2 test fullscreen:|NATIVEFS:' "$work/fullscreen-$mode.log" || true
    print '```'
  } | summary
  (( rc == 0 )) || error "fullscreen.exe failed with $mode"
  return $rc
}

fullscreen() {
  local log=$work/fullscreen-on.log w n want name on off facts mode why
  integer bad=0
  pgrep -x Dock >/dev/null ||
    { error "no Dock runs here, and the Spaces fullscreen.exe needs are the Dock's"; return 1 }
  build_activate
  fullscreen_run on "$work/fullscreen-on" || bad=1
  fullscreen_run off "$work/fullscreen-off" || bad=1
  (( bad == 0 )) || return 1

  grep -F 'NATIVEFS: on (' "$log" >/dev/null || { error "NativeFullscreen set: no \"NATIVEFS: on (\" line"; bad=1 }
  spaces "$log" "its enter and exit" '2 NATIVEFS: enter screen=' '2 NATIVEFS: entered content=' \
    '1 NATIVEFS: exit reason=windowed' '1 NATIVEFS: exit reason=other' '2 NATIVEFS: exited frame=' || bad=1
  # #435: which windows qualified, from the facts lines, whether or not the process came to the front
  hwnd() { sed -n "s/^gw2 test fullscreen: $1,.*, hwnd \(0x[0-9a-f]*\)\$/\1/p" "$log" | sed -n 1p }
  w=$(hwnd 'step 1')
  if [[ -z $w ]]; then
    error "no handle for step 1's window"; bad=1
  else
    grep -E "NATIVEFS: facts hwnd=$w qualifies=1 .* maximized=0 " "$log" >/dev/null ||
      { error "GW2's Windowed Fullscreen, a popup covering the monitor: no facts line with qualifies=1"; bad=1 }
    grep -E "NATIVEFS: facts hwnd=$w qualifies=1 .* maximized=1 " "$log" >/dev/null ||
      { error "GW2's Fullscreen, the borderless window maximized: no facts line with qualifies=1"; bad=1 }
    grep -E "NATIVEFS: facts hwnd=$w qualifies=0 .* shown=1 .* maximized=1 seethrough=1 " "$log" >/dev/null ||
      { error "step 4, the maximized window made see-through: no facts line with qualifies=0"; bad=1 }
  fi
  # each must-not window shown and maximized, with its reason: a title bar, no screen, see-through
  for name facts in 'step 7a' 'seethrough=0 borderless=0 ' \
    'step 7b' 'seethrough=0 borderless=1 screen=0 .* offscreens=1 ' \
    'step 7c' 'seethrough=1 borderless=1 screen=[1-9]'; do
    n=$(hwnd "$name")
    if [[ -z $n ]]; then
      error "no handle for $name's window"; bad=1
    elif grep -E "NATIVEFS: facts hwnd=$n qualifies=1 " "$log" >/dev/null; then
      error "$name's window qualified: $(grep -F "$name," "$log")"; bad=1
    elif ! grep -E "NATIVEFS: facts hwnd=$n qualifies=0 .* shown=1 .* maximized=1 $facts" "$log" >/dev/null; then
      error "$name's window has no facts line shown, maximized and with $facts"; bad=1
    fi
  done
  if grep -F 'NATIVEFS:' "$work/fullscreen-off.log"; then
    error "NativeFullscreen unset: the driver printed NATIVEFS lines"
    bad=1
  fi
  on=$(grep -E 'gw2 test fullscreen: (windowed|windowed again|maximized) rect' "$log" || true)
  off=$(grep -E 'gw2 test fullscreen: (windowed|windowed again|maximized) rect' "$work/fullscreen-off.log" || true)
  if [[ -z $on || $on != "$off" ]]; then
    error "the rects differ: set \"${on:-none}\", unset \"${off:-none}\""
    bad=1
  fi

  # #548: the monitor below a housing, and the window that insists on its rect
  export WINE_COMPATDB_FILE=$work/fullscreen.rules
  print 'exe=*;emulate_modeset=false' >"$WINE_COMPATDB_FILE"
  fullscreen_run prepare "$work/fullscreen-housing" || return 1
  fullscreen_run housing "$work/fullscreen-housing" || return 1
  spaces "$work/fullscreen-housing.log" "its way out of the Space (#548)" '2 NATIVEFS: enter screen=' \
    '2 NATIVEFS: entered content=' '2 NATIVEFS: fight' '2 NATIVEFS: exit reason=fight' '2 NATIVEFS: exited frame=' || bad=1

  # the user's display mode, given back while the application is inactive
  fullscreen_run givenback "$work/fullscreen-givenback" || return 1
  if grep -F 'gw2 test fullscreen: no smaller mode here' "$work/fullscreen-givenback.log" >/dev/null; then
    print "::warning::fullscreen-givenback: no smaller mode here, so a mode given back is a check on my Mac" | summary
  else
    spaces "$work/fullscreen-givenback.log" "a mode given back" '1 NATIVEFS: enter screen=' \
      '1 NATIVEFS: entered content=' '1 NATIVEFS: exit reason=' '1 NATIVEFS: exit reason=windowed' \
      '1 NATIVEFS: exited frame=' || bad=1
  fi

  # a display mode set while the application is inactive
  for mode in latent-retina latent; do
    if [[ $mode == latent-retina ]]; then
      fullscreen_run prepare-retina "$work/fullscreen-$mode" || { bad=1; continue }
    fi
    fullscreen_run $mode "$work/fullscreen-$mode" || { bad=1; continue }
    if why=$(grep -oE -m 1 'no smaller mode here|not in the background' "$work/fullscreen-$mode.log"); then
      print "::warning::fullscreen-$mode: $why, so a mode set in the background is a check on my Mac" | summary
    else
      spaces "$work/fullscreen-$mode.log" "a mode set in the background" '1 NATIVEFS: enter screen=' \
        '1 NATIVEFS: entered content=' '1 NATIVEFS: exit reason=' '1 NATIVEFS: exit reason=windowed' \
        '1 NATIVEFS: exited frame=' || bad=1
    fi
  done
  return $bad
}

step frames frames
# jdrly/gw2-on-mac#422: the native fullscreen decision, dlls/winemac.drv/nativefs.h, and seven broken
# stubs of it that have to fail
step nativefs "$native/nativefs.zsh" "$work/nativefs"
# athei/wine picks: Stage Manager fullscreen level and covering-window display-change guards (plus Mach9 0.9.2 clip/minimize regression checks)
step mouse_clip "$native/mouse_clip.zsh" "$work/mouse-clip"
# jdrly/gw2-on-mac#559: set_app_icon() cut out of window.c, and the Cocoa side
# (dlls/winemac.drv/app_icon_file.h) with AppKit. It leaves app_icon.icns for app_icon above
step app_icon-native "$native/app_icon.zsh" "$work/app-icon"
# jdrly/gw2-on-mac#564: transformProcessToForeground: cut out of cocoa_app.m, with stand-ins for NSApp
# and LaunchServices, and once on this machine's LaunchServices. It leaves "Guild Wars 2.app"
step app_identity-native "$native/app_identity.zsh" "$work/app-identity"

step window window
if ! grep -F 'gw2 test window: the Mac driver started' "$work/window.txt" >/dev/null; then
  error "the Mac driver doesn't start here, and the other tests need it"
  exit 1
fi
# none of these five asks for the front, and each run has a prefix of its own
side app_icon app_icon
side app_identity app_identity
side steam_overlay steam_overlay
side physical_keyboard physical_keyboard
side layered layered
collect || true
# alone, all four: the overlay needs its place on the screen, and the others have to be the active application
step overlay overlay
step mouse mouse
step look look
step fullscreen fullscreen

(( failed == 0 ))
