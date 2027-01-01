#!/bin/zsh
# gw2 (jdrly/gw2-on-mac#40, #57, #61, #387, #501, #715): build dlls/ntdll/ntdll.so, dlls/winemac.drv/winemac.so,
# dlls/win32u/win32u.so and the ARM64X dlls/mmdevapi/aarch64-windows/mmdevapi.dll,
# dlls/d3dx9_43/aarch64-windows/d3dx9_43.dll (docs/gw2/adr/0036),
# dlls/dwrite/aarch64-windows/dwrite.dll (docs/gw2/adr/0043) and
# dlls/kernel32/aarch64-windows/kernel32.dll (docs/gw2/adr/0045) the way Mach9 0.9.0's CI built the
# engine's (athei/mach9 at v0.9.0: bin/build-wine.sh, bin/lib/profile.sh, .github/workflows/release.yml),
# and, when it is named, my own gw2steamclient.dll and .so (docs/gw2/adr/0037), which the engine lacks.
#
#   wine.zsh prepare <commit>    check $SRC out at <commit> and give it its Wine release tag
#   wine.zsh checkout <commit>   move $SRC to another commit
#   wine.zsh configure           configure a tree in $BUILD for $SRC
#   wine.zsh build [<file>...]   build ntdll, winemac (with the win32u.so it links against), mmdevapi,
#                                d3dx9, dwrite and kernel32 in $BUILD, or only those named
#                                (jdrly/gw2-on-mac#569), and check ntdll.so's version string. steamclient only when named, since
#                                the engine's commit has no such module. Uses ccache via PATH wrapper
#                                symlinks when ccache is on PATH unless WINE_NO_CCACHE=1.
#                                CCACHE_BASEDIR rewrites source paths relative to $BUILD
#                                (../../src/..., matching Mach9's ccache build), so a
#                                WINE_NO_CCACHE=1 build keeps absolute paths and differs in DWARF
#                                N_SO directories (and __FILE__ strings)
#
# $MINGW_DIR is llvm-mingw. $SRC is a clone of this repository with its whole history, as the workflow checks it out. $SRC
# and $BUILD are the engine's own paths (its debug map names them), since the paths reach the
# file. The configure arguments are Mach9's, except that GStreamer is off: Mach9 builds it itself,
# and nothing under dlls/ntdll/unix, dlls/winemac.drv or dlls/win32u reads what it sets. OpenGL and
# Vulkan are on without their libraries: of what they set, win32u.so needs only the names it loads
# EGL and Vulkan by (SONAME_LIBEGL, SONAME_LIBVULKAN), and FreeType's (SONAME_LIBFREETYPE). Mach9
# found the three in its Mesa build and Homebrew and then rewrote them in config.h to the bundle's
# paths (athei/mach9 at v0.9.0, bin/build-wine.sh: patch_sonames). Here configure's cache variables
# give it those paths, so it never links against the libraries, and configure below checks
# config.h for them. FreeType's headers are Homebrew's, as Mach9's were (2.15.0 in its release
# run). The baseline compare in .depot/workflows/gw2.yml decides whether that holds.
#
# On my own Mac (jdrly/gw2-on-mac#688) SRC, BUILD and MINGW_DIR can be any three folders, relative ones
# too. prepare moves the checkout and changes its git config, so SRC is a clone of its own there, not a
# worktree I work in:
#
#   export SRC=~/gw2-build/src BUILD=~/gw2-build/wine MINGW_DIR=~/gw2-build/llvm-mingw MACOSX_DEPLOYMENT_TARGET=27.0
#   wine.zsh prepare <commit> && wine.zsh configure && wine.zsh build d3dx9
#
# Other paths than the engine's reach the files' debug map, so such a build is for my tests and never
# for arm64-builds.
emulate -L zsh
setopt err_exit pipe_fail no_unset extended_glob

: ${SRC:=/Users/runner/work/mach9/mach9/src} ${BUILD:=/Users/runner/work/mach9/mach9/build/wine}
: ${MINGW_DIR:?the llvm-mingw directory}
# absolute, since configure and make run in $BUILD
SRC=${SRC:a} BUILD=${BUILD:a} MINGW_DIR=${MINGW_DIR:a}
[[ -f $SRC/configure ]] || { print -u2 "wine.zsh: no Wine source in $SRC, set SRC, BUILD and MINGW_DIR"; exit 1 }
brew=/opt/homebrew
# where the engine's unix modules find the libraries Mach9 bundles
bundled=@loader_path/../../external
# appended, as Mach9 does: llvm-mingw's unprefixed clang mustn't replace Apple's
path+=("$MINGW_DIR/bin")

prepare() {
  local commit=$1 version
  git -C "$SRC" checkout --quiet --detach "$commit"
  # The fork has no Wine release tags, so git describe would find none: Mach9's CI fetches the tag
  # of the release the source is based on from Wine's mirror the same way.
  version=$(sed -n 's/^Wine version //p' "$SRC/VERSION")
  if ! git -C "$SRC" show-ref --verify --quiet "refs/tags/wine-${version}"; then
    git -C "$SRC" fetch --quiet --no-tags https://github.com/wine-mirror/wine \
      "refs/tags/wine-${version}:refs/tags/wine-${version}"
  fi
  # The engine's string has 11 digits of the commit (wine-12.0-rc3-185-g5f1357d9069). git picks the
  # length from the repository's object count, which isn't the same in my fork as in athei's.
  git -C "$SRC" config core.abbrev 11
  git -C "$SRC" describe HEAD
}

checkout() {
  git -C "$SRC" checkout --quiet --detach "$1"
  git -C "$SRC" describe HEAD
}

configure() {
  local args=(
    --enable-archs=arm64ec,aarch64,i386
    --with-coreaudio --with-freetype --with-gnutls --without-gstreamer --with-mingw --with-opencl
    --with-opengl --with-sdl --with-vulkan
    --without-alsa --without-capi --without-cups --without-dbus --without-ffmpeg --without-fontconfig
    --without-gettext --without-gphoto --without-gssapi --without-hwloc --without-inotify --without-krb5
    --without-netapi --without-oss --without-pcap --without-pcsclite --without-pulse --without-sane
    --without-udev --without-usb --without-v4l2 --without-va --without-wayland --without-x
    --without-xcomposite --without-xcursor --without-xfixes --without-xinerama --without-xinput
    --without-xinput2 --without-xrandr --without-xrender --without-xshape --without-xshm
    --without-xxf86vm
    CC="clang -arch arm64" --host=aarch64-apple-darwin --disable-tests
    BISON="$brew/opt/bison/bin/bison" PKG_CONFIG_PATH="$brew/lib/pkgconfig"
    CPPFLAGS="-I$brew/include" LDFLAGS="-L$brew/lib"
    # the names Mach9's config.h ends up with (WINE_CHECK_SONAME takes a cached value as found)
    ac_cv_lib_soname_EGL=$bundled/libEGL.1.dylib
    ac_cv_lib_soname_freetype=$bundled/libfreetype.6.dylib
    ac_cv_lib_soname_vulkan=$bundled/libvulkan.1.dylib
  )
  local def want found
  mkdir -p "$BUILD"
  cd "$BUILD"
  # -C: read and write config.cache here, configure's answers. The workflow puts an earlier run's
  # there for a run that doesn't publish (jdrly/gw2-on-mac#253); without one, configure asks everything.
  "$SRC/configure" -C "${args[@]}"
  for def want in SONAME_LIBEGL libEGL.1.dylib SONAME_LIBFREETYPE libfreetype.6.dylib SONAME_LIBVULKAN libvulkan.1.dylib; do
    found=$(sed -n "s/^#define $def //p" include/config.h)
    [[ $found == "\"$bundled/$want\"" ]] || { print -u2 "config.h: $def is ${found:-not defined}, not \"$bundled/$want\""; exit 1 }
    print "config.h: $def $found"
  done
}

# Put ccache ahead of PATH through a temporary directory of compiler symlinks (jdrly/gw2-on-mac#501)
# so Makefile compile commands, config.cache and compare.py's build_commands() stay unchanged.
# Falls back cleanly when ccache is absent or WINE_NO_CCACHE=1.
setup_ccache() {
  if [[ ${WINE_NO_CCACHE:-0} == 1 ]] || (( ! $+commands[ccache] )); then
    return 0
  fi
  local ccache_bin=${commands[ccache]} cc cc_ver sdk_ver mingw_ver
  export CCACHE_DIR="${CCACHE_DIR:-${GW2_ON_MAC_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/gw2-on-mac}/ccache}"
  export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-10G}"
  export CCACHE_BASEDIR="${CCACHE_BASEDIR:-${SRC:a}}"
  # Share hits across fresh local worktrees (DWARF DW_AT_comp_dir may then name the first
  # checkout's build directory locally; CI paths are fixed; override with CCACHE_NOHASHDIR=false).
  export CCACHE_NOHASHDIR="${CCACHE_NOHASHDIR:-true}"
  if [[ -z ${CCACHE_COMPILERCHECK:-} ]]; then
    # ccache's default mtime check sees Apple's /usr/bin/clang shim and llvm-mingw's wrapper
    # scripts, never the compilers behind them: hash the compiler, SDK and floor versions instead.
    cc_ver=$(/usr/bin/clang --version | sed -n 1p)
    sdk_ver=$(xcrun -sdk macosx --show-sdk-version)
    mingw_ver=$("$MINGW_DIR/bin/clang" --version | sed -n 1p)
    export CCACHE_COMPILERCHECK="string:cc=${cc_ver};sdk=${sdk_ver};floor=${MACOSX_DEPLOYMENT_TARGET:-};mingw=${LLVM_MINGW_VERSION:-}:${mingw_ver}"
  fi
  ccache_links=$(mktemp -d "${TMPDIR:-/tmp}/wine-ccache.XXXXXX")
  for cc in clang clang++ \
      aarch64-w64-mingw32-clang aarch64-w64-mingw32-gcc \
      arm64ec-w64-mingw32-clang arm64ec-w64-mingw32-gcc \
      i686-w64-mingw32-clang i686-w64-mingw32-gcc \
      x86_64-w64-mingw32-clang x86_64-w64-mingw32-gcc; do
    if (( $+commands[$cc] )); then
      ln -s "$ccache_bin" "$ccache_links/$cc"
    fi
  done
  path=("$ccache_links" $path)
  print -u2 "ccache: $CCACHE_DIR (max $CCACHE_MAXSIZE, base $CCACHE_BASEDIR)"
}

build() {
  local file=$BUILD/dlls/ntdll/ntdll.so commit=$(git -C "$SRC" rev-parse HEAD) version found hash lib
  local -a targets
  (( $# )) || set -- ntdll winemac mmdevapi d3dx9 dwrite kernel32
  for lib in "$@"; do
    case $lib in
      ntdll) targets+=(dlls/ntdll/ntdll.so) ;;
      winemac) targets+=(dlls/winemac.drv/winemac.so dlls/win32u/win32u.so) ;;
      mmdevapi) targets+=(dlls/mmdevapi/aarch64-windows/mmdevapi.dll) ;;
      d3dx9) targets+=(dlls/d3dx9_43/aarch64-windows/d3dx9_43.dll) ;;
      # the PE file alone: the engine's dwrite.so stays
      dwrite) targets+=(dlls/dwrite/aarch64-windows/dwrite.dll) ;;
      kernel32) targets+=(dlls/kernel32/aarch64-windows/kernel32.dll) ;;
      steamclient) targets+=(dlls/gw2steamclient/aarch64-windows/gw2steamclient.dll dlls/gw2steamclient/gw2steamclient.so) ;;
      *) print -u2 "wine.zsh: I don't build $lib"; exit 2 ;;
    esac
  done
  local ccache_links="" rc=0
  {
    setup_ccache
    make -C "$BUILD" -j"$(sysctl -n hw.ncpu)" $targets || rc=$?
  } always {
    if [[ -n $ccache_links ]]; then
      rm -rf "$ccache_links"
    fi
  }
  (( rc == 0 )) || return $rc
  # my PE files alone need no ntdll.so. Every unix module links it, so make builds it for winemac.so
  (( ${@[(I)ntdll|winemac]} )) || return 0
  # wine_build, from git describe (configure.ac's rule for dlls/ntdll/unix/version.c). It follows
  # a 16-byte table without a NUL, so strings prints the two as one.
  version=$(sed -n 's/^Wine version //p' "$SRC/VERSION")
  found=(${(f)"$(strings -a "$file" | grep -oE 'wine-[0-9]+\.[0-9]+(-rc[0-9]+)?-[0-9]+-g[0-9a-f]+' | sort -u || true)"})
  hash=${found[1]:-}
  hash=${hash##*-g}
  if (( ${#found} == 1 )) && [[ $found[1] == wine-$version-<->-g[0-9a-f]## && ${#hash} -ge 7 && $commit == $hash* ]]; then
    print "ntdll.so says $found[1], for $commit"
  else
    print -u2 "ntdll.so says ${found:-no version}, not wine-$version-<n>-g<commit> for $commit"
    exit 1
  fi
}

case ${1:-}:$# in
  prepare:2 | checkout:2 | configure:1 | build:<1->) "$@" ;;
  *) print -u2 "usage: wine.zsh prepare <commit> | checkout <commit> | configure | build [ntdll] [winemac] [mmdevapi] [d3dx9] [dwrite] [kernel32] [steamclient]"; exit 2 ;;
esac
