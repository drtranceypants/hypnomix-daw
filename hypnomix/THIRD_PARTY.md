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
- **Statically linked libraries and third-party components pulled in by the headless LV2 build (`SFIZZ_USE_SNDFILE=OFF`):**
  - `abseil-cpp` (`library/external/abseil-cpp/LICENSE`): `Apache-2.0`
  - `atomic_queue` (`library/external/atomic_queue/LICENSE`): `MIT`
  - `cephes` (`library/external/cephes/LICENSE.txt`): `BSD-3-Clause`
  - `cxxopts` (`library/external/cxxopts/LICENSE`): `MIT`
  - `filesystem` (`library/external/filesystem/LICENSE`): `MIT`
  - `fmidi` (`library/external/fmidi/LICENSE.md`): `BSL-1.0`
  - `jsl` (`library/external/jsl/LICENSE.md`): `BSL-1.0`
  - `simde` (`library/external/simde/COPYING`): `MIT`
  - `st_audiofile` (`library/external/st_audiofile/LICENSE.md`): `BSD-2-Clause`
    - `dr_libs` (`library/external/st_audiofile/thirdparty/dr_libs/LICENSE`): `MIT-0` / `Public-Domain`
    - `libaiff` (`library/external/st_audiofile/thirdparty/libaiff/LICENSE`): `MIT`
    - `stb_vorbis` (`library/external/st_audiofile/thirdparty/stb_vorbis/LICENSE`): `MIT` / `Public-Domain`
    - `wavpack` (`library/external/st_audiofile/thirdparty/wavpack/COPYING`, `license.txt`): `BSD-3-Clause` (unused `xmms/` GPL-2.0 subdir is not built)
  - `threadpool` (`library/external/threadpool/ThreadPool.h`): `Zlib`
  - `cpuid` & `platform` (`library/src/external/cpuid/LICENSE.rst`, `platform/LICENSE.rst`): `BSD-3-Clause`
  - `hiir` (`library/src/external/hiir/license.txt`): `WTFPL` v2 (owner-approved)
  - `kiss_fft` (`library/src/external/kiss_fft/COPYING`): `BSD-2-Clause`
  - `pugixml` (`library/src/external/pugixml/LICENSE.md`): `MIT`
  - `spline` (`library/src/external/spline/LICENSE`): `BSD-3-Clause`
  - `tunings` (`library/src/external/tunings/LICENSE.md`): `MIT`
  - `rbj_filters.dsp` (`library/src/sfizz/dsp/filters/rbj_filters.dsp`): `LGPL-2.1` with GRAME FAUST special exception (owner-approved)
- **Licence verification:** Before every build, `hypnomix/build_sfizz.sh` runs `hypnomix/check_sfizz_licences.py` over `third_party/sfizz-ui` with the owner-approved exceptions (`LGPL-2.1`, `WTFPL`) and unused exclusions (`wavpack/xmms`, `VST_SDK`). Any other non-permissive or unreadable licence stops the build.
- **Bundled sample libraries:** None. HypnoMix Studio ships no SFZ files or sample libraries; users point sfizz at their own SFZ folders.
