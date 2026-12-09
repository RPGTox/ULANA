/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) ULANA SDK contributors
 *
 * ULANA game mod SDK, C API (game protocol v1). Written from the published contract
 * (Game Protocol v1: messages, transports, SDK behaviour) only.
 *
 * Thread rules
 *   - The SDK runs its own I/O thread (connect, handshake, heartbeat, reconnection, file bridge polling).
 *   - Hooks are called ONLY from ulana_poll() (and, once, from ulana_stop()) on the caller's thread.
 *   - ulana_add / remove / end / send / update_characters / positions may be called from any thread.
 *   - The request id returned by a request function points to a thread-local buffer: it stays valid until
 *     the next request function call ON THE SAME THREAD. Copy it if you keep it.
 *
 * Delivered messages (on_message)
 *   - type = the envelope type ("npc_line", "action", "get_target", "result", "welcome", ...); ULANA's
 *     heartbeats are not delivered; "pause" and "block_keys" go to their own hooks.
 *   - data_json = the envelope's data object, with two fields added when absent: "id" (the envelope id) and
 *     "reply_to" (only when the envelope answers a request). A "result" is matched to the request id that
 *     ulana_add / ulana_remove / ulana_end / ulana_send returned through data.reply_to.
 *   - To answer a ULANA request (request_context, get_target, action), put "reply_to": "<its id>" in the
 *     data_json given to ulana_send: the SDK moves it into the envelope.
 *
 * Safety: on connection loss, ULANA silent past timeout_s, a pause / block_keys "on" older
 * than the max_s declared in capabilities_json ("pause": {"max_s": N}, "block_keys": {"max_s": N}), or
 * ulana_stop(), the SDK itself calls on_pause(0, reason) / on_block_keys(0, reason, NULL). Reasons:
 * "connection_lost", "ulana_silent", "max_s", "stopped".
 *
 * on_state details (changes only): "connected", "connection_lost", "ulana_silent", "handshake_timeout",
 * "no_ulana", "not_ulana",
 * "refused:<reason>[: <detail>]" (no more retries after "refused:version"), "bridge_not_writable", "stopped".
 */
#ifndef ULANA_SDK_H
#define ULANA_SDK_H

#ifdef __cplusplus
extern "C" {
#endif

#define ULANA_PROTOCOL_VERSION 1
#define ULANA_SDK_VERSION "1.0.0"

typedef struct ulana_t ulana_t;

typedef struct {
  const char* name;        /* required */
  const char* gender;      /* required: "male", "female" or "other" */
  const char* unique_id;   /* optional (NULL / "") */
  const char* race;        /* optional */
  const char* voice_hint;  /* optional */
  int is_player;           /* exactly one is_player in any list of characters */
  double distance_m;       /* optional (0 = not sent) */
  const char* context_json; /* optional: a JSON array of context blocks [{"key", "text", ...}] (NULL = none) */
} ulana_character;

typedef struct {
  const char* game_id;           /* required */
  const char* mod_version;
  const char* game_session;      /* required; new on each game load */
  const char* transport;         /* "ws" (default) or "file" */
  const char* bridge_folder;     /* file bridge: the transport folder (the SDK uses <bridge_folder>/ulana/) */
  const char* capabilities_json; /* hello.capabilities, a JSON object (NULL = {}) */
  /* hooks (NULL = not supported); called from ulana_poll() on the caller's thread */
  void (*on_pause)(int on, const char* reason, void* user);
  void (*on_block_keys)(int on, const char* reason, const char* const* except, void* user); /* except: NULL-terminated, or NULL */
  void (*on_message)(const char* type, const char* data_json, void* user); /* npc_line, action, get_target, result, ... */
  void (*on_state)(int connected, const char* detail, void* user);
  void* user;
} ulana_config;

/* Starts the I/O thread, connects, keeps reconnecting. NULL on an invalid config (missing game_id /
 * game_session, unknown transport, file transport without bridge_folder, capabilities_json not an object). */
ulana_t* ulana_start(const ulana_config* cfg);
/* Call each frame / tick: delivers the queued hooks on this thread, wakes the sender. */
void ulana_poll(ulana_t* u);
/* Sends goodbye (reason may be NULL), undoes pause / block, closes, frees u. Remaining hooks are called on
 * this thread before it returns. */
void ulana_stop(ulana_t* u, const char* reason);

/* Requests: return the request id (see thread rules), NULL on invalid arguments. Messages made while not
 * connected are queued and sent after the next welcome (same session). */
const char* ulana_add(ulana_t* u, const ulana_character* chars, int count, const char* reason);
const char* ulana_remove(ulana_t* u, const char* const* who, int count, const char* reason);
const char* ulana_end(ulana_t* u, const char* reason);
/* Any other message; data_json = its data object (NULL = {}). "hello_ULANA" and "heartbeat" belong to the SDK.
 * "game_session" (after a game load) switches the SDK to the new session id given in its data. */
const char* ulana_send(ulana_t* u, const char* type, const char* data_json);
void ulana_update_characters(ulana_t* u, const ulana_character* chars, int count);
/* entries_json: the positions entries array, or a full positions data object {"entries": [...], "reference": ...}.
 * Coalesced: only the latest call before a send / batch goes out. */
void ulana_positions(ulana_t* u, const char* entries_json);
/* Whether ULANA wants the character context kind `key` for the player character (for_player = 1) or for NPCs
 * (for_player = 0), from the latest welcome / settings_changed character_context. 1 when no character_context was
 * received yet (or the key is not in it), 0 when the user switched it off: then do not gather or send it. */
int ulana_context_enabled(ulana_t* u, const char* key, int for_player);
/* Whether ULANA wants the world context kind `key` (location, time, weather), from the latest welcome /
 * settings_changed world_context. 1 when no world_context was received yet (or the key is not in it), 0 when the
 * user switched it off: then do not gather or send it. */
int ulana_world_context_enabled(ulana_t* u, const char* key);

#ifdef __cplusplus
}
#endif

#endif /* ULANA_SDK_H */
