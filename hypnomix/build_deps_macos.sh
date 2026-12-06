#!/usr/bin/env bash
# Build the HypnoMix Studio engine's third-party library stack from source for one macOS architecture and
# minimum macOS version, into a private prefix the engine build then links against.
#
# Why: Homebrew bottles are built for the macOS they run on (minos 26 on a macOS 26 builder), so a kit linked
# against Homebrew only starts on that macOS or later. Every library here is built with
# -mmacosx-version-min=$MIN_MACOS, and new-API use without an availability check is an error
# (-Werror=unguarded-availability-new), so a configure test cannot quietly pick a function the minimum macOS lacks.
#
# Usage:
#   hypnomix/build_deps_macos.sh [--arch arm64|x86_64] [--min-macos 13.0] [--prefix DIR] [--work DIR]
#                                [--jobs N] [--only NAME[,NAME]] [--list]
#
# Defaults: --arch $(uname -m), --min-macos 13.0, --prefix /Users/Shared/hypnomix-deps/<arch>-<min>,
#           --work <prefix>-work, --jobs half the cores.
# The prefix sits outside the builder's home folder on purpose: some libraries keep their install paths
# (fontconfig, gettext), and the engine add-on refuses a kit that names /Users/<someone>/.
#
# Build tools come from the host: Xcode command line tools, cmake and pkg-config (Homebrew is fine for these,
# they are never linked), python3 (meson + ninja are installed into a venv under --work). Downloads are checked
# against hypnomix/deps-macos.lock (SHA-256); a tarball missing from the lock is refused unless
# HYPNOMIX_DEPS_TRUST_NEW=1, which records its hash there.
#
# Each package leaves a stamp in <prefix>/.stamps, so a rerun only builds what is missing. The script finishes by
# checking that every Mach-O in the prefix has minos <= the minimum (hypnomix/check_minos.py).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LOCK="$REPO_ROOT/hypnomix/deps-macos.lock"
ARCH="$(uname -m)"
MIN_MACOS="13.0"
PREFIX=""
WORK=""
JOBS=$(( $(sysctl -n hw.ncpu 2>/dev/null || echo 4) / 2 ))
[ "$JOBS" -ge 1 ] || JOBS=1
ONLY=""
LIST=0

while [ $# -gt 0 ]; do
  case "$1" in
    --arch)      ARCH="$2"; shift 2 ;;
    --min-macos) MIN_MACOS="$2"; shift 2 ;;
    --prefix)    PREFIX="$2"; shift 2 ;;
    --work)      WORK="$2"; shift 2 ;;
    --jobs)      JOBS="$2"; shift 2 ;;
    --only)      ONLY=",$2,"; shift 2 ;;
    --list)      LIST=1; shift ;;
    -h|--help)   sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Unknown option: $1" >&2; exit 2 ;;
  esac
done
case "$ARCH" in arm64|x86_64) ;; *) echo "--arch must be arm64 or x86_64" >&2; exit 2 ;; esac
PREFIX="${PREFIX:-/Users/Shared/hypnomix-deps/$ARCH-$MIN_MACOS}"
WORK="${WORK:-$PREFIX-work}"
case "$PREFIX" in
  /Users/Shared/*|/opt/*|/usr/local/*|/tmp/*|/private/tmp/*) ;;
  /Users/*) echo "WARNING: prefix $PREFIX is inside a home folder; the kit check will refuse its paths" >&2 ;;
esac

# --- package table: name|version|url|kind -------------------------------------------------------------------
PACKAGES=(
  "expat|2.6.2|https://github.com/libexpat/libexpat/releases/download/R_2_6_2/expat-2.6.2.tar.xz|autotools"
  "gettext|0.22.5|https://ftp.gnu.org/gnu/gettext/gettext-0.22.5.tar.xz|gettext"
  "libffi|3.5.2|https://github.com/libffi/libffi/releases/download/v3.5.2/libffi-3.5.2.tar.gz|autotools"
  "pcre2|10.44|https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.44/pcre2-10.44.tar.bz2|autotools"
  "glib|2.80.5|https://download.gnome.org/sources/glib/2.80/glib-2.80.5.tar.xz|meson"
  "libsigcxx|2.12.1|https://download.gnome.org/sources/libsigc++/2.12/libsigc++-2.12.1.tar.xz|meson"
  "glibmm|2.66.7|https://download.gnome.org/sources/glibmm/2.66/glibmm-2.66.7.tar.xz|meson"
  "libpng|1.6.43|https://download.sourceforge.net/libpng/libpng-1.6.43.tar.xz|autotools"
  "freetype|2.13.2|https://download.savannah.gnu.org/releases/freetype/freetype-2.13.2.tar.xz|autotools"
  "fontconfig|2.15.0|https://www.freedesktop.org/software/fontconfig/release/fontconfig-2.15.0.tar.xz|autotools"
  "pixman|0.43.4|https://www.cairographics.org/releases/pixman-0.43.4.tar.gz|meson"
  "cairo|1.18.0|https://www.cairographics.org/releases/cairo-1.18.0.tar.xz|meson"
  "cairomm|1.14.5|https://www.cairographics.org/releases/cairomm-1.14.5.tar.xz|meson"
  "fribidi|1.0.15|https://github.com/fribidi/fribidi/releases/download/v1.0.15/fribidi-1.0.15.tar.xz|meson"
  "harfbuzz|8.5.0|https://github.com/harfbuzz/harfbuzz/releases/download/8.5.0/harfbuzz-8.5.0.tar.xz|meson"
  "pango|1.52.2|https://download.gnome.org/sources/pango/1.52/pango-1.52.2.tar.xz|meson"
  "pangomm|2.46.4|https://download.gnome.org/sources/pangomm/2.46/pangomm-2.46.4.tar.xz|meson"
  "libxml2|2.12.9|https://download.gnome.org/sources/libxml2/2.12/libxml2-2.12.9.tar.xz|autotools"
  "xz|5.6.2|https://github.com/tukaani-project/xz/releases/download/v5.6.2/xz-5.6.2.tar.xz|autotools"
  "libarchive|3.7.4|https://github.com/libarchive/libarchive/releases/download/v3.7.4/libarchive-3.7.4.tar.xz|autotools"
  "libjpeg-turbo|3.0.3|https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.0.3/libjpeg-turbo-3.0.3.tar.gz|cmake"
  "libogg|1.3.5|https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.xz|autotools"
  "libvorbis|1.3.7|https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz|autotools"
  "flac|1.4.3|https://downloads.xiph.org/releases/flac/flac-1.4.3.tar.xz|autotools"
  "opus|1.5.2|https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz|autotools"
  "mpg123|1.32.6|https://www.mpg123.de/download/mpg123-1.32.6.tar.bz2|autotools"
  "lame|3.100|https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz|autotools"
  "libsndfile|1.2.2|https://github.com/libsndfile/libsndfile/releases/download/1.2.2/libsndfile-1.2.2.tar.xz|autotools"
  "libsamplerate|0.2.2|https://github.com/libsndfile/libsamplerate/releases/download/0.2.2/libsamplerate-0.2.2.tar.xz|autotools"
  "fftw|3.3.10|https://www.fftw.org/fftw-3.3.10.tar.gz|autotools"
  "waf|2.1.4|https://waf.io/waf-2.1.4|file"
  "aubio|0.4.9|https://aubio.org/pub/aubio-0.4.9.tar.bz2|waf"
  "rubberband|3.3.0|https://breakfastquay.com/files/releases/rubberband-3.3.0.tar.bz2|meson"
  "vamp-plugin-sdk|2.10.0|https://github.com/vamp-plugins/vamp-plugin-sdk/archive/refs/tags/vamp-plugin-sdk-v2.10.tar.gz|autotools"
  "taglib|1.13.1|https://taglib.org/releases/taglib-1.13.1.tar.gz|cmake"
  "liblo|0.32|https://downloads.sourceforge.net/project/liblo/liblo/0.32/liblo-0.32.tar.gz|autotools"
  "libusb|1.0.27|https://github.com/libusb/libusb/releases/download/v1.0.27/libusb-1.0.27.tar.bz2|autotools"
  "libwebsockets|4.3.3|https://github.com/warmcat/libwebsockets/archive/refs/tags/v4.3.3.tar.gz|cmake"
  "lv2|1.18.10|https://lv2plug.in/spec/lv2-1.18.10.tar.xz|meson"
  "zix|0.4.2|https://download.drobilla.net/zix-0.4.2.tar.xz|meson"
  "serd|0.32.2|https://download.drobilla.net/serd-0.32.2.tar.xz|meson"
  "sord|0.16.16|https://download.drobilla.net/sord-0.16.16.tar.xz|meson"
  "sratom|0.6.16|https://download.drobilla.net/sratom-0.6.16.tar.xz|meson"
  "lilv|0.24.24|https://download.drobilla.net/lilv-0.24.24.tar.xz|meson"
  "boost-headers|1.86.0|https://archives.boost.io/release/1.86.0/source/boost_1_86_0.tar.bz2|headers"
)

if [ "$LIST" -eq 1 ]; then
  printf '%s\n' "${PACKAGES[@]}" | cut -d'|' -f1,2 | tr '|' ' '
  exit 0
fi

mkdir -p "$PREFIX" "$WORK/src" "$WORK/build" "$PREFIX/.stamps"
touch "$LOCK"

# --- environment ------------------------------------------------------------------------------------------
TOOLS="$WORK/tools-bin"
mkdir -p "$TOOLS"
for t in cmake pkg-config; do
  p="$(command -v "$t" || true)"
  [ -z "$p" ] && [ -x "/opt/homebrew/bin/$t" ] && p="/opt/homebrew/bin/$t"
  [ -z "$p" ] && [ -x "/usr/local/bin/$t" ] && p="/usr/local/bin/$t"
  [ -n "$p" ] || { echo "ERROR: $t is required (brew install $t)" >&2; exit 1; }
  ln -sfn "$p" "$TOOLS/$t"
done
HOST_PY="$(command -v python3)"
VENV="$WORK/venv"
if [ ! -x "$VENV/bin/meson" ]; then
  "$HOST_PY" -m venv "$VENV"
  "$VENV/bin/pip" install -q --disable-pip-version-check "meson==1.5.2" "ninja==1.11.1.1" packaging
fi

# Only the prefix, the venv, the tool links and the system: no Homebrew/MacPorts headers or libraries.
export PATH="$PREFIX/bin:$VENV/bin:$TOOLS:/usr/bin:/bin:/usr/sbin:/sbin"
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig:$PREFIX/share/pkgconfig"
unset PKG_CONFIG_PATH CPATH LIBRARY_PATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH DYLD_LIBRARY_PATH
export MACOSX_DEPLOYMENT_TARGET="$MIN_MACOS"
export SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"
export CC="${CC:-clang}" CXX="${CXX:-clang++}"
AVAIL="-Werror=unguarded-availability-new -Werror=unguarded-availability"
BASE="-arch $ARCH -mmacosx-version-min=$MIN_MACOS"
export CPPFLAGS="-I$PREFIX/include"
export CFLAGS="$BASE -O2 $AVAIL"
export CXXFLAGS="$BASE -O2 $AVAIL"
export OBJCFLAGS="$CFLAGS"
export LDFLAGS="$BASE -L$PREFIX/lib -Wl,-headerpad_max_install_names"
HOST_TRIPLE="$([ "$ARCH" = arm64 ] && echo aarch64-apple-darwin || echo x86_64-apple-darwin)"

# zlib, bzip2, libcurl and libiconv come from macOS itself (the SDK), which ships no .pc files; libpng, freetype, cairo and others name
# zlib in theirs, so describe the system copies to pkg-config (nothing is copied: -lz, -lbz2, -lcurl and -liconv link to /usr/lib).
mkdir -p "$PREFIX/lib/pkgconfig"
ZVER="$(sed -n 's/^#define ZLIB_VERSION "\([0-9.]*\).*/\1/p' "$SDKROOT/usr/include/zlib.h" | head -1)"
printf 'Name: zlib\nDescription: zlib from the macOS SDK\nVersion: %s\nLibs: -lz\nCflags:\n' "${ZVER:-1.2.12}" \
  > "$PREFIX/lib/pkgconfig/zlib.pc"
printf 'Name: bzip2\nDescription: bzip2 from the macOS SDK\nVersion: 1.0.8\nLibs: -lbz2\nCflags:\n' \
  > "$PREFIX/lib/pkgconfig/bzip2.pc"
CVER="$(sed -n 's/^#define LIBCURL_VERSION "\([0-9.]*\).*/\1/p' "$SDKROOT/usr/include/curl/curlver.h" | head -1)"
printf 'Name: libcurl\nDescription: libcurl from the macOS SDK\nVersion: %s\nLibs: -lcurl\nCflags:\n' "${CVER:-7.88.1}" \
  > "$PREFIX/lib/pkgconfig/libcurl.pc"
printf 'Name: iconv\nDescription: libiconv from the macOS SDK\nVersion: 1.11\nLibs: -liconv\nCflags:\n' \
  > "$PREFIX/lib/pkgconfig/iconv.pc"

MESON_CROSS=()
if [ "$ARCH" != "$(uname -m)" ]; then
  # Building for the other Mac architecture: tell meson so it does not run test programs it cannot exec.
  cat > "$WORK/meson-cross.ini" <<EOF
[host_machine]
system = 'darwin'
cpu_family = '$([ "$ARCH" = arm64 ] && echo aarch64 || echo x86_64)'
cpu = '$ARCH'
endian = 'little'
[binaries]
c = 'clang'
cpp = 'clang++'
objc = 'clang'
objcpp = 'clang++'
pkg-config = '$TOOLS/pkg-config'
EOF
  MESON_CROSS=(--cross-file "$WORK/meson-cross.ini")
fi
CONFIGURE_HOST=()
[ "$ARCH" != "$(uname -m)" ] && CONFIGURE_HOST=(--host="$HOST_TRIPLE")

log() { printf '\n==> %s\n' "$*"; }

# --- download + verify -------------------------------------------------------------------------------------
fetch() {   # name version url -> path of the downloaded file
  local name="$1" ver="$2" url="$3" file="$WORK/src/$(basename "$3")"
  [ "$name" = "libwebsockets" ] && file="$WORK/src/libwebsockets-$ver.tar.gz"
  if [ ! -s "$file" ]; then
    if ! curl -fsSL --retry 3 -o "$file.part" "$url"; then
      echo "ERROR: could not download $name $ver from $url" >&2
      rm -f "$file.part"
      kill -TERM $$   # fetch runs in a command substitution: stop the whole build, not just the subshell
      exit 1
    fi
    mv "$file.part" "$file"
  fi
  local sum want
  sum="$(shasum -a 256 "$file" | cut -d' ' -f1)"
  want="$(awk -v k="$name-$ver" '$1==k {print $2}' "$LOCK")"
  if [ -z "$want" ]; then
    if [ "${HYPNOMIX_DEPS_TRUST_NEW:-0}" = "1" ]; then
      echo "$name-$ver $sum" >> "$LOCK"
      echo "    recorded $name-$ver $sum in $(basename "$LOCK")" >&2
    else
      echo "ERROR: $name-$ver is not in $LOCK (rerun with HYPNOMIX_DEPS_TRUST_NEW=1 to record it)" >&2
      exit 1
    fi
  elif [ "$want" != "$sum" ]; then
    echo "ERROR: $file has SHA-256 $sum, expected $want" >&2
    exit 1
  fi
  printf '%s' "$file"
}

unpack() {  # archive -> fresh source dir
  local archive="$1" dir="$WORK/build/$2"
  rm -rf "$dir"
  mkdir -p "$dir"
  tar -xf "$archive" -C "$dir" --strip-components 1
  printf '%s' "$dir"
}

# Keep only -D options this package's meson knows (an unknown option is a hard error in meson), and fit
# enabled/disabled vs true/false to the option's declared type (packages move options between the two).
meson_opts() {
  local src="$1"; shift
  python3 - "$src" "$@" <<'PY'
import re, sys, pathlib
src = pathlib.Path(sys.argv[1])
text = "".join(p.read_text() for p in (src / "meson_options.txt", src / "meson.options") if p.exists())
types = {m.group(1): m.group(2) for m in re.finditer(
    r"option\(\s*'([^']+)'\s*,[^)]*?type\s*:\s*'([a-z]+)'", text, re.S)}
for o in sys.argv[2:]:
    key, _, val = o[2:].partition("=")
    t = types.get(key)
    if t is None:
        continue
    if t == "boolean" and val in ("enabled", "disabled"):
        val = "true" if val == "enabled" else "false"
    elif t == "feature" and val in ("true", "false"):
        val = "enabled" if val == "true" else "disabled"
    print(f"-D{key}={val}")
PY
}

do_meson() {  # src [-Dopts...]
  local src="$1"; shift
  local opts=()
  while IFS= read -r line; do [ -n "$line" ] && opts+=("$line"); done < <(meson_opts "$src" "$@")
  (cd "$src" && meson setup _b --prefix="$PREFIX" --libdir=lib --buildtype=release \
      --wrap-mode=nodownload -Ddefault_library=shared ${MESON_CROSS[@]+"${MESON_CROSS[@]}"} \
      -Dc_args="$CFLAGS $CPPFLAGS" -Dcpp_args="$CXXFLAGS $CPPFLAGS" \
      -Dc_link_args="$LDFLAGS" -Dcpp_link_args="$LDFLAGS" \
      ${opts[@]+"${opts[@]}"} \
    && meson compile -C _b -j "$JOBS" && meson install -C _b)
}

do_configure() {  # src [configure args...]
  local src="$1"; shift
  (cd "$src" && ./configure --prefix="$PREFIX" --disable-dependency-tracking --enable-shared --disable-static \
      ${CONFIGURE_HOST[@]+"${CONFIGURE_HOST[@]}"} "$@" && make -j "$JOBS" && make install)
}

do_cmake() {  # src [cmake args...]
  local src="$1"; shift
  cmake -S "$src" -B "$src/_b" -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_INSTALL_NAME_DIR="$PREFIX/lib" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$ARCH" -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN_MACOS" \
    -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_FIND_FRAMEWORK=LAST \
    -DCMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local;/opt/local" \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_SHARED_LIBS=ON -G "Unix Makefiles" "$@"
  cmake --build "$src/_b" -j "$JOBS"
  cmake --install "$src/_b"
}

# --- per-package recipes ----------------------------------------------------------------------------------
build_one() {
  local name="$1" ver="$2" url="$3" kind="$4"
  local archive src
  archive="$(fetch "$name" "$ver" "$url")"
  if [ "$kind" = "file" ]; then
    install -m 0755 "$archive" "$WORK/$(basename "$url")"
    return 0
  fi
  src="$(unpack "$archive" "$name-$ver")"
  case "$name" in
    expat)        do_configure "$src" --without-docbook --without-examples --without-tests ;;
    gettext)      (cd "$src/gettext-runtime" && ./configure --prefix="$PREFIX" --disable-dependency-tracking \
                     --enable-shared --disable-static --disable-java --disable-csharp --disable-libasprintf \
                     --without-emacs --with-included-gettext ${CONFIGURE_HOST[@]+"${CONFIGURE_HOST[@]}"} \
                     && make -j "$JOBS" -C intl && make -C intl install) ;;
    libffi)       do_configure "$src" --disable-docs ;;
    pcre2)        do_configure "$src" --disable-jit --enable-pcre2-8 --disable-pcre2-16 --disable-pcre2-32 ;;
    glib)         do_meson "$src" -Dtests=false -Dinstalled_tests=false -Dintrospection=disabled \
                    -Ddocumentation=false -Dman-pages=disabled -Ddtrace=disabled -Dsystemtap=disabled \
                    -Dsysprof=disabled -Dlibmount=disabled -Dselinux=disabled -Dnls=disabled \
                    -Dglib_debug=disabled -Dbsymbolic_functions=false -Doss_fuzz=disabled -Dlibelf=disabled ;;
    libsigcxx)    do_meson "$src" -Dbuild-examples=false -Dbuild-documentation=false -Dbuild-tests=false \
                    -Dvalidation=false ;;
    glibmm)       do_meson "$src" -Dbuild-examples=false -Dbuild-documentation=false ;;
    libpng)       do_configure "$src" --without-binconfigs ;;
    freetype)     do_configure "$src" --without-harfbuzz --without-brotli --without-bzip2 --with-png=yes \
                    --with-zlib=yes ;;
    fontconfig)   do_configure "$src" --disable-docs --disable-cache-build --disable-iconv \
                    --with-expat="$PREFIX" ;;
    pixman)       do_meson "$src" -Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled \
                    -Da64-neon=disabled -Dopenmp=disabled ;;
    cairo)        do_meson "$src" -Dxlib=disabled -Dxcb=disabled -Dxlib-xcb=disabled -Dquartz=enabled \
                    -Dfreetype=enabled -Dfontconfig=enabled -Dpng=enabled -Dzlib=enabled -Dglib=enabled \
                    -Dtests=disabled -Dspectre=disabled -Dsymbol-lookup=disabled -Dgtk2-utils=disabled \
                    -Dlzo=disabled -Dgtk_doc=false -Dtee=disabled -Ddwrite=disabled ;;
    cairomm)      do_meson "$src" -Dbuild-examples=false -Dbuild-documentation=false -Dbuild-tests=false \
                    -Dboost-shared=false ;;
    fribidi)      do_meson "$src" -Ddocs=false -Dtests=false -Dbin=false ;;
    harfbuzz)     do_meson "$src" -Dcoretext=enabled -Dfreetype=enabled -Dglib=enabled -Dgobject=disabled \
                    -Dcairo=disabled -Dicu=disabled -Dgraphite2=disabled -Dgraphite=disabled -Dtests=disabled \
                    -Ddocs=disabled -Dintrospection=disabled -Dutilities=disabled -Dchafa=disabled \
                    -Dbenchmark=disabled ;;
    pango)        do_meson "$src" -Dintrospection=disabled -Dfontconfig=enabled -Dfreetype=enabled \
                    -Dcairo=enabled -Dlibthai=disabled -Dxft=disabled -Dbuild-testsuite=false \
                    -Dbuild-examples=false -Ddocumentation=false -Dman-pages=false -Dsysprof=disabled ;;
    pangomm)      do_meson "$src" -Dbuild-documentation=false ;;
    libxml2)      do_configure "$src" --without-python --without-lzma --without-icu --with-zlib --without-readline \
                    --without-http --without-ftp --without-debug ;;
    xz)           do_configure "$src" --disable-xz --disable-xzdec --disable-lzmadec --disable-lzmainfo \
                    --disable-lzma-links --disable-scripts --disable-doc --disable-nls ;;
    libarchive)   do_configure "$src" --without-lz4 --without-zstd --without-openssl --without-xml2 \
                    --without-expat --without-nettle --without-mbedtls --without-cng --without-lzo2 \
                    --without-libb2 --disable-bsdtar --disable-bsdcpio --disable-bsdcat --disable-bsdunzip \
                    --with-lzma --with-zlib --with-bz2lib ;;
    libjpeg-turbo) simd=ON
                  [ "$ARCH" = x86_64 ] && ! command -v nasm >/dev/null && simd=OFF   # x86 SIMD needs nasm
                  do_cmake "$src" -DWITH_JPEG8=ON -DENABLE_STATIC=OFF -DWITH_TURBOJPEG=OFF -DWITH_SIMD=$simd ;;
    libogg)       do_configure "$src" ;;
    libvorbis)    sed -i '' 's/ -force_cpusubtype_ALL//g' "$src/configure"
                  do_configure "$src" --disable-docs --disable-examples --disable-oggtest ;;
    flac)         do_configure "$src" --disable-cpplibs --disable-programs --disable-examples \
                    --disable-doxygen-docs --disable-xmms-plugin --disable-oggtest --disable-thorough-tests ;;
    opus)         do_configure "$src" --disable-doc --disable-extra-programs ;;
    mpg123)       do_configure "$src" --with-default-audio=dummy --with-audio=dummy --disable-modules \
                    --disable-components --enable-libmpg123 ;;
    lame)         sed -i '' '/lame_init_old/d' "$src/include/libmp3lame.sym"
                  do_configure "$src" --disable-frontend --disable-gtktest --disable-debug ;;
    libsndfile)   do_configure "$src" --enable-external-libs --enable-mpeg --disable-sqlite --disable-alsa \
                    --disable-full-suite ;;
    libsamplerate) do_configure "$src" --disable-fftw --disable-sndfile ;;
    fftw)         do_configure "$src" --enable-float --enable-threads --disable-fortran --disable-doc \
                    $([ "$ARCH" = arm64 ] && echo --enable-neon || echo "--enable-sse2 --enable-avx") ;;
    aubio)        # waf from the lock (aubio's own waf predates current Python); Accelerate instead of fftw/ffmpeg,
                  # matching the Intel kit.
                  [ -s "$WORK/waf-2.1.4" ] || build_one waf 2.1.4 https://waf.io/waf-2.1.4 file
                  rm -rf "$src/waflib" "$src"/.waf*; cp "$WORK/waf-2.1.4" "$src/waf"
                  (cd "$src" && python3 ./waf configure --prefix="$PREFIX" --libdir="$PREFIX/lib" \
                     --disable-avcodec --disable-jack --disable-sndfile --disable-samplerate --disable-fftw3 \
                     --disable-fftw3f --enable-accelerate --disable-docs --disable-tests \
                     && python3 ./waf build --notests -j "$JOBS" && python3 ./waf install --notests)
                  install_name_tool -id "$PREFIX/lib/libaubio.5.dylib" "$PREFIX/lib/libaubio.5.dylib" ;;
    vamp-plugin-sdk) # Only the two SDK libraries (its example host needs more and its install target insists on it),
                  # installed by hand under macOS names, with the headers and the three .pc files.
                  (cd "$src" && ./configure --prefix="$PREFIX" --disable-programs \
                     ${CONFIGURE_HOST[@]+"${CONFIGURE_HOST[@]}"} && make -j "$JOBS" sdk)
                  mkdir -p "$PREFIX/include" "$PREFIX/lib/pkgconfig"
                  for d in vamp vamp-sdk vamp-hostsdk; do
                    rm -rf "${PREFIX:?}/include/$d" && cp -R "$src/$d" "$PREFIX/include/$d"
                    sed "s,%PREFIX%,$PREFIX," "$src/pkgconfig/$d.pc.in" > "$PREFIX/lib/pkgconfig/$d.pc"
                  done
                  sed -i '' 's/ -ldl//' "$PREFIX/lib/pkgconfig/vamp-hostsdk.pc"
                  for l in libvamp-sdk libvamp-hostsdk; do
                    install -m 0755 "$src/$l.so" "$PREFIX/lib/$l.dylib"
                    install_name_tool -id "$PREFIX/lib/$l.dylib" "$PREFIX/lib/$l.dylib"
                  done
                  test -f "$PREFIX/lib/pkgconfig/vamp-sdk.pc" ;;
    rubberband)   do_meson "$src" -Dfft=vdsp -Dresampler=builtin -Djni=disabled -Dladspa=disabled \
                    -Dlv2=disabled -Dvamp=disabled -Dcmdline=disabled -Dtests=disabled ;;
    taglib)       do_cmake "$src" -DWITH_ZLIB=ON -DBUILD_TESTING=OFF -DBUILD_EXAMPLES=OFF -DBUILD_BINDINGS=OFF ;;
    liblo)        do_configure "$src" --disable-tests --disable-network-tests --disable-tools --disable-examples \
                    --disable-doc ;;
    libusb)       do_configure "$src" --disable-examples-build --disable-tests-build ;;
    libwebsockets) do_cmake "$src" -DLWS_WITH_SSL=OFF -DLWS_WITH_SHARED=ON -DLWS_WITH_STATIC=OFF \
                    -DLWS_WITHOUT_TESTAPPS=ON -DLWS_WITHOUT_TEST_SERVER=ON -DLWS_WITHOUT_TEST_CLIENT=ON \
                    -DLWS_WITH_MINIMAL_EXAMPLES=OFF -DLWS_WITH_LIBUV=OFF -DLWS_WITH_LIBEV=OFF \
                    -DLWS_WITH_LIBEVENT=OFF -DLWS_WITH_GLIB=OFF -DLWS_IPV6=ON -DDISABLE_WERROR=ON ;;
    lv2)          do_meson "$src" -Ddocs=disabled -Dtests=disabled -Dplugins=disabled -Dlint=disabled \
                    -Donline_docs=false -Dold_headers=true ;;
    zix)          do_meson "$src" -Ddocs=disabled -Dtests=disabled -Dbenchmarks=disabled -Dtests_cpp=disabled ;;
    serd|sord|sratom|lilv)
                  do_meson "$src" -Ddocs=disabled -Dtests=disabled -Dtools=disabled -Dman=disabled \
                    -Dhtml=disabled -Dsinglehtml=disabled -Dbindings_py=disabled -Dbindings_cpp=disabled \
                    -Ddynmanifest=disabled ;;
    boost-headers) rm -rf "$PREFIX/include/boost" && cp -R "$src/boost" "$PREFIX/include/boost" ;;
    *) echo "ERROR: no recipe for $name" >&2; exit 1 ;;
  esac
}

START=$(date +%s)
for entry in "${PACKAGES[@]}"; do
  IFS='|' read -r name ver url kind <<<"$entry"
  if [ -n "$ONLY" ] && [[ "$ONLY" != *",$name,"* ]]; then continue; fi
  stamp="$PREFIX/.stamps/$name-$ver"
  if [ -f "$stamp" ] && [ -z "$ONLY" ]; then continue; fi
  t0=$(date +%s)
  log "$name $ver ($kind) for $ARCH, macOS $MIN_MACOS+"
  build_one "$name" "$ver" "$url" "$kind"
  touch "$stamp"
  rm -rf "$WORK/build/$name-$ver"
  echo "    $name done in $(( $(date +%s) - t0 ))s"
done

# libtool archives name absolute build paths and confuse later links; nothing needs them.
find "$PREFIX/lib" -name '*.la' -delete 2>/dev/null || true

log "Checking every Mach-O in $PREFIX for minos <= $MIN_MACOS and arch $ARCH"
python3 "$REPO_ROOT/hypnomix/check_minos.py" --max-minos "$MIN_MACOS" --arch "$ARCH" "$PREFIX/lib" "$PREFIX/bin"
echo "Dependency stack ready in $PREFIX ($(( $(date +%s) - START ))s)"
