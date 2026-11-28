# Third-Party Notices (HypnoMix Studio Engine)

This file records third-party software bundled into the HypnoMix Studio engine add-on,
their pinned upstream revisions, licences, and statically linked dependencies.

## sfizz (SFZ sample player LV2)

- **Name:** sfizz
- **Upstream:** https://github.com/sfztools/sfizz
- **Submodule path:** `third_party/sfizz`
- **Pinned release tag:** PENDING (awaiting owner approval to fetch submodule)
- **Pinned commit ID:** PENDING (awaiting owner approval to fetch submodule)
- **Licence:** PENDING (to be verified from the pinned tag's `LICENSE` file once fetched)
- **Statically linked libraries (pulled in by sfizz CMake):** PENDING (to be enumerated from the pinned tag's `CMakeLists.txt` and nested submodules once fetched)
- **Licence verification:** Before every build, `hypnomix/build_sfizz.sh` runs `hypnomix/check_sfizz_licences.py` over `third_party/sfizz` to check all licence files, licence headers, and Faust-derived DSP files against the permissive allow-list (`MIT`, `BSD-2-Clause`, `BSD-3-Clause`, `ISC`, `Zlib`, `BSL-1.0`, `Apache-2.0`, `CC0-1.0`, `Unlicense`, `Public-Domain`). Any non-permissive or unreadable licence stops the build for owner review.
- **Bundled sample libraries:** None. HypnoMix Studio ships no SFZ files or sample libraries; users point sfizz at their own SFZ folders.
