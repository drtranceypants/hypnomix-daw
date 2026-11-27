# HypnoMix Studio Engine

The audio engine behind **HypnoMix Studio**, the built-in DAW mode of [HypnoMix](https://github.com/drtranceypants/hypnomix).

## Built on Ardour (GNU GPL)

This repository is a fork of [Ardour](https://ardour.org/) 9.9, licensed under the **GNU General Public License, version 2 or later** (see [COPYING](COPYING), including the Ardour developers' plugin clarification). It is not made or supported by the Ardour project.

For upstream Ardour documentation and development resources, see https://ardour.org/ and https://ardour.org/development.html.

## How it relates to HypnoMix

[HypnoMix](https://github.com/drtranceypants/hypnomix) (MIT licence) is a separate application with two setups:

- **HypnoMix Standalone** works beside a DAW you already use.
- **HypnoMix Studio** runs this engine underneath the HypnoMix web UI as a headless process (`hypnomix-engine`), driven over localhost MCP HTTP (`hypnomix/engine/README.md`).

HypnoMix itself holds none of this GPL code. What this fork adds on top of Ardour 9.9 includes `hypnomix-engine`, additional MCP tools (warp maps, takes and comping, sidechains and group tracks, meters and track bounce, cues and A/B playlists, MPE tracks and MIDI input monitor), the `hx` LV2 plug-ins, CoreAudio fixes (default output, start timeout, sample-rate recovery), sample-exact bounces in new sessions, and the self-contained engine kit scripts under `hypnomix/`.

## Prebuilt engine archives

Prebuilt engine archives (`HypnoMix-engine-<version>-<platform>.tar.gz`) are published on the HypnoMix app repository's releases page:

- https://github.com/drtranceypants/hypnomix/releases

From inside HypnoMix, choose **HypnoMix Studio** in Setup (or run `hypnomix engine install`) to download and verify the archive against its SHA-256 fingerprint before unpacking.

## Building from source (macOS, Apple silicon)

Build from a full git clone (not a GitHub source tarball; `waf` reads the revision from git tags, see `README-GITHUB.txt`).

Prerequisites: Python 3, Boost headers at `/opt/homebrew/include`, Ardour's macOS build dependencies, and the Homebrew packages configured in `hypnomix/env.sh` (`libsigc++@2`, `glibmm@2.66`, `cairomm@1.14`, `pangomm@2.46`, `libxml2`, `libarchive`).

To build the self-contained engine kit from a clean commit:

```bash
hypnomix/build_kit.sh [SOURCE_COMMIT]
```

`hypnomix/build_kit.sh` checks for a clean working tree, maps the checkout path to `/hypnomix-daw` (`-ffile-prefix-map`), sources `hypnomix/env.sh`, writes `libs/ardour/revision.cc`, and runs:

```bash
source hypnomix/env.sh
python3 ./waf configure --program-name=Hypnomix --boost-include=/opt/homebrew/include --with-backends=coreaudio --no-phone-home --optimize
python3 ./waf -j"$(sysctl -n hw.ncpu)"
(cd tools/osx_packaging && ./osx_build --hypnomix --nodmg)
```

This leaves the self-contained kit in `tools/osx_packaging/HypnomixEngine` with `COPYING`, `SOURCE.txt`, and `VERSION` at its top.

To run the fork's test suite against the build tree:

```bash
hypnomix/tests/run_all.sh
```

To pack the kit into a release archive, run `packaging/mac/build_engine_archive.sh KIT` from the [HypnoMix](https://github.com/drtranceypants/hypnomix) repository. For engine CLI options and architecture notes, see [`hypnomix/engine/README.md`](hypnomix/engine/README.md) and [`hypnomix/PLAN.md`](hypnomix/PLAN.md).

## Known limits

- **Apple-silicon Macs only (`mac-arm64`).** There is no engine build for Intel Macs or Windows yet.
- **Not notarised.** Binaries in the engine kit are ad-hoc signed; Developer ID signing and Apple notarisation have not been done yet.
- **Not yet tried in real hardware sessions:** playback through a real audio interface, recording from a hardware input, and MPE with real MPE controllers (MPE has passed automated tests only).
