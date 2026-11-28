#!/usr/bin/env python3
"""Audio I/O routing and monitoring MCP tools in the engine (Dummy backend).

  io_engine_test.py [--engine hypnomix/engine/engine-dev] [--port 5134] [--scratch DIR] [--keep]

Checks:
  hardware     io_list_hardware lists input and output hardware ports
  from_inputs  tracks_from_inputs creates 4 mono tracks wired 1:1 to 4 inputs in one undo step
  connections  track_get_io, track_disconnect_input, track_connect_input round-trip
  monitoring   track_set_monitoring (input, disk, auto) appears in track_get_info
  bus_output   a bus routed to a hardware output pair and restored via route_set_output_auto
  undo         session_undo removes the tracks_from_inputs batch in one step
  reopen       save + reload keeps audio input/output connections and monitoring mode

Exit status: number of failed checks. No audio device.
"""
import argparse, os, shutil, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402

NAME = "Demo"


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        print("   " + ("ok    " if cond else "FAIL  ") + what + (("  [" + str(detail)[:400] + "]") if detail else ""),
              flush=True)
        return cond


def route_ids(eng):
    tl = eng.call("tracks_list", {"includeHidden": True})
    items = tl.get("tracks", tl)
    return [r["id"] for r in items]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5134)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-io-test-")
    os.makedirs(scratch, exist_ok=True)
    sess_dir = os.path.join(scratch, NAME)
    if os.path.exists(sess_dir):
        shutil.rmtree(sess_dir)

    c = Checks()
    eng = Engine(args.engine, args.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", sess_dir, NAME])

        # 1. Hardware ports
        hw_in = eng.call("io_list_hardware", {"direction": "input"})
        hw_out = eng.call("io_list_hardware", {"direction": "output"})
        in_ports = hw_in.get("ports", [])
        out_ports = hw_out.get("ports", [])
        c.ok(len(in_ports) >= 2, "io_list_hardware input returns ports", f"count={len(in_ports)}")
        c.ok(len(out_ports) >= 2, "io_list_hardware output returns ports", f"count={len(out_ports)}")
        if in_ports:
            p0 = in_ports[0]
            c.ok("port" in p0 and "pretty_name" in p0 and "channel" in p0, "hardware port has port/pretty_name/channel", p0)

        # Pick 4 inputs (cycle if Dummy only exposes 2)
        four_ports = [in_ports[i % len(in_ports)]["port"] for i in range(4)]

        # 2. tracks_from_inputs for 4 inputs
        before_ids = set(route_ids(eng))
        res = eng.call("tracks_from_inputs", {"ports": four_ports, "mono": True, "name_prefix": "Rec"})
        tids = res.get("trackIds", [])
        c.ok(len(tids) == 4, "tracks_from_inputs created 4 tracks", f"tids={tids}")

        # Check 1:1 connections
        all_wired = True
        for i, tid in enumerate(tids):
            io = eng.call("track_get_io", {"track_id": tid})
            ins = io.get("inputs", [])
            if not (len(ins) == 1 and ins[0] == [four_ports[i]]):
                all_wired = False
        c.ok(all_wired, "each created track is connected 1:1 to its input")

        # 3. Disconnect and reconnect
        t0 = tids[0]
        eng.call("track_disconnect_input", {"track_id": t0, "channel": 0, "port": four_ports[0]})
        io_disc = eng.call("track_get_io", {"track_id": t0})
        c.ok(io_disc["inputs"][0] == [], "track_disconnect_input cleared channel 0", io_disc["inputs"])

        eng.call("track_connect_input", {"track_id": t0, "channel": 0, "port": four_ports[1], "exclusive": True})
        io_re = eng.call("track_get_io", {"track_id": t0})
        c.ok(io_re["inputs"][0] == [four_ports[1]], "track_connect_input reconnected channel 0", io_re["inputs"])

        # 4. Monitoring modes
        for mode in ("input", "disk", "auto"):
            eng.call("track_set_monitoring", {"track_id": t0, "mode": mode})
            info = eng.call("track_get_info", {"id": t0})
            c.ok(info.get("monitoring") == mode, f"track_set_monitoring -> {mode} appears in track_get_info", info.get("monitoring"))

        # 5. Undo removes the 4 tracks in one step
        eng.call("session_undo", {})
        after_undo_ids = set(route_ids(eng))
        c.ok(after_undo_ids == before_ids, "session_undo removes tracks_from_inputs in one step",
             f"before={len(before_ids)} after={len(after_undo_ids)}")

        # Recreate 2 tracks + 1 bus to test bus output routing and save/reopen
        res2 = eng.call("tracks_from_inputs", {"ports": four_ports[:2], "mono": True})
        keep_tids = res2.get("trackIds", [])
        eng.call("track_set_monitoring", {"track_id": keep_tids[0], "mode": "input"})

        eng.call("buses_add", {"type": "audio", "count": 1, "name": "Stream", "inputChannels": 2, "outputChannels": 2})
        tl_bus = eng.call("tracks_list", {"includeHidden": True})
        bus_id = [r["id"] for r in tl_bus.get("tracks", tl_bus) if r.get("name") == "Stream"][0]
        # Route bus outputs to hardware output pair
        eng.call("route_connect_output", {"route_id": bus_id, "channel": 0, "port": out_ports[0]["port"], "exclusive": True})
        eng.call("route_connect_output", {"route_id": bus_id, "channel": 1, "port": out_ports[1]["port"], "exclusive": True})
        bus_io = eng.call("track_get_io", {"track_id": bus_id})
        c.ok(bus_io["outputs"] == [[out_ports[0]["port"]], [out_ports[1]["port"]]],
             "bus routed to hardware output pair", bus_io["outputs"])

        # Master feeding the bus keeps its hardware output; the bus may not feed back into master
        master_id = [r["id"] for r in eng.call("tracks_list", {"includeHidden": True}).get("tracks", []) if r.get("name") == "Master"][0]
        bus_in0 = eng.call("track_get_io", {"track_id": bus_id})
        eng.call("route_connect_output", {"route_id": master_id, "channel": 0, "port": "hypnomix:Stream/audio_in 1"})
        m_io = eng.call("track_get_io", {"track_id": master_id})
        c.ok(len(m_io["outputs"][0]) == 2 and any(p.startswith("system:") for p in m_io["outputs"][0]),
             "master keeps its hardware output when also sent to the bus", m_io["outputs"][0])
        try:
            eng.call("route_connect_output", {"route_id": bus_id, "channel": 0, "port": "hypnomix:Master/audio_in 1"})
            looped = True
        except EngineError:
            looped = False
        c.ok(not looped, "bus to master is refused while master feeds the bus (feedback loop)")
        try:
            eng.call("route_set_output_auto", {"route_id": bus_id})
            looped = True
        except EngineError:
            looped = False
        c.ok(not looped, "route_set_output_auto refuses a feedback loop")
        eng.call("route_disconnect_output", {"route_id": master_id, "channel": 0, "port": "hypnomix:Stream/audio_in 1"})

        eng.call("route_connect_output", {"route_id": bus_id, "channel": 0, "port": "hypnomix:Master/audio_in 1"})
        try:
            eng.call("route_connect_output", {"route_id": master_id, "channel": 0, "port": "hypnomix:Stream/audio_in 1"})
            looped = True
        except EngineError:
            looped = False
        c.ok(not looped, "master to bus is refused while the bus feeds master (feedback loop)")
        eng.call("route_disconnect_output", {"route_id": bus_id, "channel": 0, "port": "hypnomix:Master/audio_in 1"})

        # A track input fed from master's output is refused while the track feeds master
        try:
            eng.call("track_connect_input", {"track_id": keep_tids[1], "channel": 0, "port": "hypnomix:Master/audio_out 1"})
            looped = True
        except EngineError:
            looped = False
        c.ok(not looped, "track input from master is refused while the track feeds master (feedback loop)")

        # Restore bus output to auto (master)
        auto_res = eng.call("route_set_output_auto", {"route_id": bus_id})
        outs = auto_res.get("outputs", [])
        c.ok(len(outs) == 2 and all(len(ch) == 1 and "Master/audio_in" in ch[0] for ch in outs),
             "route_set_output_auto restores bus output to Master", outs)

        # Route bus back to hardware output pair before save + reload
        eng.call("route_connect_output", {"route_id": bus_id, "channel": 0, "port": out_ports[0]["port"], "exclusive": True})
        eng.call("route_connect_output", {"route_id": bus_id, "channel": 1, "port": out_ports[1]["port"], "exclusive": True})
        # Stream setup: master to the bus on both channels, keeping master's hardware outputs
        m_hw = eng.call("track_get_io", {"track_id": master_id})["outputs"]
        eng.call("route_connect_output", {"route_id": master_id, "channel": 0, "port": "hypnomix:Stream/audio_in 1", "exclusive": False})
        eng.call("route_connect_output", {"route_id": master_id, "channel": 1, "port": "hypnomix:Stream/audio_in 2", "exclusive": False})
        m_stream = eng.call("track_get_io", {"track_id": master_id})["outputs"]
        c.ok(all(set(m_hw[i]) | {f"hypnomix:Stream/audio_in {i + 1}"} == set(m_stream[i]) for i in range(2)),
             "master feeds the bus on both channels and keeps its hardware outputs", m_stream)
        eng.call("session_save", {})
        eng.stop()

        # 6. Reload and verify persistence
        eng.start([sess_dir, NAME])
        re_t0_io = eng.call("track_get_io", {"track_id": keep_tids[0]})
        c.ok(re_t0_io["inputs"][0] == [four_ports[0]], "track input connection persists after reload", re_t0_io["inputs"])
        re_t0_info = eng.call("track_get_info", {"id": keep_tids[0]})
        c.ok(re_t0_info.get("monitoring") == "input", "track monitoring mode persists after reload", re_t0_info.get("monitoring"))
        re_bus_io = eng.call("track_get_io", {"track_id": bus_id})
        c.ok(re_bus_io["outputs"] == [[out_ports[0]["port"]], [out_ports[1]["port"]]],
             "bus hardware output pair persists after reload", re_bus_io["outputs"])
        re_m_io = eng.call("track_get_io", {"track_id": master_id})
        c.ok([sorted(ch) for ch in re_m_io["outputs"]] == [sorted(ch) for ch in m_stream], "master hardware outputs and bus feed persist after reload", re_m_io["outputs"])

    finally:
        if eng is not None:
            eng.stop()
        if not args.keep and args.scratch is None:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# io_engine_test: {c.n_ok} ok, {c.n_fail} failed", flush=True)
    return c.n_fail


if __name__ == "__main__":
    sys.exit(main())
