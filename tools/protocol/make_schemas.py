"""Writes protocol/schemas/*.schema.json (game protocol v1, JSON Schema draft-07) from the tables below.

The generated files are the source of truth that ULANA, the SDK tests and the fake game validate against
; this script only keeps the shared definitions (character, codes) identical in every file.
Run: python -I tools/protocol/make_schemas.py   (writes into protocol/schemas next to this repository's root)
Guide: sdk/ULANA-Game-Mod-Development-Guide.md
"""
import json
import os
import sys

DRAFT = "http://json-schema.org/draft-07/schema#"
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "protocol", "schemas")

S = {"type": "string"}
NS = {"type": "string", "minLength": 1}
B = {"type": "boolean"}
# A field kept in the contract for later: accepted, not used yet.
IGNORED = "Ignored for now: accepted, not used by ULANA."
I = {"type": "integer"}
N = {"type": "number"}
VEC3 = {"type": "object", "required": ["x", "y", "z"],
        "properties": {"x": N, "y": N, "z": N}}
# Names that can be folder names: no \ / : * ? " < > | and no control characters.
# ULANA's switch delay: a player-character switch applies once it has stayed the same this long (seconds).
SWITCH_DELAY = {"type": "number", "minimum": 0}
NAME = {"type": "string", "minLength": 1, "maxLength": 100, "pattern": "^[^\\\\/:*?\"<>|\\u0000-\\u001f]+$"}
GENDER = {"type": "string", "enum": ["male", "female", "other"]}
# A line's .ulana.ls file, or why it has none.
PHONEMES_REASON = {"type": "string", "enum": ["no_model", "failed", "late"]}
PHONEMES = {"type": "object", "oneOf": [{"required": ["file"], "not": {"required": ["reason"]}},
                                        {"required": ["reason"], "not": {"required": ["file"]}}],
            "properties": {"file": NS, "reason": PHONEMES_REASON}}
ENVELOPE_DATA = {"type": "object", "required": ["rate_hz", "values"],
                 "properties": {"rate_hz": N, "values": {"type": "array",
                                                         "items": {"type": "number", "minimum": 0, "maximum": 1}}}}
BLOCK = {"type": "object", "required": ["key"],
         "properties": {"key": NS, "text": S, "priority": I, "ttl": {"type": "string", "enum": ["line", "conversation"]}}}
CHARACTER = {
    "type": "object",
    "required": ["name", "gender"],
    "properties": {
        "name": NAME, "gender": GENDER, "unique_id": S, "template_id": S, "race": S, "voice_hint": S,
        "is_player": B, "distance_m": N,
        "context": {"type": "array", "items": BLOCK},
        # How this NPC regards the player character of the same message (or the current one).
        "trust": {"type": "string", "enum": ["stranger", "acquaintance", "friend", "close_friend", "lover", "enemy"]},
    },
}
CODES = ("^(done|ignored:(already_in|not_in|no_conversation|speaker_not_in|unknown_type|old_session|external_off)"
         "|refused:(name_present|invalid_name|one_player|invalid|not_allowed))$")
CHARS = {"type": "array", "minItems": 1, "items": {"$ref": "#/definitions/character"}}


def obj(required, props):
    return {"type": "object", "required": required, "properties": props}


# An event kind the mod reports: its name, or {kind, description, react} (react: the participants react to
# it by default; the player changes it in the Game Mod tab).
EVENT_KIND = {"oneOf": [NS, obj(["kind"], {"kind": NS, "description": S, "react": B})]}
# A kind of character context the mod can send: its key, or {key, description}. The player switches each one on or
# off, separately for the player character and for NPCs, in the Game Mod tab.
CONTEXT_KEY = {"oneOf": [NS, obj(["key"], {"key": NS, "description": S})]}
# true: context supported (world context, request_context) with no character keys. The object also declares the
# character context keys, and the world keys that fill prompt variables (location, time, weather; others are
# ignored). The player switches each world key on or off in the Game Mod tab.
CONTEXT_CAPABILITY = {"oneOf": [B, obj([], {"characters": {"type": "array", "items": CONTEXT_KEY},
                                            "world": {"type": "array", "items": CONTEXT_KEY}})]}
# Which declared character context keys are on, for the player character and for NPCs.
CHARACTER_CONTEXT = obj([], {"player": {"type": "object", "additionalProperties": B},
                             "npcs": {"type": "object", "additionalProperties": B}})
# Which declared world context keys are on.
WORLD_CONTEXT = {"type": "object", "additionalProperties": B}
CAPABILITIES = obj([], {
    "voice_hint": B, "player_changed": B, "input_state": B, "game_paused": B, "interrupt_speech": B, "events": {"type": "array", "items": EVENT_KIND},
    "pause": obj([], {"max_s": N}), "block_keys": obj([], {"max_s": N}),
    "positions": obj([], {"camera": B, "reference": {"type": "string", "enum": ["player", "camera"]}}),
    "context": CONTEXT_CAPABILITY, "actions": {"type": "array", "items": S},
    "subtitles": obj([], {"max_chars": {"type": "integer", "minimum": 10}, "player_lines": B}),
    "plays_audio": obj([], {"folder": S}),
    "lipsync": obj(["formats"], {"formats": {"type": "array", "minItems": 1,
                                             "items": {"type": "string", "enum": ["envelope", "audio", "phonemes"]}},
                                 "prepare_ms": {"type": "integer", "minimum": 0}}),
    "look_at": B, "reports_saves": B, "vanilla_lines": B, "target_query": B, "fullscreen_warning": B,
    "nearby_npcs": B, "notifications": B, "external_events": B,
})
GAME_SUBTITLES = {"type": "string", "enum": ["game_only", "overlay_only", "both"]}
# What ULANA asks of a mod that reports nearby NPCs (radiant conversations). Absent = send nothing.
NEARBY_NPCS = obj([], {"npcs": {"type": "integer", "minimum": 1, "maximum": 50},
                       "interval_s": {"type": "number", "minimum": 1}, "radius_m": {"type": "number", "minimum": 1}})
PAUSE_POLICY = {"type": "string", "enum": ["never", "while_typing", "while_talking", "whole_turn"]}

MESSAGES = {
    # game -> ULANA
    "hello_ULANA": obj(["protocol", "game_id", "mod_version", "game_session"], {
        "protocol": {"type": "integer", "minimum": 1}, "game_id": NS, "mod_version": S, "game_session": NS,
        "process_id": I, "capabilities": CAPABILITIES}),
    "heartbeat": obj([], {"last_read": {"type": "integer", "minimum": 0}}),
    "goodbye_ULANA": obj([], {"reason": S}),
    "game_session": obj(["game_session"], {"game_session": NS, "reports_saves": B}),
    "game_saved": obj(["save_id"], {"save_id": S, "time": dict(N, description=IGNORED)}),
    "characters_update": obj(["characters"], {"characters": CHARS}),
    "player_changed": obj(["new"], {"old": S, "new": {"$ref": "#/definitions/character"}, "near": B}),
    "positions": obj(["entries"], {
        "entries": {"type": "array", "items": obj(["who"], {"who": NS, "player": VEC3, "camera": VEC3, "distance_m": N})},
        "reference": {"type": "string", "enum": ["player", "camera"]}}),
    "add_character": obj(["characters"], {"characters": CHARS, "reason": S}),
    "remove_character": obj(["who"], {"who": {"type": "array", "minItems": 1, "items": NS}, "reason": S, "uppercase": B}),
    "end_conversation": obj([], {"reason": S}),
    "game_event": obj(["text"], {"text": NS, "kind": S, "source": NS, "react": B}),
    "npc_reaction": obj([], {"text": S, "interrupt": B}),
    "remember_event": obj(["names", "text"], {"names": {"type": "array", "minItems": 1, "items": NS}, "text": NS,
                                              "uppercase": B}),
    "vanilla_line": obj(["speaker", "text"], {"speaker": NS, "text": NS, "listener": dict(S, description=IGNORED)}),
    "input_state": obj(["allowed"], {"allowed": B, "reason": S}),
    "game_paused": obj(["paused"], {"paused": B}),
    "interrupt_speech": obj([], {"reason": S}),
    "context_update": obj(["blocks"], {"character": S, "blocks": {"type": "array", "items": BLOCK}}),
    "target": obj(["who"], {"who": {"type": ["string", "null"]}}),
    "action_result": obj(["action", "actor", "success"], {"action": NS, "actor": NS, "success": B, "reason": S}),
    "line_started": obj(["line_id"], {"line_id": {"type": "integer", "minimum": 0}}),
    "line_finished": obj(["line_id"], {"line_id": {"type": "integer", "minimum": 0}}),
    "lip_ready": obj(["line_id"], {"line_id": {"type": "integer", "minimum": 0}}),
    "display_mode": obj(["exclusive_fullscreen"], {"exclusive_fullscreen": B}),
    "nearby_npcs": obj(["characters"], {"characters": {"type": "array", "maxItems": 50,
                                                       "items": {"$ref": "#/definitions/character"}}}),
    "set_spatial_reference": obj(["reference"], {"reference": {"type": "string", "enum": ["player", "camera"]}}),
    # ULANA -> game
    "welcome": obj(["server", "protocol", "heartbeat_s", "timeout_s"], {
        "server": {"const": "ULANA"}, "ulana_version": S, "protocol": I, "heartbeat_s": N, "timeout_s": N,
        "poll_ms": obj(["active", "idle"], {"active": I, "idle": I}), "batch_ms": I,
        "enabled_actions": {"type": "array", "items": S}, "tracked_events": {"type": "object", "additionalProperties": B},
        "pause_policy": PAUSE_POLICY, "block_keys": B, "line_limits": obj([], {"max_chars": I}),
        "game_subtitles": GAME_SUBTITLES, "mod_settings": {"type": "object"}, "nearby_npcs": NEARBY_NPCS,
        "external_events": B, "character_context": CHARACTER_CONTEXT, "world_context": WORLD_CONTEXT,
        "switch_debounce_s": SWITCH_DELAY}),
    "refused": obj(["reason"], {"reason": {"type": "string", "enum": ["version", "busy", "invalid"]}, "detail": S,
                                "supported": {"type": "array", "items": I, "minItems": 2, "maxItems": 2}}),
    "settings_changed": obj([], {"tracked_events": {"type": "object", "additionalProperties": B},
                                 "mod_settings": {"type": "object"}, "pause_policy": PAUSE_POLICY,
                                 "enabled_actions": {"type": "array", "items": S}, "game_subtitles": GAME_SUBTITLES,
                                 "block_keys": B,
                                 "nearby_npcs": dict(NEARBY_NPCS, type=["object", "null"]),  # null: stop
                                 "external_events": B, "character_context": CHARACTER_CONTEXT,
                                 "world_context": WORLD_CONTEXT, "switch_debounce_s": SWITCH_DELAY}),
    "result": obj(["code"], {"code": {"type": "string", "pattern": CODES}, "detail": S,
                             "items": {"type": "array", "items": obj(["who", "code"], {
                                 "who": S, "code": {"type": "string", "pattern": CODES}, "detail": S})}}),
    "conversation_started": obj([], {"participants": {"type": "array", "items": S}, "reason": S}),
    "conversation_ended": obj([], {"participants": {"type": "array", "items": S}, "reason": S, "detail": S}),
    "character_added": obj(["who"], {"who": NS, "reason": S}),
    "character_removed": obj(["who"], {"who": NS, "reason": S}),
    "npc_line": obj(["line_id", "speaker", "text"], {
        "line_id": I, "speaker": NS, "text": S, "duration_s": N, "part": {"type": "integer", "minimum": 1},
        "parts": {"type": "integer", "minimum": 1}, "audio": S, "envelope": ENVELOPE_DATA, "phonemes": PHONEMES,
        "start_time": N}),
    "line_audio": obj(["line_id", "audio"], {"line_id": I, "audio": NS}),
    "line_phonemes": {"type": "object", "required": ["line_id"],
                      "oneOf": PHONEMES["oneOf"],
                      "properties": {"line_id": {"type": "integer", "minimum": 0}, "file": NS, "reason": PHONEMES_REASON}},
    "line_start": obj(["line_id"], {"line_id": I, "start_time": N}),
    "stop_speech": obj([], {"who": S}),
    "player_line": obj(["speaker", "text"], {"line_id": I, "speaker": NS, "text": S, "duration_s": N, "audio": S,
                                             "envelope": ENVELOPE_DATA, "phonemes": PHONEMES}),
    "pause": obj(["on", "reason"], {"on": B, "reason": S}),
    "block_keys": obj(["on", "reason"], {"on": B, "reason": S, "except": {"type": "array", "items": S}}),
    "request_context": obj([], {"characters": {"type": "array", "items": S}}),
    "get_target": obj([], {}),
    "look_at": obj(["actor", "target"], {"actor": NS, "target": NS}),
    "action": obj(["action", "actor"], {"action": NS, "actor": NS, "target": S, "line": S}),
    "notification": obj(["severity", "text"], {"severity": {"type": "string", "enum": ["info", "warning", "error"]},
                                               "text": S}),
}

ENVELOPE = {
    "$schema": DRAFT, "$id": "https://ulana.invalid/protocol/v1/envelope.schema.json", "title": "ULANA protocol envelope",
    "type": "object", "required": ["type", "id", "session", "time", "data"],
    "properties": {"type": {"type": "string", "pattern": "^[A-Za-z_]+$"}, "id": NS,
                   "reply_to": {"type": ["string", "null"]}, "session": S, "time": {"type": "integer"},
                   "data": {"type": "object"}},
}


def main():
    os.makedirs(OUT, exist_ok=True)
    written = []

    def put(name, schema):
        path = os.path.join(OUT, name + ".schema.json")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(schema, f, indent=2, ensure_ascii=False)
            f.write("\n")
        written.append(name)

    put("envelope", ENVELOPE)
    put("character", {"$schema": DRAFT, "$id": "https://ulana.invalid/protocol/v1/character.schema.json", "title": "Character facts", **CHARACTER})
    for name, data in sorted(MESSAGES.items()):
        schema = {"$schema": DRAFT, "$id": "https://ulana.invalid/protocol/v1/" + name + ".schema.json", "title": name + " (data)", **data,
                  "definitions": {"character": CHARACTER}}
        put(name, schema)
    print(f"{len(written)} schemas written to {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
