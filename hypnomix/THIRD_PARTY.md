# Third-Party Notices (HypnoMix Studio Engine)

This file records third-party software bundled into the HypnoMix Studio engine add-on,
their pinned upstream revisions, licences, and statically linked dependencies.

## sfizz (SFZ sample player LV2)

- **Name:** sfizz / sfizz-ui
- **Upstream:** https://github.com/sfztools/sfizz-ui (wraps https://github.com/sfztools/sfizz in `library/`)
- **Submodule path:** `third_party/sfizz-ui` (with nested `library/` submodule)
- **Pinned release tag:** `1.2.3`
- **Pinned commit IDs:**
  - `third_party/sfizz-ui`: `6ef7b89b6e5aa914593c7f3ca19b859915c30337`
  - `third_party/sfizz-ui/library` (`sfztools/sfizz` `1.2.3`): `4e70dc0bef53b41f2853ed46e26f5911114c92d0`
- **Licences:**
  - `sfizz-ui` & `sfizz` core library: `BSD-2-Clause` (`third_party/sfizz-ui/LICENSE`, `library/LICENSE`)
  - LV2 plug-in wrapper (`plugins/lv2`): `ISC` (`plugins/lv2/LICENSE.md.in`, `plugins/lv2/vendor/lv2/...`)
- **Statically linked libraries and third-party components pulled in by the LV2 + LV2 UI build (`PLUGIN_LV2=ON`, `PLUGIN_LV2_UI=ON`, `SFIZZ_USE_SNDFILE=OFF`):**
  - `abseil-cpp` (`third_party/sfizz-ui/library/external/abseil-cpp/LICENSE`): `Apache-2.0`
  - `atomic_queue` (`third_party/sfizz-ui/library/external/atomic_queue/LICENSE`): `MIT`
  - `cephes` (`third_party/sfizz-ui/library/external/cephes/LICENSE.txt`): `BSD-3-Clause`
  - `cxxopts` (`third_party/sfizz-ui/library/external/cxxopts/LICENSE`): `MIT`
  - `filesystem` (`third_party/sfizz-ui/library/external/filesystem/LICENSE`): `MIT`
  - `fmidi` (`third_party/sfizz-ui/library/external/fmidi/LICENSE.md`): `BSL-1.0`
  - `jsl` (`third_party/sfizz-ui/library/external/jsl/LICENSE.md`): `BSL-1.0`
  - `simde` (`third_party/sfizz-ui/library/external/simde/COPYING`): `MIT`
  - `st_audiofile` (`third_party/sfizz-ui/library/external/st_audiofile/LICENSE.md`): `BSD-2-Clause`
    - `dr_libs` (`third_party/sfizz-ui/library/external/st_audiofile/thirdparty/dr_libs/LICENSE`): `MIT-0` / `Public-Domain`
    - `libaiff` (`third_party/sfizz-ui/library/external/st_audiofile/thirdparty/libaiff/LICENSE`): `MIT`
    - `stb_vorbis` (`third_party/sfizz-ui/library/external/st_audiofile/thirdparty/stb_vorbis/LICENSE`): `MIT` / `Public-Domain`
    - `wavpack` (`third_party/sfizz-ui/library/external/st_audiofile/thirdparty/wavpack/COPYING`, `third_party/sfizz-ui/library/external/st_audiofile/thirdparty/wavpack/license.txt`): `BSD-3-Clause`
  - `threadpool` (`third_party/sfizz-ui/library/external/threadpool/ThreadPool.h`): `Zlib`
  - `cpuid` & `platform` (`third_party/sfizz-ui/library/src/external/cpuid/LICENSE.rst`, `third_party/sfizz-ui/library/src/external/platform/LICENSE.rst`): `BSD-3-Clause`
  - `kiss_fft` (`third_party/sfizz-ui/library/src/external/kiss_fft/COPYING`): `BSD-2-Clause`
  - `pugixml` (`third_party/sfizz-ui/library/src/external/pugixml/LICENSE.md`): `MIT`
  - `spline` (`third_party/sfizz-ui/library/src/external/spline/LICENSE`): `BSD-3-Clause`
  - `tunings` (`third_party/sfizz-ui/library/src/external/tunings/LICENSE.md`): `MIT`
  - LV2 editor UI components (`plugins/editor/external/`):
    - `color-spaces` (`third_party/sfizz-ui/plugins/editor/external/color-spaces/LICENSE`): `MIT`
    - `stb_image` (`third_party/sfizz-ui/plugins/editor/external/stb_image/LICENSE`): `MIT`
    - `vstgui4` (`third_party/sfizz-ui/plugins/editor/external/vstgui4/LICENSE`): `BSD-3-Clause`
    - `miniz` (`third_party/sfizz-ui/plugins/editor/external/vstgui4/vstgui/uidescription/miniz/LICENSE`): `MIT`
    - `rapidjson` (`third_party/sfizz-ui/plugins/editor/external/vstgui4/vstgui/uidescription/rapidjson/license.txt`): `MIT`
- **Owner-approved named licence exceptions (2026-11-28):**
  - `rbj_filters.dsp` (`third_party/sfizz-ui/library/src/sfizz/dsp/filters/rbj_filters.dsp`): `LGPL-2.1` with GRAME FAUST special exception (see licence header in vendored file)
  - `hiir` (`third_party/sfizz-ui/library/src/external/hiir/license.txt`): `WTFPL` v2 (full licence text in vendored file)
  - `wavpack/xmms` (`third_party/sfizz-ui/library/external/st_audiofile/thirdparty/wavpack/xmms/COPYING`): `GPL-2.0` (unused XMMS plug-in directory, not compiled into `sfizz.lv2`; full licence text in vendored file)
- **Licence verification:** Before every build, `hypnomix/build_sfizz.sh` runs `hypnomix/check_sfizz_licences.py` over `third_party/sfizz-ui` (with the three owner-approved named exceptions built into `NAMED_EXCEPTIONS` and unused `plugins/vst/external/VST_SDK` excluded because `PLUGIN_VST3=OFF`). Any other non-permissive or unreadable licence stops the build.
- **Bundled sample libraries:** None. HypnoMix Studio ships no SFZ files or sample libraries; users point sfizz at their own SFZ folders.
