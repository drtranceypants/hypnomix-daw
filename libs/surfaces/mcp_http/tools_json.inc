R"mcp({
  "tools": [
    {
      "name": "hello_world",
      "title": "Hello World",
      "description": "Return a greeting from Ardour.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "session_get_info",
      "title": "Session Info",
      "description": "Return basic session and transport info.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "session_save",
      "title": "Save Session",
      "description": "Save current session state, optionally to a snapshot name.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "snapshotName": {
            "type": "string"
          },
          "switchToSnapshot": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "session_undo",
      "title": "Undo",
      "description": "Undo one or more operations from session history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "count": {
            "type": "integer",
            "minimum": 1
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "session_redo",
      "title": "Redo",
      "description": "Redo one or more operations from session history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "count": {
            "type": "integer",
            "minimum": 1
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "session_rename",
      "title": "Rename Session",
      "description": "Rename current session.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "newName": {
            "type": "string"
          }
        },
        "required": [
          "newName"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "session_quick_snapshot",
      "title": "Quick Snapshot",
      "description": "Trigger quick snapshot action; optionally switch to the new snapshot.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "switchToSnapshot": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "session_store_mixer_scene",
      "title": "Store Mixer Scene",
      "description": "Store mixer scene by index.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "index": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "index"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "session_recall_mixer_scene",
      "title": "Recall Mixer Scene",
      "description": "Recall mixer scene by index.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "index": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "index"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "transport_get_state",
      "title": "Transport State",
      "description": "Return transport state (rolling, speed, sample, state).",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "rolling",
          "speed",
          "sample",
          "state"
        ],
        "properties": {
          "rolling": {
            "type": "boolean"
          },
          "speed": {
            "type": "number"
          },
          "sample": {
            "type": "integer"
          },
          "state": {
            "type": "string"
          },
          "syncSource": {
            "type": "string",
            "enum": [
              "internal",
              "midi_clock",
              "mtc",
              "ltc",
              "wall_clock",
              "link"
            ]
          },
          "externalSync": {
            "type": "boolean"
          },
          "locked": {
            "type": "boolean"
          },
          "bpm": {
            "type": "number"
          },
          "midiClockSend": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "transport_locate_sample",
      "title": "Transport Locate By Sample",
      "description": "Move playhead to an absolute sample position. Answers once the playhead is there (up to 2 s; landed:false if not).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "sample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "sample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "requestedSample",
          "requestedBbt",
          "transport"
        ],
        "properties": {
          "requestedSample": {
            "type": "integer"
          },
          "requestedBbt": {
            "type": "object"
          },
          "transport": {
            "type": "object"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "transport_locate_bbt",
      "title": "Transport Locate By Bar Beat",
      "description": "Move playhead to an absolute musical location using {bar, beat}. beat may be fractional. Answers once the playhead is there (up to 2 s; landed:false if not).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "beat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "bar",
          "beat"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "requestedSample",
          "requestedBbt",
          "transport"
        ],
        "properties": {
          "requestedSample": {
            "type": "integer"
          },
          "requestedBbt": {
            "type": "object"
          },
          "transport": {
            "type": "object"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "transport_goto_start",
      "title": "Transport Go To Start",
      "description": "Move playhead to session start. Optional andRoll starts playback after locate.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "andRoll": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "transport_goto_end",
      "title": "Transport Go To End",
      "description": "Move playhead to session end.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "transport_prev_marker",
      "title": "Transport Previous Marker",
      "description": "Move playhead to the previous visible marker/range boundary.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "transport_next_marker",
      "title": "Transport Next Marker",
      "description": "Move playhead to the next visible marker/range boundary.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "transport_loop_toggle",
      "title": "Transport Loop Toggle",
      "description": "Toggle loop playback, or set explicit loop state. Shows loop range if available.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "transport_loop_location_samples",
      "title": "Transport Loop Location By Samples",
      "description": "Set loop range using absolute sample positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "startSample",
          "endSample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "kind": {
            "type": "string"
          },
          "locationId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "startBbt": {
            "type": "object"
          },
          "endBbt": {
            "type": "object"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "hidden": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "transport_loop_location_bbt",
      "title": "Transport Loop Location By Bar Beat",
      "description": "Set loop range using musical positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "startBar",
          "startBeat",
          "endBar",
          "endBeat"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "kind": {
            "type": "string"
          },
          "locationId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "startBbt": {
            "type": "object"
          },
          "endBbt": {
            "type": "object"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "hidden": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "transport_set_record_enable",
      "title": "Set Global Record Enable",
      "description": "Set session record-enable (global rec arm) state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "enabled"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "transport_set_speed",
      "title": "Set Transport Speed",
      "description": "Set transport speed (as in OSC set_transport_speed).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "speed": {
            "type": "number"
          }
        },
        "required": [
          "speed"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "transport_play",
      "title": "Transport Play",
      "description": "Start transport playback.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "transport_stop",
      "title": "Transport Stop",
      "description": "Stop transport playback. Answers once the transport has really stopped (up to 2 s; an error if it has not), with the stopped state, so the next call (locate, cue_launch, get_state) sees it stopped.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "markers_list",
      "title": "Markers List",
      "description": "List all session markers regardless of marker subtype.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      }
    },
    {
      "name": "markers_add",
      "title": "Add Marker",
      "description": "Add one marker at current playhead/audible position or a specific bar+beat. If name is omitted or empty, Ardour assigns a default name. Optional type: mark, section (arrangement), scene.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "type": {
            "type": "string",
            "enum": [
              "mark",
              "section",
              "scene",
              "arrangement"
            ]
          },
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "beat": {
            "type": "number",
            "minimum": 1
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "markers_add_range_samples",
      "title": "Add Range Marker By Samples",
      "description": "Add one range marker using absolute sample positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "startSample",
          "endSample"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_add_range_bbt",
      "title": "Add Range Marker By Bar Beat",
      "description": "Add one range marker using musical positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "startBar",
          "startBeat",
          "endBar",
          "endBeat"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_set_auto_loop_samples",
      "title": "Set Auto Loop Range By Samples",
      "description": "Set auto-loop range using absolute sample positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "startSample",
          "endSample"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_set_auto_loop_bbt",
      "title": "Set Auto Loop Range By Bar Beat",
      "description": "Set auto-loop range using musical positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "startBar",
          "startBeat",
          "endBar",
          "endBeat"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_hide_auto_loop",
      "title": "Hide Auto Loop Range",
      "description": "Hide or show the current auto-loop range without changing its endpoints.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "hidden": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "markers_set_auto_punch_samples",
      "title": "Set Auto Punch Range By Samples",
      "description": "Set auto-punch range using absolute sample positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "startSample",
          "endSample"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_set_auto_punch_bbt",
      "title": "Set Auto Punch Range By Bar Beat",
      "description": "Set auto-punch range using musical positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "startBar",
          "startBeat",
          "endBar",
          "endBeat"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_hide_auto_punch",
      "title": "Hide Auto Punch Range",
      "description": "Hide or show the current auto-punch range without changing its endpoints.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "hidden": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "markers_delete_by_location_id",
      "title": "Delete Marker By Location ID",
      "description": "Delete one marker or range by locationId.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "locationId": {
            "type": "string"
          }
        },
        "required": [
          "locationId"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_delete_by_name",
      "title": "Delete Marker By Name",
      "description": "Delete one marker or range by name. Optional sample disambiguates duplicates.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "sample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "name"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_rename_by_location_id",
      "title": "Rename Marker By Location ID",
      "description": "Rename one marker or range by locationId.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "locationId": {
            "type": "string"
          },
          "newName": {
            "type": "string"
          }
        },
        "required": [
          "locationId",
          "newName"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "markers_rename_by_name",
      "title": "Rename Marker By Name",
      "description": "Rename one marker or range by name. Optional sample disambiguates duplicates.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "sample": {
            "type": "integer",
            "minimum": 0
          },
          "newName": {
            "type": "string"
          }
        },
        "required": [
          "name",
          "newName"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "tracks_list",
      "title": "Tracks List",
      "description": "List session tracks and buses. includeHidden=true includes hidden routes.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "includeHidden": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "tracks"
        ],
        "properties": {
          "tracks": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "tracks_add",
      "title": "Add Track",
      "description": "Add one or more tracks (audio or MIDI). insert can be end/before/after; when before/after and relativeToId is omitted, selected route is used if available.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "type": {
            "type": "string",
            "enum": [
              "audio",
              "midi"
            ]
          },
          "count": {
            "type": "integer",
            "minimum": 1
          },
          "name": {
            "type": "string"
          },
          "inputChannels": {
            "type": "integer",
            "minimum": 1
          },
          "outputChannels": {
            "type": "integer",
            "minimum": 1
          },
          "strictIo": {
            "type": "boolean"
          },
          "insert": {
            "type": "string",
            "enum": [
              "end",
              "before",
              "after"
            ]
          },
          "relativeToId": {
            "type": "string"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "buses_add",
      "title": "Add Bus",
      "description": "Add one or more buses (audio or MIDI). insert can be end/before/after; when before/after and relativeToId is omitted, selected route is used if available.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "type": {
            "type": "string",
            "enum": [
              "audio",
              "midi"
            ]
          },
          "count": {
            "type": "integer",
            "minimum": 1
          },
          "name": {
            "type": "string"
          },
          "inputChannels": {
            "type": "integer",
            "minimum": 1
          },
          "outputChannels": {
            "type": "integer",
            "minimum": 1
          },
          "strictIo": {
            "type": "boolean"
          },
          "insert": {
            "type": "string",
            "enum": [
              "end",
              "before",
              "after"
            ]
          },
          "relativeToId": {
            "type": "string"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "track_get_info",
      "title": "Get Route Info",
      "description": "Get one route info (fader, pan, rec, mute, solo, sends, plugins). Pan uses Ardour convention: 0.0=right, 0.5=center, 1.0=left.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          }
        },
        "required": [
          "id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "name",
          "type"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "type": {
            "type": "string"
          },
          "sends": {
            "type": "array"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "track_get_regions",
      "title": "Get Track Regions",
      "description": "List regions in one track playlist. includeHidden=true includes hidden regions. Audio regions include sourceFiles, sourceStartSamples, sourceLengthSamples, sourceChannels, and sourceFileLengthSamples (session-rate samples).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "includeHidden": {
            "type": "boolean"
          }
        },
        "required": [
          "id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "regions"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "regions": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "sourceFiles": {
                  "type": "array",
                  "items": {
                    "type": "string"
                  }
                },
                "sourceStartSamples": {
                  "type": "integer"
                },
                "sourceLengthSamples": {
                  "type": "integer"
                },
                "sourceChannels": {
                  "type": "integer"
                },
                "sourceFileLengthSamples": {
                  "type": "integer"
                }
              },
              "additionalProperties": true
            }
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_get_info",
      "title": "Get Region Info",
      "description": "Get one region info. If regionId is omitted, resolves to selected track's top region at playhead. includeAnalysis=true adds audio peak/RMS analysis. Audio regions include sourceFiles, sourceStartSamples, sourceLengthSamples, sourceChannels, and sourceFileLengthSamples (session-rate samples).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "includeAnalysis": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "type",
          "startSample",
          "endSample",
          "isAudio"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "type": {
            "type": "string"
          },
          "isAudio": {
            "type": "boolean"
          },
          "audio": {
            "type": [
              "object",
              "null"
            ]
          },
          "sourceFiles": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "sourceStartSamples": {
            "type": "integer"
          },
          "sourceLengthSamples": {
            "type": "integer"
          },
          "sourceChannels": {
            "type": "integer"
          },
          "sourceFileLengthSamples": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_set_gain_linear",
      "title": "Set Region Gain Linear",
      "description": "Set one audio region gain using linear gain. Optional invertPolarity toggles polarity.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "linear": {
            "type": "number",
            "minimum": 0
          },
          "invertPolarity": {
            "type": "boolean"
          }
        },
        "required": [
          "linear"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "updated",
          "gain"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "updated": {
            "type": "boolean"
          },
          "gain": {
            "type": "object"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_set_gain_db",
      "title": "Set Region Gain dB",
      "description": "Set one audio region gain using dB. Optional invertPolarity toggles polarity.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "db": {
            "type": "number"
          },
          "invertPolarity": {
            "type": "boolean"
          }
        },
        "required": [
          "db"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "updated",
          "gain"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "updated": {
            "type": "boolean"
          },
          "gain": {
            "type": "object"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_normalize",
      "title": "Normalize Region",
      "description": "Normalize one audio region to targetDb (default 0.0 dBFS).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "targetDb": {
            "type": "number"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "targetDb",
          "peakAmplitude",
          "updated",
          "gain"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "targetDb": {
            "type": "number"
          },
          "peakAmplitude": {
            "type": "number"
          },
          "updated": {
            "type": "boolean"
          },
          "gain": {
            "type": "object"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_split",
      "title": "Split Region",
      "description": "Split one region (audio or MIDI) at sample, bar+beat, or current playhead if no split point is provided. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sample": {
            "type": "integer",
            "minimum": 0
          },
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "beat": {
            "type": "number",
            "minimum": 1
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "split",
          "splitSample",
          "createdRegions"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "split": {
            "type": "boolean"
          },
          "splitSample": {
            "type": "integer"
          },
          "createdRegions": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_resize_samples",
      "title": "Resize Region By Samples",
      "description": "Resize one region (audio or MIDI) by updating startSample and/or endSample. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_resize_bbt",
      "title": "Resize Region By Bar Beat",
      "description": "Resize one region (audio or MIDI) by updating startBar/startBeat and/or endBar/endBeat. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_copy_to_sample",
      "title": "Copy Region To Sample",
      "description": "Copy one region (audio or MIDI) to an absolute sample position. Optional trackId copies to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "sample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "sample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_copy_to_bbt",
      "title": "Copy Region To Bar Beat",
      "description": "Copy one region (audio or MIDI) to an absolute musical position. Optional trackId copies to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "beat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "bar",
          "beat"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_copy_by_samples",
      "title": "Copy Region By Sample Delta",
      "description": "Copy one region (audio or MIDI) by a sample delta. Optional trackId copies to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "deltaSamples": {
            "type": "integer"
          }
        },
        "required": [
          "deltaSamples"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_copy_by_beats",
      "title": "Copy Region By Beat Delta",
      "description": "Copy one region (audio or MIDI) by a beat delta. deltaBeats may be fractional. Optional trackId copies to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "deltaBeats": {
            "type": "number"
          }
        },
        "required": [
          "deltaBeats"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_move_to_sample",
      "title": "Move Region To Sample",
      "description": "Move one region (audio or MIDI) to an absolute sample position. Optional trackId moves to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "sample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "sample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_move_to_bbt",
      "title": "Move Region To Bar Beat",
      "description": "Move one region (audio or MIDI) to an absolute musical position. Optional trackId moves to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "beat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "bar",
          "beat"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_move_by_samples",
      "title": "Move Region By Sample Delta",
      "description": "Move one region (audio or MIDI) by a sample delta. Optional trackId moves to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "deltaSamples": {
            "type": "integer"
          }
        },
        "required": [
          "deltaSamples"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_move_by_beats",
      "title": "Move Region By Beat Delta",
      "description": "Move one region (audio or MIDI) by a beat delta. deltaBeats may be fractional. Optional trackId moves to another track. If regionId is omitted, uses selected track's top region at playhead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "deltaBeats": {
            "type": "number"
          }
        },
        "required": [
          "deltaBeats"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "sourceRegionId",
          "startSample",
          "endSample"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "resolvedVia": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "crossTrack": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_get_description",
      "title": "Plugin Description",
      "description": "Get plugin descriptor and parameter metadata for a route plugin.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "id",
          "pluginIndex"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "plugin_set_parameter_by_index_value",
      "title": "Set Plugin Parameter By Index Value",
      "description": "Set one plugin parameter identified by parameterIndex using its native/internal value range.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          },
          "parameterIndex": {
            "type": "integer",
            "minimum": 0
          },
          "value": {
            "type": "number"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "parameterIndex",
          "value"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "pluginIndex",
          "parameterIndex",
          "controlId",
          "value",
          "interface"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "parameterIndex": {
            "type": "integer"
          },
          "controlId": {
            "type": "integer"
          },
          "value": {
            "type": "number"
          },
          "interface": {
            "type": "number"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_set_parameter_by_index_interface",
      "title": "Set Plugin Parameter By Index Interface",
      "description": "Set one plugin parameter identified by parameterIndex using normalized/display-mapped interface value.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          },
          "parameterIndex": {
            "type": "integer",
            "minimum": 0
          },
          "interface": {
            "type": "number"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "parameterIndex",
          "interface"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "pluginIndex",
          "parameterIndex",
          "controlId",
          "value",
          "interface"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "parameterIndex": {
            "type": "integer"
          },
          "controlId": {
            "type": "integer"
          },
          "value": {
            "type": "number"
          },
          "interface": {
            "type": "number"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_set_parameter_by_control_value",
      "title": "Set Plugin Parameter By Control Value",
      "description": "Set one plugin parameter identified by controlId using its native/internal value range.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          },
          "controlId": {
            "type": "integer",
            "minimum": 0
          },
          "value": {
            "type": "number"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "controlId",
          "value"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "pluginIndex",
          "parameterIndex",
          "controlId",
          "value",
          "interface"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "parameterIndex": {
            "type": "integer"
          },
          "controlId": {
            "type": "integer"
          },
          "value": {
            "type": "number"
          },
          "interface": {
            "type": "number"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_set_parameter_by_control_interface",
      "title": "Set Plugin Parameter By Control Interface",
      "description": "Set one plugin parameter identified by controlId using normalized/display-mapped interface value.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          },
          "controlId": {
            "type": "integer",
            "minimum": 0
          },
          "interface": {
            "type": "number"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "controlId",
          "interface"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "pluginIndex",
          "parameterIndex",
          "controlId",
          "value",
          "interface"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "parameterIndex": {
            "type": "integer"
          },
          "controlId": {
            "type": "integer"
          },
          "value": {
            "type": "number"
          },
          "interface": {
            "type": "number"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_set_enabled",
      "title": "Set Plugin Enabled",
      "description": "Enable or disable one route plugin by index.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          },
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "enabled"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "plugin_remove",
      "title": "Remove Plugin",
      "description": "Remove one route plugin by index.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "id",
          "pluginIndex"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "removed",
          "id",
          "pluginIndex",
          "plugins"
        ],
        "properties": {
          "removed": {
            "type": "boolean"
          },
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_reorder",
      "title": "Reorder Plugin",
      "description": "Move one route plugin from fromIndex to toIndex.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "fromIndex": {
            "type": "integer",
            "minimum": 0
          },
          "toIndex": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "id",
          "fromIndex",
          "toIndex"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "moved",
          "id",
          "fromIndex",
          "toIndex",
          "plugins"
        ],
        "properties": {
          "moved": {
            "type": "boolean"
          },
          "id": {
            "type": "string"
          },
          "fromIndex": {
            "type": "integer"
          },
          "toIndex": {
            "type": "integer"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_set_position",
      "title": "Set Plugin Position",
      "description": "Move one route plugin between pre-fader and post-fader sections.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0
          },
          "postFader": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "postFader"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "moved",
          "id",
          "pluginIndex",
          "preFader",
          "postFader",
          "plugins"
        ],
        "properties": {
          "moved": {
            "type": "boolean"
          },
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "preFader": {
            "type": "boolean"
          },
          "postFader": {
            "type": "boolean"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_list_available",
      "title": "List Available Plugins",
      "description": "List discovered plugins from Ardour's plugin manager. Returns stable pluginId values suitable for plugin_add_by_plugin_id.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "search": {
            "type": "string"
          },
          "type": {
            "type": "string"
          },
          "includeHidden": {
            "type": "boolean"
          },
          "includeInternal": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "count",
          "plugins"
        ],
        "properties": {
          "count": {
            "type": "integer"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_add_by_plugin_id",
      "title": "Add Plugin By Plugin ID",
      "description": "Add one plugin to a route by pluginId. Optional position inserts at a plugin index.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginId": {
            "type": "string"
          },
          "position": {
            "type": "integer",
            "minimum": 0
          },
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "pluginId"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "pluginIndex",
          "plugins"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_add_by_unique_id",
      "title": "Add Plugin By Unique ID",
      "description": "Add one plugin to a route by uniqueId and type. Optional position inserts at a plugin index.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "uniqueId": {
            "type": "string"
          },
          "type": {
            "type": "string"
          },
          "position": {
            "type": "integer",
            "minimum": 0
          },
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "uniqueId",
          "type"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "pluginIndex",
          "plugins"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "plugins": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "track_get_fader",
      "title": "Get Route Fader",
      "description": "Get current route fader as normalized position and dB.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          }
        },
        "required": [
          "id"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_select",
      "title": "Select Track",
      "description": "Select a route in Ardour.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          }
        },
        "required": [
          "id"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_rename",
      "title": "Rename Track",
      "description": "Rename one route by ID.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "newName": {
            "type": "string"
          }
        },
        "required": [
          "id",
          "newName"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_mute",
      "title": "Set Track Mute",
      "description": "Set route mute state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "value": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "value"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_solo",
      "title": "Set Track Solo",
      "description": "Set route solo state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "value": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "value"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_rec_enable",
      "title": "Set Record Enable",
      "description": "Set track record-enable state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "value": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "value"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_rec_safe",
      "title": "Set Record Safe",
      "description": "Set track record-safe state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "value": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "value"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_pan",
      "title": "Set Pan",
      "description": "Set route pan position (Ardour convention: 0.0=right, 0.5=center, 1.0=left).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "position": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          }
        },
        "required": [
          "id",
          "position"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_send_level_position",
      "title": "Set Send Level Position",
      "description": "Set route send level by send index using normalized position (0.0 to 1.0).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer",
            "minimum": 0
          },
          "position": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          }
        },
        "required": [
          "id",
          "sendIndex",
          "position"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_send_level_db",
      "title": "Set Send Level dB",
      "description": "Set route send level by send index using dB. Valid range is -193.0 to +6.0, and -193.0 is silence floor.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer",
            "minimum": 0
          },
          "db": {
            "type": "number",
            "minimum": -193.0,
            "maximum": 6.0
          }
        },
        "required": [
          "id",
          "sendIndex",
          "db"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_add_send",
      "title": "Add Send",
      "description": "Add one internal aux send from a source route to a target route. Optional level and enabled state are applied to the resolved send. For dB mode, valid range is -193.0 to +6.0, and -193.0 is silence floor.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "targetId": {
            "type": "string"
          },
          "position": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          },
          "db": {
            "type": "number",
            "minimum": -193.0,
            "maximum": 6.0
          },
          "enabled": {
            "type": "boolean"
          },
          "postFader": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "targetId"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "created",
          "send",
          "sends"
        ],
        "properties": {
          "created": {
            "type": "boolean"
          },
          "send": {
            "type": "object"
          },
          "sends": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "track_set_send_position",
      "title": "Set Send Position",
      "description": "Set send pre/post-fader position for an existing internal aux send.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer",
            "minimum": 0
          },
          "postFader": {
            "type": "boolean"
          }
        },
        "required": [
          "id",
          "sendIndex",
          "postFader"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "routeName",
          "sendIndex",
          "preFader",
          "postFader"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "routeName": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer"
          },
          "preFader": {
            "type": "boolean"
          },
          "postFader": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "track_remove_send",
      "title": "Remove Send",
      "description": "Remove one route send by send index. Optional targetId can be used as a safety check for internal sends.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer",
            "minimum": 0
          },
          "targetId": {
            "type": "string"
          }
        },
        "required": [
          "id",
          "sendIndex"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "removed",
          "routeId",
          "routeName",
          "sendIndex",
          "sends"
        ],
        "properties": {
          "removed": {
            "type": "boolean"
          },
          "routeId": {
            "type": "string"
          },
          "routeName": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer"
          },
          "sends": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "track_set_fader_position",
      "title": "Set Route Fader Position",
      "description": "Set route fader using normalized position (0.0 to 1.0).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "position": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          }
        },
        "required": [
          "id",
          "position"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "track_set_fader_db",
      "title": "Set Route Fader dB",
      "description": "Set route fader using dB. Valid range is -193.0 to +6.0, and -193.0 is silence floor.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "db": {
            "type": "number",
            "minimum": -193.0,
            "maximum": 6.0
          }
        },
        "required": [
          "id",
          "db"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "midi_region_add_samples",
      "title": "Add MIDI Region By Samples",
      "description": "Create an empty MIDI region on a MIDI track using absolute sample positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "trackId",
          "startSample",
          "endSample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "created"
        ],
        "properties": {
          "created": {
            "type": "object"
          },
          "usedDefaultName": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "midi_region_add_bbt",
      "title": "Add MIDI Region By Bar Beat",
      "description": "Create an empty MIDI region on a MIDI track using musical positions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "trackId",
          "startBar",
          "startBeat",
          "endBar",
          "endBeat"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "created"
        ],
        "properties": {
          "created": {
            "type": "object"
          },
          "usedDefaultName": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "midi_note_add_region_beat",
      "title": "Add MIDI Note By Region Beat",
      "description": "Add one MIDI note to an existing MIDI region using regionBeat relative to the region start.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "note": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "velocity": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16
          },
          "lengthBeats": {
            "type": "number",
            "exclusiveMinimum": 0
          },
          "regionBeat": {
            "type": "number",
            "minimum": 0
          }
        },
        "required": [
          "regionId",
          "note",
          "lengthBeats",
          "regionBeat"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "midi_note_add_sample",
      "title": "Add MIDI Note By Sample",
      "description": "Add one MIDI note to an existing MIDI region using an absolute sample position.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "note": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "velocity": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16
          },
          "lengthBeats": {
            "type": "number",
            "exclusiveMinimum": 0
          },
          "sample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "regionId",
          "note",
          "lengthBeats",
          "sample"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "midi_note_add_bbt",
      "title": "Add MIDI Note By Bar Beat",
      "description": "Add one MIDI note to an existing MIDI region using an absolute musical position.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "note": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "velocity": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16
          },
          "lengthBeats": {
            "type": "number",
            "exclusiveMinimum": 0
          },
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "beat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "regionId",
          "note",
          "lengthBeats",
          "bar",
          "beat"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "midi_note_list",
      "title": "List MIDI Notes",
      "description": "List all MIDI notes in a MIDI region.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          }
        },
        "required": [
          "regionId"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "midi_note_edit",
      "title": "Edit MIDI Notes",
      "description": "Add, edit, or delete MIDI notes in a MIDI region in a single undo step. Existing notes are targeted by noteId; set add: true with note, start (or startBeats), length (or lengthBeats), and optional velocity/channel to insert new notes atomically alongside edits or deletes.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "carry_expression": {
            "type": "boolean",
            "description": "Move or delete pitch bend, channel pressure, and CC 74 (slide) points on the note's channel within the note's span together with the note. Defaults to true when the track has MPE enabled, false otherwise."
          },
          "edits": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "noteId": {
                  "type": "integer"
                },
                "add": {
                  "type": "boolean"
                },
                "delete": {
                  "type": "boolean"
                },
                "note": {
                  "type": "integer",
                  "minimum": 0,
                  "maximum": 127
                },
                "deltaSemitones": {
                  "type": "integer"
                },
                "velocity": {
                  "type": "integer",
                  "minimum": 0,
                  "maximum": 127
                },
                "deltaVelocity": {
                  "type": "integer"
                },
                "channel": {
                  "type": "integer",
                  "minimum": 1,
                  "maximum": 16
                },
                "start": {
                  "type": "number",
                  "minimum": 0
                },
                "startBeats": {
                  "type": "number",
                  "minimum": 0
                },
                "deltaBeats": {
                  "type": "number"
                },
                "length": {
                  "type": "number",
                  "exclusiveMinimum": 0
                },
                "lengthBeats": {
                  "type": "number",
                  "exclusiveMinimum": 0
                },
                "probability": {
                  "type": "number",
                  "minimum": 0.0,
                  "maximum": 1.0,
                  "description": "Per-note playback chance (0..1)."
                },
                "vel_range": {
                  "type": "integer",
                  "minimum": -127,
                  "maximum": 127,
                  "description": "Per-note velocity randomization range (-127..+127)."
                }
              },
              "additionalProperties": false
            }
          },
          "add": {
            "type": "array",
            "description": "Optional list of new notes to add in the same undo step as edits.",
            "items": {
              "type": "object",
              "properties": {
                "note": {
                  "type": "integer",
                  "minimum": 0,
                  "maximum": 127
                },
                "velocity": {
                  "type": "integer",
                  "minimum": 0,
                  "maximum": 127
                },
                "channel": {
                  "type": "integer",
                  "minimum": 1,
                  "maximum": 16
                },
                "startBeats": {
                  "type": "number",
                  "minimum": 0
                },
                "lengthBeats": {
                  "type": "number",
                  "exclusiveMinimum": 0
                }
              },
              "required": [
                "note",
                "startBeats",
                "lengthBeats"
              ],
              "additionalProperties": false
            }
          }
        },
        "required": [
          "regionId"
        ],
        "additionalProperties": false
      }
    },
    {
      "name": "midi_note_import_json_into_region",
      "title": "Import MIDI JSON Into Existing Region",
      "description": "Import MIDI JSON notes into an existing MIDI region. midi.midi_events is required. Event positions are relative to region start: bar 1 beat 1 = region start, not absolute session time. Each normal item is one note: bar, b, n, optional v, optional l, optional t, optional channel. b may be fractional, for example 1.5 for an off-beat 8th note in 4/4. l is note length in Ardour beats and may be fractional; omit l for 1 beat in melodic mode or 0 beats in drum mode. t is extra tick offset inside the beat using ticks_per_quarter. Repeat items use only bar and repeat; repeat is the source bar number to copy. Channel numbering is 1..16 by default (channel_base=\"one\"). For legacy 0..15 payloads set channel_base=\"zero\". By default is_drum_mode is false and omitted channel defaults to 1. Set is_drum_mode=true for drums; then omitted channel defaults to 10.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "midi": {
            "type": "object",
            "properties": {
              "channel_base": {
                "type": "string",
                "enum": [
                  "one",
                  "zero"
                ]
              },
              "channel": {
                "type": "integer",
                "minimum": 0,
                "maximum": 16
              },
              "is_drum_mode": {
                "type": "boolean"
              },
              "ticks_per_quarter": {
                "type": "integer",
                "minimum": 1,
                "maximum": 96000
              },
              "time_signature": {
                "type": "string"
              },
              "midi_events": {
                "type": "array",
                "minItems": 1,
                "items": {
                  "type": "object",
                  "properties": {
                    "bar": {
                      "type": "integer",
                      "minimum": 1,
                      "description": "Region-relative bar number. Bar 1 starts at the beginning of the region."
                    },
                    "repeat": {
                      "type": "integer",
                      "minimum": 1,
                      "description": "Optional source bar number to copy into this bar. Repeat items should only include bar and repeat."
                    },
                    "b": {
                      "type": "number",
                      "minimum": 1,
                      "description": "Beat number inside the bar. Decimal values are allowed; 1.5 is the off-beat eighth note after beat 1 in 4/4."
                    },
                    "t": {
                      "type": "integer",
                      "minimum": 0,
                      "description": "Optional additional tick offset inside the beat using ticks_per_quarter."
                    },
                    "n": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 127,
                      "description": "MIDI note number."
                    },
                    "v": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 127,
                      "description": "Optional velocity. Defaults to 64."
                    },
                    "l": {
                      "type": "number",
                      "minimum": 0,
                      "description": "Optional note length in Ardour beats. Decimal values are allowed; 0.5 is an eighth note in 4/4. Defaults to 1.0 for melodic MIDI and 0.0 for drum mode."
                    },
                    "channel": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 16,
                      "description": "Optional per-note channel using midi.channel_base."
                    }
                  },
                  "required": [
                    "bar"
                  ],
                  "additionalProperties": false
                }
              }
            },
            "required": [
              "midi_events"
            ],
            "additionalProperties": false
          },
          "regionId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          }
        },
        "required": [
          "midi",
          "regionId"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "createdRegion",
          "region",
          "summary"
        ],
        "properties": {
          "createdRegion": {
            "type": "boolean"
          },
          "region": {
            "type": "object"
          },
          "summary": {
            "type": "object"
          },
          "warnings": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "midi_note_import_json_to_new_region_samples",
      "title": "Import MIDI JSON To New Region By Samples",
      "description": "Create and populate a new MIDI region from MIDI JSON using absolute sample positions. midi.midi_events is required. Event positions are relative to the new region start: bar 1 beat 1 = region start, not absolute session time. Each normal item is one note: bar, b, n, optional v, optional l, optional t, optional channel. b may be fractional, for example 1.5 for an off-beat 8th note in 4/4. l is note length in Ardour beats and may be fractional; omit l for 1 beat in melodic mode or 0 beats in drum mode. t is extra tick offset inside the beat using ticks_per_quarter. Repeat items use only bar and repeat; repeat is the source bar number to copy. Channel numbering is 1..16 by default (channel_base=\"one\"). For legacy 0..15 payloads set channel_base=\"zero\". By default is_drum_mode is false and omitted channel defaults to 1. Set is_drum_mode=true for drums; then omitted channel defaults to 10.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "midi": {
            "type": "object",
            "properties": {
              "channel_base": {
                "type": "string",
                "enum": [
                  "one",
                  "zero"
                ]
              },
              "channel": {
                "type": "integer",
                "minimum": 0,
                "maximum": 16
              },
              "is_drum_mode": {
                "type": "boolean"
              },
              "ticks_per_quarter": {
                "type": "integer",
                "minimum": 1,
                "maximum": 96000
              },
              "time_signature": {
                "type": "string"
              },
              "midi_events": {
                "type": "array",
                "minItems": 1,
                "items": {
                  "type": "object",
                  "properties": {
                    "bar": {
                      "type": "integer",
                      "minimum": 1,
                      "description": "Region-relative bar number. Bar 1 starts at the beginning of the region."
                    },
                    "repeat": {
                      "type": "integer",
                      "minimum": 1,
                      "description": "Optional source bar number to copy into this bar. Repeat items should only include bar and repeat."
                    },
                    "b": {
                      "type": "number",
                      "minimum": 1,
                      "description": "Beat number inside the bar. Decimal values are allowed; 1.5 is the off-beat eighth note after beat 1 in 4/4."
                    },
                    "t": {
                      "type": "integer",
                      "minimum": 0,
                      "description": "Optional additional tick offset inside the beat using ticks_per_quarter."
                    },
                    "n": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 127,
                      "description": "MIDI note number."
                    },
                    "v": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 127,
                      "description": "Optional velocity. Defaults to 64."
                    },
                    "l": {
                      "type": "number",
                      "minimum": 0,
                      "description": "Optional note length in Ardour beats. Decimal values are allowed; 0.5 is an eighth note in 4/4. Defaults to 1.0 for melodic MIDI and 0.0 for drum mode."
                    },
                    "channel": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 16,
                      "description": "Optional per-note channel using midi.channel_base."
                    }
                  },
                  "required": [
                    "bar"
                  ],
                  "additionalProperties": false
                }
              }
            },
            "required": [
              "midi_events"
            ],
            "additionalProperties": false
          },
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "startSample": {
            "type": "integer",
            "minimum": 0
          },
          "endSample": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "midi",
          "trackId",
          "startSample",
          "endSample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "createdRegion",
          "region",
          "summary"
        ],
        "properties": {
          "createdRegion": {
            "type": "boolean"
          },
          "region": {
            "type": "object"
          },
          "summary": {
            "type": "object"
          },
          "warnings": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "midi_note_import_json_to_new_region_bbt",
      "title": "Import MIDI JSON To New Region By Bar Beat",
      "description": "Create and populate a new MIDI region from MIDI JSON using musical positions. midi.midi_events is required. Event positions are relative to the new region start: bar 1 beat 1 = region start, not absolute session time. Each normal item is one note: bar, b, n, optional v, optional l, optional t, optional channel. b may be fractional, for example 1.5 for an off-beat 8th note in 4/4. l is note length in Ardour beats and may be fractional; omit l for 1 beat in melodic mode or 0 beats in drum mode. t is extra tick offset inside the beat using ticks_per_quarter. Repeat items use only bar and repeat; repeat is the source bar number to copy. Channel numbering is 1..16 by default (channel_base=\"one\"). For legacy 0..15 payloads set channel_base=\"zero\". By default is_drum_mode is false and omitted channel defaults to 1. Set is_drum_mode=true for drums; then omitted channel defaults to 10.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "midi": {
            "type": "object",
            "properties": {
              "channel_base": {
                "type": "string",
                "enum": [
                  "one",
                  "zero"
                ]
              },
              "channel": {
                "type": "integer",
                "minimum": 0,
                "maximum": 16
              },
              "is_drum_mode": {
                "type": "boolean"
              },
              "ticks_per_quarter": {
                "type": "integer",
                "minimum": 1,
                "maximum": 96000
              },
              "time_signature": {
                "type": "string"
              },
              "midi_events": {
                "type": "array",
                "minItems": 1,
                "items": {
                  "type": "object",
                  "properties": {
                    "bar": {
                      "type": "integer",
                      "minimum": 1,
                      "description": "Region-relative bar number. Bar 1 starts at the beginning of the region."
                    },
                    "repeat": {
                      "type": "integer",
                      "minimum": 1,
                      "description": "Optional source bar number to copy into this bar. Repeat items should only include bar and repeat."
                    },
                    "b": {
                      "type": "number",
                      "minimum": 1,
                      "description": "Beat number inside the bar. Decimal values are allowed; 1.5 is the off-beat eighth note after beat 1 in 4/4."
                    },
                    "t": {
                      "type": "integer",
                      "minimum": 0,
                      "description": "Optional additional tick offset inside the beat using ticks_per_quarter."
                    },
                    "n": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 127,
                      "description": "MIDI note number."
                    },
                    "v": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 127,
                      "description": "Optional velocity. Defaults to 64."
                    },
                    "l": {
                      "type": "number",
                      "minimum": 0,
                      "description": "Optional note length in Ardour beats. Decimal values are allowed; 0.5 is an eighth note in 4/4. Defaults to 1.0 for melodic MIDI and 0.0 for drum mode."
                    },
                    "channel": {
                      "type": "integer",
                      "minimum": 0,
                      "maximum": 16,
                      "description": "Optional per-note channel using midi.channel_base."
                    }
                  },
                  "required": [
                    "bar"
                  ],
                  "additionalProperties": false
                }
              }
            },
            "required": [
              "midi_events"
            ],
            "additionalProperties": false
          },
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "startBar": {
            "type": "integer",
            "minimum": 1
          },
          "startBeat": {
            "type": "number",
            "minimum": 1
          },
          "endBar": {
            "type": "integer",
            "minimum": 1
          },
          "endBeat": {
            "type": "number",
            "minimum": 1
          }
        },
        "required": [
          "midi",
          "trackId",
          "startBar",
          "startBeat",
          "endBar",
          "endBeat"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "createdRegion",
          "region",
          "summary"
        ],
        "properties": {
          "createdRegion": {
            "type": "boolean"
          },
          "region": {
            "type": "object"
          },
          "summary": {
            "type": "object"
          },
          "warnings": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "midi_note_get_json",
      "title": "Export MIDI JSON",
      "description": "Export all notes from a MIDI region as import-compatible MIDI JSON using one note item per note. Each item includes bar, b, t, n, v, and l. Export uses channel_base=\"one\" and channels 1..16.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "ticksPerQuarter": {
            "type": "integer",
            "minimum": 1
          },
          "timeSignature": {
            "type": "string"
          }
        },
        "required": [
          "regionId"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "region",
          "midi"
        ],
        "properties": {
          "region": {
            "type": "object"
          },
          "midi": {
            "type": "object",
            "required": [
              "channel_base",
              "channel",
              "is_drum_mode",
              "time_signature",
              "ticks_per_quarter",
              "midi_events"
            ],
            "properties": {
              "channel_base": {
                "type": "string",
                "enum": [
                  "one"
                ]
              },
              "channel": {
                "type": "integer"
              },
              "is_drum_mode": {
                "type": "boolean"
              },
              "time_signature": {
                "type": "string"
              },
              "ticks_per_quarter": {
                "type": "integer"
              },
              "midi_events": {
                "type": "array"
              }
            },
            "additionalProperties": true
          },
          "warnings": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "session_import_audio",
      "title": "Import Audio",
      "description": "Import audio files into the session (copied into the session's sound folder and sample-rate converted, like the editor's Import). Default: one new audio track per file, named after the file (or names[i]). mode \"to_track\" puts the files one after another on an existing audio track. Blocks until the copy is done. The playlist edits are one undo step; new tracks are not removed by undo.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "paths": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "minItems": 1,
            "description": "Absolute paths of audio files (wav, aiff, flac, mp3 if supported)"
          },
          "mode": {
            "type": "string",
            "enum": [
              "new_tracks",
              "to_track"
            ],
            "default": "new_tracks"
          },
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list)"
          },
          "position_samples": {
            "type": "integer",
            "minimum": 0,
            "description": "Timeline position for the first region (default 0)"
          },
          "names": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Track names for new tracks, in the order of paths"
          }
        },
        "required": [
          "paths"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "imported",
          "failed"
        ],
        "properties": {
          "mode": {
            "type": "string"
          },
          "imported": {
            "type": "array"
          },
          "failed": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "import_midi",
      "title": "Import MIDI",
      "description": "Import a standard MIDI file (.mid, up to 16 MB, starting with MThd) into the session without splitting channels. Pitch bend, channel pressure, note pressure, and CC 74 lists present in the file are prepared with Discrete interpolation so MPE expression plays back as written. Creates a new MIDI track when track_id is omitted, or places the region on the given MIDI track at position (samples, default 0). Returns the track and region ids.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "path": {
            "type": "string",
            "description": "Absolute path to a standard MIDI file (.mid)"
          },
          "track_id": {
            "type": "string",
            "description": "Optional MIDI track id (decimal string from tracks_list); a new MIDI track is created when absent"
          },
          "position": {
            "type": "integer",
            "minimum": 0,
            "description": "Timeline position in samples (default 0)"
          }
        },
        "required": [
          "path"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "regionId",
          "imported"
        ],
        "properties": {
          "path": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "track_id": {
            "type": "string"
          },
          "trackName": {
            "type": "string"
          },
          "newTrack": {
            "type": "boolean"
          },
          "regionId": {
            "type": "string"
          },
          "region_id": {
            "type": "string"
          },
          "regionName": {
            "type": "string"
          },
          "positionSample": {
            "type": "integer"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "imported": {
            "type": "array"
          }
        }
      }
    },
    {
      "name": "region_get_peaks",
      "title": "Region Peaks",
      "description": "Min/max peak pairs of an audio region for drawing its waveform, read from the session's peak files. Give width_px (number of pixels to fill) or samples_per_pixel. Values are linear (-1..1) with the region gain applied, without fades or envelope. Error -32002 means the peak file is still being built (just after import): retry. At most 40000 [min,max] pairs per call over all returned channels (width x channels); ask for one channel or a sub-range for more.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "width_px": {
            "type": "integer",
            "minimum": 1,
            "maximum": 40000
          },
          "samples_per_pixel": {
            "type": "number",
            "minimum": 1
          },
          "channel": {
            "type": "integer",
            "minimum": 0,
            "description": "One channel (default: all channels)"
          },
          "start_samples": {
            "type": "integer",
            "minimum": 0,
            "description": "Offset from the region start (default 0)"
          },
          "length_samples": {
            "type": "integer",
            "minimum": 1,
            "description": "Default: to the region end"
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "samplesPerPixel",
          "channels"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "samplesPerPixel": {
            "type": "number"
          },
          "npeaks": {
            "type": "integer"
          },
          "channels": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "channel": {
                  "type": "integer"
                },
                "peaks": {
                  "type": "array",
                  "items": {
                    "type": "array",
                    "items": {
                      "type": "number"
                    },
                    "minItems": 2,
                    "maxItems": 2
                  }
                }
              }
            }
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "meters_get",
      "title": "Meters",
      "description": "Per-route meter levels at each route's meter point (post-fader by default) plus master, in dBFS (null = silence). peakDb falls off like the mixer meters; maxPeakDb holds the highest peak. rmsDb is given when the route's meter type computes RMS (K-meter / RMS+Peak); ensure_rms:true switches routes to the RMS+Peak meter type so it does. No loudness here (loudness is null): live LUFS, true peak, correlation and bands are on the meter stream (meters_stream_info). Cheap: fine to poll at 10-20 Hz.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "route_ids": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Default: all tracks and buses"
          },
          "ensure_rms": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "routes",
          "master"
        ],
        "properties": {
          "sample": {
            "type": "integer"
          },
          "rolling": {
            "type": "boolean"
          },
          "routes": {
            "type": "array"
          },
          "master": {
            "type": [
              "object",
              "null"
            ]
          },
          "loudness": {
            "type": "null"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_set_fades",
      "title": "Set Region Fades",
      "description": "Set an audio region's fade-in and/or fade-out length (samples; 0 turns the fade off) and shape. Undoable.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "fade_in_samples": {
            "type": "integer",
            "minimum": 0
          },
          "fade_out_samples": {
            "type": "integer",
            "minimum": 0
          },
          "shape": {
            "type": "string",
            "enum": [
              "linear",
              "fast",
              "slow",
              "constant_power",
              "symmetric"
            ],
            "description": "Both fades"
          },
          "shape_in": {
            "type": "string",
            "enum": [
              "linear",
              "fast",
              "slow",
              "constant_power",
              "symmetric"
            ]
          },
          "shape_out": {
            "type": "string",
            "enum": [
              "linear",
              "fast",
              "slow",
              "constant_power",
              "symmetric"
            ]
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "region_set_envelope",
      "title": "Set Region Envelope",
      "description": "Replace an audio region's gain envelope. points: [[t_samples, gain], ...] with t relative to the region start (0..length) and gain linear 0..2 (1 = 0 dB). An empty array resets the envelope (flat, inactive). Undoable.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "points": {
            "type": "array",
            "items": {
              "type": "array",
              "items": {
                "type": "number"
              },
              "minItems": 2,
              "maxItems": 2
            }
          }
        },
        "required": [
          "region_id",
          "points"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "region_get_warp",
      "title": "Get Region Warp Map",
      "description": "Read an audio region's warp map (Live's warp markers): its anchors as {source_time, timeline_time} in seconds (and samples), whether it is warped, engine (live: stretched while it plays from the original files; render: plays files rendered by phase A; null: not warped), mode (smooth, mixed, crisp, repitch), followTempo (with clipBpm, effectiveAnchors and the quarters it spans), units {count, cached, stretchedSeconds, joinSamples}, speedRange, outOfRange, the original audio and what it plays. Read only.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          }
        },
        "required": [
          "region_id"
        ]
      }
    },
    {
      "name": "region_set_warp",
      "title": "Set Region Warp Map",
      "description": "Warp an audio region (Live's warp markers). Anchors pin moments of the ORIGINAL audio (source_time) to session times (timeline_time); between anchors the audio is stretched with RubberBand, before the first and after the last it plays at normal speed. Always rendered from the original take (never from an earlier warp) into interchange/<session>/audiofiles/warped/. Spans played at normal speed (unmoved, or shifted by whole samples) are copied sample for sample from the original; only stretched spans are re-synthesised, joined with 4 ms crossfades. Put an unmoved anchor on each side of what you move. engine live (the default; warp_set_options default_engine) changes the region in place (same id) and stretches while it plays, from a RAM cache filled ahead of the playhead, with the same samples as a render; engine render writes the files and replaces the region by a new region (new id, returned) with the same position, length, gain, envelope and fades. One undo step either way. An empty anchors list removes the map. Not for a region that follows the tempo (region_set_follow_tempo off first).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "engine": {
            "type": "string",
            "enum": [
              "live",
              "render"
            ],
            "description": "live (default): stretched as it plays, region kept in place; render: phase A files in audiofiles/warped/"
          },
          "mode": {
            "type": "string",
            "enum": [
              "smooth",
              "mixed",
              "crisp",
              "repitch",
              "beats",
              "tones",
              "texture",
              "complex",
              "complex_pro"
            ],
            "description": "How stretched spans sound (live only; render is always smooth): smooth for vocals, pads and mixes, mixed for guitars, keys and bass, crisp for drums, repitch for varispeed (the pitch follows the speed, like Live's Re-Pitch)"
          },
          "anchors": {
            "type": "array",
            "items": {
              "type": "object",
              "description": "One warp anchor (Live: a warp marker): the audio recorded at source_time plays at timeline_time. Give seconds, or samples with source_sample/timeline_sample.",
              "properties": {
                "source_time": {
                  "type": "number",
                  "minimum": 0,
                  "description": "Seconds into the region's ORIGINAL audio file (not the render)"
                },
                "timeline_time": {
                  "type": "number",
                  "description": "Session seconds where that audio should play"
                },
                "source_sample": {
                  "type": "integer",
                  "minimum": 0
                },
                "timeline_sample": {
                  "type": "integer"
                }
              }
            }
          },
          "semitones": {
            "type": "integer",
            "minimum": -48,
            "maximum": 48,
            "description": "Clip pitch shift in semitones (-48..+48)."
          },
          "cents": {
            "type": "number",
            "minimum": -50,
            "maximum": 50,
            "description": "Clip fine detune in cents (-50..+50)."
          },
          "formants": {
            "type": "number",
            "minimum": 0,
            "maximum": 100,
            "description": "Formant preservation amount (0..100) for complex_pro."
          },
          "preserve": {
            "type": "string",
            "description": "Beats mode transient preservation (transients, 1/4, 1/8, 1/16, 1/32)."
          },
          "transient_envelope": {
            "type": "number",
            "minimum": 0,
            "maximum": 100,
            "description": "Beats mode transient envelope (0..100)."
          },
          "transient_loop": {
            "type": "string",
            "enum": [
              "off",
              "forward",
              "pingpong"
            ],
            "description": "Beats mode transient loop mode."
          }
        },
        "required": [
          "region_id"
        ]
      }
    },
    {
      "name": "region_clear_warp",
      "title": "Clear Region Warp Map",
      "description": "Remove an audio region's warp map (live or rendered, and following the tempo): the region plays its original audio again, sample for sample (a live warp is cleared in place, a render gives a new region id, returned). One undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          }
        },
        "required": [
          "region_id"
        ]
      }
    },
    {
      "name": "region_set_follow_tempo",
      "title": "Region Follows Tempo",
      "description": "Make an audio region follow the session tempo map (Live: a warped clip in an arrangement whose tempo changes), or stop. Switching on keeps what plays now: the clip tempo is the session tempo at the region (or clip_bpm, which then changes the speed), and a span where the session tempo equals the clip tempo plays the original sample for sample. After that every tempo_set_points (or tempo change in the editor) re-places and re-stretches the region so each clip beat stays on its bar and beat; undo of the tempo change puts it back exactly. Moving the region moves it to new beats. Switching off keeps what plays now as fixed anchors. In place (same region id; a rendered warp is switched to live first). One undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "on": {
            "type": "boolean",
            "description": "true (default) to follow the tempo map, false to stop"
          },
          "clip_bpm": {
            "type": "number",
            "minimum": 20,
            "maximum": 999,
            "description": "The clip's own tempo; default: the session tempo at the region now (nothing changes)"
          },
          "mode": {
            "type": "string",
            "enum": [
              "smooth",
              "mixed",
              "crisp",
              "repitch"
            ],
            "description": "Warp mode for the stretched spans"
          }
        },
        "required": [
          "region_id"
        ]
      }
    },
    {
      "name": "region_set_warp_mode",
      "title": "Set Region Warp Mode",
      "description": "Change how a live-warped region's stretched spans sound: smooth (vocals, pads, mixes), mixed (guitars, keys, bass) crisp (drums: shorter window and shorter joins between units) or repitch (varispeed, like Live's Re-Pitch: no stretcher, the pitch rises and falls with the speed). Spans that play at normal speed are unchanged. In place, one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "mode": {
            "type": "string",
            "enum": [
              "smooth",
              "mixed",
              "crisp",
              "repitch"
            ]
          }
        },
        "required": [
          "region_id",
          "mode"
        ]
      }
    },
    {
      "name": "region_bake_warp",
      "title": "Bake Region Warp",
      "description": "Render a live warp (or what a following region plays now) into files in audiofiles/warped/, with the same samples it plays live, and replace the region by one that plays them (new region id, returned; it no longer follows the tempo). One undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          }
        },
        "required": [
          "region_id"
        ]
      }
    },
    {
      "name": "warp_status",
      "title": "Warp Engine Status",
      "description": "The live warp engine: how many regions are live-warped or follow the tempo, the RAM cache (units, MB, budget), renders (total, prefetch, inline, inlineWhileRolling: units rendered on the disk thread while the transport rolled, and waitedWhileRolling: reads that waited there for a unit still rendering, both of which should stay 0; failed, cancelled, renderSeconds, worstRenderMs), prefetchSeconds, defaultEngine, dspLoad, xruns and idle. wait_idle_ms waits until nothing is queued or rendering. Read only (reset clears the counters).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "wait_idle_ms": {
            "type": "integer",
            "minimum": 0,
            "maximum": 600000,
            "description": "Wait at most this long for the prefetch to finish"
          },
          "reset": {
            "type": "boolean",
            "description": "Reset the render counters and the xrun count after reading"
          }
        }
      }
    },
    {
      "name": "warp_set_options",
      "title": "Set Warp Engine Options",
      "description": "Tune the live warp engine for this run of the engine (not saved, not an undo step): cache_mb (16..16384, default 256: RAM for rendered units, least recently used dropped first), prefetch_seconds (1..120, default 10: how far ahead of the playhead units are rendered), default_engine (live or render: what region_set_warp uses when it is not told).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "cache_mb": {
            "type": "integer",
            "minimum": 16,
            "maximum": 16384
          },
          "prefetch_seconds": {
            "type": "number",
            "minimum": 1,
            "maximum": 120
          },
          "default_engine": {
            "type": "string",
            "enum": [
              "live",
              "render"
            ]
          }
        }
      }
    },
    {
      "name": "region_mute",
      "title": "Mute Region",
      "description": "Mute or unmute a region (muted defaults to true). Undoable.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          },
          "muted": {
            "type": "boolean"
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "region_remove",
      "title": "Remove Region",
      "description": "Remove a region from its playlist (the timeline). The source audio stays in the session. Undoable.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Region id (decimal string from track_get_regions)"
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "track_set_color",
      "title": "Set Track Color",
      "description": "Set a track or bus colour. Not undoable (Ardour keeps colours out of the undo history).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list)"
          },
          "color": {
            "type": "string",
            "pattern": "^#?[0-9a-fA-F]{6}$",
            "description": "#rrggbb"
          }
        },
        "required": [
          "track_id",
          "color"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "track_reorder",
      "title": "Reorder Tracks",
      "description": "Change track/bus order. Either track_id + index (0-based position among tracks and buses, master excluded) or order (route ids top to bottom; routes not listed keep their order after them). Not undoable.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list)"
          },
          "index": {
            "type": "integer",
            "minimum": 0
          },
          "order": {
            "type": "array",
            "items": {
              "type": "string"
            }
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "track_remove",
      "title": "Remove Track",
      "description": "Remove a track or bus (not master/monitor). This CANNOT be undone: ask the person first, then pass confirm:true. Save a snapshot first if in doubt.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list)"
          },
          "confirm": {
            "type": "boolean",
            "description": "Must be true"
          }
        },
        "required": [
          "track_id",
          "confirm"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "session_export_mix",
      "title": "Export Mix",
      "description": "Bounce the master bus to a WAV file (faster than realtime, freewheeling). Returns a job id at once; poll export_status {job_id} until state is done or failed. Or pass wait_ms to block up to that long. Range defaults to the session range. The finished job includes peak, true peak and integrated loudness of the bounce. Only one export runs at a time; transport is stopped while it runs.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "path": {
            "type": "string",
            "description": "Absolute output path ending in .wav (the folder must exist; an existing file is replaced)"
          },
          "format": {
            "type": "string",
            "enum": [
              "wav"
            ],
            "default": "wav"
          },
          "start_samples": {
            "type": "integer",
            "minimum": 0
          },
          "end_samples": {
            "type": "integer",
            "minimum": 0
          },
          "bit_depth": {
            "type": "integer",
            "enum": [
              16,
              24,
              32
            ],
            "default": 24,
            "description": "32 = float"
          },
          "normalize": {
            "type": "boolean",
            "default": false
          },
          "normalize_dbfs": {
            "type": "number",
            "maximum": 0,
            "minimum": -60,
            "default": 0
          },
          "wait_ms": {
            "type": "integer",
            "minimum": 0,
            "maximum": 600000,
            "description": "Block up to this long for the bounce to finish"
          },
          "sample_rate": {
            "type": "integer",
            "description": "Target export sample rate in Hz (e.g. 44100, 48000, 88200, 96000)."
          },
          "dither": {
            "type": "string",
            "enum": [
              "none",
              "rect",
              "tri",
              "shaped"
            ],
            "description": "Dither type for integer bit depths."
          },
          "mono": {
            "type": "boolean",
            "description": "Export a mono downmix (1 channel)."
          },
          "realtime": {
            "type": "boolean",
            "description": "Run export in realtime mode."
          }
        },
        "required": [
          "path"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "jobId",
          "state"
        ],
        "properties": {
          "jobId": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "running",
              "done",
              "failed"
            ]
          },
          "path": {
            "type": "string"
          },
          "progress": {
            "type": "number"
          },
          "analysis": {
            "type": [
              "object",
              "null"
            ]
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "export_status",
      "title": "Export Status",
      "description": "State of a session_export_mix job (running/done/failed, progress 0..1, analysis when done). Without job_id, lists every job since the session was opened.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "job_id": {
            "type": "string"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "session_list_snapshots",
      "title": "List Snapshots",
      "description": "List the session's snapshots (.ardour files in the session folder) and which one is open. Opening another snapshot from MCP is not supported: it reloads the session and this server with it.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "current",
          "snapshots"
        ],
        "properties": {
          "current": {
            "type": "string"
          },
          "snapshots": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "playlist_list",
      "title": "List Track Playlists",
      "description": "List every playlist of an audio track: the one it plays (active; the comp) and the others, with which are takes (named \"<track>.take N\"), region count and extent. include_regions adds each playlist's regions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track route id (decimal string from tracks_list)"
          },
          "include_regions": {
            "type": "boolean",
            "description": "Default false"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "activePlaylistId",
          "playlists"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "activePlaylistId": {
            "type": "string"
          },
          "playlists": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "playlist_new",
      "title": "New Take Playlist",
      "description": "Create a playlist for an audio track. With no name it is the next take (\"<track>.take N\"), like a new Live take lane; with name, a plain playlist of that name. copy_active starts it as a copy of what the track plays now. It does not become active unless select is true. Playlist creation is not an undo step (Ardour keeps playlists until a cleanup).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track route id (decimal string from tracks_list)"
          },
          "name": {
            "type": "string",
            "minLength": 1,
            "maxLength": 200
          },
          "copy_active": {
            "type": "boolean",
            "description": "Default false"
          },
          "select": {
            "type": "boolean",
            "description": "Make it the track's active playlist (default false)"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "name",
          "isTake"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "isTake": {
            "type": "boolean"
          },
          "take": {
            "type": [
              "integer",
              "null"
            ]
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "playlist_select",
      "title": "Select Track Playlist",
      "description": "Make one of the track's playlists the one it plays (by playlist_id, or by name). Select a take to audition it, then select the comp again; comp_range always writes to the comp. Not an undo step; refused while recording.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track route id (decimal string from tracks_list)"
          },
          "playlist_id": {
            "type": "string",
            "description": "From playlist_list"
          },
          "name": {
            "type": "string",
            "minLength": 1
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "id",
          "name",
          "active"
        ],
        "properties": {
          "id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "active": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "take_list",
      "title": "List Takes",
      "description": "The track's comp (the playlist it plays, when that is not a take) and its takes in take order, each with its regions (positions, lengths, gain, fades), like Live's take lanes. Recording passes land on the comp and also go into a new take (recordTakes, session option hx-record-takes).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track route id (decimal string from tracks_list)"
          },
          "include_regions": {
            "type": "boolean",
            "description": "Default true"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "comp",
          "takes"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "comp": {
            "type": [
              "object",
              "null"
            ]
          },
          "takes": {
            "type": "array"
          },
          "auditioning": {
            "type": "boolean"
          },
          "recordTakes": {
            "type": "boolean"
          },
          "sampleRate": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "comp_range",
      "title": "Comp a Range from a Take",
      "description": "Copy a time range from one take onto the track's comp with a crossfade at each join, as ONE undo step (session_undo restores the comp). The take plays alone from start + xfade/2 to end - xfade/2; the comp is untouched before start - xfade/2 and after end + xfade/2; each join is an xfade-long crossfade centred on start and on end. Comp regions inside the range are removed, those across a join are trimmed (a region across both joins is split). Gain, envelope and fades inside the copied take regions come along. Give the range as start_sample + end_sample, or start + end in seconds. Fixes afterwards stay clip edits on the comp regions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track route id (decimal string from tracks_list)"
          },
          "take": {
            "type": "integer",
            "minimum": 1,
            "description": "Take number (from take_list)"
          },
          "take_playlist_id": {
            "type": "string",
            "description": "Or the take's playlist id"
          },
          "start_sample": {
            "type": "integer",
            "minimum": 0
          },
          "end_sample": {
            "type": "integer",
            "minimum": 1
          },
          "start": {
            "type": "number",
            "minimum": 0,
            "description": "Seconds"
          },
          "end": {
            "type": "number",
            "exclusiveMinimum": 0,
            "description": "Seconds"
          },
          "xfade_ms": {
            "type": "number",
            "minimum": 0,
            "maximum": 500,
            "description": "Crossfade length at each join (default 10 ms; 0 = hard cut)"
          },
          "shape": {
            "type": "string",
            "enum": [
              "linear",
              "fast",
              "slow",
              "constant_power",
              "symmetric"
            ],
            "description": "Crossfade shape (default linear)"
          },
          "comp_playlist_id": {
            "type": "string",
            "description": "Default: the playlist the track plays (must not be a take)"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "compPlaylistId",
          "takePlaylistId",
          "startSample",
          "endSample",
          "xfadeSamples",
          "joins",
          "addedRegionIds"
        ],
        "properties": {
          "compPlaylistId": {
            "type": "string"
          },
          "takePlaylistId": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "xfadeSamples": {
            "type": "integer"
          },
          "joins": {
            "type": "array"
          },
          "addedRegionIds": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "removedRegionIds": {
            "type": "array"
          },
          "trimmedRegionIds": {
            "type": "array"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_set_sidechain",
      "title": "Set Plug-in Sidechain",
      "description": "Hypnomix: feed a plug-in's sidechain (key) input from another track, or from nothing. Makes a sidechain send on the source (pre-fader by default: after its plug-ins, before its fader, like Live's \"Post FX\"), connected to the plug-in's sidechain input; adds that input if the plug-in has sidechain pins but no input yet. Any feed it had before is removed once the new one is in place. A plug-in switch labelled \"Sidechain\" (ACE Compressor, ACE Expander) is switched on with a source and off without one unless set_switch is false. Not in the undo history: call again with previousSources to put it back. Read it with plugin_get_sidechain; the gain reduction shows in plugin_get_description's output ports.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id of the track with the plug-in (tracks_list)"
          },
          "plugin_index": {
            "type": "integer",
            "minimum": 0,
            "description": "Plug-in index on that track (track_get_info plugins[].index)"
          },
          "source_track_id": {
            "type": [
              "string",
              "null"
            ],
            "description": "Route id of the track that keys it, or \"none\" / null to disconnect"
          },
          "tap": {
            "type": "string",
            "enum": [
              "pre_fx",
              "pre_fader",
              "post_fader"
            ],
            "description": "Where the source is tapped (default pre_fader)"
          },
          "set_switch": {
            "type": "boolean",
            "description": "Also switch the plug-in's own Sidechain switch on/off (default true)"
          }
        },
        "required": [
          "track_id",
          "plugin_index",
          "source_track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "plugin_get_sidechain",
      "title": "Get Plug-in Sidechains",
      "description": "Hypnomix: what feeds plug-in sidechains. track_id + plugin_index: that plug-in; track_id: every plug-in on the track; nothing: every plug-in in the session that can take a key. Each entry: canSidechain, sidechainPins, hasSidechainInput, the plug-in's Sidechain switch, and sources [{trackId, name, kind send|direct, tap, sendDb}].",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "plugin_index": {
            "type": "integer",
            "minimum": 0
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "sidechains"
        ],
        "properties": {
          "sidechains": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "group_create",
      "title": "Create Group Track",
      "description": "Hypnomix: a group track as Live has it: an Ardour route group plus its subgroup bus, made together. The tracks' outputs are routed to the new bus (named like the group), the bus goes to the master, and the bus sits right above its tracks, which move together under it. The bus fader is the group fader; the members' own faders, mutes and solos stay independent unless gain / mute / solo is true (shared through the route group). All tracks need the same number of output channels and must not be in another group. Not in the undo history: group_delete undoes it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string",
            "minLength": 1
          },
          "track_ids": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "minItems": 1
          },
          "gain": {
            "type": "boolean",
            "description": "members' faders move together (default false)"
          },
          "relative": {
            "type": "boolean",
            "description": "shared gain moves relatively (default true)"
          },
          "mute": {
            "type": "boolean",
            "description": "muting one mutes all (default false)"
          },
          "solo": {
            "type": "boolean",
            "description": "soloing one solos all (default false)"
          },
          "color": {
            "type": "string",
            "pattern": "^#?[0-9a-fA-F]{6}$"
          }
        },
        "required": [
          "name",
          "track_ids"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "group_add",
      "title": "Add Tracks to Group",
      "description": "Hypnomix: add tracks to a group: they join the route group, their outputs go to the group bus, and they move under it. They must not be in another group, and need as many output channels as the bus has inputs. Not in the undo history: group_remove undoes it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "group_id": {
            "type": "string"
          },
          "track_ids": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "minItems": 1
          }
        },
        "required": [
          "group_id",
          "track_ids"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "group_remove",
      "title": "Remove Tracks from Group",
      "description": "Hypnomix: take tracks out of a group: they leave the route group and, when they were routed to its bus, their outputs go to the master again (members of a plain route group, or routed elsewhere, keep their routing; they keep their place). Taking the last ones out removes the group and its bus; when the bus has plug-ins or sends that needs confirm:true (ask first). Not in the undo history: group_add undoes it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "group_id": {
            "type": "string"
          },
          "track_ids": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "minItems": 1
          },
          "confirm": {
            "type": "boolean"
          }
        },
        "required": [
          "group_id",
          "track_ids"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "group_delete",
      "title": "Ungroup",
      "description": "Hypnomix: ungroup (Live's Ungroup): every member routed to the group bus goes to the master again (others keep their routing), the group bus is removed and the route group with it. When the bus has plug-ins or sends that needs confirm:true (ask first). Not in the undo history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "group_id": {
            "type": "string"
          },
          "confirm": {
            "type": "boolean"
          }
        },
        "required": [
          "group_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "group_set",
      "title": "Set Group Properties",
      "description": "Hypnomix: rename a group (and its bus), choose what its members share (gain, relative, mute, solo), switch the group on or off (active), fold or unfold it (folded: Ardour hides the members' lanes) and set its colour (group and bus). Only the fields given change. Not in the undo history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "group_id": {
            "type": "string"
          },
          "name": {
            "type": "string",
            "minLength": 1
          },
          "gain": {
            "type": "boolean"
          },
          "relative": {
            "type": "boolean"
          },
          "mute": {
            "type": "boolean"
          },
          "solo": {
            "type": "boolean"
          },
          "active": {
            "type": "boolean"
          },
          "folded": {
            "type": "boolean"
          },
          "color": {
            "type": "string",
            "pattern": "^#?[0-9a-fA-F]{6}$"
          }
        },
        "required": [
          "group_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "group_list",
      "title": "List Groups",
      "description": "Hypnomix: every route group with its subgroup bus (busId, or null for a plain route group), what it shares, folded, colour and members [{trackId, name, routedToBus}] in track order.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "groups"
        ],
        "properties": {
          "groups": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "device_watch",
      "title": "Watch Device Signal",
      "description": "Tap a plug-in's input and output for live spectrum (64 log-spaced 1/6-oct bins, 20 Hz-20 kHz, dBFS floor -120) and/or dynamics (50 ms blocks with in_rms, in_peak, out_rms, out_peak, gr) in the meter stream under frame.devices[\"<route_id>/<device_index>\"]. Cap of 8 watched devices; unwatched automatically on session close.",
      "inputSchema": {
        "type": "object",
        "required": [
          "route",
          "device",
          "kinds"
        ],
        "properties": {
          "route": {
            "type": "string",
            "description": "Route ID, as tracks_list gives it."
          },
          "device": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the route."
          },
          "kinds": {
            "type": "array",
            "items": {
              "type": "string",
              "enum": [
                "spectrum",
                "dynamics"
              ]
            },
            "minItems": 1,
            "description": "Analysis kinds to stream for this device."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "watching"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "watching": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "device_unwatch",
      "title": "Unwatch Device Signal",
      "description": "Stop tapping a watched plug-in's input and output for the meter stream.",
      "inputSchema": {
        "type": "object",
        "required": [
          "route",
          "device"
        ],
        "properties": {
          "route": {
            "type": "string",
            "description": "Route ID, as tracks_list gives it."
          },
          "device": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the route."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "watching"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "watching": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "device_response",
      "title": "Device Frequency Response",
      "description": "Return a plug-in's real magnitude response (dB) at the 64 log-spaced frequencies (20 Hz-20 kHz). Supported for built-in ACE EQ (urn:ardour:a-eq); returns error 'no response' for plug-ins that cannot provide one.",
      "inputSchema": {
        "type": "object",
        "required": [
          "route",
          "device"
        ],
        "properties": {
          "route": {
            "type": "string",
            "description": "Route ID, as tracks_list gives it."
          },
          "device": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the route."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "freqs",
          "db"
        ],
        "properties": {
          "freqs": {
            "type": "array",
            "items": {
              "type": "number"
            }
          },
          "db": {
            "type": "array",
            "items": {
              "type": "number"
            }
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "meters_stream_info",
      "title": "Meter Stream",
      "description": "Where the live meter stream is: a WebSocket on its own loopback port, ws://127.0.0.1:PORT/meters?token=TOKEN (the token is only given here; Origin must be absent or loopback). About 20 frames a second: per-route peak / RMS / momentary, short-term and integrated LUFS / estimated true peak / correlation / 8 band levels, the master's the same, the playhead sample and rolling state, and the Hypnomix Probe / Main readings. Measured off the audio thread (cpuPercent is the analysis thread's cost).",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "running",
          "url",
          "rateHz"
        ],
        "properties": {
          "running": {
            "type": "boolean"
          },
          "url": {
            "type": [
              "string",
              "null"
            ]
          },
          "port": {
            "type": [
              "integer",
              "null"
            ]
          },
          "path": {
            "type": "string"
          },
          "token": {
            "type": [
              "string",
              "null"
            ]
          },
          "rateHz": {
            "type": "number"
          },
          "blockMs": {
            "type": "number"
          },
          "frames": {
            "type": "integer"
          },
          "clients": {
            "type": "integer"
          },
          "routesMeasured": {
            "type": "integer"
          },
          "droppedFrames": {
            "type": "integer"
          },
          "cpuPercent": {
            "type": "number"
          },
          "tickMs": {
            "type": "number"
          },
          "error": {
            "type": "string"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "track_bounce",
      "title": "Bounce One Track",
      "description": "Bounce one track or bus through its own chain (its output: after its plug-ins, fader and pan; not its sends, not the master) to a WAV, for review A/Bs. Offline, like session_export_mix, and shares its job list: poll export_status, or give wait_ms. A muted track bounces silent (the reply says muted), and so does one silenced by another track's solo (silencedBySolo). Range: start_samples/end_samples, or the session range; at most 2 hours.",
      "inputSchema": {
        "type": "object",
        "required": [
          "track_id",
          "path"
        ],
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (tracks_list)"
          },
          "path": {
            "type": "string",
            "description": "Absolute path ending in .wav; the folder must exist"
          },
          "start_samples": {
            "type": "integer",
            "minimum": 0
          },
          "end_samples": {
            "type": "integer",
            "minimum": 1
          },
          "bit_depth": {
            "type": "integer",
            "enum": [
              16,
              24,
              32
            ]
          },
          "wait_ms": {
            "type": "integer",
            "minimum": 0,
            "maximum": 600000,
            "description": "Block until the bounce ends or this many ms pass"
          },
          "realtime": {
            "type": "boolean",
            "description": "Bounce at real-time pace instead of freewheeling (the disk thread at playback speed, as when you listen); the first few thousand samples carry the transport's start declick"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "jobId",
          "state",
          "path",
          "trackId"
        ],
        "properties": {
          "jobId": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "running",
              "done",
              "failed"
            ]
          },
          "path": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "trackName": {
            "type": "string"
          },
          "muted": {
            "type": "boolean"
          },
          "silencedBySolo": {
            "type": "boolean"
          },
          "analysis": {
            "type": [
              "object",
              "null"
            ]
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "session_get_card",
      "title": "Get Song Card",
      "description": "The song card kept in the session file (the session's extra XML): key, tempo, notes, genre, target LUFS, ceiling dBTP, and when it was last set. card is null when the session has none.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "card"
        ],
        "properties": {
          "card": {
            "type": [
              "object",
              "null"
            ]
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "session_set_card",
      "title": "Set Song Card",
      "description": "Set fields of the song card (kept in the session file when it is saved: session_save). Fields left out keep their value; a field given as null is removed; clear:true starts from an empty card. tempo is the card's note of the song's tempo, not the session tempo map.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "key": {
            "type": [
              "string",
              "null"
            ],
            "maxLength": 40,
            "description": "e.g. \"A minor\""
          },
          "tempo": {
            "type": [
              "number",
              "null"
            ],
            "minimum": 20,
            "maximum": 999
          },
          "notes": {
            "type": [
              "string",
              "null"
            ],
            "maxLength": 20000
          },
          "genre": {
            "type": [
              "string",
              "null"
            ],
            "maxLength": 80
          },
          "target_lufs": {
            "type": [
              "number",
              "null"
            ],
            "minimum": -40,
            "maximum": 0
          },
          "ceiling_dbtp": {
            "type": [
              "number",
              "null"
            ],
            "minimum": -12,
            "maximum": 0
          },
          "clear": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "card"
        ],
        "properties": {
          "card": {
            "type": [
              "object",
              "null"
            ]
          },
          "dirty": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      }
    },
    {
      "name": "cue_list",
      "title": "List Cue Slots",
      "description": "Read the Session view clip grid (Ardour's cue slots, 16 per track): for each track, its filled slots (or every slot with all_slots) with the clip's name, region id, state (stopped, waiting_to_start, running, waiting_to_switch, waiting_to_stop, ...), launch style, quantization, follow actions, gain, tempo and length (estimatedTempo is the loader's guess and is not saved: after a reopen it reads the stored tempo), which slot is playing and how far through it is; plus the transport sample. Read only.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Only this track (else every track)"
          },
          "all_slots": {
            "type": "boolean",
            "description": "List empty slots too"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true
      }
    },
    {
      "name": "cue_set_clip",
      "title": "Set Cue Slot Clip",
      "description": "Put a clip into a track's cue slot (Session view): a copy of an Arrangement region (region_id), an audio file (file: an absolute path, copied into the session like an import), or clear:true to empty the slot. Waits until the slot holds it (the engine loads clips in the background), then applies any settings given (launch_style, quantize, follow_action, tempo, ...) and returns the slot. Shows the track on the Cue page. Not an undo step (like dragging into a slot). A track with a clip in any slot stops playing its Arrangement regions (Ardour's triggerbox-overrides-disk-monitoring), and clearing the slot (clear:true) brings them back at once: put clips on a track of their own.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track id (decimal string from tracks_list)"
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15,
            "description": "Slot (scene row) from 0; 16 per track"
          },
          "region_id": {
            "type": "string",
            "description": "Region id: a copy of it goes into the slot"
          },
          "file": {
            "type": "string",
            "description": "Absolute path of an audio file (MIDI file for a MIDI track)"
          },
          "clear": {
            "type": "boolean",
            "description": "true: empty the slot"
          },
          "show": {
            "type": "boolean",
            "description": "Show the track on the Cue page (default true)"
          },
          "launch_style": {
            "type": "string",
            "enum": [
              "oneshot",
              "trigger",
              "retrigger",
              "gate",
              "toggle",
              "repeat"
            ],
            "description": "oneshot (default): plays on; trigger/retrigger: re-clicking restarts from the start on the quantize grid; gate: plays while held and stops on cue_unbang; toggle: second launch stops it; repeat: repeats every quantization step while held and stops on cue_unbang"
          },
          "legato": {
            "type": "boolean",
            "description": "Legato mode: launching this clip on a playing track takes over the previous clip's play position"
          },
          "quantize": {
            "type": "string",
            "enum": [
              "global",
              "none",
              "8bars",
              "4bars",
              "2bars",
              "bar",
              "half",
              "beat",
              "eighth",
              "sixteenth",
              "thirtysecond"
            ],
            "description": "When a launch (or a switch from the playing clip) happens: 'global' follows the global launch quantization set by cue_set_global_quantize; 'bar' by default"
          },
          "follow_action": {
            "type": "string",
            "enum": [
              "none",
              "stop",
              "again",
              "next",
              "prev",
              "first",
              "last",
              "jump"
            ],
            "description": "What happens after the clip has played follow_count times: again = loop (the default), next/prev = the next/previous filled slot on this track, stop, jump = one of jump_targets"
          },
          "jump_targets": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0,
              "maximum": 15
            },
            "description": "Slots a 'jump' follow action picks from"
          },
          "follow_action2": {
            "type": "string",
            "enum": [
              "none",
              "stop",
              "again",
              "next",
              "prev",
              "first",
              "last",
              "jump"
            ],
            "description": "The other follow action, taken with follow_probability percent chance"
          },
          "jump_targets2": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0,
              "maximum": 15
            }
          },
          "follow_probability": {
            "type": "number",
            "minimum": 0,
            "maximum": 100,
            "description": "Percent chance of follow_action2 instead of follow_action"
          },
          "follow_count": {
            "type": "integer",
            "minimum": 1,
            "maximum": 128,
            "description": "Plays before the follow action"
          },
          "follow_length_bars": {
            "type": "integer",
            "minimum": 0,
            "maximum": 1024,
            "description": "Take the follow action after this many bars instead of the clip's own length; 0 = the clip's length"
          },
          "gain_db": {
            "type": "number",
            "minimum": -60,
            "maximum": 12,
            "description": "The clip's own gain"
          },
          "stretchable": {
            "type": "boolean",
            "description": "Stretch the clip to the session tempo (from its own tempo)"
          },
          "tempo": {
            "type": "number",
            "minimum": 20,
            "maximum": 400,
            "description": "The clip's own BPM (what it was played at); with stretchable it plays at the session tempo"
          },
          "beats": {
            "type": "number",
            "exclusiveMinimum": 0,
            "maximum": 4096,
            "description": "The clip's length in beats (sets its tempo from its length: a 2-bar loop in 4/4 is 8)"
          },
          "cue_isolated": {
            "type": "boolean",
            "description": "Ignore scene launches"
          },
          "name": {
            "type": "string",
            "description": "The clip's name"
          }
        },
        "required": [
          "track_id",
          "slot"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "cue_set_props",
      "title": "Set Cue Slot Settings",
      "description": "Change a cue slot's settings: launch style, quantization, follow actions (loop, next, stop, jump), follow count and length, gain, its own tempo or length in beats (with stretchable it then plays at the session tempo), cue isolation and name. Returns the slot.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track id (decimal string from tracks_list)"
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15,
            "description": "Slot (scene row) from 0; 16 per track"
          },
          "launch_style": {
            "type": "string",
            "enum": [
              "oneshot",
              "trigger",
              "retrigger",
              "gate",
              "toggle",
              "repeat"
            ],
            "description": "oneshot (default): plays on; trigger/retrigger: re-clicking restarts from the start on the quantize grid; gate: plays while held and stops on cue_unbang; toggle: second launch stops it; repeat: repeats every quantization step while held and stops on cue_unbang"
          },
          "legato": {
            "type": "boolean",
            "description": "Legato mode: launching this clip on a playing track takes over the previous clip's play position"
          },
          "quantize": {
            "type": "string",
            "enum": [
              "global",
              "none",
              "8bars",
              "4bars",
              "2bars",
              "bar",
              "half",
              "beat",
              "eighth",
              "sixteenth",
              "thirtysecond"
            ],
            "description": "When a launch (or a switch from the playing clip) happens: 'global' follows the global launch quantization set by cue_set_global_quantize; 'bar' by default"
          },
          "follow_action": {
            "type": "string",
            "enum": [
              "none",
              "stop",
              "again",
              "next",
              "prev",
              "first",
              "last",
              "jump"
            ],
            "description": "What happens after the clip has played follow_count times: again = loop (the default), next/prev = the next/previous filled slot on this track, stop, jump = one of jump_targets"
          },
          "jump_targets": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0,
              "maximum": 15
            },
            "description": "Slots a 'jump' follow action picks from"
          },
          "follow_action2": {
            "type": "string",
            "enum": [
              "none",
              "stop",
              "again",
              "next",
              "prev",
              "first",
              "last",
              "jump"
            ],
            "description": "The other follow action, taken with follow_probability percent chance"
          },
          "jump_targets2": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0,
              "maximum": 15
            }
          },
          "follow_probability": {
            "type": "number",
            "minimum": 0,
            "maximum": 100,
            "description": "Percent chance of follow_action2 instead of follow_action"
          },
          "follow_count": {
            "type": "integer",
            "minimum": 1,
            "maximum": 128,
            "description": "Plays before the follow action"
          },
          "follow_length_bars": {
            "type": "integer",
            "minimum": 0,
            "maximum": 1024,
            "description": "Take the follow action after this many bars instead of the clip's own length; 0 = the clip's length"
          },
          "gain_db": {
            "type": "number",
            "minimum": -60,
            "maximum": 12,
            "description": "The clip's own gain"
          },
          "stretchable": {
            "type": "boolean",
            "description": "Stretch the clip to the session tempo (from its own tempo)"
          },
          "tempo": {
            "type": "number",
            "minimum": 20,
            "maximum": 400,
            "description": "The clip's own BPM (what it was played at); with stretchable it plays at the session tempo"
          },
          "beats": {
            "type": "number",
            "exclusiveMinimum": 0,
            "maximum": 4096,
            "description": "The clip's length in beats (sets its tempo from its length: a 2-bar loop in 4/4 is 8)"
          },
          "cue_isolated": {
            "type": "boolean",
            "description": "Ignore scene launches"
          },
          "name": {
            "type": "string",
            "description": "The clip's name"
          },
          "follow_length_beats": {
            "type": "integer",
            "minimum": 0,
            "description": "Follow action length beats component."
          },
          "follow_length_sixteenths": {
            "type": "integer",
            "minimum": 0,
            "description": "Follow action length sixteenths component."
          },
          "semitones": {
            "type": "integer",
            "minimum": -48,
            "maximum": 48,
            "description": "Clip pitch shift in semitones (-48..+48)."
          },
          "cents": {
            "type": "number",
            "minimum": -50,
            "maximum": 50,
            "description": "Clip fine detune in cents (-50..+50)."
          },
          "loop_start": {
            "type": "number",
            "minimum": 0,
            "description": "Clip loop start in beats."
          },
          "loop_end": {
            "type": "number",
            "minimum": 0,
            "description": "Clip loop end in beats."
          }
        },
        "required": [
          "track_id",
          "slot"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "cue_launch",
      "title": "Launch Cue Slot",
      "description": "Launch a track's clip (a mouse-down/click on its slot): it starts on the slot's quantization (or Global Quantization when set to 'global'); a clip already playing on the track stops there and this one takes over. Starts the transport if it is stopped. Refused (-32003) while an export runs.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track id (decimal string from tracks_list)"
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15,
            "description": "Slot (scene row) from 0; 16 per track"
          },
          "velocity": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          },
          "wait": {
            "type": "boolean",
            "description": "Wait for the audio thread to consume the launch before replying (default true; set false for lowest-latency fire-and-forget)"
          }
        },
        "required": [
          "track_id",
          "slot"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "cue_unbang",
      "title": "Release Cue Slot",
      "description": "Release (mouse-up / note-off) a cue slot. Stops Gate clips immediately and stops Repeat clips at the next quantization boundary (or cancels if waiting to start). Ignored by OneShot, Trigger/ReTrigger, and Toggle clips.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track id (decimal string from tracks_list)"
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15,
            "description": "Slot (scene row) from 0; 16 per track"
          },
          "wait": {
            "type": "boolean",
            "description": "Wait for the audio thread to consume the release before replying (default true; set false for lowest-latency fire-and-forget)"
          }
        },
        "required": [
          "track_id",
          "slot"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "cue_set_global_quantize",
      "title": "Set Global Launch Quantization",
      "description": "Set the session's Global Launch Quantization (default 'bar'). Used by cue clips whose quantization is set to 'global' and by quantized clip stops (cue_stop). Alias: session_set_global_quantize.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "quantize": {
            "type": "string",
            "enum": [
              "none",
              "8bars",
              "4bars",
              "2bars",
              "bar",
              "half",
              "beat",
              "eighth",
              "sixteenth",
              "thirtysecond"
            ],
            "description": "Global launch quantization value."
          }
        },
        "required": [
          "quantize"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "cue_stop",
      "title": "Stop Cue Clips",
      "description": "Stop a track's playing clip (track_id), or every clip (no track_id): at the clip's quantization, or at once with now:true. The transport keeps rolling. Refused (-32003) while an export runs.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track id (decimal string from tracks_list)"
          },
          "now": {
            "type": "boolean",
            "description": "Stop at once instead of at the quantization"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "cue_back_to_arrangement",
      "title": "Back to Arrangement",
      "description": "Return all tracks (or one track when track_id is given) from Session view precedence back to their Arrangement playlists without stopping the transport. Stops any active or queued Session clips on the target track(s) and clears their sessionDiffersFromArrangement latch. Alias: session_back_to_arrangement.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Optional track id (decimal string from tracks_list). Omit to return every track to the Arrangement."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "scene_launch",
      "title": "Launch Scene",
      "description": "Launch a scene: every track's clip in that slot row starts on its quantization (a track whose slot in the row is empty stops its clip; cue-isolated slots are left alone). Starts the transport if it is stopped. Refused (-32003) while an export runs.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15,
            "description": "Scene (slot row) from 0"
          }
        },
        "required": [
          "scene"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "ab_list",
      "title": "List Track Playlists",
      "description": "For each track (or one), the playlists it can play: the one it plays now and its others (for example the 'B <finding>' versions a hypnomix A/B session holds), with region counts. Read only.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Only this track"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true
      }
    },
    {
      "name": "ab_use_playlist",
      "title": "Use Track Playlist",
      "description": "Switch which of its playlists a track plays (A/B of a clip fix: the original or a fixed copy), by playlist_id or playlist_name from ab_list. Instant and seamless while playing; not an undo step (like the editor's playlist button).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track id (decimal string from tracks_list)"
          },
          "playlist_id": {
            "type": "string",
            "description": "Playlist id (decimal string from ab_list)"
          },
          "playlist_name": {
            "type": "string"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      }
    },
    {
      "name": "midi_ports_list",
      "title": "List MIDI Ports",
      "description": "The MIDI ports outside the session: controllers, virtual sources made by other apps, the virtual keyboard, and on the Dummy backend its midi_capture / midi_playback ports. Direction 'input' (default) lists ports whose data comes into HypnoMix (what a track's MIDI input connects to); 'output' lists ports HypnoMix sends to. Each port: full name (what the other midi tools take), pretty and hardware names, physical, flags (music, control, selection, virtual, mpe: as set with midi_port_set_flags, kept in the user's port_metadata file), and the tracks connected to it. Read only.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "direction": {
            "type": "string",
            "enum": [
              "input",
              "output",
              "all"
            ],
            "description": "input (default), output or all"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true
      }
    },
    {
      "name": "midi_port_set_flags",
      "title": "Set MIDI Port Flags",
      "description": "Mark a MIDI port: music (note data: new MIDI tracks auto-connect only to music ports, or to ports with no flags at all), control (a control surface's port: tracks never auto-connect to it; music and control exclude each other), selection (follows the selected track), mpe (an MPE controller: one channel per sounding note; metadata the track MPE setup will use). Each flag given is set (true) or cleared (false); flags not given are left alone. Port by full name from midi_ports_list (or a unique pretty name). Saved at once in the user's port_metadata file for this backend, not in the session, and not an undo step: the result's 'previous' holds the flags before, to put them back.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "port": {
            "type": "string",
            "minLength": 1,
            "description": "Full port name from midi_ports_list (or a unique pretty name)"
          },
          "music": {
            "type": "boolean"
          },
          "control": {
            "type": "boolean"
          },
          "selection": {
            "type": "boolean"
          },
          "mpe": {
            "type": "boolean"
          }
        },
        "required": [
          "port"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_track_connect_input",
      "title": "Connect Track MIDI Input",
      "description": "Connect a track's MIDI input to a MIDI input port (a controller, a virtual source, a Dummy midi_capture port) by its full name from midi_ports_list (or a unique pretty name). exclusive: true first disconnects every other connection of that input. Connections are not undo steps in HypnoMix (as in Ardour): the result's 'previous' lists the connections before, so midi_track_disconnect_input and this tool can put them back. Saved with the session.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$",
            "description": "Track id (decimal string from tracks_list)"
          },
          "port": {
            "type": "string",
            "minLength": 1,
            "description": "Full port name from midi_ports_list (or a unique pretty name)"
          },
          "exclusive": {
            "type": "boolean",
            "description": "Disconnect the input's other connections first (default false)"
          }
        },
        "required": [
          "track_id",
          "port"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_track_disconnect_input",
      "title": "Disconnect Track MIDI Input",
      "description": "Disconnect a track's MIDI input from one port (port given), or from everything (port omitted). Not an undo step: the result's 'previous' lists the connections before, to restore them with midi_track_connect_input.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$",
            "description": "Track id (decimal string from tracks_list)"
          },
          "port": {
            "type": "string",
            "minLength": 1,
            "description": "Full port name; omit to disconnect all"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_monitor_get",
      "title": "MIDI Input Monitor",
      "description": "What a track's MIDI input is receiving, per channel, for checking an MPE controller. The first call attaches a lock-free tap to the track's first MIDI input port (it changes nothing in the session and nothing that is heard) and returns an empty state; later calls return: per channel (only channels with events unless all_channels) its role in the zone (from an MPE Configuration Message if one was seen, else lower zone assumed), active notes, bend (raw 0..16383 and semitones, using the range from RPN 0 if seen on that channel or, newer, on another member channel of its zone, else 48 on members and 2 on the global channel: track MPE settings do not exist yet), pressure, slide (CC 74), the last RPN (pitch_bend_range, mpe_configuration, ...), counts, events per second (last full second), and flags: expressionAfterNoteOn (a bend, pressure or CC 74 at a note-on's own sample time but after it: initial values arrived late), noteOnsWithInitialValues, bendOffCentreAtNoteOff, staleBendAtNoteOn (a note-on on a channel whose bend was left off centre since the last note-off), channelReuse (a note-on on a channel that already sounds a note). recent: decoded events with an index; pass nextSince back as since to get only newer ones (the ring keeps the last 4096; 'missed' counts those dropped before you read them). Times are engine sample times. reset: true clears the state before the next event arrives. Read only.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$",
            "description": "Track id (decimal string from tracks_list)"
          },
          "since": {
            "type": "integer",
            "minimum": 0,
            "description": "Return events with index >= since (nextSince of the previous call); a since beyond the event count (the monitor was reset) reads from 0"
          },
          "max_events": {
            "type": "integer",
            "minimum": 0,
            "maximum": 4096,
            "description": "At most this many of the newest events (default 64; 0: state only)"
          },
          "all_channels": {
            "type": "boolean",
            "description": "All 16 channels, also those with no events"
          },
          "reset": {
            "type": "boolean",
            "description": "Clear the monitor's state and counts"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true
      }
    },
    {
      "name": "midi_monitor_stop",
      "title": "Stop MIDI Input Monitor",
      "description": "Detach the monitor tap from one track (track_id) or from every track. Nothing in the session changes.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$",
            "description": "Track id (decimal string from tracks_list)"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_get_mpe",
      "title": "Get Track MPE Mode",
      "description": "Read only. A MIDI track's MPE (MIDI Polyphonic Expression) mode: off, or the zone (lower: global channel 1, members 2 up; upper: global 16, members 15 down), the member count and the member and global pitch-bend ranges in semitones; the channel modes; whether recorded setup messages are kept out of playback; how many setup bursts were sent; and the first instrument plug-in with, for an Audio Unit, its own answer to whether it supports MPE (a hint only).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "MIDI track route id (decimal string from tracks_list)"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "name",
          "on",
          "zone",
          "members",
          "memberBendRange",
          "globalBendRange",
          "globalChannel",
          "memberChannels",
          "playbackChannelMode",
          "captureChannelMode",
          "recordedSetupFiltered",
          "setupsSent",
          "instrument"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "on": {
            "type": "boolean"
          },
          "zone": {
            "type": "string",
            "enum": [
              "off",
              "lower",
              "upper"
            ]
          },
          "members": {
            "type": [
              "integer",
              "null"
            ]
          },
          "memberBendRange": {
            "type": [
              "integer",
              "null"
            ]
          },
          "globalBendRange": {
            "type": [
              "integer",
              "null"
            ]
          },
          "globalChannel": {
            "type": [
              "integer",
              "null"
            ],
            "description": "1..16"
          },
          "memberChannels": {
            "type": "array",
            "items": {
              "type": "integer"
            },
            "description": "1..16, in allocation order"
          },
          "playbackChannelMode": {
            "type": "string",
            "enum": [
              "all",
              "filter",
              "force"
            ]
          },
          "captureChannelMode": {
            "type": "string",
            "enum": [
              "all",
              "filter",
              "force"
            ]
          },
          "recordedSetupFiltered": {
            "type": "boolean",
            "description": "true while MPE is on: recorded RPN/NRPN, data entry and reset-all-controllers messages are kept out of playback (nothing is deleted)"
          },
          "setupsSent": {
            "type": "integer",
            "description": "setup bursts the engine has sent to this track's instrument since the session was opened"
          },
          "instrument": {
            "type": [
              "object",
              "null"
            ],
            "properties": {
              "name": {
                "type": "string"
              },
              "type": {
                "type": "string",
                "enum": [
                  "AU",
                  "LV2",
                  "VST3",
                  "VST",
                  "LADSPA",
                  "Lua",
                  "other"
                ]
              },
              "supportsMpe": {
                "type": [
                  "boolean",
                  "null"
                ],
                "description": "an Audio Unit's own answer (kAudioUnitProperty_SupportsMPE); null when it cannot be asked"
              },
              "hint": {
                "type": "string"
              }
            }
          }
        }
      },
      "annotations": {
        "readOnlyHint": true
      }
    },
    {
      "name": "track_set_mpe",
      "title": "Set Track MPE Mode",
      "description": "Changes the track (one undo step). Turn a MIDI track's MPE mode on (zone lower or upper) or off. While on: the channel filter and force modes are refused; new recordings and new MIDI regions on the track play bend, channel pressure and CC 74 back exactly as recorded (Discrete); the engine sends the instrument the MPE setup (reset all controllers, the MPE Configuration Message RPN 6, then RPN 0 bend range on the global and every member channel, in that order) now, at session load, after a plug-in is added or replaced, on transport start and after every locate; recorded setup messages (RPN/NRPN, data entry, reset all controllers) are kept out of playback, nothing is deleted. Fields not given keep the track's current values (or the defaults 15 members, 48 and 2 semitones). Turning MPE off sends the instrument a Configuration Message with 0 members.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "MIDI track route id (decimal string from tracks_list)"
          },
          "zone": {
            "type": "string",
            "enum": [
              "off",
              "lower",
              "upper"
            ]
          },
          "members": {
            "type": "integer",
            "minimum": 1,
            "maximum": 15,
            "description": "member channels (default 15)"
          },
          "member_bend_range": {
            "type": "integer",
            "minimum": 0,
            "maximum": 96,
            "description": "member pitch-bend range in semitones (default 48)"
          },
          "global_bend_range": {
            "type": "integer",
            "minimum": 0,
            "maximum": 96,
            "description": "global channel pitch-bend range in semitones (default 2)"
          },
          "clear_channel_filter": {
            "type": "boolean",
            "description": "when the track uses a channel filter or force mode, set both back to all channels (undo puts them back); without it turning MPE on is refused"
          },
          "resend": {
            "type": "boolean",
            "description": "when nothing changes, send the setup to the instrument again"
          }
        },
        "required": [
          "track_id",
          "zone"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "name",
          "on",
          "zone",
          "members",
          "memberBendRange",
          "globalBendRange",
          "globalChannel",
          "memberChannels",
          "playbackChannelMode",
          "captureChannelMode",
          "recordedSetupFiltered",
          "setupsSent",
          "instrument",
          "changed",
          "channelModesCleared",
          "setupQueued",
          "undoable"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "on": {
            "type": "boolean"
          },
          "zone": {
            "type": "string",
            "enum": [
              "off",
              "lower",
              "upper"
            ]
          },
          "members": {
            "type": [
              "integer",
              "null"
            ]
          },
          "memberBendRange": {
            "type": [
              "integer",
              "null"
            ]
          },
          "globalBendRange": {
            "type": [
              "integer",
              "null"
            ]
          },
          "globalChannel": {
            "type": [
              "integer",
              "null"
            ],
            "description": "1..16"
          },
          "memberChannels": {
            "type": "array",
            "items": {
              "type": "integer"
            },
            "description": "1..16, in allocation order"
          },
          "playbackChannelMode": {
            "type": "string",
            "enum": [
              "all",
              "filter",
              "force"
            ]
          },
          "captureChannelMode": {
            "type": "string",
            "enum": [
              "all",
              "filter",
              "force"
            ]
          },
          "recordedSetupFiltered": {
            "type": "boolean",
            "description": "true while MPE is on: recorded RPN/NRPN, data entry and reset-all-controllers messages are kept out of playback (nothing is deleted)"
          },
          "setupsSent": {
            "type": "integer",
            "description": "setup bursts the engine has sent to this track's instrument since the session was opened"
          },
          "instrument": {
            "type": [
              "object",
              "null"
            ],
            "properties": {
              "name": {
                "type": "string"
              },
              "type": {
                "type": "string",
                "enum": [
                  "AU",
                  "LV2",
                  "VST3",
                  "VST",
                  "LADSPA",
                  "Lua",
                  "other"
                ]
              },
              "supportsMpe": {
                "type": [
                  "boolean",
                  "null"
                ],
                "description": "an Audio Unit's own answer (kAudioUnitProperty_SupportsMPE); null when it cannot be asked"
              },
              "hint": {
                "type": "string"
              }
            }
          },
          "changed": {
            "type": "boolean"
          },
          "channelModesCleared": {
            "type": "boolean"
          },
          "setupQueued": {
            "type": "boolean",
            "description": "the setup goes to the instrument on the next process cycle"
          },
          "undoable": {
            "type": "boolean",
            "description": "true when the change made one undo step (session_undo reverts it)"
          }
        }
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "automation_list",
      "title": "List Automation",
      "description": "Read only. Every automatable control on a route: the fader (gain), trim, pan (azimuth, and width on stereo panners), mute, each send's level and each plug-in input parameter (processor id, plug-in index, parameter index and name), with its automation state (manual, play, write, touch, latch), number of points, range and current value in natural units. Also says whether the route is a bus, the group whose bus it is with that group's member tracks, the group it belongs to, and the routes that feed it, so a caller can keep automation off a bus that holds tracks it should not move. The engine does not know track roles: that rule is the caller's.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list): a track, bus or the master"
          },
          "only_automated": {
            "type": "boolean",
            "default": false,
            "description": "only controls with points or a state other than manual"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "trackName": {
            "type": "string"
          },
          "routeType": {
            "type": "string"
          },
          "isBus": {
            "type": "boolean"
          },
          "isMaster": {
            "type": "boolean"
          },
          "memberOf": {
            "type": [
              "object",
              "null"
            ],
            "description": "{groupId, name, busId} of the route group this route is in"
          },
          "busOfGroup": {
            "type": [
              "object",
              "null"
            ],
            "description": "{groupId, name, members [{trackId, name, routeType}]} when this route is a group's bus"
          },
          "feeders": {
            "type": "array",
            "description": "[{trackId, name, routeType, via: output|send}] routes feeding this one directly"
          },
          "controls": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "control": {
                  "type": "string"
                },
                "kind": {
                  "type": "string",
                  "enum": [
                    "gain",
                    "trim",
                    "pan_azimuth",
                    "pan_width",
                    "mute",
                    "send",
                    "plugin"
                  ]
                },
                "name": {
                  "type": "string"
                },
                "unit": {
                  "type": "string"
                },
                "state": {
                  "type": "string",
                  "enum": [
                    "manual",
                    "play",
                    "write",
                    "touch",
                    "latch"
                  ]
                },
                "points": {
                  "type": "integer",
                  "description": "number of automation points"
                },
                "interpolation": {
                  "type": "string",
                  "enum": [
                    "discrete",
                    "linear",
                    "logarithmic",
                    "fader",
                    "curved"
                  ],
                  "description": "how the engine plays between points; fader = along the fader's travel (gain and sends)"
                },
                "toggled": {
                  "type": "boolean"
                },
                "min": {
                  "type": [
                    "number",
                    "null"
                  ]
                },
                "max": {
                  "type": [
                    "number",
                    "null"
                  ]
                },
                "normal": {
                  "type": [
                    "number",
                    "null"
                  ]
                },
                "current": {
                  "type": [
                    "number",
                    "null"
                  ]
                },
                "processorId": {
                  "type": "string"
                },
                "pluginIndex": {
                  "type": "integer"
                },
                "pluginName": {
                  "type": "string"
                },
                "parameterIndex": {
                  "type": "integer",
                  "description": "the parameter index plugin_get_description and plugin_set_parameter use"
                },
                "controlId": {
                  "type": "integer"
                },
                "parameterName": {
                  "type": "string"
                },
                "sendIndex": {
                  "type": "integer"
                },
                "sendName": {
                  "type": "string"
                },
                "targetId": {
                  "type": "string"
                },
                "targetName": {
                  "type": "string"
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "automation_get",
      "title": "Get Automation",
      "description": "Read only. The automation points of one control (time in seconds, value in its natural unit: dB for the fader, trim and sends, null = silence; -1..1 for pan; -1..1 for width; 0/1 for mute; plug-in units for plug-in parameters), its state and interpolation, and the steepest move as it plays. start/end (seconds) limit the points returned.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list): a track, bus or the master"
          },
          "control": {
            "type": "string",
            "description": "gain (the fader), trim, pan_azimuth, pan_width, mute, send:<processorId> or plugin:<processorId>:<parameterIndex>, as automation_list gives them (fader, pan and width are accepted as names too)"
          },
          "start": {
            "type": "number",
            "minimum": 0
          },
          "end": {
            "type": "number",
            "minimum": 0
          }
        },
        "required": [
          "track_id",
          "control"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "control": {
            "type": "string"
          },
          "kind": {
            "type": "string",
            "enum": [
              "gain",
              "trim",
              "pan_azimuth",
              "pan_width",
              "mute",
              "send",
              "plugin"
            ]
          },
          "name": {
            "type": "string"
          },
          "unit": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "manual",
              "play",
              "write",
              "touch",
              "latch"
            ]
          },
          "points": {
            "type": "integer",
            "description": "number of automation points"
          },
          "interpolation": {
            "type": "string",
            "enum": [
              "discrete",
              "linear",
              "logarithmic",
              "fader",
              "curved"
            ],
            "description": "how the engine plays between points; fader = along the fader's travel (gain and sends)"
          },
          "toggled": {
            "type": "boolean"
          },
          "min": {
            "type": [
              "number",
              "null"
            ]
          },
          "max": {
            "type": [
              "number",
              "null"
            ]
          },
          "normal": {
            "type": [
              "number",
              "null"
            ]
          },
          "current": {
            "type": [
              "number",
              "null"
            ]
          },
          "processorId": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "pluginName": {
            "type": "string"
          },
          "parameterIndex": {
            "type": "integer",
            "description": "the parameter index plugin_get_description and plugin_set_parameter use"
          },
          "controlId": {
            "type": "integer"
          },
          "parameterName": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer"
          },
          "sendName": {
            "type": "string"
          },
          "targetId": {
            "type": "string"
          },
          "targetName": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "trackName": {
            "type": "string"
          },
          "start": {
            "type": [
              "number",
              "null"
            ]
          },
          "end": {
            "type": [
              "number",
              "null"
            ]
          },
          "returned": {
            "type": "integer"
          },
          "steepest": {
            "type": [
              "object",
              "null"
            ],
            "description": "the steepest move as it plays (the list's own interpolation): perSecond (dB/s for gain-like controls; null for a jump), jump, from {time, value}, to {time, value}"
          },
          "pointList": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number",
                  "description": "seconds from the session start"
                },
                "value": {
                  "type": [
                    "number",
                    "null"
                  ],
                  "description": "natural unit: dB for gain, trim and sends (null = silence); -1 (left) .. 1 (right) for pan_azimuth; -1 .. 1 for pan_width; 0 or 1 for mute; the plug-in's own value for a plug-in parameter"
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "automation_write",
      "title": "Write Automation",
      "description": "Write automation points on one control as ONE undo step (session_undo puts the points and the state back). mode replace-range (default) replaces the points from start to end (seconds; default the first to the last given point) and, with guard (default true), keeps the old line's value at start and end so the automation outside plays as before; replace-all replaces every point. curve s_curve adds points between each pair so every move is a smooth cosine S (about one per 50 ms, 8 to 64 per move); linear leaves the engine's own interpolation between the points (for the fader and sends that is along the fader's travel). state (default play) is set in the same undo step; keep leaves it. Safety check on the fader, trim and sends: a move steeper than 7 dB/s anywhere it touches (as it plays, silence counted as -90 dB; a jump counts as infinitely steep) is refused with the segment named, unless force is true; the reply gives the steepest move.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list): a track, bus or the master"
          },
          "control": {
            "type": "string",
            "description": "gain (the fader), trim, pan_azimuth, pan_width, mute, send:<processorId> or plugin:<processorId>:<parameterIndex>, as automation_list gives them (fader, pan and width are accepted as names too)"
          },
          "points": {
            "type": "array",
            "items": {
              "anyOf": [
                {
                  "type": "object",
                  "properties": {
                    "time": {
                      "type": "number",
                      "description": "seconds from the session start"
                    },
                    "value": {
                      "type": [
                        "number",
                        "null"
                      ],
                      "description": "natural unit: dB for gain, trim and sends (null = silence); -1 (left) .. 1 (right) for pan_azimuth; -1 .. 1 for pan_width; 0 or 1 for mute; the plug-in's own value for a plug-in parameter"
                    }
                  }
                },
                {
                  "type": "array",
                  "minItems": 2,
                  "maxItems": 2,
                  "items": {
                    "type": [
                      "number",
                      "null"
                    ]
                  }
                }
              ]
            },
            "maxItems": 20000,
            "description": "[{time, value}] or [[time, value]]; values in the control's natural unit"
          },
          "mode": {
            "type": "string",
            "enum": [
              "replace-range",
              "replace-all"
            ],
            "default": "replace-range"
          },
          "curve": {
            "type": "string",
            "enum": [
              "linear",
              "s_curve"
            ],
            "default": "linear"
          },
          "state": {
            "type": "string",
            "enum": [
              "manual",
              "play",
              "write",
              "touch",
              "latch",
              "keep"
            ],
            "default": "play"
          },
          "start": {
            "type": "number",
            "minimum": 0,
            "description": "replace-range: seconds"
          },
          "end": {
            "type": "number",
            "minimum": 0,
            "description": "replace-range: seconds"
          },
          "guard": {
            "type": "boolean",
            "default": true
          },
          "force": {
            "type": "boolean",
            "default": false,
            "description": "write a gain-like move steeper than 7 dB/s anyway"
          }
        },
        "required": [
          "track_id",
          "control",
          "points"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "control": {
            "type": "string"
          },
          "kind": {
            "type": "string",
            "enum": [
              "gain",
              "trim",
              "pan_azimuth",
              "pan_width",
              "mute",
              "send",
              "plugin"
            ]
          },
          "name": {
            "type": "string"
          },
          "unit": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "manual",
              "play",
              "write",
              "touch",
              "latch"
            ]
          },
          "points": {
            "type": "integer",
            "description": "number of automation points"
          },
          "interpolation": {
            "type": "string",
            "enum": [
              "discrete",
              "linear",
              "logarithmic",
              "fader",
              "curved"
            ],
            "description": "how the engine plays between points; fader = along the fader's travel (gain and sends)"
          },
          "toggled": {
            "type": "boolean"
          },
          "min": {
            "type": [
              "number",
              "null"
            ]
          },
          "max": {
            "type": [
              "number",
              "null"
            ]
          },
          "normal": {
            "type": [
              "number",
              "null"
            ]
          },
          "current": {
            "type": [
              "number",
              "null"
            ]
          },
          "processorId": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "pluginName": {
            "type": "string"
          },
          "parameterIndex": {
            "type": "integer",
            "description": "the parameter index plugin_get_description and plugin_set_parameter use"
          },
          "controlId": {
            "type": "integer"
          },
          "parameterName": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer"
          },
          "sendName": {
            "type": "string"
          },
          "targetId": {
            "type": "string"
          },
          "targetName": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "mode": {
            "type": "string"
          },
          "curve": {
            "type": "string"
          },
          "written": {
            "type": "integer",
            "description": "points written, with the S-curve points"
          },
          "given": {
            "type": "integer"
          },
          "guards": {
            "type": "integer"
          },
          "removed": {
            "type": "integer"
          },
          "previousState": {
            "type": "string"
          },
          "steepest": {
            "type": [
              "object",
              "null"
            ],
            "description": "the steepest move as it plays (the list's own interpolation): perSecond (dB/s for gain-like controls; null for a jump), jump, from {time, value}, to {time, value}"
          },
          "forced": {
            "type": "boolean"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "automation_clear",
      "title": "Clear Automation",
      "description": "Remove a control's automation points, all of them or those from start to end (seconds), as ONE undo step. The state is left as it is (automation_set_state changes it).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list): a track, bus or the master"
          },
          "control": {
            "type": "string",
            "description": "gain (the fader), trim, pan_azimuth, pan_width, mute, send:<processorId> or plugin:<processorId>:<parameterIndex>, as automation_list gives them (fader, pan and width are accepted as names too)"
          },
          "start": {
            "type": "number",
            "minimum": 0
          },
          "end": {
            "type": "number",
            "minimum": 0
          }
        },
        "required": [
          "track_id",
          "control"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "control": {
            "type": "string"
          },
          "kind": {
            "type": "string",
            "enum": [
              "gain",
              "trim",
              "pan_azimuth",
              "pan_width",
              "mute",
              "send",
              "plugin"
            ]
          },
          "name": {
            "type": "string"
          },
          "unit": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "manual",
              "play",
              "write",
              "touch",
              "latch"
            ]
          },
          "points": {
            "type": "integer",
            "description": "number of automation points"
          },
          "interpolation": {
            "type": "string",
            "enum": [
              "discrete",
              "linear",
              "logarithmic",
              "fader",
              "curved"
            ],
            "description": "how the engine plays between points; fader = along the fader's travel (gain and sends)"
          },
          "toggled": {
            "type": "boolean"
          },
          "min": {
            "type": [
              "number",
              "null"
            ]
          },
          "max": {
            "type": [
              "number",
              "null"
            ]
          },
          "normal": {
            "type": [
              "number",
              "null"
            ]
          },
          "current": {
            "type": [
              "number",
              "null"
            ]
          },
          "processorId": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "pluginName": {
            "type": "string"
          },
          "parameterIndex": {
            "type": "integer",
            "description": "the parameter index plugin_get_description and plugin_set_parameter use"
          },
          "controlId": {
            "type": "integer"
          },
          "parameterName": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer"
          },
          "sendName": {
            "type": "string"
          },
          "targetId": {
            "type": "string"
          },
          "targetName": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "removed": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "automation_set_state",
      "title": "Set Automation State",
      "description": "Set a control's automation state: manual (the automation is ignored), play (it plays), write, touch or latch (they record moves of the control while the transport rolls). Not an undo step (as in the editor): the reply gives the previous state to set it back.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id (decimal string from tracks_list): a track, bus or the master"
          },
          "control": {
            "type": "string",
            "description": "gain (the fader), trim, pan_azimuth, pan_width, mute, send:<processorId> or plugin:<processorId>:<parameterIndex>, as automation_list gives them (fader, pan and width are accepted as names too)"
          },
          "state": {
            "type": "string",
            "enum": [
              "manual",
              "play",
              "write",
              "touch",
              "latch"
            ]
          }
        },
        "required": [
          "track_id",
          "control",
          "state"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "control": {
            "type": "string"
          },
          "kind": {
            "type": "string",
            "enum": [
              "gain",
              "trim",
              "pan_azimuth",
              "pan_width",
              "mute",
              "send",
              "plugin"
            ]
          },
          "name": {
            "type": "string"
          },
          "unit": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "manual",
              "play",
              "write",
              "touch",
              "latch"
            ]
          },
          "points": {
            "type": "integer",
            "description": "number of automation points"
          },
          "interpolation": {
            "type": "string",
            "enum": [
              "discrete",
              "linear",
              "logarithmic",
              "fader",
              "curved"
            ],
            "description": "how the engine plays between points; fader = along the fader's travel (gain and sends)"
          },
          "toggled": {
            "type": "boolean"
          },
          "min": {
            "type": [
              "number",
              "null"
            ]
          },
          "max": {
            "type": [
              "number",
              "null"
            ]
          },
          "normal": {
            "type": [
              "number",
              "null"
            ]
          },
          "current": {
            "type": [
              "number",
              "null"
            ]
          },
          "processorId": {
            "type": "string"
          },
          "pluginIndex": {
            "type": "integer"
          },
          "pluginName": {
            "type": "string"
          },
          "parameterIndex": {
            "type": "integer",
            "description": "the parameter index plugin_get_description and plugin_set_parameter use"
          },
          "controlId": {
            "type": "integer"
          },
          "parameterName": {
            "type": "string"
          },
          "sendIndex": {
            "type": "integer"
          },
          "sendName": {
            "type": "string"
          },
          "targetId": {
            "type": "string"
          },
          "targetName": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "previous": {
            "type": "string"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "tempo_get_map",
      "title": "Get Tempo Map",
      "description": "Read only. The whole tempo map: every tempo point (time in seconds and samples, bar/beat/ticks, quarter notes from the start, bpm at the point and bpmEnd the ramp reaches at the next point, ramped, note type), every meter (divisions per bar, note value) and every BBT marker.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "required": [],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "tempos": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number",
                  "description": "seconds"
                },
                "sample": {
                  "type": "integer"
                },
                "bbt": {
                  "type": "object",
                  "properties": {
                    "bar": {
                      "type": "integer"
                    },
                    "beat": {
                      "type": "integer"
                    },
                    "ticks": {
                      "type": "integer"
                    }
                  }
                },
                "quarters": {
                  "type": "number",
                  "description": "quarter notes from the start"
                },
                "bpm": {
                  "type": "number",
                  "description": "note types per minute at this point"
                },
                "bpmEnd": {
                  "type": "number",
                  "description": "the tempo the ramp reaches at the next point (= bpm when not ramped)"
                },
                "ramped": {
                  "type": "boolean"
                },
                "noteType": {
                  "type": "integer"
                },
                "quarterBpm": {
                  "type": "number"
                },
                "continuing": {
                  "type": "boolean"
                },
                "bbtMarker": {
                  "type": "boolean",
                  "description": "a BBT marker (music time point) that also carries a tempo"
                }
              }
            }
          },
          "meters": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number"
                },
                "bbt": {
                  "type": "object"
                },
                "divisionsPerBar": {
                  "type": "integer"
                },
                "noteValue": {
                  "type": "integer"
                }
              }
            }
          },
          "bbtMarkers": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number"
                },
                "bbt": {
                  "type": "object"
                },
                "name": {
                  "type": "string"
                },
                "bpm": {
                  "type": "number"
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "tempo_set_points",
      "title": "Set Tempo Points",
      "description": "Replace tempo points as ONE undo step (session_undo restores the map). Each point sits on a beat, given by bar (and beat, default 1) or by time in seconds (read on the map as it is before this call and moved to the nearest beat). bpm counts note_type notes per minute (default 4 = quarter notes), 20 to 400. bpm_end different from bpm ramps the tempo smoothly to bpm_end at the next tempo point (the last point cannot ramp). mode replace-range (default) removes the tempo points from start to end (seconds, or start_bar/end_bar; default the first to the last given point) and adds the given ones; replace-all removes every tempo point and needs a point at bar 1. BBT markers stay. Audio regions keep their time, except regions that follow the tempo (region_set_follow_tempo): they are re-placed and re-stretched to stay on their beats and listed in the reply's followRegions; MIDI and music-time regions follow the bars.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "points": {
            "type": "array",
            "maxItems": 4096,
            "items": {
              "type": "object",
              "properties": {
                "bar": {
                  "type": "integer",
                  "minimum": 1
                },
                "beat": {
                  "type": "integer",
                  "minimum": 1
                },
                "time": {
                  "type": "number",
                  "minimum": 0
                },
                "bpm": {
                  "type": "number",
                  "minimum": 20,
                  "maximum": 400
                },
                "bpm_end": {
                  "type": "number",
                  "minimum": 20,
                  "maximum": 400
                },
                "note_type": {
                  "type": "integer",
                  "enum": [
                    1,
                    2,
                    4,
                    8,
                    16
                  ]
                }
              },
              "required": [
                "bpm"
              ],
              "additionalProperties": false
            }
          },
          "mode": {
            "type": "string",
            "enum": [
              "replace-range",
              "replace-all"
            ],
            "default": "replace-range"
          },
          "start": {
            "type": "number",
            "minimum": 0
          },
          "end": {
            "type": "number",
            "minimum": 0
          },
          "start_bar": {
            "type": "integer",
            "minimum": 1
          },
          "end_bar": {
            "type": "integer",
            "minimum": 1
          }
        },
        "required": [
          "points"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "tempos": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number",
                  "description": "seconds"
                },
                "sample": {
                  "type": "integer"
                },
                "bbt": {
                  "type": "object",
                  "properties": {
                    "bar": {
                      "type": "integer"
                    },
                    "beat": {
                      "type": "integer"
                    },
                    "ticks": {
                      "type": "integer"
                    }
                  }
                },
                "quarters": {
                  "type": "number",
                  "description": "quarter notes from the start"
                },
                "bpm": {
                  "type": "number",
                  "description": "note types per minute at this point"
                },
                "bpmEnd": {
                  "type": "number",
                  "description": "the tempo the ramp reaches at the next point (= bpm when not ramped)"
                },
                "ramped": {
                  "type": "boolean"
                },
                "noteType": {
                  "type": "integer"
                },
                "quarterBpm": {
                  "type": "number"
                },
                "continuing": {
                  "type": "boolean"
                },
                "bbtMarker": {
                  "type": "boolean",
                  "description": "a BBT marker (music time point) that also carries a tempo"
                }
              }
            }
          },
          "meters": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number"
                },
                "bbt": {
                  "type": "object"
                },
                "divisionsPerBar": {
                  "type": "integer"
                },
                "noteValue": {
                  "type": "integer"
                }
              }
            }
          },
          "bbtMarkers": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number"
                },
                "bbt": {
                  "type": "object"
                },
                "name": {
                  "type": "string"
                },
                "bpm": {
                  "type": "number"
                }
              }
            }
          },
          "mode": {
            "type": "string"
          },
          "set": {
            "type": "integer"
          },
          "removed": {
            "type": "integer"
          },
          "keptBbtMarkers": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "tempo_set_meter",
      "title": "Set Meter",
      "description": "Set the meter (time signature) from a bar line, or remove a meter change (remove true; the first meter cannot be removed), as ONE undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "bar": {
            "type": "integer",
            "minimum": 1
          },
          "divisions_per_bar": {
            "type": "integer",
            "minimum": 1,
            "maximum": 99
          },
          "note_value": {
            "type": "integer",
            "enum": [
              1,
              2,
              4,
              8,
              16
            ],
            "default": 4
          },
          "remove": {
            "type": "boolean",
            "default": false
          }
        },
        "required": [
          "bar"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "tempos": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number",
                  "description": "seconds"
                },
                "sample": {
                  "type": "integer"
                },
                "bbt": {
                  "type": "object",
                  "properties": {
                    "bar": {
                      "type": "integer"
                    },
                    "beat": {
                      "type": "integer"
                    },
                    "ticks": {
                      "type": "integer"
                    }
                  }
                },
                "quarters": {
                  "type": "number",
                  "description": "quarter notes from the start"
                },
                "bpm": {
                  "type": "number",
                  "description": "note types per minute at this point"
                },
                "bpmEnd": {
                  "type": "number",
                  "description": "the tempo the ramp reaches at the next point (= bpm when not ramped)"
                },
                "ramped": {
                  "type": "boolean"
                },
                "noteType": {
                  "type": "integer"
                },
                "quarterBpm": {
                  "type": "number"
                },
                "continuing": {
                  "type": "boolean"
                },
                "bbtMarker": {
                  "type": "boolean",
                  "description": "a BBT marker (music time point) that also carries a tempo"
                }
              }
            }
          },
          "meters": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number"
                },
                "bbt": {
                  "type": "object"
                },
                "divisionsPerBar": {
                  "type": "integer"
                },
                "noteValue": {
                  "type": "integer"
                }
              }
            }
          },
          "bbtMarkers": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "time": {
                  "type": "number"
                },
                "bbt": {
                  "type": "object"
                },
                "name": {
                  "type": "string"
                },
                "bpm": {
                  "type": "number"
                }
              }
            }
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "cue_record_arm",
      "description": "Arm a Session cue slot on a track for recording from the track's input. The track must not be record-enabled for the Arrangement. While the transport rolls, recording begins after a two-bar count-in from the slot's quantization point and finishes after bars (or the slot's capture duration, or at the slot's next quantization point after cue_record_stop, or at once on transport stop).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID."
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "description": "Zero-based cue slot index (0 to 15)."
          },
          "bars": {
            "type": "integer",
            "minimum": 0,
            "description": "Optional capture duration in bars (0 records until cue_record_stop or transport stop)."
          },
          "start_transport": {
            "type": "boolean",
            "description": "If true, start transport playback after arming the slot."
          }
        },
        "required": [
          "track_id",
          "slot"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "slot": {
            "type": "integer"
          },
          "armed": {
            "type": "boolean"
          },
          "recordState": {
            "type": "string"
          },
          "captureDurationBars": {
            "type": "integer"
          },
          "transportRolling": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "cue_record_stop",
      "description": "Disarm a Session cue slot (or all slots on the track) and stop cue slot recording. Pass stop_transport=true to stop transport playback immediately and finalize the capture, and wait=true to wait until the captured clip is loaded into the slot.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID."
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "description": "Optional zero-based cue slot index to disarm; omit to disarm all slots on the track."
          },
          "stop_transport": {
            "type": "boolean",
            "description": "If true, stop transport playback immediately to finalize recording."
          },
          "wait": {
            "type": "boolean",
            "description": "If true, wait for recording to finish and the captured clip to appear in the slot."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "slot": {
            "type": "integer"
          },
          "armed": {
            "type": "boolean"
          },
          "hasClip": {
            "type": "boolean"
          },
          "regionId": {
            "type": "string"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "recordState": {
            "type": "string"
          },
          "transportRolling": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_set_cue_record",
      "description": "Enable or disable Session-to-Arrangement recording. While enabled (or while global Arrangement record-enable is on) and rolling, every Session clip/scene launch and stop writes trimmed region copies onto each track's Arrangement playlist (extending the session range past the current song end when needed) as well as optional timeline cue markers, flushed in one undo step on stop or when disabled with flush:true.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean",
            "description": "True to arm cue/Session-to-Arrangement recording, false to disarm."
          },
          "write_regions": {
            "type": "boolean",
            "description": "Write trimmed clip region copies onto each track's Arrangement playlist (default true)."
          },
          "write_markers": {
            "type": "boolean",
            "description": "Also write timeline cue markers for scene launches (default true)."
          },
          "flush": {
            "type": "boolean",
            "description": "When disabling while rolling, immediately flush recorded regions to the Arrangement (default true)."
          }
        },
        "required": [
          "enabled"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "cueRecording": {
            "type": "boolean"
          },
          "writeRegions": {
            "type": "boolean"
          },
          "writeMarkers": {
            "type": "boolean"
          },
          "regionsWritten": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "cue_capture_to_arrangement",
      "description": "Copy a Session cue slot's clip onto the track's active Arrangement playlist as a region at at_sample (one undo step), optionally trimmed to length_samples and starting at clip_offset_samples. Optionally place it on target_track_id instead.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Source track ID holding the cue slot."
          },
          "slot": {
            "type": "integer",
            "minimum": 0,
            "description": "Zero-based cue slot index (0 to 15)."
          },
          "at_sample": {
            "type": "integer",
            "minimum": 0,
            "description": "Timeline position in samples where the region will be placed."
          },
          "length_samples": {
            "type": "integer",
            "minimum": 1,
            "description": "Optional trimmed region length in samples (defaults to full clip length)."
          },
          "clip_offset_samples": {
            "type": "integer",
            "minimum": 0,
            "description": "Optional start offset into the source clip in samples (default 0)."
          },
          "target_track_id": {
            "type": "string",
            "description": "Optional destination track ID (defaults to track_id)."
          }
        },
        "required": [
          "track_id",
          "slot",
          "at_sample"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "targetTrackId": {
            "type": "string"
          },
          "slot": {
            "type": "integer"
          },
          "regionId": {
            "type": "string"
          },
          "sourceRegionId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "playlistId": {
            "type": "string"
          },
          "startSample": {
            "type": "integer"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "engine_get_latency",
      "title": "Engine Latency and Buffer Info",
      "description": "Read-only. Return the audio engine sample rate, buffer size (samples and ms), backend-reported system input/output latency, and the session's worst playback/capture/route/IO latencies (all in samples and ms).",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "sample_rate": {
            "type": "integer"
          },
          "buffer_size": {
            "type": "integer"
          },
          "buffer_size_ms": {
            "type": "number"
          },
          "backend": {
            "type": "string"
          },
          "system_input_latency_samples": {
            "type": "integer"
          },
          "system_input_latency_ms": {
            "type": "number"
          },
          "system_output_latency_samples": {
            "type": "integer"
          },
          "system_output_latency_ms": {
            "type": "number"
          },
          "worst_playback_latency_samples": {
            "type": "integer"
          },
          "worst_playback_latency_ms": {
            "type": "number"
          },
          "worst_capture_latency_samples": {
            "type": "integer"
          },
          "worst_capture_latency_ms": {
            "type": "number"
          },
          "worst_route_latency_samples": {
            "type": "integer"
          },
          "worst_route_latency_ms": {
            "type": "number"
          },
          "io_latency_samples": {
            "type": "integer"
          },
          "io_latency_ms": {
            "type": "number"
          },
          "dsp_load": {
            "type": "number",
            "description": "Audio engine DSP load, percent of the cycle budget (0 to 100)."
          },
          "xruns": {
            "type": "integer",
            "description": "Xruns since the engine started."
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_get_latency",
      "title": "Track Latency Info",
      "description": "Read-only. Return a route's own signal latency, per-processor delays (name, active, is_plugin, latency in samples and ms), playback latency (how far ahead a track reads from disk), and alignment offset (the latency-compensation delay the route adds to line up with the others), all in samples and ms.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route id from tracks_list."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "sample_rate": {
            "type": "integer"
          },
          "route_latency_samples": {
            "type": "integer"
          },
          "route_latency_ms": {
            "type": "number"
          },
          "playback_latency_samples": {
            "type": "integer"
          },
          "playback_latency_ms": {
            "type": "number"
          },
          "playback_latency_incl_downstream_samples": {
            "type": "integer"
          },
          "playback_latency_incl_downstream_ms": {
            "type": "number"
          },
          "alignment_offset_samples": {
            "type": "integer"
          },
          "alignment_offset_ms": {
            "type": "number"
          },
          "processors": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "id": {
                  "type": "string"
                },
                "name": {
                  "type": "string"
                },
                "active": {
                  "type": "boolean"
                },
                "is_plugin": {
                  "type": "boolean"
                },
                "latency_samples": {
                  "type": "integer"
                },
                "latency_ms": {
                  "type": "number"
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "scene/list",
      "description": "List all cue scenes (0..15) with their display name (custom name or default \"Scene N\") and timeline cue marker positions if any.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "count": {
            "type": "integer"
          },
          "scenes": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "index": {
                  "type": "integer"
                },
                "name": {
                  "type": "string"
                },
                "customName": {
                  "type": [
                    "string",
                    "null"
                  ]
                },
                "cueMarkerSamples": {
                  "type": [
                    "integer",
                    "null"
                  ]
                },
                "cueMarkerSeconds": {
                  "type": [
                    "number",
                    "null"
                  ]
                },
                "cueMarkers": {
                  "type": "array",
                  "items": {
                    "type": "object",
                    "properties": {
                      "id": {
                        "type": "string"
                      },
                      "samples": {
                        "type": "integer"
                      },
                      "seconds": {
                        "type": "number"
                      }
                    }
                  }
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "scene/rename",
      "description": "Rename a cue scene (0..15). Stored with the session and recorded as one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "index": {
            "type": "integer",
            "description": "Zero-based scene index (0..15)."
          },
          "name": {
            "type": "string",
            "description": "New non-empty scene name."
          }
        },
        "required": [
          "index",
          "name"
        ],
        "additionalProperties": true
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "index": {
            "type": "integer"
          },
          "name": {
            "type": "string"
          },
          "previousName": {
            "type": "string"
          },
          "changed": {
            "type": "boolean"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_set_solo_isolate",
      "description": "Enable or disable solo isolate on a track or bus. A solo-isolated track stays audible when other tracks are soloed.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route ID from tracks_list."
          },
          "on": {
            "type": "boolean",
            "description": "True to enable solo isolate, false to disable."
          }
        },
        "required": [
          "track_id",
          "on"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "soloIsolate": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_set_solo_safe",
      "description": "Enable or disable solo safe on a track or bus. A solo-safe track ignores solo commands.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route ID from tracks_list."
          },
          "on": {
            "type": "boolean",
            "description": "True to enable solo safe, false to disable."
          }
        },
        "required": [
          "track_id",
          "on"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "soloSafe": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_set_listen",
      "description": "Enable or disable pre/after-fader listen on a track or bus through the monitor section. Requires the monitor section and solo mode after_fader or pre_fader (session_set_solo_mode).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Route ID from tracks_list."
          },
          "on": {
            "type": "boolean",
            "description": "True to enable listen, false to disable."
          }
        },
        "required": [
          "track_id",
          "on"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "listen": {
            "type": "boolean"
          },
          "listenPosition": {
            "type": "string",
            "enum": [
              "after_fader",
              "pre_fader"
            ]
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_set_solo_mode",
      "description": "Set the session solo mode to in_place, after_fader, or pre_fader. after_fader and pre_fader require the monitor section.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "mode": {
            "type": "string",
            "enum": [
              "in_place",
              "after_fader",
              "pre_fader"
            ],
            "description": "Solo mode: in_place (SIP), after_fader (AFL), or pre_fader (PFL)."
          }
        },
        "required": [
          "mode"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "mode": {
            "type": "string"
          },
          "monitorSection": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_clear_solos",
      "description": "Clear all active solos and listens across the session.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "cleared": {
            "type": "boolean"
          },
          "soloing": {
            "type": "boolean"
          },
          "listening": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_set_monitor_section",
      "description": "Enable or disable the session monitor section (needed for after-fader and pre-fader listen).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "on": {
            "type": "boolean",
            "description": "True to add the monitor section, false to remove it."
          }
        },
        "required": [
          "on"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "monitorSection": {
            "type": "boolean"
          },
          "soloMode": {
            "type": "string"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "vca_list",
      "description": "List all VCA faders in the HypnoMix session with their id, name, gain in dB, mute and solo state, and assigned track ids.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "vca_create",
      "description": "Create a new VCA fader in the HypnoMix session. Not an undo step in the engine.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string",
            "description": "Optional name for the new VCA fader."
          }
        },
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "vca_remove",
      "description": "Remove a VCA fader from the HypnoMix session, unassigning its tracks. Requires confirm: true. Not an undo step in the engine.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "vca_id": {
            "type": "string",
            "description": "ID (or name) of the VCA fader to remove."
          },
          "confirm": {
            "type": "boolean",
            "description": "Must be true to confirm removing the VCA fader."
          }
        },
        "required": [
          "vca_id",
          "confirm"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": false
      }
    },
    {
      "name": "vca_assign",
      "description": "Assign one or more tracks or buses to a VCA fader in HypnoMix.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "vca_id": {
            "type": "string",
            "description": "ID (or name) of the VCA fader."
          },
          "track_ids": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Track or bus IDs to assign to the VCA fader."
          }
        },
        "required": [
          "vca_id",
          "track_ids"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "vca_unassign",
      "description": "Unassign one or more tracks or buses from a VCA fader in HypnoMix.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "vca_id": {
            "type": "string",
            "description": "ID (or name) of the VCA fader."
          },
          "track_ids": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Track or bus IDs to unassign from the VCA fader."
          }
        },
        "required": [
          "vca_id",
          "track_ids"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "vca_set_gain_db",
      "description": "Set a VCA fader's gain in dB (values <= -192 dB set silence).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "vca_id": {
            "type": "string",
            "description": "ID (or name) of the VCA fader."
          },
          "db": {
            "type": "number",
            "description": "Gain in dB (e.g. 0.0 for unity, -6.0 for -6 dB)."
          }
        },
        "required": [
          "vca_id",
          "db"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "vca_set_mute",
      "description": "Set a VCA fader's mute state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "vca_id": {
            "type": "string",
            "description": "ID (or name) of the VCA fader."
          },
          "on": {
            "type": "boolean",
            "description": "True to mute, false to unmute."
          }
        },
        "required": [
          "vca_id",
          "on"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "vca_set_solo",
      "description": "Set a VCA fader's solo state.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "vca_id": {
            "type": "string",
            "description": "ID (or name) of the VCA fader."
          },
          "on": {
            "type": "boolean",
            "description": "True to solo, false to unsolo."
          }
        },
        "required": [
          "vca_id",
          "on"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_capture_status",
      "description": "Read-only status of a MIDI track's retroactive capture buffer: events held, note count, time span, and whether anything is capturable.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Decimal MIDI track id from tracks_list."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_capture",
      "description": "Capture the most recent MIDI phrase played on a MIDI track into a new MIDI region (one undo step) and clear the capture buffer.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Decimal MIDI track id from tracks_list."
          },
          "at": {
            "type": "string",
            "enum": [
              "playhead",
              "original_time"
            ],
            "description": "Where to place the captured region: 'original_time' (default when rolling) or 'playhead' snapped to the nearest bar (default when stopped)."
          },
          "trim_silence": {
            "type": "boolean",
            "description": "true (default): the region starts on the first captured event. false: keep the lead-in from the start of the bar the first note was played in (phrases played while the transport was rolling)."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "midi_capture_clear",
      "description": "Empty a MIDI track's retroactive capture buffer.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Decimal MIDI track id from tracks_list."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "track_add_midi",
      "title": "Add MIDI Track",
      "description": "Create a MIDI track, optionally with an installed instrument plug-in as its first processor.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string",
            "description": "Track name."
          },
          "instrument": {
            "type": "string",
            "description": "URI, pluginId (type:uniqueId), or name of an installed instrument plug-in."
          },
          "position": {
            "type": "integer",
            "minimum": 0,
            "description": "Optional 0-based track order position; omit to append at the end."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "name",
          "type",
          "instrument",
          "plugins",
          "undoable"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "type": {
            "type": "string"
          },
          "instrument": {
            "type": [
              "object",
              "null"
            ]
          },
          "plugins": {
            "type": "array"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "instrument_set",
      "title": "Set Track Instrument",
      "description": "Add, replace, or remove the instrument plug-in on an existing MIDI track.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "MIDI track ID."
          },
          "instrument": {
            "type": [
              "string",
              "null"
            ],
            "description": "URI, pluginId (type:uniqueId), or name of an installed instrument plug-in; empty, null, or 'none' removes the current instrument."
          }
        },
        "required": [
          "track_id",
          "instrument"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "trackName",
          "previousInstrument",
          "instrument",
          "plugins",
          "undoable"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "trackName": {
            "type": "string"
          },
          "previousInstrument": {
            "type": [
              "object",
              "null"
            ]
          },
          "instrument": {
            "type": [
              "object",
              "null"
            ]
          },
          "plugins": {
            "type": "array"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "sf2_load",
      "title": "Load Soundfont (SF2/SF3)",
      "description": "Load an .sf2 or .sf3 soundfont file into an SF2 player plug-in via its LV2 file property and report its banks and presets.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID containing the soundfont player plug-in."
          },
          "processor_id": {
            "type": "string",
            "description": "Processor ID of the soundfont player plug-in (optional: defaults to the track's instrument)."
          },
          "path": {
            "type": "string",
            "description": "Path to an existing .sf2 or .sf3 soundfont file."
          }
        },
        "required": [
          "track_id",
          "path"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "processorId",
          "pluginName",
          "path",
          "presetCount",
          "banks",
          "undoable"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "processorId": {
            "type": "string"
          },
          "pluginName": {
            "type": "string"
          },
          "path": {
            "type": "string"
          },
          "midnamUpdated": {
            "type": "boolean"
          },
          "presetCount": {
            "type": "integer"
          },
          "banks": {
            "type": "array"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_inline_display",
      "title": "Plug-in Inline Display",
      "description": "Hypnomix: render a plug-in's inline display off the audio thread at the requested size and return a base64-encoded PNG plus its pixel dimensions, or refuse if the plug-in has no inline display. Rate-limited to at most 10 calls/s per plug-in.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "processor_id": {
            "type": "string",
            "description": "Plug-in processor ID (or 0-based plugin index)"
          },
          "width": {
            "type": "integer",
            "minimum": 16,
            "maximum": 1024,
            "default": 200
          },
          "height": {
            "type": "integer",
            "minimum": 16,
            "maximum": 1024,
            "default": 100
          }
        },
        "required": [
          "track_id",
          "processor_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "processorId",
          "pluginName",
          "width",
          "height",
          "mimeType",
          "pngBase64"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "processorId": {
            "type": "string"
          },
          "pluginName": {
            "type": "string"
          },
          "width": {
            "type": "integer"
          },
          "height": {
            "type": "integer"
          },
          "mimeType": {
            "type": "string"
          },
          "pngBase64": {
            "type": "string"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "stems_export",
      "description": "Export multiple tracks or buses as WAV stems in a single batch job. Supports dry (before plug-ins and fader), pre_fader (after plug-ins, before fader), post_fader (track output ports), and via_master (soloing each route through the master bus, optionally bypassing master plug-ins, and restoring solo state). Refuses to overwrite existing files; poll export_status for per-stem progress and peak/true-peak/LUFS analysis. A MIDI track with no instrument is left out and named in skipped [{trackName, reason}] instead of failing the job (an error only when every track is left out).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "tracks": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Track or bus route ids to export as stems."
          },
          "tap": {
            "type": "string",
            "enum": [
              "dry",
              "pre_fader",
              "post_fader",
              "via_master"
            ],
            "description": "Signal tap point: dry, pre_fader, post_fader (default), or via_master."
          },
          "folder": {
            "type": "string",
            "description": "Existing absolute folder path where stem WAV files are written."
          },
          "name_pattern": {
            "type": "string",
            "description": "Filename pattern supporting {name}, {index}, and {tap} placeholders (default '{name}')."
          },
          "bit_depth": {
            "type": "integer",
            "enum": [
              16,
              24,
              32
            ],
            "description": "WAV bit depth: 16, 24 (default), or 32 (32-bit float)."
          },
          "sample_rate": {
            "type": "integer",
            "description": "Optional target sample rate in Hz (e.g. 44100, 48000, 96000); defaults to session sample rate."
          },
          "dither": {
            "description": "Dither mode: none, rect, tri, shaped, or boolean (defaults to shaped at 16-bit, none otherwise)."
          },
          "tail_seconds": {
            "type": "number",
            "description": "Extra tail duration in seconds appended to the export range (default 0)."
          },
          "range": {
            "type": "object",
            "properties": {
              "start_samples": {
                "type": "number"
              },
              "end_samples": {
                "type": "number"
              }
            },
            "description": "Optional sample range {start_samples, end_samples}; defaults to session range."
          },
          "start_samples": {
            "type": "number",
            "description": "Optional start sample (alternative to range.start_samples)."
          },
          "end_samples": {
            "type": "number",
            "description": "Optional end sample (alternative to range.end_samples)."
          },
          "include_master_chain": {
            "type": "boolean",
            "description": "For via_master tap, whether to keep master bus plug-ins active (default true)."
          },
          "wait_ms": {
            "type": "number",
            "description": "Optional milliseconds to wait for the batch job to finish before returning."
          },
          "normalize": {
            "type": "boolean",
            "description": "Normalize each exported stem."
          },
          "normalize_dbfs": {
            "type": "number",
            "description": "Peak target in dBFS when normalize is true."
          },
          "mono": {
            "type": "boolean",
            "description": "Export mono downmix stems (1 channel)."
          },
          "realtime": {
            "type": "boolean",
            "description": "Run stems export in realtime mode."
          }
        },
        "required": [
          "tracks",
          "folder"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "jobId": {
            "type": "string"
          },
          "state": {
            "type": "string"
          },
          "tap": {
            "type": "string"
          },
          "folder": {
            "type": "string"
          },
          "progress": {
            "type": "number"
          },
          "completedStems": {
            "type": "integer"
          },
          "totalStems": {
            "type": "integer"
          },
          "stems": {
            "type": "array"
          },
          "skipped": {
            "type": "array"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "macro_list",
      "title": "List Track Macros",
      "description": "List the 8 macro controls on a track, their values, names, automation state, and mapped plug-in parameter targets.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID or name"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_set",
      "title": "Set Track Macro",
      "description": "Set a track macro knob's normalized value (0..1) and/or display name, pushing mapped values to all target plug-in parameters in one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID or name"
          },
          "macro_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 7,
            "description": "Macro index (0..7)"
          },
          "value": {
            "type": "number",
            "minimum": 0,
            "maximum": 1,
            "description": "Normalized macro value (0..1)"
          },
          "name": {
            "type": "string",
            "description": "Display name for the macro"
          }
        },
        "required": [
          "track_id",
          "macro_index"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_map",
      "title": "Map Macro to Plug-in Parameter",
      "description": "Map a track macro knob (0..7) to a writable plug-in input parameter with optional min/max range (min > max inverts) and response curve (linear, log, exp) in one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID or name"
          },
          "macro_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 7,
            "description": "Macro index (0..7)"
          },
          "plugin_index": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the track"
          },
          "parameter_index": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in parameter index"
          },
          "control_id": {
            "type": "integer",
            "minimum": 0,
            "description": "Raw plug-in parameter control ID (alternative to parameter_index)"
          },
          "min": {
            "type": "number",
            "description": "Target value at macro 0.0 (defaults to parameter lower bound; min > max inverts)"
          },
          "max": {
            "type": "number",
            "description": "Target value at macro 1.0 (defaults to parameter upper bound)"
          },
          "curve": {
            "type": "string",
            "enum": [
              "linear",
              "log",
              "exp"
            ],
            "description": "Response curve (default: linear)"
          },
          "replace": {
            "type": "boolean",
            "description": "Replace existing mapping for the same parameter on this macro"
          }
        },
        "required": [
          "track_id",
          "macro_index",
          "plugin_index"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "macro_unmap",
      "title": "Unmap Macro Parameter",
      "description": "Remove a macro-to-parameter mapping by mapping_id in one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID or name"
          },
          "macro_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 7,
            "description": "Macro index (0..7)"
          },
          "mapping_id": {
            "type": "string",
            "description": "Mapping ID returned by macro_map or macro_list"
          }
        },
        "required": [
          "track_id",
          "macro_index",
          "mapping_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "rack_create",
      "description": "Group contiguous plug-ins on a track into a named serial rack in HypnoMix Studio. Refuses non-contiguous indices or plug-ins already in another rack.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "name": {
            "type": "string",
            "description": "Display name for the rack"
          },
          "plugin_indices": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0
            },
            "description": "Contiguous 0-based plug-in indices on the track"
          },
          "parallel": {
            "type": "boolean",
            "description": "Create a parallel multi-chain rack (allows empty plugin_indices)."
          }
        },
        "required": [
          "track_id",
          "name"
        ],
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "rack_list",
      "description": "List serial racks on one track or across the HypnoMix Studio session, reconciling member plug-ins against current track order.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Optional track or bus ID to filter by"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_set",
      "description": "Rename a serial rack, toggle its collapsed state, or enable/bypass all member plug-ins as one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string",
            "description": "Rack ID returned by rack_create or rack_list"
          },
          "name": {
            "type": "string",
            "description": "New display name"
          },
          "enabled": {
            "type": "boolean",
            "description": "Enable or bypass all member plug-ins together"
          },
          "collapsed": {
            "type": "boolean",
            "description": "Whether the rack card is collapsed"
          }
        },
        "required": [
          "rack_id"
        ],
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_delete",
      "description": "Unwrap a serial rack (default keep_plugins=true) or remove the rack and its plug-ins (requires keep_plugins=false and confirm=true).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string",
            "description": "Rack ID to delete"
          },
          "keep_plugins": {
            "type": "boolean",
            "description": "Keep member plug-ins on the track (default true)"
          },
          "confirm": {
            "type": "boolean",
            "description": "Required when keep_plugins is false"
          }
        },
        "required": [
          "rack_id"
        ],
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": false
      }
    },
    {
      "name": "plugin_get_files",
      "title": "Get Plugin File Properties",
      "description": "Hypnomix: list an LV2 plug-in's writable and read-only file-path properties (patch:writable / patch:readable, atom:Path) with their current reported paths. Sends patch:Get and waits up to timeoutMs for the plug-in to report. Non-LV2 plug-ins or plug-ins without file-path properties return an empty list.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string",
            "description": "Route ID"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0,
            "description": "Zero-based plug-in index on the route"
          },
          "timeoutMs": {
            "type": "integer",
            "minimum": 0,
            "maximum": 5000,
            "description": "Milliseconds to wait for the plug-in to report current values (default 500, max 5000)"
          }
        },
        "required": [
          "id",
          "pluginIndex"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_set_file",
      "title": "Set Plugin File Property",
      "description": "Hypnomix: set an LV2 plug-in's writable file-path property (patch:writable, atom:Path) by URI (for example on HypnoMix Sampler in HypnoMix Studio), and wait until the plug-in confirms the loaded path via PropertyChanged or patch:Get read-back.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string",
            "description": "Route ID"
          },
          "pluginIndex": {
            "type": "integer",
            "minimum": 0,
            "description": "Zero-based plug-in index on the route"
          },
          "property": {
            "type": "string",
            "description": "Writable atom:Path property URI (from plugin_get_files)"
          },
          "path": {
            "type": "string",
            "description": "Absolute path to an existing readable file"
          },
          "timeoutMs": {
            "type": "integer",
            "minimum": 1,
            "maximum": 60000,
            "description": "Milliseconds to wait for the plug-in to confirm the file (default 10000, max 60000)"
          }
        },
        "required": [
          "id",
          "pluginIndex",
          "property",
          "path"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_set_property",
      "title": "Set Plugin Property",
      "description": "HypnoMix: set a writable property on a plug-in, refused when the plug-in does not declare it (for example, urn:hypnomix:sampler:sample on HypnoMix Sampler to load an audio file on the worker thread).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string",
            "description": "Track or bus MCP id"
          },
          "trackId": {
            "type": "string",
            "description": "Alias of id"
          },
          "pluginIndex": {
            "type": "integer",
            "description": "Zero-based plug-in index on the track"
          },
          "propertyUri": {
            "type": "string",
            "description": "LV2 property URI (e.g. urn:hypnomix:sampler:sample)"
          },
          "value": {
            "type": "string",
            "description": "Property value (file path when valueType is path)"
          },
          "valueType": {
            "type": "string",
            "enum": [
              "path",
              "string"
            ],
            "description": "LV2 atom type (default: path)"
          }
        },
        "required": [
          "pluginIndex",
          "propertyUri",
          "value"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "io_list_hardware",
      "title": "List Hardware Audio Ports",
      "description": "List physical audio hardware ports for the running audio backend.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "direction": {
            "type": "string",
            "enum": [
              "input",
              "output"
            ],
            "description": "Port direction (default input)"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "track_get_io",
      "title": "Get Track Audio I/O",
      "description": "Return a track, bus, or master route's audio input and output port connections per channel.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$",
            "description": "Route id (decimal string from tracks_list)"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "track_connect_input",
      "title": "Connect Track Audio Input",
      "description": "Connect a channel of a track's audio input to an audio source port by full name from io_list_hardware (or unique pretty name).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$"
          },
          "channel": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based audio input channel (default 0)"
          },
          "port": {
            "type": "string",
            "minLength": 1
          },
          "exclusive": {
            "type": "boolean",
            "description": "Disconnect other connections on this channel first (default false)"
          }
        },
        "required": [
          "track_id",
          "port"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_disconnect_input",
      "title": "Disconnect Track Audio Input",
      "description": "Disconnect a channel of a track's audio input from one port, or from all ports when port is omitted.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$"
          },
          "channel": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based audio input channel (default 0)"
          },
          "port": {
            "type": "string",
            "minLength": 1
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "route_connect_output",
      "title": "Connect Route Audio Output",
      "description": "Connect a channel of a track, bus, or master route's audio output to a destination port.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "route_id": {
            "type": "string",
            "pattern": "^[0-9]+$"
          },
          "channel": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based audio output channel (default 0)"
          },
          "port": {
            "type": "string",
            "minLength": 1
          },
          "exclusive": {
            "type": "boolean",
            "description": "Disconnect other connections on this channel first (default false)"
          }
        },
        "required": [
          "route_id",
          "port"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "route_disconnect_output",
      "title": "Disconnect Route Audio Output",
      "description": "Disconnect a channel of a track, bus, or master route's audio output from one port, or from all ports when port is omitted.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "route_id": {
            "type": "string",
            "pattern": "^[0-9]+$"
          },
          "channel": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based audio output channel (default 0)"
          },
          "port": {
            "type": "string",
            "minLength": 1
          }
        },
        "required": [
          "route_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "route_set_output_auto",
      "title": "Restore Route Default Output",
      "description": "Restore a track, bus, or master route's audio output to its default routing (master bus for tracks and buses, hardware outputs for master).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "route_id": {
            "type": "string",
            "pattern": "^[0-9]+$"
          }
        },
        "required": [
          "route_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "tracks_from_inputs",
      "title": "Create Tracks From Hardware Inputs",
      "description": "Create audio tracks connected 1:1 to the given hardware input ports in order, as one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "ports": {
            "type": "array",
            "items": {
              "type": "string",
              "minLength": 1
            },
            "minItems": 1
          },
          "mono": {
            "type": "boolean",
            "description": "One mono-in track per port (default true); false pairs ports into stereo tracks"
          },
          "name_prefix": {
            "type": "string",
            "description": "Optional prefix before each track's name"
          }
        },
        "required": [
          "ports"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "track_set_monitoring",
      "title": "Set Track Monitoring Mode",
      "description": "Set a track's input monitoring mode to auto, input, or disk.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "pattern": "^[0-9]+$"
          },
          "mode": {
            "type": "string",
            "enum": [
              "auto",
              "input",
              "disk"
            ]
          }
        },
        "required": [
          "track_id",
          "mode"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "region_fx_list",
      "title": "List Region Effects",
      "description": "List plug-in effects attached to one audio region.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "fx"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "regionName": {
            "type": "string"
          },
          "fx": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "index": {
                  "type": "integer"
                },
                "name": {
                  "type": "string"
                },
                "plugin_id": {
                  "type": "string"
                },
                "enabled": {
                  "type": "boolean"
                }
              }
            }
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_fx_add",
      "title": "Add Region Effect",
      "description": "Add one plug-in effect to an audio region by plugin_id. Optional position inserts at an effect index. Recorded in undo history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          },
          "plugin_id": {
            "type": "string"
          },
          "position": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "region_id",
          "plugin_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "index",
          "fx"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "index": {
            "type": "integer"
          },
          "plugin": {
            "type": "object"
          },
          "fx": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_fx_remove",
      "title": "Remove Region Effect",
      "description": "Remove one plug-in effect from an audio region by index. Recorded in undo history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          },
          "index": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "region_id",
          "index"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "removed",
          "regionId",
          "index",
          "fx"
        ],
        "properties": {
          "removed": {
            "type": "boolean"
          },
          "regionId": {
            "type": "string"
          },
          "index": {
            "type": "integer"
          },
          "fx": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_fx_set_enabled",
      "title": "Set Region Effect Enabled",
      "description": "Enable or bypass one plug-in effect on an audio region by index. Recorded in undo history.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          },
          "index": {
            "type": "integer",
            "minimum": 0
          },
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "region_id",
          "index",
          "enabled"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "index",
          "enabled"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "index": {
            "type": "integer"
          },
          "enabled": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_fx_get_description",
      "title": "Get Region Effect Description",
      "description": "Describe one plug-in effect on an audio region and its parameters.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          },
          "index": {
            "type": "integer",
            "minimum": 0
          }
        },
        "required": [
          "region_id",
          "index"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "plugin",
          "parameters"
        ],
        "properties": {
          "plugin": {
            "type": "object"
          },
          "parameters": {
            "type": "array"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_fx_set_parameter",
      "title": "Set Region Effect Parameter",
      "description": "Set a parameter on a region effect by control ID and raw value.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          },
          "index": {
            "type": "integer",
            "minimum": 0
          },
          "control": {
            "type": "integer",
            "minimum": 0
          },
          "value": {
            "type": "number"
          }
        },
        "required": [
          "region_id",
          "index",
          "control",
          "value"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "regionId",
          "index",
          "controlId",
          "value"
        ],
        "properties": {
          "regionId": {
            "type": "string"
          },
          "index": {
            "type": "integer"
          },
          "controlId": {
            "type": "integer"
          },
          "value": {
            "type": "number"
          }
        },
        "additionalProperties": true
      }
    },
    {
      "name": "region_consolidate",
      "description": "Consolidate regions in a time range on a track into one new region (render mode writes a new audio/MIDI region without track plug-ins; combine mode creates an unconsolidatable compound region). One undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "start": {
            "type": "integer",
            "description": "Range start in samples (or use start_bar / start_bbt)."
          },
          "end": {
            "type": "integer",
            "description": "Range end in samples (or use end_bar / end_bbt)."
          },
          "start_bar": {
            "type": "integer"
          },
          "start_beat": {
            "type": "integer"
          },
          "start_tick": {
            "type": "integer"
          },
          "end_bar": {
            "type": "integer"
          },
          "end_beat": {
            "type": "integer"
          },
          "end_tick": {
            "type": "integer"
          },
          "start_bbt": {
            "type": "string",
            "description": "bar|beat|tick, for example 2|1|0"
          },
          "end_bbt": {
            "type": "string",
            "description": "bar|beat|tick, for example 4|1|0"
          },
          "mode": {
            "type": "string",
            "enum": [
              "render",
              "combine"
            ]
          },
          "name": {
            "type": "string"
          }
        },
        "required": [
          "track_id"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "region_unconsolidate",
      "description": "Unconsolidate a compound region created with region_consolidate (mode: combine) back into its original regions. One undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string"
          }
        },
        "required": [
          "region_id"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "midi_virtual_note",
      "description": "Send a note-on or note-off into HypnoMix Studio's virtual keyboard MIDI port so armed/monitored MIDI tracks play and record it immediately.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "note": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "velocity": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "on": {
            "type": "boolean"
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16
          }
        },
        "required": [
          "note",
          "on"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "midi_virtual_panic",
      "description": "Turn off all hanging notes on all 16 channels of the virtual keyboard MIDI port.",
      "inputSchema": {
        "type": "object",
        "properties": {}
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_virtual_route",
      "description": "Route the virtual keyboard MIDI port to all record-armed MIDI tracks ('armed') or a specific MIDI track id.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          }
        }
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_rescan",
      "title": "Rescan Plug-ins",
      "description": "Start a background scan of third-party and built-in plug-ins (VST3, AU, VST, LV2), out of process with a per-plug-in timeout, caching the results in the HypnoMix engine config folder. Returns started:true at once; poll plugin_scan_status for progress, the counts per format and any plug-ins that failed or timed out. plugin_list_available and plugin_add answer 'Plug-in scan in progress' until it finishes.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "formats": {
            "type": "array",
            "items": {
              "type": "string",
              "enum": [
                "vst3",
                "au",
                "vst",
                "lv2"
              ]
            },
            "description": "Plug-in formats to scan (default: all supported formats)"
          },
          "force": {
            "type": "boolean",
            "description": "Clear cached scan results and blacklists for the requested formats before scanning (default: false)"
          },
          "timeoutSec": {
            "type": "integer",
            "minimum": 1,
            "description": "Per-plug-in scan timeout in seconds (default: 30)"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "started",
          "formats",
          "scanners"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "started": {
            "type": "boolean"
          },
          "formats": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "force": {
            "type": "boolean"
          },
          "counts": {
            "type": "object",
            "properties": {
              "vst3": {
                "type": "integer"
              },
              "au": {
                "type": "integer"
              },
              "vst": {
                "type": "integer"
              },
              "lv2": {
                "type": "integer"
              }
            }
          },
          "failed": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "format": {
                  "type": "string"
                },
                "path": {
                  "type": "string"
                },
                "status": {
                  "type": "string"
                },
                "reason": {
                  "type": "string"
                }
              }
            }
          },
          "scanners": {
            "type": "object",
            "properties": {
              "vst3": {
                "type": "boolean"
              },
              "au": {
                "type": "boolean"
              },
              "vst": {
                "type": "boolean"
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_scan_status",
      "title": "Plug-in Scan Status",
      "description": "Report whether a HypnoMix plug-in scan is currently running, which format and plug-in it is on, current counts per format, and whether the out-of-process scanner helpers are available.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "scanning",
          "counts",
          "failedCount",
          "scanners"
        ],
        "properties": {
          "scanning": {
            "type": "boolean"
          },
          "ok": {
            "type": "boolean"
          },
          "error": {
            "type": "string"
          },
          "failed": {
            "type": "array",
            "items": {
              "type": "object"
            }
          },
          "currentFormat": {
            "type": "string"
          },
          "currentPlugin": {
            "type": "string"
          },
          "counts": {
            "type": "object",
            "properties": {
              "vst3": {
                "type": "integer"
              },
              "au": {
                "type": "integer"
              },
              "vst": {
                "type": "integer"
              },
              "lv2": {
                "type": "integer"
              }
            }
          },
          "failedCount": {
            "type": "integer"
          },
          "bypassed": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "id": {
                  "type": "string"
                },
                "name": {
                  "type": "string"
                },
                "elapsedMs": {
                  "type": "integer"
                },
                "reason": {
                  "type": "string"
                }
              }
            }
          },
          "scanners": {
            "type": "object",
            "properties": {
              "vst3": {
                "type": "boolean"
              },
              "au": {
                "type": "boolean"
              },
              "vst": {
                "type": "boolean"
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_blocklist",
      "title": "Plug-in Blocklist",
      "description": "List or remove blocklisted plug-ins (ones that crashed the engine while loading or hung the audio thread), or clear watchdog 'bypassed' entries (clear_bypassed, optionally for one id).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "action": {
            "type": "string",
            "enum": [
              "list",
              "remove",
              "clear_bypassed"
            ]
          },
          "id": {
            "type": "string"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "action",
          "count",
          "entries"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "action": {
            "type": "string"
          },
          "count": {
            "type": "integer"
          },
          "entries": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "id": {
                  "type": "string"
                },
                "reason": {
                  "type": "string"
                }
              }
            }
          },
          "id": {
            "type": "string"
          },
          "removed": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_freeze_state",
      "description": "Read a track's freeze state (no, frozen, or unfrozen). When frozen, also returns the frozen playlist name, original playlist name, and the list of frozen plug-ins. Read-only (no undo step).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track ID from session_get_summary or tracks_list."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "state": {
            "type": "string",
            "enum": [
              "no",
              "frozen",
              "unfrozen"
            ]
          },
          "frozen": {
            "type": "boolean"
          },
          "freezing": {
            "type": "boolean"
          },
          "progress": {
            "type": "number"
          },
          "playlist": {
            "type": "string"
          },
          "originalPlaylist": {
            "type": "string"
          },
          "processorsFrozen": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "id": {
                  "type": "string"
                },
                "name": {
                  "type": "string"
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_freeze",
      "description": "Freeze an audio track by rendering its audio through its plug-ins into a frozen playlist and deactivating those plug-ins to save CPU. Renders from the session start to its end; on a track with a send, insert or sidechain only the plug-ins before the first one are frozen (stoppedAtSend). Refuses buses, master, MIDI tracks, already-frozen tracks, empty tracks, or while recording. Not an undo step: use track_unfreeze to restore the original playlist and plug-ins.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Audio track ID to freeze."
          },
          "wait_ms": {
            "type": "number",
            "description": "Milliseconds to wait before returning if the freeze is still running (default 30000; poll track_freeze_state if still running)."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "state": {
            "type": "string"
          },
          "frozen": {
            "type": "boolean"
          },
          "freezing": {
            "type": "boolean"
          },
          "progress": {
            "type": "number"
          },
          "playlist": {
            "type": "string"
          },
          "originalPlaylist": {
            "type": "string"
          },
          "processorsFrozen": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "id": {
                  "type": "string"
                },
                "name": {
                  "type": "string"
                }
              }
            }
          },
          "undoable": {
            "type": "boolean"
          },
          "stoppedAtSend": {
            "type": "boolean",
            "description": "True when the track has a send, insert or sidechain: the freeze stops at the first one."
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "track_unfreeze",
      "description": "Unfreeze a frozen track, restoring its original playlist and reactivating its frozen plug-ins. Refuses tracks that are not frozen or while recording. Not an undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Frozen track ID to unfreeze."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "state": {
            "type": "string"
          },
          "frozen": {
            "type": "boolean"
          },
          "freezing": {
            "type": "boolean"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "midi_map_learn_start",
      "description": "Start MIDI learn for a track control (gain, pan, mute, solo, rec_arm), send level, plug-in parameter, or transport action (play, stop, record, loop). Automatically enables the Generic MIDI surface and binds the first incoming CC or note. Not an undo step: the engine has no undo for controller mappings, so session_undo does not touch it; the session is marked modified and the mapping is saved with it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "target": {
            "type": "object",
            "properties": {
              "kind": {
                "type": "string",
                "enum": [
                  "gain",
                  "pan",
                  "mute",
                  "solo",
                  "rec_arm",
                  "send",
                  "plugin",
                  "transport"
                ]
              },
              "track_id": {
                "type": "string"
              },
              "send_index": {
                "type": "integer"
              },
              "plugin_index": {
                "type": "integer"
              },
              "param_index": {
                "type": "integer"
              },
              "action": {
                "type": "string",
                "enum": [
                  "play",
                  "stop",
                  "record",
                  "loop"
                ]
              }
            },
            "required": [
              "kind"
            ]
          },
          "port": {
            "type": "string"
          },
          "timeout_ms": {
            "type": "integer"
          }
        },
        "required": [
          "target"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "midi_map_learn_cancel",
      "description": "Cancel any active MIDI learn session.",
      "inputSchema": {
        "type": "object",
        "properties": {}
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_map_list",
      "description": "List all active MIDI controller mappings and current learn status.",
      "inputSchema": {
        "type": "object",
        "properties": {}
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_map_set",
      "description": "Update min/max range (0..1) and mode (absolute or relative) for a MIDI mapping. Not an undo step: the engine has no undo for controller mappings, so session_undo does not touch it; the session is marked modified and the mapping is saved with it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "min": {
            "type": "number"
          },
          "max": {
            "type": "number"
          },
          "mode": {
            "type": "string",
            "enum": [
              "absolute",
              "relative"
            ]
          }
        },
        "required": [
          "id"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_map_remove",
      "description": "Remove a MIDI mapping by id. Not an undo step: the engine has no undo for controller mappings, so session_undo does not touch it; the session is marked modified and the mapping is saved with it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          }
        },
        "required": [
          "id"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_map_clear",
      "description": "Clear all learned MIDI mappings in the session (a loaded controller binding map is left as it is). Requires confirm: true. Not an undo step: the engine has no undo for controller mappings, so session_undo does not touch it; the session is marked modified and the mapping is saved with it.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "confirm": {
            "type": "boolean"
          }
        },
        "required": [
          "confirm"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_editor_open",
      "title": "Open Plug-in Editor Window",
      "description": "Open a native macOS floating editor window for a VST3 or AU plug-in on a track, or return an error if the plug-in has no window.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "plugin": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the track"
          }
        },
        "required": [
          "track",
          "plugin"
        ],
        "additionalProperties": true
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "open",
          "title",
          "width",
          "height"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "open": {
            "type": "boolean"
          },
          "title": {
            "type": "string"
          },
          "width": {
            "type": "integer"
          },
          "height": {
            "type": "integer"
          }
        }
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_editor_close",
      "title": "Close Plug-in Editor Window",
      "description": "Close an open native plug-in editor window for a plug-in on a track.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "plugin": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the track"
          }
        },
        "required": [
          "track",
          "plugin"
        ],
        "additionalProperties": true
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "open",
          "closed"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "open": {
            "type": "boolean"
          },
          "closed": {
            "type": "boolean"
          }
        }
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_editor_state",
      "title": "Plug-in Editor Window State",
      "description": "Report whether a native plug-in editor window is currently open, along with its title and pixel size.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "plugin": {
            "type": "integer",
            "minimum": 0,
            "description": "0-based plug-in index on the track"
          }
        },
        "required": [
          "track",
          "plugin"
        ],
        "additionalProperties": true
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "ok",
          "open",
          "title",
          "width",
          "height"
        ],
        "properties": {
          "ok": {
            "type": "boolean"
          },
          "open": {
            "type": "boolean"
          },
          "title": {
            "type": "string"
          },
          "width": {
            "type": "integer"
          },
          "height": {
            "type": "integer"
          }
        }
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "transport_get_record_mode",
      "description": "Return the session's recording mode (layered, non_layered, or sound_on_sound).",
      "inputSchema": {
        "type": "object",
        "properties": {}
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "transport_set_record_mode",
      "description": "Set the session's recording mode (saved in the session): layered, non_layered, or sound_on_sound. Loop recording creates one take per full pass (trimmed to the loop range; partial final passes shorter than half the loop are dropped) on audio and MIDI tracks, with the newest full pass active.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "mode": {
            "type": "string",
            "enum": [
              "layered",
              "non_layered",
              "sound_on_sound"
            ]
          }
        },
        "required": [
          "mode"
        ]
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "transport_set_punch",
      "description": "Enable or disable auto punch-in and/or punch-out recording.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "punchIn": {
            "type": "boolean"
          },
          "punchOut": {
            "type": "boolean"
          }
        }
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "transport_set_sync_source",
      "title": "Set Transport Sync Source",
      "description": "Select the transport sync source (internal, midi_clock, mtc, ltc, link) and enable or disable external sync. Optionally connects a MIDI input port for MIDI clock follow.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "source": {
            "type": "string",
            "enum": [
              "internal",
              "midi_clock",
              "mtc",
              "ltc",
              "link"
            ]
          },
          "enabled": {
            "type": "boolean"
          },
          "port": {
            "type": "string"
          }
        },
        "required": [
          "source"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "syncSource",
          "externalSync",
          "transport"
        ],
        "properties": {
          "syncSource": {
            "type": "string"
          },
          "externalSync": {
            "type": "boolean"
          },
          "inputPort": {
            "type": "string"
          },
          "connections": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "transport": {
            "type": "object"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_clock_send",
      "title": "MIDI Clock Send",
      "description": "Enable or disable 24 PPQN MIDI clock output (Start/Stop/Continue/SPP/Clock) and optionally connect the MIDI Clock out port to a target MIDI output port. This edits an app preference (RC config), not session state, so it adds no undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          },
          "port": {
            "type": "string"
          }
        },
        "required": [
          "enabled"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "enabled",
          "midiClockOutPort",
          "connections",
          "undoable"
        ],
        "properties": {
          "enabled": {
            "type": "boolean"
          },
          "midiClockOutPort": {
            "type": "string"
          },
          "connections": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "link_get_state",
      "title": "Ableton Link State",
      "description": "Return Ableton Link state (enabled, startStopSync, numPeers, tempo, beat, phase, quantum, isPlaying).",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "enabled",
          "startStopSync",
          "numPeers",
          "tempo",
          "beat",
          "phase",
          "quantum",
          "isPlaying"
        ],
        "properties": {
          "enabled": {
            "type": "boolean"
          },
          "startStopSync": {
            "type": "boolean"
          },
          "numPeers": {
            "type": "integer"
          },
          "tempo": {
            "type": "number"
          },
          "beat": {
            "type": "number"
          },
          "phase": {
            "type": "number"
          },
          "quantum": {
            "type": "number"
          },
          "isPlaying": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "link_set_enabled",
      "title": "Enable or Disable Ableton Link",
      "description": "Enable or disable Ableton Link peer discovery and tempo and start/stop follow (no transport phase lock).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "enabled"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "link_set_tempo",
      "title": "Set Ableton Link Tempo",
      "description": "Commit a new tempo (20-999 BPM) to the Ableton Link session.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "bpm": {
            "type": "number",
            "minimum": 20,
            "maximum": 999
          }
        },
        "required": [
          "bpm"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "link_set_start_stop_sync",
      "title": "Ableton Link Start/Stop Sync",
      "description": "Enable or disable Ableton Link Start/Stop Sync (default off).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "enabled"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "transport_set_click",
      "title": "Set Metronome Click",
      "description": "Configure the HypnoMix metronome click: enable or disable it, set its level in dB (-40 to +6), limit it to recording only, or toggle downbeat emphasis. Omitted fields are left unchanged.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean",
            "description": "Turn the metronome click on or off"
          },
          "gain_db": {
            "type": "number",
            "minimum": -40,
            "maximum": 6,
            "description": "Click output gain in dB (-40 to +6)"
          },
          "record_only": {
            "type": "boolean",
            "description": "Play the click only while recording"
          },
          "emphasis": {
            "type": "boolean",
            "description": "Emphasize the first beat of each bar"
          },
          "output_ports": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Optional hardware output ports for the metronome click (e.g. Cue 3/4)."
          },
          "sound": {
            "type": "string",
            "enum": [
              "classic",
              "wood",
              "digital"
            ],
            "description": "Metronome click sound preset."
          },
          "subdivision": {
            "type": "string",
            "enum": [
              "1/4",
              "1/8",
              "1/16"
            ],
            "description": "Metronome beat subdivision."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "clickEnabled": {
            "type": "boolean"
          },
          "clickGainDb": {
            "type": "number"
          },
          "clickRecordOnly": {
            "type": "boolean"
          },
          "clickEmphasis": {
            "type": "boolean"
          },
          "countInBars": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "transport_set_count_in",
      "title": "Set Recording Count-In",
      "description": "Set the recording count-in length in bars (0 to disable, or 1, 2, or 4 bars). Saved with the session.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "bars": {
            "type": "integer",
            "enum": [
              0,
              1,
              2,
              4
            ],
            "description": "Number of count-in bars before recording starts (0, 1, 2, or 4)"
          }
        },
        "required": [
          "bars"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "clickEnabled": {
            "type": "boolean"
          },
          "clickGainDb": {
            "type": "number"
          },
          "clickRecordOnly": {
            "type": "boolean"
          },
          "clickEmphasis": {
            "type": "boolean"
          },
          "countInBars": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_note_preview",
      "title": "Preview MIDI Note",
      "description": "Play an immediate note-on and scheduled note-off on a MIDI track's instrument for auditioning. No undo step; does not dirty the session.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "MIDI track ID (camelCase trackId also accepted)."
          },
          "note": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127,
            "description": "MIDI note number (0..127)."
          },
          "velocity": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127,
            "description": "MIDI note-on velocity (0..127)."
          },
          "duration_ms": {
            "type": "integer",
            "minimum": 50,
            "maximum": 2000,
            "default": 250,
            "description": "Duration in milliseconds before note-off (50..2000, default 250)."
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16,
            "default": 1,
            "description": "MIDI channel (1..16, default 1)."
          }
        },
        "required": [
          "track_id",
          "note",
          "velocity"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "session_save_as",
      "description": "Save a copy of the current HypnoMix Studio session under a new name and optional parent folder, refusing an existing target folder.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "new_name": {
            "type": "string",
            "description": "Name for the new session folder and state file (no path separators)."
          },
          "folder": {
            "type": "string",
            "description": "Optional parent folder where the new session folder will be created; defaults to the current session's parent folder."
          },
          "copy_media": {
            "type": "boolean",
            "description": "Copy session media files into the new session folder (default true)."
          },
          "switch_to": {
            "type": "boolean",
            "description": "Switch the open session to the newly saved copy (default true)."
          }
        },
        "required": [
          "new_name"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "folder": {
            "type": "string"
          },
          "copyMedia": {
            "type": "boolean"
          },
          "switchTo": {
            "type": "boolean"
          },
          "currentSessionName": {
            "type": "string"
          },
          "currentSessionPath": {
            "type": "string"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "session_save_template",
      "description": "Save the current HypnoMix Studio session as a reusable user session template, refusing an existing name unless overwrite is true.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string",
            "description": "Template name (no path separators)."
          },
          "description": {
            "type": "string",
            "description": "Optional short description stored in the template."
          },
          "overwrite": {
            "type": "boolean",
            "description": "Replace an existing template with the same name (default false)."
          }
        },
        "required": [
          "name"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "description": {
            "type": "string"
          },
          "path": {
            "type": "string"
          },
          "overwritten": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "session_list_templates",
      "description": "List user session templates in HypnoMix Studio with name, description, and path relative to the user template folder.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "templates": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "name": {
                  "type": "string"
                },
                "description": {
                  "type": "string"
                },
                "path": {
                  "type": "string"
                }
              }
            }
          },
          "count": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "region/rename",
      "description": "Rename a region in one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "Target region ID."
          },
          "name": {
            "type": "string",
            "description": "New region name."
          }
        },
        "required": [
          "region_id",
          "name"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "oldName": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track/set_delay",
      "description": "Set a track's playback delay offset in milliseconds (-1000 to 1000 ms). Positive delays playback later; negative advances playback earlier.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Target track ID."
          },
          "ms": {
            "type": "number",
            "description": "Playback delay offset in milliseconds (-1000 to 1000)."
          },
          "delay_ms": {
            "type": "number",
            "description": "Alias for ms (track or bus delay in milliseconds)."
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "trackName": {
            "type": "string"
          },
          "delayMs": {
            "type": "number"
          },
          "previousDelayMs": {
            "type": "number"
          },
          "delaySamples": {
            "type": "integer"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "region_reverse",
      "description": "Replace an audio region with a reversed copy in one undo step, leaving the original audio file untouched.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "ID of the audio region to reverse."
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "previousRegionId": {
            "type": "string"
          },
          "regionId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "positionSamples": {
            "type": "integer"
          },
          "startSamples": {
            "type": "integer"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "sampleRate": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "region_slip",
      "description": "Slip the audio inside an audio region by delta_samples without moving the region or changing its length (one undo step). Refuses moves past either end of the source or on a warped region.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "ID of the audio region to slip."
          },
          "delta_samples": {
            "type": "integer",
            "description": "Signed sample offset to add to the region's start inside its source."
          }
        },
        "required": [
          "region_id",
          "delta_samples"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "positionSamples": {
            "type": "integer"
          },
          "previousStartSamples": {
            "type": "integer"
          },
          "startSamples": {
            "type": "integer"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "deltaSamples": {
            "type": "integer"
          },
          "sampleRate": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "session_insert_time",
      "description": "Insert time into the timeline at a bar or sample position, shifting later regions, automation, markers, and tempo map in one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "at_sample": {
            "type": "integer",
            "minimum": 0,
            "description": "Insert position in samples (provide either at_sample or at_bar)"
          },
          "at_bar": {
            "type": "integer",
            "minimum": 1,
            "description": "Insert position as a 1-based bar number (provide either at_sample or at_bar)"
          },
          "length_samples": {
            "type": "integer",
            "minimum": 1,
            "description": "Amount of time to insert in samples (provide either length_samples or length_bars)"
          },
          "length_bars": {
            "type": "integer",
            "minimum": 1,
            "description": "Amount of time to insert in bars (provide either length_samples or length_bars)"
          },
          "tracks": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Optional list of track IDs or names to affect (defaults to all non-hidden tracks and buses)"
          },
          "move_markers": {
            "type": "boolean",
            "default": true,
            "description": "Shift unlocked markers and ranges at or after the insert point"
          },
          "move_tempo": {
            "type": "boolean",
            "default": true,
            "description": "Shift the tempo map at the insert point"
          },
          "move_automation": {
            "type": "boolean",
            "default": true,
            "description": "Shift automation points on affected tracks"
          },
          "split": {
            "type": "boolean",
            "default": true,
            "description": "Split regions that cross the insert point before shifting"
          },
          "start_samples": {
            "type": "integer",
            "minimum": 0,
            "description": "Alias for at_sample."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "atSample": {
            "type": "integer"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "tracksAffected": {
            "type": "integer"
          },
          "playlistsAffected": {
            "type": "integer"
          },
          "markersMoved": {
            "type": "integer"
          },
          "tempoMoved": {
            "type": "boolean"
          },
          "automationMoved": {
            "type": "boolean"
          },
          "split": {
            "type": "boolean"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "session_delete_time",
      "description": "Delete a time range from the timeline and close the gap across regions, automation, markers, and tempo map in one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "start": {
            "type": "integer",
            "minimum": 0,
            "description": "Range start in samples (alias: start_sample; provide either start or start_bar)"
          },
          "end": {
            "type": "integer",
            "minimum": 1,
            "description": "Range end in samples (alias: end_sample; provide either end or end_bar)"
          },
          "start_sample": {
            "type": "integer",
            "minimum": 0,
            "description": "Range start in samples"
          },
          "end_sample": {
            "type": "integer",
            "minimum": 1,
            "description": "Range end in samples"
          },
          "start_bar": {
            "type": "integer",
            "minimum": 1,
            "description": "Range start as a 1-based bar number"
          },
          "end_bar": {
            "type": "integer",
            "minimum": 1,
            "description": "Range end as a 1-based bar number"
          },
          "tracks": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Optional list of track IDs or names to affect (defaults to all non-hidden tracks and buses)"
          },
          "move_markers": {
            "type": "boolean",
            "default": true,
            "description": "Remove unlocked markers inside the range and shift later ones earlier"
          },
          "move_tempo": {
            "type": "boolean",
            "default": true,
            "description": "Remove time from the tempo map over the deleted range"
          },
          "move_automation": {
            "type": "boolean",
            "default": true,
            "description": "Shift automation points on affected tracks to close the gap"
          },
          "split": {
            "type": "boolean",
            "default": true,
            "description": "Cut regions crossing the deleted range before closing the gap"
          },
          "start_samples": {
            "type": "integer",
            "minimum": 0,
            "description": "Alias for start_sample."
          },
          "end_samples": {
            "type": "integer",
            "minimum": 1,
            "description": "Alias for end_sample."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "startSample": {
            "type": "integer"
          },
          "endSample": {
            "type": "integer"
          },
          "lengthSamples": {
            "type": "integer"
          },
          "tracksAffected": {
            "type": "integer"
          },
          "playlistsAffected": {
            "type": "integer"
          },
          "markersMoved": {
            "type": "integer"
          },
          "markersRemoved": {
            "type": "integer"
          },
          "tempoMoved": {
            "type": "boolean"
          },
          "automationMoved": {
            "type": "boolean"
          },
          "split": {
            "type": "boolean"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": false
      }
    },
    {
      "name": "plugin_list_presets",
      "title": "List Plug-in Presets",
      "description": "List a plug-in's factory and user presets (name, uri/id, user or factory, and which preset is currently loaded if known).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "processor_id": {
            "type": "string",
            "description": "Plug-in processor ID or 0-based plug-in index on the track"
          }
        },
        "required": [
          "track_id",
          "processor_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "trackId",
          "processorId",
          "pluginName",
          "count",
          "presets"
        ],
        "properties": {
          "trackId": {
            "type": "string"
          },
          "processorId": {
            "type": "string"
          },
          "pluginName": {
            "type": "string"
          },
          "count": {
            "type": "integer"
          },
          "loaded": {
            "type": [
              "object",
              "null"
            ]
          },
          "presets": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "name": {
                  "type": "string"
                },
                "uri": {
                  "type": "string"
                },
                "id": {
                  "type": "string"
                },
                "user": {
                  "type": "boolean"
                },
                "kind": {
                  "type": "string",
                  "enum": [
                    "factory",
                    "user"
                  ]
                },
                "loaded": {
                  "type": "boolean"
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_load_preset",
      "title": "Load Plug-in Preset",
      "description": "Load a factory or user preset by URI/ID or name on a plug-in processor. Preset loads are not recorded as undo steps.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "processor_id": {
            "type": "string",
            "description": "Plug-in processor ID or 0-based plug-in index on the track"
          },
          "preset": {
            "type": "string",
            "description": "Preset URI/ID or name"
          }
        },
        "required": [
          "track_id",
          "processor_id",
          "preset"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "loaded",
          "trackId",
          "processorId",
          "name",
          "uri",
          "undoable"
        ],
        "properties": {
          "loaded": {
            "type": "boolean"
          },
          "trackId": {
            "type": "string"
          },
          "processorId": {
            "type": "string"
          },
          "pluginName": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "uri": {
            "type": "string"
          },
          "id": {
            "type": "string"
          },
          "user": {
            "type": "boolean"
          },
          "kind": {
            "type": "string"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "plugin_save_preset",
      "title": "Save Plug-in Preset",
      "description": "Save the current plug-in state as a user preset. Refuses an existing preset name unless overwrite is true (factory presets cannot be overwritten).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string",
            "description": "Track or bus ID"
          },
          "processor_id": {
            "type": "string",
            "description": "Plug-in processor ID or 0-based plug-in index on the track"
          },
          "name": {
            "type": "string",
            "description": "Name for the user preset"
          },
          "overwrite": {
            "type": "boolean",
            "description": "Set true to replace an existing user preset with the same name (default false)"
          }
        },
        "required": [
          "track_id",
          "processor_id",
          "name"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "required": [
          "saved",
          "overwritten",
          "trackId",
          "processorId",
          "name",
          "uri"
        ],
        "properties": {
          "saved": {
            "type": "boolean"
          },
          "overwritten": {
            "type": "boolean"
          },
          "trackId": {
            "type": "string"
          },
          "processorId": {
            "type": "string"
          },
          "pluginName": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "uri": {
            "type": "string"
          },
          "id": {
            "type": "string"
          },
          "user": {
            "type": "boolean"
          },
          "kind": {
            "type": "string"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "midi_cc_list",
      "description": "List MIDI CC, pitch bend, channel pressure, and poly pressure controller curves in a MIDI region's model. Natural units: CC/pressure/poly_pressure 0..127; pitch bend -8192..8191 (center 0).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "MIDI region ID."
          },
          "channels": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 1,
              "maximum": 16
            },
            "description": "Optional filter: MIDI channels 1..16."
          },
          "controllers": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0,
              "maximum": 127
            },
            "description": "Optional filter: CC numbers 0..127 (applies to kind cc)."
          },
          "include_bend": {
            "type": "boolean",
            "description": "Include pitch bend lists (default true)."
          },
          "include_pressure": {
            "type": "boolean",
            "description": "Include channel pressure and poly pressure lists (default true)."
          },
          "start_beats": {
            "type": "number",
            "minimum": 0,
            "description": "Optional start of region-relative beat range."
          },
          "end_beats": {
            "type": "number",
            "minimum": 0,
            "description": "Optional end of region-relative beat range."
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "count": {
            "type": "integer"
          },
          "lists": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "channel": {
                  "type": "integer"
                },
                "kind": {
                  "type": "string"
                },
                "controller": {
                  "type": "integer"
                },
                "interpolation": {
                  "type": "string"
                },
                "points": {
                  "type": "array",
                  "items": {
                    "type": "object",
                    "properties": {
                      "beat": {
                        "type": "number"
                      },
                      "value": {
                        "type": "number"
                      }
                    }
                  }
                }
              }
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_cc_write",
      "description": "Write MIDI CC, pitch bend, channel pressure, or poly pressure points into a MIDI region as one undo step. Natural units: CC/pressure/poly_pressure 0..127; pitch bend -8192..8191 (center 0). Leaves other channels untouched.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "MIDI region ID."
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16,
            "description": "MIDI channel 1..16."
          },
          "kind": {
            "type": "string",
            "enum": [
              "cc",
              "bend",
              "pressure",
              "poly_pressure"
            ],
            "description": "Controller kind."
          },
          "controller": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127,
            "description": "CC number 0..127 (required when kind is cc)."
          },
          "points": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "beat": {
                  "type": "number",
                  "minimum": 0
                },
                "value": {
                  "type": "number"
                }
              },
              "required": [
                "beat",
                "value"
              ]
            },
            "description": "Region-relative {beat, value} points."
          },
          "mode": {
            "type": "string",
            "enum": [
              "replace-range",
              "replace-all"
            ],
            "description": "replace-range (default) keeps points outside start_beats..end_beats; replace-all replaces the whole list."
          },
          "start_beats": {
            "type": "number",
            "minimum": 0,
            "description": "Optional start of replaced beat range (mode replace-range)."
          },
          "end_beats": {
            "type": "number",
            "minimum": 0,
            "description": "Optional end of replaced beat range (mode replace-range)."
          },
          "discrete": {
            "type": "boolean",
            "description": "Optional: set list interpolation to discrete (true) or linear (false); omit to preserve existing interpolation."
          }
        },
        "required": [
          "region_id",
          "channel",
          "kind",
          "points"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "channel": {
            "type": "integer"
          },
          "kind": {
            "type": "string"
          },
          "controller": {
            "type": "integer"
          },
          "interpolation": {
            "type": "string"
          },
          "mode": {
            "type": "string"
          },
          "pointCount": {
            "type": "integer"
          },
          "written": {
            "type": "integer"
          },
          "removed": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "midi_cc_clear",
      "description": "Clear MIDI CC, pitch bend, channel pressure, or poly pressure points in a MIDI region (all points or within start_beats..end_beats) as one undo step.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "region_id": {
            "type": "string",
            "description": "MIDI region ID."
          },
          "channel": {
            "type": "integer",
            "minimum": 1,
            "maximum": 16,
            "description": "MIDI channel 1..16."
          },
          "kind": {
            "type": "string",
            "enum": [
              "cc",
              "bend",
              "pressure",
              "poly_pressure"
            ],
            "description": "Controller kind."
          },
          "controller": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127,
            "description": "CC number 0..127 (required when kind is cc)."
          },
          "start_beats": {
            "type": "number",
            "minimum": 0,
            "description": "Optional start of cleared beat range (omit both bounds to clear all)."
          },
          "end_beats": {
            "type": "number",
            "minimum": 0,
            "description": "Optional end of cleared beat range."
          }
        },
        "required": [
          "region_id",
          "channel",
          "kind"
        ],
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "regionId": {
            "type": "string"
          },
          "channel": {
            "type": "integer"
          },
          "kind": {
            "type": "string"
          },
          "controller": {
            "type": "integer"
          },
          "pointCount": {
            "type": "integer"
          },
          "removed": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_autosave",
      "description": "Write the session's current state to its recovery (.pending) file without saving: the session stays unsaved, keeps its snapshot name and the main session file is not touched. With path, the recovery file is also copied there. Safe while playing.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "path": {
            "type": "string",
            "description": "Optional absolute file path to copy the recovery file to (never the session's own .ardour file)."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "path": {
            "type": "string"
          },
          "pendingPath": {
            "type": "string"
          },
          "snapshotName": {
            "type": "string"
          },
          "dirty": {
            "type": "boolean"
          },
          "wasDirty": {
            "type": "boolean"
          },
          "bytes": {
            "type": "integer"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_set_gain",
      "description": "Set a track's fader in dB. A value outside the fader's range is clamped to it (use track_set_fader_db for an error instead).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string",
            "description": "Track id (or use name)."
          },
          "track_id": {
            "type": "string"
          },
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string",
            "description": "Track name, when no id is given."
          },
          "db": {
            "type": "number",
            "description": "Gain in dB."
          },
          "gain_db": {
            "type": "number"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "trackId": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "requestedDb": {
            "type": "number"
          },
          "db": {
            "type": "number"
          },
          "clamped": {
            "type": "boolean"
          },
          "fader": {
            "type": "object"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_get_record_format",
      "description": "The format new takes are recorded in (file type wav/aiff/flac, bit depth 16/24/32 float) and whether recorded audio regions get short edge fades.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "fileType": {
            "type": "string"
          },
          "bitDepth": {
            "type": "integer"
          },
          "float": {
            "type": "boolean"
          },
          "extension": {
            "type": "string"
          },
          "createFades": {
            "type": "boolean"
          },
          "dirty": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_set_record_format",
      "description": "Set the format new takes are recorded in and whether recorded audio regions get short edge fades. file_type wav (WAV, RF64 past 4 GB), aiff or flac; bit_depth 16, 24 or 32 (32-bit float; FLAC has no float, so FLAC at 32 records 24-bit and says so in note). create_fades false records takes with their edge fades switched off. Applies to the next take (armed tracks get new files at once). Refused while recording. An app preference: it never makes a clean session unsaved, adds no undo step, and create_fades is not saved in the session (send it again after a load).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "file_type": {
            "type": "string",
            "enum": [
              "wav",
              "aiff",
              "flac"
            ]
          },
          "bit_depth": {
            "type": "integer",
            "enum": [
              16,
              24,
              32
            ]
          },
          "create_fades": {
            "type": "boolean"
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "fileType": {
            "type": "string"
          },
          "bitDepth": {
            "type": "integer"
          },
          "float": {
            "type": "boolean"
          },
          "extension": {
            "type": "string"
          },
          "createFades": {
            "type": "boolean"
          },
          "changed": {
            "type": "boolean"
          },
          "note": {
            "type": "string"
          },
          "dirty": {
            "type": "boolean"
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "audio_get_device",
      "description": "The running audio backend and its settings: input and output device, sample rate, buffer size, the session's sample rate, whether the buffer size can change while running, and the devices the backend offers now (enumerated again, so newly plugged devices show).",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "backend": {
            "type": "string"
          },
          "running": {
            "type": "boolean"
          },
          "separateIO": {
            "type": "boolean"
          },
          "inputDevice": {
            "type": "string"
          },
          "outputDevice": {
            "type": "string"
          },
          "sampleRate": {
            "type": "number"
          },
          "bufferSize": {
            "type": "integer"
          },
          "sessionSampleRate": {
            "type": "integer"
          },
          "canChangeBufferSizeLive": {
            "type": "boolean"
          },
          "outputDevices": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "inputDevices": {
            "type": "array",
            "items": {
              "type": "string"
            }
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "audio_set_device",
      "description": "Switch the audio output and/or input device, sample rate or buffer size with the session left open. A buffer size the backend can change while running changes in place (live true); anything else stops the transport and the engine, applies the settings and starts again (Ardour's Audio/MIDI Setup does the same). Device names are as audio_get_device lists them; 'None' turns a direction off on backends with separate input and output. Backends with one device for both directions (separateIO false) take device or output_device. A rate or buffer size the device does not offer is refused with the ones it does. If the new settings do not start, the previous ones are restored and the error says so. Hardware connections (track inputs, the master output) carry over by port name to a device that has none remembered: reconnected counts them, notReconnected names any the new device lacks. Refused while recording. Never edits the session or adds an undo step (a clean session stays clean).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "output_device": {
            "type": "string",
            "description": "Output device name."
          },
          "input_device": {
            "type": "string",
            "description": "Input device name, or 'None'."
          },
          "device": {
            "type": "string",
            "description": "Same as output_device (for one-device backends)."
          },
          "sample_rate": {
            "type": "number",
            "description": "Sample rate in Hz."
          },
          "buffer_size": {
            "type": "integer",
            "description": "Buffer size in samples."
          }
        },
        "additionalProperties": false
      },
      "outputSchema": {
        "type": "object",
        "properties": {
          "changed": {
            "type": "boolean"
          },
          "live": {
            "type": "boolean"
          },
          "running": {
            "type": "boolean"
          },
          "inputDevice": {
            "type": "string"
          },
          "outputDevice": {
            "type": "string"
          },
          "sampleRate": {
            "type": "number"
          },
          "bufferSize": {
            "type": "integer"
          },
          "dirty": {
            "type": "boolean"
          },
          "reconnected": {
            "type": "integer"
          },
          "notReconnected": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "undoable": {
            "type": "boolean"
          }
        },
        "additionalProperties": true
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "surface_list",
      "description": "List all discovered hardware control surfaces (Push 2/3, Mackie/MCU, Launchpad, Launchkey, FaderPort, Console1, SSL UF8, OSC, Generic MIDI, etc.) with active state and MIDI port connections.",
      "inputSchema": {
        "type": "object",
        "properties": {},
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "surface_set_active",
      "description": "Activate or deactivate a discovered control surface by name.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string",
            "description": "Surface name from surface_list."
          },
          "active": {
            "type": "boolean"
          },
          "config": {
            "type": "string",
            "description": "Optional surface configuration string."
          }
        },
        "required": [
          "name",
          "active"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "surface_set_ports",
      "description": "Connect or disconnect MIDI input/output ports on an active control surface.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "input_port": {
            "type": "string",
            "description": "MIDI input port name, or empty/'none' to disconnect."
          },
          "output_port": {
            "type": "string",
            "description": "MIDI output port name, or empty/'none' to disconnect."
          }
        },
        "required": [
          "name"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "region_set_pitch",
      "description": "Set live clip transpose (semitones -48..+48), detune (cents -50..+50), warp mode (beats, tones, texture, repitch, complex, complex_pro), and formants (0..100) on an audio region.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "region_id": {
            "type": "string"
          },
          "semitones": {
            "type": "number",
            "minimum": -48,
            "maximum": 48
          },
          "cents": {
            "type": "number",
            "minimum": -50,
            "maximum": 50
          },
          "mode": {
            "type": "string",
            "enum": [
              "beats",
              "tones",
              "texture",
              "repitch",
              "complex",
              "complex_pro",
              "smooth",
              "mixed",
              "crisp"
            ]
          },
          "formants": {
            "type": "number",
            "minimum": 0,
            "maximum": 100
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "region_detect_transients",
      "description": "Detect audio onset transients on an audio region using aubio/energy-flux analysis, returning onset times in seconds and beats.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "region_id": {
            "type": "string"
          },
          "sensitivity": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          },
          "min_interval_ms": {
            "type": "number",
            "minimum": 10,
            "maximum": 2000
          }
        },
        "required": [
          "region_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_variation_list",
      "description": "List saved named Macro Variations for a track's 16-macro bank.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_variation_save",
      "description": "Save the current values of all 16 macros on a track as a named Macro Variation (persisted in session XML, undoable).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          }
        },
        "required": [
          "track_id",
          "name"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_variation_recall",
      "description": "Recall a saved named Macro Variation on a track, restoring all 16 macro values and pushing them to mapped targets (undoable).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          }
        },
        "required": [
          "track_id",
          "name"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_variation_delete",
      "description": "Delete a saved named Macro Variation on a track (undoable).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          }
        },
        "required": [
          "track_id",
          "name"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "macro_randomize",
      "description": "Randomize mapped (or selected) macros in a track's 16-macro bank within their mapped ranges (undoable).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "macro_indices": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0,
              "maximum": 15
            }
          },
          "only_mapped": {
            "type": "boolean"
          },
          "seed": {
            "type": "integer"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "mod_list",
      "description": "List real-time audio-thread modulators (LFO, Envelope Follower, Shaper) and their target mappings on a track.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": true,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "mod_add",
      "description": "Add a real-time audio-thread modulator (lfo, env_follower, or shaper) to a track (up to 16 per track).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "type": {
            "type": "string",
            "enum": [
              "lfo",
              "env_follower",
              "shaper"
            ]
          },
          "name": {
            "type": "string"
          },
          "enabled": {
            "type": "boolean"
          },
          "waveform": {
            "type": "string",
            "enum": [
              "sine",
              "triangle",
              "saw_up",
              "saw_down",
              "square",
              "sample_hold"
            ]
          },
          "rate_hz": {
            "type": "number"
          },
          "tempo_sync": {
            "type": "boolean"
          },
          "sync_beats": {
            "type": "number"
          },
          "phase": {
            "type": "number"
          },
          "depth": {
            "type": "number"
          },
          "offset": {
            "type": "number"
          },
          "smooth_ms": {
            "type": "number"
          },
          "attack_ms": {
            "type": "number"
          },
          "release_ms": {
            "type": "number"
          },
          "gain": {
            "type": "number"
          },
          "sensitivity": {
            "type": "number"
          },
          "env_peak_mode": {
            "type": "boolean"
          },
          "shaper_points": {
            "type": "array",
            "items": {
              "type": "array",
              "items": {
                "type": "number"
              }
            }
          }
        },
        "required": [
          "track_id",
          "type"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "mod_set",
      "description": "Update parameters of an existing real-time modulator on a track.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "mod_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15
          },
          "mod_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "enabled": {
            "type": "boolean"
          },
          "waveform": {
            "type": "string"
          },
          "rate_hz": {
            "type": "number"
          },
          "tempo_sync": {
            "type": "boolean"
          },
          "sync_beats": {
            "type": "number"
          },
          "phase": {
            "type": "number"
          },
          "depth": {
            "type": "number"
          },
          "offset": {
            "type": "number"
          },
          "smooth_ms": {
            "type": "number"
          },
          "attack_ms": {
            "type": "number"
          },
          "release_ms": {
            "type": "number"
          },
          "gain": {
            "type": "number"
          },
          "sensitivity": {
            "type": "number"
          },
          "env_peak_mode": {
            "type": "boolean"
          },
          "shaper_points": {
            "type": "array",
            "items": {
              "type": "array",
              "items": {
                "type": "number"
              }
            }
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "mod_remove",
      "description": "Remove a real-time modulator from a track.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "mod_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15
          },
          "mod_id": {
            "type": "string"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "mod_map",
      "description": "Map a real-time modulator to any automatable plug-in parameter or route control on the same track or another track (cross-track modulation).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "mod_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15
          },
          "mod_id": {
            "type": "string"
          },
          "target_track_id": {
            "type": "string",
            "description": "Optional target track ID (defaults to track_id)."
          },
          "plugin_index": {
            "type": "integer",
            "minimum": 0
          },
          "parameter_index": {
            "type": "integer",
            "minimum": 0
          },
          "control_id": {
            "type": "integer",
            "minimum": 0
          },
          "control": {
            "type": "string",
            "description": "Route control: gain, pan, pan_width, trim, send:N, macro:N."
          },
          "min": {
            "type": "number"
          },
          "max": {
            "type": "number"
          },
          "depth": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          },
          "bipolar": {
            "type": "boolean"
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "mod_unmap",
      "description": "Remove a target mapping from a real-time modulator.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "mod_index": {
            "type": "integer",
            "minimum": 0,
            "maximum": 15
          },
          "mod_id": {
            "type": "string"
          },
          "mapping_id": {
            "type": "string"
          }
        },
        "required": [
          "track_id",
          "mapping_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_add_chain",
      "description": "Add a parallel processing chain (backed by an internal subgroup bus and send) to a rack.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "gain_db": {
            "type": "number"
          },
          "pan": {
            "type": "number",
            "minimum": -1,
            "maximum": 1
          },
          "chain_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "chain_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "fade_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "fade_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "key_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "key_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "vel_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "vel_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          }
        },
        "required": [
          "rack_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "rack_remove_chain",
      "description": "Remove a parallel chain and its internal bus/send from a rack.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string"
          },
          "chain_id": {
            "type": "string"
          }
        },
        "required": [
          "rack_id",
          "chain_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_set_chain",
      "description": "Configure gain, pan, mute, solo, chain-selector zone/crossfade, key zone, and velocity zone on a parallel rack chain.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string"
          },
          "chain_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "gain_db": {
            "type": "number"
          },
          "pan": {
            "type": "number",
            "minimum": -1,
            "maximum": 1
          },
          "mute": {
            "type": "boolean"
          },
          "solo": {
            "type": "boolean"
          },
          "chain_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "chain_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "fade_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "fade_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "key_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "key_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "vel_lo": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          },
          "vel_hi": {
            "type": "integer",
            "minimum": 0,
            "maximum": 127
          }
        },
        "required": [
          "rack_id",
          "chain_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_set_chain_selector",
      "description": "Set a parallel rack's Chain Selector (0..127), smoothly crossfading chains according to their zone and fade bounds.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string"
          },
          "selector": {
            "type": "number",
            "minimum": 0,
            "maximum": 127
          }
        },
        "required": [
          "rack_id",
          "selector"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_save_preset",
      "description": "Save a rack's configuration and chain states to an .hxrack preset file.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "rack_id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "path": {
            "type": "string"
          }
        },
        "required": [
          "rack_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "rack_load_preset",
      "description": "Load a saved .hxrack preset onto a track.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "path": {
            "type": "string"
          }
        },
        "required": [
          "track_id",
          "path"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": false
      }
    },
    {
      "name": "track_set_pan_mode",
      "description": "Switch a stereo track/bus between stereo_balance and split_stereo pan modes, optionally setting pan_l and pan_r (-1..+1).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "mode": {
            "type": "string",
            "enum": [
              "stereo_balance",
              "split_stereo"
            ]
          },
          "pan_l": {
            "type": "number",
            "minimum": -1,
            "maximum": 1
          },
          "pan_r": {
            "type": "number",
            "minimum": -1,
            "maximum": 1
          }
        },
        "required": [
          "track_id",
          "mode"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_set_pan_width",
      "description": "Set the stereo pan width (-1..+1; 0=mono, 1=full stereo, -1=swapped L/R) on a track or bus.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "width": {
            "type": "number",
            "minimum": -1,
            "maximum": 1
          }
        },
        "required": [
          "track_id",
          "width"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_set_crossfader",
      "description": "Set the native real-time crossfader position (-1 full A .. 0 center .. +1 full B) and curve (constant_power, linear, transition, cut).",
      "inputSchema": {
        "type": "object",
        "properties": {
          "position": {
            "type": "number",
            "minimum": -1,
            "maximum": 1
          },
          "curve": {
            "type": "string",
            "enum": [
              "constant_power",
              "linear",
              "transition",
              "cut"
            ]
          }
        },
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_set_crossfade_assign",
      "description": "Assign a track or bus to crossfader bus A, B, or none.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "assign": {
            "type": "string",
            "enum": [
              "none",
              "A",
              "B"
            ]
          }
        },
        "required": [
          "track_id",
          "assign"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "track_flatten",
      "description": "Bounce an audio or MIDI track post-FX pre-fader to WAV, replace its clips in place (converting MIDI tracks to audio tracks), and strip its insert plug-ins.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "track_id": {
            "type": "string"
          },
          "keep_original": {
            "type": "boolean"
          },
          "wait_ms": {
            "type": "integer",
            "minimum": 0,
            "maximum": 120000
          }
        },
        "required": [
          "track_id"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": true,
        "idempotentHint": false
      }
    },
    {
      "name": "session_set_reduced_latency_monitoring",
      "description": "Enable or disable Reduced Latency When Monitoring, bypassing PDC delay on live-monitored tracks.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          }
        },
        "required": [
          "enabled"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "session_set_record_quantize",
      "description": "Configure automatic MIDI Record Quantize (enabled, grid_beats, strength 0..1) applied to newly captured MIDI regions.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "enabled": {
            "type": "boolean"
          },
          "grid_beats": {
            "type": "number",
            "minimum": 0.03125,
            "maximum": 16
          },
          "strength": {
            "type": "number",
            "minimum": 0,
            "maximum": 1
          }
        },
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "scene_set_tempo",
      "description": "Set optional tempo (BPM) and time signature (meter_num/meter_den) metadata on a Session View scene (0..63), applied atomically on scene_launch.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "integer",
            "minimum": 0,
            "maximum": 63
          },
          "bpm": {
            "type": "number",
            "minimum": 0,
            "maximum": 999
          },
          "meter_num": {
            "type": "integer",
            "minimum": 0,
            "maximum": 32
          },
          "meter_den": {
            "type": "integer",
            "enum": [
              0,
              1,
              2,
              4,
              8,
              16
            ]
          }
        },
        "required": [
          "scene"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    },
    {
      "name": "scene_set_follow_action",
      "description": "Configure a Session View scene follow action (action, action2, probability, bars, beats, sixteenths, target_scene) persisted in session XML.",
      "inputSchema": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "integer",
            "minimum": 0,
            "maximum": 63
          },
          "action": {
            "type": "string",
            "enum": [
              "none",
              "stop",
              "again",
              "next",
              "prev",
              "first",
              "last",
              "any",
              "other",
              "jump"
            ]
          },
          "action2": {
            "type": "string",
            "enum": [
              "none",
              "stop",
              "again",
              "next",
              "prev",
              "first",
              "last",
              "any",
              "other",
              "jump"
            ]
          },
          "probability": {
            "type": "integer",
            "minimum": 0,
            "maximum": 100
          },
          "bars": {
            "type": "integer",
            "minimum": 0,
            "maximum": 1024
          },
          "beats": {
            "type": "integer",
            "minimum": 0,
            "maximum": 1024
          },
          "sixteenths": {
            "type": "integer",
            "minimum": 0,
            "maximum": 64
          },
          "target_scene": {
            "type": "integer",
            "minimum": -1,
            "maximum": 63
          }
        },
        "required": [
          "scene",
          "action"
        ],
        "additionalProperties": false
      },
      "annotations": {
        "readOnlyHint": false,
        "destructiveHint": false,
        "idempotentHint": true
      }
    }
  ]
})mcp"
