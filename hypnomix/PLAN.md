# Hypnomix DAW: the plan

Hypnomix becomes a DAW with the engineer built in, in two stages, on Ardour 9.9's engine (GPLv2+).
This tree is a fork of Ardour on branch `hypnomix`. "Ardour" is a trademark: everything a person sees says
Hypnomix (`--program-name=Hypnomix`), with credit to Ardour in About and the docs.

## Stage 1: the fork, with the first pass built in (now)

- Builds on macOS from Homebrew: `source hypnomix/env.sh`, then
  `./waf configure --program-name=Hypnomix --boost-include=/opt/homebrew/include --with-backends=coreaudio --no-phone-home --optimize`
  and `./waf -j10`. Run it from the tree with `gtk2_ardour/ardev`.
- **Hypnomix panel**: the first tab of the editor's sidebar (`gtk2_ardour/hypnomix_panel.cc`).
  Scan (saves first, after asking) → the findings list (selecting one moves the playhead there) → Approve / Skip /
  Undecide with a note → Apply approved writes ONE new snapshot beside the original and offers to open it.
  It runs `share/hypnomix/hypnomix-bridge.sh`, which runs the hypnomix CLI: the panel holds no audio logic, and
  hypnomix (MIT) stays a separate program.
- **MCP**: Ardour 9.9's MCP HTTP surface (`libs/surfaces/mcp_http`, Preferences → Control Surfaces → MCPHttp,
  `http://127.0.0.1:4820/mcp`) lets Claude or the app's Assistant drive transport, tracks, regions, plug-ins,
  sends and markers.
- **Warp maps, phase A** (branch `warp`, `hypnomix/WARP.md`): Live's warp markers on audio regions, rendered
  offline from the original take (`libs/ardour/region_warp.cc`), MCP `region_get_warp` / `region_set_warp` /
  `region_clear_warp`.

- **Devices**: Hypnomix Probe, Hypnomix Main, Hypnomix Bass Mono (Lua DSP) and the mastering-chain actions replace
  hypnomix's Max for Live devices: see `hypnomix/DEVICES.md` (what each replaces, and what is not covered yet).

Still to do in stage 1: an app bundle and icon (`tools/osx_packaging`), Hypnomix colours and splash, the About
credits, the MCPHttp surface on by default, and merging hypnomix's `review/ardour-write` (Ardour fixes) into main.

## Stage 2: one app, an Ableton-like interface with the Assistant built in

The hypnomix web app becomes the whole interface, and Ardour's engine runs underneath it with no GTK windows.

```
 Hypnomix.app ─ web UI (Arrangement, Session clips, Mixer, Devices, Browser, Assistant chat, Review)
      │  WebSocket / MCP over HTTP (localhost only)
 Ardour engine, headless (libardour: audio, plug-ins, sessions, export) + the mcp_http and websockets surfaces
      │
 hypnomix toolkit (scan, fix, ears, engineer) and the Assistant's model
```

- **Look and feel**: Ableton's working model (Arrangement and a clip grid, one device chain along the
  bottom, a browser on the left), done more calmly: one quiet palette, real type, no clutter, everything scaling.
- **The Assistant**: the chat panel is part of the window. It sees the session through MCP and acts through
  it, with the same rules as now: it asks before a change, and every change can be undone or goes into a new snapshot.
- **Order of work**: a transport bar and mixer on MCP first (no timeline), then the arrangement (waveforms from
  Ardour's peak files, regions, fades, automation), devices and plug-in windows, then clips. The GTK windows go
  once the web UI does all of it.
- **Engine**: `hypnomix-engine` (`hypnomix/engine/`, in the bundle as `Contents/MacOS/hypnomix-engine`):
  Ardour's engine with no GUI, MCP and WebSockets surfaces on, a READY/ERROR line protocol for the app's
  supervisor; tested by `hypnomix/tests/engine_smoke.sh` (Dummy backend). If MCP latency hurts meters
  and waveforms, add a small dedicated WebSocket surface for meters and the playhead.

## Two downloads

On the website's /download/ page and in Setup, people choose:

| download | for | contains |
|---|---|---|
| **Hypnomix** (full) | a DAW with the engineer and Assistant built in | the DAW (this fork) + the app + hypnomix |
| **Hypnomix Assistant** | people who keep their own DAW (Live, REAPER, Ardour) | today's app + hypnomix |

The Assistant installer can add the DAW later (Setup → Extras); the full one includes everything. Both use
the same updater and the same virus-scanned release process. The full download carries GPL source and a link to it.

## Known issues (2026-11-26)

- Warp: `warp_test.py` "bounce after clear is the original" failed once under load (correlation 0.33, lag 0) and
  passed 47/47 twice when run alone. Likely an export started right after `region_clear_warp` reading stale disk
  buffers: make the export wait for the butler to refill (or re-locate) after a playlist change.
- Before the fork is ever published: commit a8f9995d13 carries a 58 MB DMG (untracked since); purge it from
  history (git filter-repo) first. No home paths or paid product names in our own files (checked with hypnomix's
  `banned_in`); upstream Ardour lines are left as they are.
