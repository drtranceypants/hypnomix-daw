# Source before ./waf: Homebrew build environment for Hypnomix (Ardour fork) on macOS.
B=$(brew --prefix)
PKG_CONFIG_PATH="$B/lib/pkgconfig"
for f in libsigc++@2 glibmm@2.66 cairomm@1.14 pangomm@2.46 libxml2 libarchive; do
  PKG_CONFIG_PATH="$PKG_CONFIG_PATH:$(brew --prefix $f)/lib/pkgconfig"
done
export PKG_CONFIG_PATH
export CPPFLAGS="-I$B/include" LDFLAGS="-L$B/lib"
# Homebrew's glib turns on GCC symbol aliases in the bundled GTK (ydk/ytk); clang on macOS has none.
# Keg-only libarchive: some targets include file_archive.h without its pkg-config flags.
X="-DDISABLE_VISIBILITY -I$(brew --prefix libarchive)/include"
export CFLAGS="$X" CXXFLAGS="$X" LINKFLAGS="-L$(brew --prefix libarchive)/lib"
