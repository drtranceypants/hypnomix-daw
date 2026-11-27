#!/bin/bash
# Build the HypnoMix Studio engine kit from this checkout, fit to publish:
#
#   hypnomix/build_kit.sh [SOURCE_COMMIT]
#
# It configures and builds with the checkout's path mapped to /hypnomix-daw (so no builder path is compiled in),
# runs tools/osx_packaging/osx_build --hypnomix --nodmg, and leaves the kit in tools/osx_packaging/HypnomixEngine
# with COPYING, SOURCE.txt and VERSION at its top. SOURCE_COMMIT is the commit SOURCE.txt names (default: HEAD);
# the version is hypnomix/ENGINE_VERSION. Needs the Homebrew packages hypnomix/env.sh lists and python3.
# Then: hypnomix/tests/run_all.sh, and in the hypnomix repository packaging/mac/build_engine_archive.sh KIT.
set -euo pipefail
cd "$(dirname "$0")/.."
TOP=$(pwd)
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
	echo "this checkout has uncommitted changes: a published kit must be built from a commit"; exit 1
fi
source hypnomix/env.sh
MAP="-ffile-prefix-map=$TOP=/hypnomix-daw"
export CFLAGS="$CFLAGS $MAP" CXXFLAGS="$CXXFLAGS $MAP"
export HYPNOMIX_ENGINE_VERSION="$(cat hypnomix/ENGINE_VERSION)"
export HYPNOMIX_SOURCE_COMMIT="${1:-$(git rev-parse HEAD)}"
# waf reads the revision from .git only when it is a folder; in a linked worktree write it here
printf '#include "ardour/revision.h"\nnamespace ARDOUR { const char* revision = "%s"; const char* date = "%s"; }\n' \
	"$(git describe --tags --always)" "$(git log -1 --format=%cs)" > libs/ardour/revision.cc
python3 ./waf configure --program-name=Hypnomix --boost-include=/opt/homebrew/include --with-backends=coreaudio --no-phone-home --optimize
python3 ./waf -j"$(sysctl -n hw.ncpu)"
(cd tools/osx_packaging && ./osx_build --hypnomix --nodmg)
echo "kit: $TOP/tools/osx_packaging/HypnomixEngine (engine $HYPNOMIX_ENGINE_VERSION, source commit $HYPNOMIX_SOURCE_COMMIT)"
