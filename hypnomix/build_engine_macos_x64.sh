#!/usr/bin/env bash
# Build and package the standalone x86_64 (Intel) macOS HypnomixEngine kit.
#
# Kept for the Intel CI workflow and old instructions: the recipe is hypnomix/build_engine_macos.sh, run with
# --arch x86_64 --min-macos 11.0 (the Intel MacPorts stack is built for macOS 11.0, which is within the
# macOS 13+ requirement). Every option of build_engine_macos.sh is accepted; later --arch/--min-macos win.
#
#   hypnomix/build_engine_macos_x64.sh [OPTIONS]      (see hypnomix/build_engine_macos.sh --help)
set -euo pipefail
exec "$(cd "$(dirname "$0")" && pwd)/build_engine_macos.sh" --arch x86_64 --min-macos 11.0 "$@"
