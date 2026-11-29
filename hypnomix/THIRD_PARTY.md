# Third-Party Components

Third-party open-source components bundled in the Hypnomix engine kit.

## Dragonfly Reverb

- **Version / tag:** `3.2.10`
- **Commit:** `772cb2a7e6244aef7cd68188392ef6924a479dcc`
- **Source URL:** https://github.com/michaelwillis/dragonfly-reverb
- **License:** GNU General Public License v3.0 (GPL-3.0)
- **Bundled artefacts:** Headless LV2 DSP-only bundles (`DragonflyHallReverb.lv2`, `DragonflyRoomReverb.lv2`, `DragonflyPlateReverb.lv2`, `DragonflyEarlyReflections.lv2`), built from source by `hypnomix/build_dragonfly.sh` with no UI binary and no other plug-in formats.
- **Shipped licence file:** `<kit>/lib/LV2/DRAGONFLY-LICENSE.txt` (includes the full GPL-3.0 text, the DPF ISC licence, and the source offer).
- **Source offer:** Complete corresponding source code for the bundled Dragonfly Reverb binaries is available at https://github.com/michaelwillis/dragonfly-reverb (tag `3.2.10`, commit `772cb2a7e6244aef7cd68188392ef6924a479dcc`) and upon written request for at least three years in accordance with GPL-3.0 Section 6.

### DISTRHO Plugin Framework (DPF)

Used as a git submodule by Dragonfly Reverb (`dpf/`, commit `dc6557a3c935ae4bb68f89d8bc698a805fff788e`, https://github.com/DISTRHO/DPF).

- **License:** ISC License

```
Copyright (C) 2012-2022 Filipe Coelho <falktx@falktx.com>

Permission to use, copy, modify, and/or distribute this software for any purpose with
or without fee is hereby granted, provided that the above copyright notice and this
permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD
TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN
NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER
IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```
