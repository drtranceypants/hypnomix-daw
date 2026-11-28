#!/usr/bin/env python3
"""Virtual keyboard over MCP (r22-eng-virtual-keys): midi_virtual_note, midi_virtual_panic, midi_virtual_route.

  virtual_keys_test.py [--engine hypnomix/engine/engine-dev] [--port 5144] [--scratch DIR] [--keep]

Checks: refusals for bad values; four notes sent with midi_virtual_note are recorded on an armed MIDI track with
the right pitch, velocity and order; panic and a closed client connection turn held notes off (the recorded notes
end); midi_virtual_route to a track that is not armed. Dummy backend, no audio or MIDI device.
"""
import argparse, http.client, json, os, shutil, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError, tracks  # noqa: E402


class Conn:
    """One keep-alive connection: the engine ties held notes to the connection that sent them."""
    def __init__(self, port):
        self.c, self.n = http.client.HTTPConnection("127.0.0.1", port, timeout=60), 0

    def raw(self, name, args=None):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}})
        self.c.request("POST", "/mcp", body, {"Content-Type": "application/json",
                                              "Accept": "application/json, text/event-stream"})
        return json.loads(self.c.getresponse().read())

    def call(self, name, args=None):
        r = self.raw(name, args)
        res = r.get("result", {})
        if "error" in r or res.get("isError"):
            raise EngineError(name + ": " + json.dumps(r)[:300])
        return res.get("structuredContent", res)

    def refused(self, name, args):
        r = self.raw(name, args)
        return "error" in r or r.get("result", {}).get("isError", False)

    def close(self):
        self.c.close()


def notes_of(eng, tid):
    regs = eng.call("track_get_regions", {"id": tid}).get("regions", [])
    out = []
    for r in regs:
        out += eng.call("midi_note_list", {"regionId": r.get("id") or r.get("regionId")}).get("notes", [])
    return sorted(out, key=lambda n: n["startSourceBeats"])


def vkbd_tracks(eng):
    """Names of the tracks whose MIDI input the virtual keyboard port is connected to."""
    ports = eng.call("midi_ports_list", {"direction": "input"}).get("ports", [])
    return sorted(t["name"] for p in ports if p.get("virtualKeyboard") for t in p.get("tracks", []))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(HERE, "..", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5144)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    scratch = a.scratch or tempfile.mkdtemp(prefix="hx-vkbd-")
    os.makedirs(scratch, exist_ok=True)
    fails = 0

    def check(name, ok, detail=""):
        nonlocal fails
        fails += 0 if ok else 1
        print(("PASS " if ok else "FAIL ") + name + (": " + str(detail) if detail else ""), flush=True)

    eng = Engine(a.engine, a.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", os.path.join(scratch, "Demo"), "Demo"])
        eng.call("tracks_add", {"type": "midi", "name": "Lead", "count": 1})
        eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        ids = tracks(eng)
        lead, keys = ids["Lead"], ids["Keys"]
        k = Conn(a.port)

        for name, args in [("note_high", {"note": 128, "on": True}), ("note_neg", {"note": -1, "on": True}),
                           ("vel_zero_on", {"note": 60, "velocity": 0, "on": True}),
                           ("vel_high", {"note": 60, "velocity": 128, "on": True}),
                           ("chan_zero", {"note": 60, "on": True, "channel": 0}),
                           ("chan_high", {"note": 60, "on": True, "channel": 17}),
                           ("missing_on", {"note": 60}), ("missing_note", {"on": True})]:
            check("refuse_" + name, k.refused("midi_virtual_note", args))
        check("refuse_route_unknown", k.refused("midi_virtual_route", {"track_id": "999999"}))
        check("refuse_route_audio", k.refused("midi_virtual_route", {"track_id": ids.get("Master", "1")}))

        # record four notes on the armed track
        eng.call("track_set_rec_enable", {"id": lead, "value": True})
        # no route call: the first note-on makes the connection to the armed track itself and must not be lost
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_set_record_enable", {"enabled": True})
        time.sleep(0.5)
        eng.call("transport_play")
        sent = [(60, 90), (64, 95), (67, 100), (72, 105)]
        for p, v in sent:
            check("on_%d" % p, k.call("midi_virtual_note", {"note": p, "velocity": v, "on": True}).get("ok") is True)
            time.sleep(0.3)
            check("off_%d" % p, k.call("midi_virtual_note", {"note": p, "on": False}).get("ok") is True)
            time.sleep(0.1)
        # a held note, then panic ends it
        k.call("midi_virtual_note", {"note": 62, "velocity": 80, "on": True})
        time.sleep(0.4)
        check("panic_ok", k.call("midi_virtual_panic").get("ok") is True)
        time.sleep(0.4)
        # a held note whose connection closes is turned off
        k2 = Conn(a.port)
        k2.call("midi_virtual_note", {"note": 65, "velocity": 70, "on": True, "channel": 2})
        time.sleep(0.4)
        k2.close()
        time.sleep(1.5)  # long enough that a note only the stop ended would be far longer than the checks allow
        eng.call("transport_stop")
        eng.call("transport_set_record_enable", {"enabled": False})
        eng.call("track_set_rec_enable", {"id": lead, "value": False})
        time.sleep(0.5)

        got = notes_of(eng, lead)
        check("recorded_count", len(got) == 6, len(got))
        first4 = got[:4]
        check("pitch_order", [n["note"] for n in first4] == [p for p, _ in sent], [n["note"] for n in first4])
        check("velocity", [n["velocity"] for n in first4] == [v for _, v in sent], [n["velocity"] for n in first4])
        check("lengths_sane", all(0.1 < n["lengthBeats"] < 1.5 for n in first4), [n["lengthBeats"] for n in first4])
        held = [n for n in got if n["note"] in (62, 65)]
        # 120 bpm: about 0.8 beats each (0.4 s); the stop alone would have made them 3.8 beats or more
        check("held_notes_ended", len(held) == 2 and all(n["lengthBeats"] < 1.6 for n in held),
              [(n["note"], n["lengthBeats"]) for n in held])
        check("held_channel", any(n["note"] == 65 and n["channel"] == 2 for n in held))
        check("keys_empty", notes_of(eng, keys) == [])

        # "armed" follows the arm: a newly armed track is connected, one it connected and now disarmed is dropped
        check("armed_connected", vkbd_tracks(eng) == ["Lead"], vkbd_tracks(eng))
        eng.call("track_set_rec_enable", {"id": keys, "value": True})
        time.sleep(0.5)  # the arm lands on a later process cycle
        k.call("midi_virtual_note", {"note": 60, "velocity": 90, "on": True})
        k.call("midi_virtual_note", {"note": 60, "on": False})
        check("armed_follows_arm", vkbd_tracks(eng) == ["Keys"], vkbd_tracks(eng))
        eng.call("track_set_rec_enable", {"id": keys, "value": False})

        # route to one track by id: only it is connected
        check("route_lead", k.call("midi_virtual_route", {"track_id": lead}).get("ok") is True)
        check("route_lead_only", vkbd_tracks(eng) == ["Lead"], vkbd_tracks(eng))
        check("route_track", k.call("midi_virtual_route", {"track_id": keys}).get("ok") is True)
        check("route_track_only", vkbd_tracks(eng) == ["Keys"], vkbd_tracks(eng))
        k.close()
    except Exception as e:
        check("exception", False, repr(e))
    finally:
        eng.stop()
        if not a.keep and not a.scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    print("# %d failure(s)" % fails, flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
