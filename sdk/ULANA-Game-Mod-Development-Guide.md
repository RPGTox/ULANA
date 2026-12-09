# ULANA Game Mod Development Guide

**Purpose:** Build a game integration mod that connects a supported game
to ULANA.

**Audience:** Human developers and AI coding agents.

------------------------------------------------------------------------

## 1. What a ULANA game mod is

A ULANA game mod is a thin integration layer between a game and the
ULANA application.

Its job is to:

1.  Observe relevant game state and report facts to ULANA.
2.  Receive commands from ULANA and carry them out in the game when
    supported.
3.  Translate game lifecycle, characters, positions, input state,
    events, and optional speech features into the ULANA protocol.
4.  Keep the game stable when ULANA is unavailable, reconnects, or sends
    a command that cannot be carried out.

The mod is **not** responsible for dialogue generation, voice synthesis,
long-term memory, policy, or the ULANA settings UI. Those belong to
ULANA.

The mod should be a thin reporter and command executor, not a second
implementation of ULANA.

## 2. Normative language and sources of truth

The words **MUST**, **MUST NOT**, **SHOULD**, **SHOULD NOT**, and
**MAY** are used as follows:

-   **MUST / MUST NOT:** required for protocol or architecture
    compatibility.
-   **SHOULD / SHOULD NOT:** recommended unless the game or SDK makes it
    impractical.
-   **MAY:** optional capability.

Use these sources of truth:

1.  **Wire protocol:** Game Protocol v1
    (this guide, `games/README.md`, and for phoneme lip sync
    `protocol/lipsync/ulana-ls.md`) and its JSON Schemas
    (`protocol/schemas/<type>.schema.json`). Every transport uses the
    same message types and payloads. The schema governs wire validity.
    If a schema and the protocol prose disagree, report it to the ULANA
    project instead of guessing.
2.  **SDK:** Use the official ULANA SDK for the target language and
    transport. Ship an unmodified copy and record its protocol major
    (and, if useful, the commit it came from).
3.  **Mod manifest:** One declarative manifest defines settings, event
    kinds, actions, and relevant constants. Generate the profile data
    from it or test the generated profile against it.
4.  **Message builders:** Keep one canonical builder per outgoing
    message type in `core/Messages`.
5.  **Welcome state:** Keep the merged `welcome` and `settings_changed`
    state in one `Link` implementation.
6.  **Game API:** Access game-specific APIs only through the game
    adapter or game-only feature modules.

Do not change ULANA, its SDK, or the protocol to make an individual game
mod work around a missing feature. Raise the gap with the ULANA project
instead.

These rules apply to every mod, and especially to AI coding agents:

-   **Ask before guessing.** If an engine API is unknown (how to get the
    targeted NPC, the gender, a stable unique ID, how to pause), stop
    and ask the mod's maintainer, listing the known options. Never
    write code that only looks plausible. Never invent a message type,
    field or result code.
-   **Licence.** The SDKs are MIT, and the mod may use any licence. Copy
    no code from Mantella, MantellaSoftware or existing Mantella mods.
-   **Clear comments.** Comments SHOULD explain what the code does in the
    game's terms.

## 3. Core design principles

1.  **Thin reporter:** Report facts and execute commands. Keep dialogue,
    voices, memory, settings UI, and policy in ULANA.
2.  **Declared means implemented:** Every capability declared in
    `hello_ULANA.capabilities` MUST have an installed implementation and
    working handler. An absent module declares nothing.
3.  **One source of truth per contract artefact:** Message builders,
    manifest, and welcome state each have one canonical implementation.
4.  **Game-free core:** Code that does not need the game API belongs in
    `core/` and is unit-tested offline.
5.  **One game adapter:** Generic features access the game only through
    a narrow `GameAdapter` interface.
6.  **One contract item, one module:** Keep separate responsibilities
    separate. For example, membership/earshot logic does not belong in
    Positions; input blockers do not belong in Events.
7.  **Never block, never crash:** Poll the SDK from the game tick. Guard
    handlers independently, log useful raw values, and do not allow an
    integration failure to crash the game.
8.  **Mechanics are not narration:** Membership rules such as death,
    unload, and earshot removal always run. `tracked_events` controls
    only whether a `game_event` is sent; it must not disable mechanics.

## 4. Recommended repository layout

Use this layout for native plugins and script-based mods. Adapt only the
physical source location required by the game; preserve the logical
separation.

``` text
ULANA-<Game>-Mod/
├─ README.md                    # Player guide and developer guide
├─ LICENSE
├─ docs/                        # Optional
│  └─ in_game_test.md           # Manual test procedure
├─ profile/<game_id>/
│  ├─ game.json                 # Game profile and mod settings
│  ├─ characters.csv
│  ├─ lore.txt
│  ├─ actions/
│  └─ prompts/
├─ third_party/ulana_sdk/
│  └─ VERSION.txt               # Protocol major; optionally commit, branch
├─ src/                         # Or mod/<...>/Lua/ for script games
│  ├─ core/                     # No game API; offline unit tests
│  ├─ link/                     # The only code that touches the SDK
│  ├─ features/                 # Generic feature modules
│  ├─ game/                     # GameAdapter and game-only features
│  └─ entry/                    # Plugin/bootstrap, lifecycle wiring, tick
├─ game_data/                   # ESP YAML, pak sources, sounds, localisation, icons, etc.
├─ tests/
│  ├─ unit/
│  ├─ scenario/
│  └─ reconnect/
└─ tools/
   ├─ build.ps1                 # Single entry point: build, test, package
   └─ ...                       # Game-specific tooling
```

Release archives use consistent names:

``` text
dist/ULANA-<Game>-<version>.zip
dist/<game_id>-profile-<version>.zip
```

## 5. Architecture and responsibilities

The recommended dependency direction is:

``` text
entry/
  └── composes features/

features/
  ├── use link/
  └── use GameAdapter/

link/
  └── wraps the ULANA SDK
      └── uses core/

game/
  └── implements GameAdapter and game-only features

core/
  └── game-independent logic and data structures
```

### 5.1 `core/`: game-independent code

`core/` MUST NOT call game APIs.

  -----------------------------------------------------------------------
  Module                              Responsibility
  ----------------------------------- -----------------------------------
  `Manifest`                          Declarative settings (`id`, `type`,
                                      `label`, `description`, `default`,
                                      `min`, `max`, `options`), event
                                      kinds, actions, and constants.
                                      Produces or validates the
                                      `mod_settings` section of
                                      `game.json`.

  `Messages`                          One builder per outgoing message
                                      type, plus parsers for structured
                                      incoming payloads such as
                                      `npc_line` and `welcome`.

  `Settings`                          Typed store built from
                                      `Manifest.settings`. Applies
                                      settings, returns changed IDs,
                                      exposes typed getters/listeners,
                                      and coerces/clamps values according
                                      to manifest constraints.

  `Facts`                             Character facts structure,
                                      including `trust` and `context`,
                                      JSON conversion, and name
                                      sanitisation.

  `Roster`                            Tracks participants from
                                      `conversation_started`,
                                      `character_added`,
                                      `character_removed`, and
                                      `conversation_ended`. Supports
                                      membership checks by ID or name.

  `Address`                           Implements the `who` rule: unique
                                      ID if present, otherwise name.
                                      Incoming references accept either.

  `Texts`                             Shared player-facing text table for
                                      protocol result codes and local
                                      fallback messages. Game-specific
                                      terms such as "companion" or
                                      "follower" are parameters.

  `Keys`                              Parses W3C `KeyboardEvent.code`
                                      plus modifiers (`Ctrl+`, `Alt+`,
                                      `AltGr+`, `Shift+`) and maps them
                                      through a game-specific key-code
                                      table. An empty value means the
                                      key is not assigned.

  `Session`                           Creates file-name-safe session IDs
                                      in the `<prefix><hex>` form.
  -----------------------------------------------------------------------

Character name sanitisation must respect the protocol: names containing
`\ / : * ? " < > |` or control characters are invalid
(`refused:invalid_name`). The schemas also cap a name at 100 characters
(`maxLength: 100`). Truncate on a UTF-8 code point boundary, never in
the middle of a multi-byte character, and use the name the player sees
in game.

### 5.2 `link/`: the only SDK user

All SDK access MUST be encapsulated in `Link`. Feature modules must not
call the SDK directly.

`Link` exposes this interface (Lua-style names; C++ may use
CamelCase):

``` text
link.start(game_id, mod_version, capabilities_json, transport, folder?)
link.new_session()              # after a load
link.stop(reason)               # goodbye_ULANA; SDK safety undoes pause/block_keys
link.tick()                     # poll SDK; deliver handlers on game thread

link.on(type, fn(data, env))    # multiple handlers per type
link.on_connected(fn)
link.on_disconnected(fn)

link.request(type, data, on_result?) -> id | nil
link.fact(type, data)
link.reply(type, data, request_id)
link.positions(data)             # coalesced

link.state.tracked(kind) -> bool
link.state.action_enabled(id) -> bool
link.state.external_events() -> bool
link.state.game_subtitles() -> string
link.state.switch_debounce_s() -> number
link.state.nearby_npcs() -> {npcs, interval_s, radius_m} | nil
link.state.context_enabled(key, for_player) -> bool
link.state.world_context_enabled(key) -> bool
link.state.mod_settings() -> table
```

Semantics:

-   `fact` is for facts and may queue them while disconnected, to be
    sent after the next `welcome`.
-   `request` is for commands/requests. It is sent only while connected.
    A stale request is worse than not sending one.
-   `reply` answers an incoming request such as `request_context`,
    `get_target`, or `action`.
-   The result of a request is delivered to that request's callback, not
    to a global result table.
-   `positions` is coalesced.
-   `Link` owns the merged welcome state. Apply each `settings_changed`
    update to the current state; feature modules read it through
    accessors.

Facts include `characters_update`, `game_saved`, `game_paused`,
`positions`, and `nearby_npcs`. Commands use `request`.

#### Differences between the C and Lua SDKs

The two official SDKs do not behave the same way. `Link` hides the
differences so features see the semantics above:

  -------------------------------------------------------------------------------------
  Concern                 C SDK (`ulana.h`)                  Lua SDK (`ulana.lua`)
  ----------------------- ---------------------------------- --------------------------
  Message sent while      Queued and sent after the next     `nil` returned; not sent
  disconnected            `welcome`, requests included.      (facts too).
                          `link.request` must check the
                          connection itself and return
                          `nil`.

  Fact queue              The SDK queues facts.              `Link` keeps the latest
                                                             `characters_update` /
                                                             `game_paused` and sends
                                                             them in `on_connected`.

  Merged welcome state    None: `welcome` and                `u.welcome` is shallowly
                          `settings_changed` arrive through  updated by
                          `on_message`. `Link` merges them.  `settings_changed`.
                                                             `Link` still owns the
                                                             typed accessors.

  New session after a     `ulana_send("game_session",        No switch: stop the client
  load                    {game_session, reports_saves})`    and create a new one
                          switches the session id.           (`sdk/lua/README.md`).

  Full character facts    `ulana_character` has only `name`, Lua tables carry every
                          `gender`, `unique_id`, `race`,     field.
                          `voice_hint`, `is_player`,
                          `distance_m` and `context_json`
                          (a JSON array of context blocks,
                          `NULL` = none). For
                          `template_id` or              
                          `trust`, build the JSON with
                          `core/Messages` and send it with
                          `ulana_send("characters_update" |
                          "add_character", …)`.

  Character context       `ulana_context_enabled(u, key,     `u:context_enabled(key,
  switches                for_player)`.                      for_player)`.

  World context           `ulana_world_context_enabled(u,    `u:world_context_enabled(key)`.
  switches                key)`.
  -------------------------------------------------------------------------------------

Only `Link` deals with these differences; feature modules never do.

### 5.3 `game/GameAdapter`: the game port

Implement one adapter per game. Generic feature modules must use only
this interface to access game state.

The port:

``` text
# Characters
host() -> actor
party() / followers() -> [actor]
loaded_actors() -> [actor]
facts_of(actor, player) -> core.Facts
find(who) -> actor | nil
is_dead(actor)
is_downed(actor)
is_loaded(actor)
can_talk(actor)
distance_m(a, b)
position(actor) -> {x,y,z}
facing(actor) -> frame
camera() -> {pos, frame} | nil

# Player input and UI
target() -> actor | nil
input_blockers() / subscribe_input_blockers(cb)
is_paused() / subscribe_pause(cb)
notify(text)
give_entry_points(on)
```

`input_blockers` covers conditions such as menus, dialogue, cutscenes,
loading, and text entry.

Hooks, Papyrus, Osiris, Ext.Net, and other game-specific mechanisms
belong in `game/`, not in generic features or `core/`.

### 5.4 `features/`: one module per contract item

Every feature module follows the same shape:

``` text
Feature = {
  capability() -> partial table | nil
  install(ctx)
  on_session_start()
  on_session_end()
  on_connected()
  on_disconnected()
  tick(now)                 # optional
}
```

`ctx` provides dependencies such as `link`, `game`, `settings`,
`roster`, `texts`, and `clock`.

The entry layer maintains the installed feature list. Build
`hello_ULANA.capabilities` by merging the capability declarations of installed
features. Do not separately maintain a capability list that can drift
from the implementation.

#### Generic feature responsibilities

  ---------------------------------------------------------------------
  Feature            Sends                     Handles
  ------------------ ------------------------- ------------------------
  `Lifecycle`        `game_session`,           `welcome`, `refused`
                     `game_saved`,
                     `goodbye_ULANA` through
                     `link.stop`

  `Characters`       `characters_update`       ---

  `PlayerSwitch`     `player_changed`          ---

  `Membership`       `remove_character` /      ---
                     `end_conversation` with
                     reason

  `Commands`         `add_character`,          `result` through the
                     `remove_character`,       request callback
                     `end_conversation`
                     without reason

  `InputState`       `input_state`             ---

  `GamePause`        `game_paused`             ---

  `BlockKeys` /      ---                       SDK hooks
  `Pause`

  `Positions`        `positions`,              ---
                     `set_spatial_reference`

  `Events`           `game_event` with `kind`  ---

  `ExternalEvents`   `game_event` with         ---
                     `source` and `react`

  `Actions`          `action_result`           `action`

  `LookAt`           ---                       `look_at`

  `Speech`           `line_started`,           `npc_line`,
                     `line_finished`,          `player_line`,
                     `lip_ready`,              `line_audio`,
                     `interrupt_speech`        `line_phonemes`,
                                               `line_start`,
                                               `stop_speech`

  `Subtitles`        ---                       `npc_line`,
                                               `player_line`,
                                               `stop_speech`

  `VanillaLines`     `vanilla_line`            ---

  `Display`          `display_mode`            ---

  `Target`           `target`                  `get_target`

  `Notifications`    ---                       `notification`

  `NearbyNpcs`       `nearby_npcs`             `welcome`,
                                               `settings_changed`

  `Context`          `context_update`          `request_context`
  ---------------------------------------------------------------------

A game installs the generic features its adapter can support, then adds
game-only modules where needed, for example Skyrim-specific `Hold` and `Dialogues`, and BG3-specific
`Spells` and `AutoStart`.

## 6. Transport, threading, and tick

### 6.1 Transport choice

Choose the transport supported reliably by the target game environment:

1.  Use WebSocket if the plugin can open and maintain sockets. For a
    native C/C++ plugin, use `sdk/cpp`.
2.  Otherwise use the file bridge. For a sandboxed Lua script mod, use
    `sdk/lua/ulana.lua`.
3.  For another language with sockets, port the C API's behaviour, or
    use a WebSocket client and follow the transport rules exactly. Envelope,
    handshake, heartbeat, reconnection and safety must behave like the
    SDK's.

The wire messages and payloads remain the same on every transport.

### 6.2 Threading model

  -----------------------------------------------------------------------
  Concern                 Native plugin (C++)     Script mod (Lua)
  ----------------------- ----------------------- -----------------------
  Tick source             Per-frame hook          Engine tick event

  SDK polling             SDK I/O thread; deliver `client:poll()`; no SDK
                          hooks through           threads
                          `ulana_poll()` on game  
                          thread                  

  Game callbacks off main Marshal to main thread  Not applicable
  thread                  using the game's task
                          mechanism               

  Split contexts          Game-specific           Client context (keys,
                                                  cursor, camera) may
                                                  send to server context
                                                  over the game's network
                                                  channel; SDK and logic
                                                  run server-side
  -----------------------------------------------------------------------

Do not call game APIs from a worker thread unless the game's API
explicitly permits it. Marshal callbacks to the main/game thread.

### 6.3 Tick order

Tick in this order:

1.  `GamePause` updates the game-aware clock.
2.  `link.tick()` polls the SDK and delivers handlers on the game
    thread.
3.  Feature modules tick.

Slow work, such as spell synchronisation or log flushing, belongs on a
slower sub-tick (approximately once per second), not the per-frame path.

Handlers must be guarded individually (`try` / `Util.try` or the
language equivalent). A failed feature handler must not crash the game
or prevent unrelated handlers from running.

## 7. Game lifecycle mapping

For every new game, document the actual game callbacks that map to these
generic lifecycle events.

  -----------------------------------------------------------------------
  Generic event                       Required mod behaviour
  ----------------------------------- -----------------------------------
  Plugin ready                        Install features and start hooks.

  Session start (load/new game)       Call `link.new_session()`, call
                                      each feature's `on_session_start`,
                                      and send `characters_update`.

  Before load                         Nothing is required. The
                                      `game_session` sent after the load
                                      invalidates the old session, ends
                                      its conversation and empties the
                                      overlay history. If the mod ends
                                      the conversation itself, it sends
                                      `end_conversation` **with** a
                                      roleplay reason, so ULANA shows no
                                      notification (Section 11.2).

  Save                                Send `game_saved`.

  Main menu                           `link.stop("main_menu")`: sends
                                      `goodbye_ULANA`, which ends the
                                      conversation at once, left
                                      unfinished like a load. Start a new
                                      link on the next session start.

  Game closing                        Stop the link with a closing
                                      reason,
                                      e.g. `link.stop("game_closing")`.

  Paused/resumed                      Send `game_paused` transitions if
                                      the capability is declared.
  -----------------------------------------------------------------------

Examples:

  ---------------------------------------------------------------------------------------
  Generic event           Skyrim SE               BG3
  ----------------------- ----------------------- ---------------------------------------
  Plugin ready            `kDataLoaded`           Script load

  Session start           `kPostLoadGame`,        `SessionLoaded`
                          `kNewGame`              

  Before load             `kPreLoadGame`          `GameStateChanged → UnloadSession`

  Save                    `kSaveGame`             `GameStateChanged` from `Save`

  Main menu               `MainMenu` opens        `UnloadSession`

  Game closing            `Main::quitGame`        `Exit` / `Disconnect` / `Shutdown`
                          observed in tick        

  Paused/resumed          `UI::GameIsPaused()`    `GameStateChanged → Paused / Running`
  ---------------------------------------------------------------------------------------

The exact callbacks are game-specific. Verify them against the target
game's SDK and document them in the mod.

## 8. Protocol implementation: Game Protocol v1

### 8.1 Message envelope

Every message uses the same envelope:

``` json
{
  "type": "add_character",
  "id": "s7f2_000042",
  "reply_to": null,
  "session": "s7f2",
  "time": 1732451234567,
  "data": {}
}
```

Envelope rules:

  -----------------------------------------------------------------------
  Field                               Rule
  ----------------------------------- -----------------------------------
  `type`                              Protocol message type. Unknown
                                      types receive `result` with
                                      `ignored:unknown_type`.

  `id`                                Game messages use
                                      `<session>_<6-digit seq>`; ULANA
                                      messages use `u_<6-digit seq>`. IDs
                                      sort in sending order.

  `reply_to`                          Request ID being answered,
                                      otherwise `null`.

  `session`                           Current game session ID. Messages
                                      for another session are ignored as
                                      `ignored:old_session`.

  `time`                              Sender clock in milliseconds since
                                      epoch; informative.

  `data`                              Payload for the message type.
                                      Unknown fields are retained/ignored
                                      within the same major protocol
                                      version.
  -----------------------------------------------------------------------

Protocol major version is `1`. A `hello_ULANA` using another major is refused
with `supported: [1, 1]`.

Validate both outgoing and incoming messages against the protocol
schemas. Do not invent fields or reinterpret a schema-defined field.

### 8.2 Character facts

A character fact has this shape:

``` json
{
  "name": "Lydia",
  "gender": "female",
  "unique_id": "0x000A2C94",
  "template_id": "",
  "race": "Nord",
  "voice_hint": "FemaleEvenToned",
  "is_player": false,
  "distance_m": 3.2,
  "trust": "friend",
  "context": [
    { "key": "mood", "text": "...", "priority": 50, "ttl": "conversation" }
  ]
}
```

Rules:

-   `name` and `gender` are required.
-   `gender` is `male`, `female`, or `other`.
-   Other fields are optional.
-   If `unique_id` is absent, address the character by `name`.
-   A character list MUST contain exactly one character with
    `is_player: true`; otherwise ULANA refuses it with
    `refused:one_player`.
-   Invalid names are refused with `refused:invalid_name`.
-   `trust` is optional and maps the game's relationship/approval to one
    of: `stranger`, `acquaintance`, `friend`, `close_friend`, `lover`,
    `enemy`.
-   In `characters_update`, `trust` describes the player character in
    that message. In `add_character`, it describes the current player.
-   Send trust again after a player-character switch. A later fact
    carrying `trust` updates it. If absent, ULANA uses its own value.
-   `context` is a list of context blocks for that character, with the
    same shape and rules as the blocks of `context_update`: a block
    replaces the earlier block with the same key, an empty `text`
    removes it, and `priority` and `ttl` apply as there. It may be sent
    in `characters_update`, `add_character`, `player_changed.new` and
    `nearby_npcs`.
-   A character block is used only if its key is declared under
    `capabilities.context.characters` and is switched on for that
    character's current role, player or NPC (Section 15.2). ULANA drops
    every other character block.

The `Facts` module centralises this mapping, sanitisation, and JSON
serialisation.

### 8.3 Addressing characters

For outgoing `who`, `speaker`, `listener`, `actor`, `positions.who`, and
`player_changed.old` values:

-   Use the unique character ID when available.
-   Otherwise use the character name.

`player_changed.old` is such an address (a string). Only
`player_changed.new` is a full character fact.

For incoming references, accept either unique ID or name.

The player's `unique_id` follows the profile's `player_shares_id`
setting.

### 8.4 Game-to-ULANA messages

The following table summarises the protocol's game-to-ULANA messages.
The schema for each message remains authoritative for exact field types
and required fields.

  -----------------------------------------------------------------------
  Message                             Purpose
  ----------------------------------- -----------------------------------
  `hello_ULANA`                             First message; identifies protocol,
                                      game, mod version, session,
                                      process ID, and capabilities.
                                      ULANA answers
                                      `welcome` or `refused`.

  `heartbeat`                         Keeps the connection alive; file
                                      bridge may include `last_read`.

  `goodbye_ULANA`                           Game is quitting or returning to
                                      menu; ends the connection/session.

  `game_session`                      Announces a new game session after
                                      a load; invalidates the old
                                      session.

  `game_saved`                        Reports a save mark (`save_id`).
                                      `time` is accepted but not used
                                      for now.

  `characters_update`                 Reports current character facts.

  `player_changed`                    Reports a player-character switch.

  `positions`                         Reports character positions and
                                      optional camera positions.

  `add_character`                     Adds one or more characters to the
                                      conversation.

  `remove_character`                  Removes one or more participants.

  `end_conversation`                  Ends the current conversation.

  `game_event`                        Reports a game event; may include
                                      kind, source, and reaction
                                      preference.

  `npc_reaction`                      Supplies an NPC reaction or
                                      empty-text nudge.

  `remember_event`                    Asks ULANA to remember an event
                                      associated with names.

  `vanilla_line`                      Forwards a line of vanilla game
                                      dialogue. Only with the
                                      `vanilla_lines` capability.

  `input_state`                       Reports whether ULANA input is
                                      currently allowed.

  `interrupt_speech`                  Interrupts the current ULANA reply
                                      without ending the conversation.

  `game_paused`                       Reports that game time has stopped
                                      or resumed.

  `context_update`                    Supplies context blocks for a
                                      character or the world.

  `target`                            Answers a pending `get_target`
                                      with an ID/name or `null`.

  `action_result`                     Reports the outcome of an action
                                      requested by ULANA.

  `line_started` / `line_finished`    Reports when game-played audio
                                      begins/ends.

  `lip_ready`                         Reports that lip-sync data is
                                      ready.

  `display_mode`                      Reports exclusive fullscreen mode.

  `set_spatial_reference`             Selects player or camera as spatial
                                      reference.

  `nearby_npcs`                       Reports nearby talkable NPCs when
                                      ULANA has requested reporting. Not
                                      used yet (Section 13.3).
  -----------------------------------------------------------------------

### 8.5 ULANA-to-game messages

  -----------------------------------------------------------------------
  Message                             Purpose
  ----------------------------------- -----------------------------------
  `welcome`                           Handshake response and initial
                                      settings/capability state.

  `refused`                           Rejects the connection,
                                      e.g. version, busy, or invalid.

  `heartbeat`                         Heartbeat response.

  `settings_changed`                  Updates settings and
                                      capability-related state.

  `result`                            Answers a request.

  `conversation_started` /            Updates the participant roster and
  `conversation_ended`                conversation state.

  `character_added` /                 Updates roster membership.
  `character_removed`                 

  `npc_line`                          NPC speech text and optional
                                      audio/lip-sync metadata.

  `line_audio`                        Supplies completed audio for a
                                      line.

  `line_phonemes`                     Supplies phoneme file or reason
                                      phonemes are unavailable/late.

  `line_start`                        Tells the mod when ULANA starts
                                      playback.

  `stop_speech`                       Stops speech currently played by
                                      the mod.

  `player_line`                       Player's own line, when configured
                                      and supported.

  `pause` / `block_keys`              Requests temporary game pause or
                                      key blocking. ULANA pauses while
                                      its text box, participants panel
                                      or history view is open
                                      (Section 12.3).

  `request_context`                   Requests context for
                                      characters/world.

  `get_target`                        Requests the current target. Only
                                      to a mod declaring
                                      `target_query`.

  `look_at`                           Requests an actor to look at a
                                      target.

  `action`                            Requests a game action.

  `notification`                      Supplies a player-facing
                                      notification to mods declaring
                                      notification support.
  -----------------------------------------------------------------------

Ignore incoming types the mod does not know or did not declare: ULANA
may add new ones within protocol major 1. Never crash on a malformed
message. Log it and skip it.

### 8.6 Request results

Every request with an `id` receives a `result` whose `reply_to` is the
request ID.

Result codes include:

-   `done`
-   `ignored:already_in`
-   `ignored:not_in`
-   `ignored:no_conversation`
-   `ignored:speaker_not_in`
-   `ignored:unknown_type`
-   `ignored:old_session`
-   `ignored:external_off`
-   `refused:name_present`
-   `refused:invalid_name`
-   `refused:one_player`
-   `refused:invalid`
-   `refused:not_allowed`

For list requests, `items` contains one result per character in request
order. The overall code is `done` if at least one item succeeded.

Use the protocol's shared result-text table for player-facing fallback
messages. Do not expose technical errors as roleplay text.

### 8.7 Message ordering and logging

Messages are processed in arrival order.

The protocol marks these as immediate, including while ULANA waits for
microphone input, the model, or voices: `add_character`,
`remove_character`, `end_conversation`, `npc_reaction`,
`remember_event`, `positions`, `characters_update`, `input_state`,
`game_saved`, `game_session`, `goodbye_ULANA`, and `heartbeat`.

Log every inbound and outbound message to the mod's protocol log in a
one-line envelope format. Do not log secrets. Include enough diagnostic
information to investigate invalid payloads, transport failures, and
game API errors.

## 9. Capabilities: declare only what works

Capabilities are advertised in `hello_ULANA.capabilities`. Every declared
capability MUST be implemented and tested. If the feature is not
installed or cannot work reliably in the target game, omit it.

Capabilities include:

  -----------------------------------------------------------------------
  Capability                          Meaning
  ----------------------------------- -----------------------------------
  `voice_hint`                        Character voice hints are
                                      available.

  `player_changed`                    Player-character changes are
                                      reported explicitly.

  `input_state`                       Game input blockers are reported.

  `game_paused`                       Game pause/resume state is
                                      reported.

  `interrupt_speech`                  Game conditions can interrupt ULANA
                                      speech.

  `events`                            Supported event kinds and
                                      descriptions are declared.

  `pause`                             Temporary game pause is supported,
                                      with maximum duration. Required
                                      when the game can pause.

  `block_keys`                        Temporary key blocking is
                                      supported, with maximum duration.

  `positions`                         Positions and optional camera frame
                                      are supported.

  `context`                           Context requests/updates are
                                      supported. `true`, or
                                      `{"characters": [...]}` to also
                                      declare the character context
                                      keys: each entry is a key or
                                      `{key, description}`
                                      (Section 15.2).

  `actions`                           Named game actions are supported.

  `subtitles`                         Subtitle capability, character
                                      limit, and player-line support.

  `plays_audio`                       Mod plays audio from the declared
                                      relative folder.

  `lipsync`                           Supported lip-sync formats and
                                      preparation time.

  `look_at`                           Actors can be directed to look at a
                                      target.

  `reports_saves`                     Save marks are reported.

  `vanilla_lines`                     Vanilla dialogue lines can be
                                      forwarded. Required to send
                                      `vanilla_line`; without it ULANA
                                      answers `refused:not_allowed`.

  `target_query`                      Target query is supported. ULANA
                                      sends `get_target` only to a mod
                                      declaring it.

  `fullscreen_warning`                Exclusive-fullscreen state is
                                      reported.

  `nearby_npcs`                       Nearby talkable NPC reporting is
                                      supported. Not used yet
                                      (Section 13.3).

  `external_events`                   Events from other game mods can be
                                      forwarded.

  `notifications`                     ULANA notifications can be shown
                                      in-game.
  -----------------------------------------------------------------------

Capabilities are optional unless the mod supports them. Use the exact
protocol capability structure and schema; the table above is
explanatory, not a replacement for the schema.

## 10. Settings and shared vocabulary

### 10.1 Manifest-driven settings

Define settings once in `Manifest`, including their IDs, types, labels,
descriptions, defaults, bounds, and options. Use the manifest to produce
or validate the profile's `mod_settings`.

Shared setting IDs:

  ------------------------------------------------------------------------------
  ID                             Type                    Label / meaning
  ------------------------------ ----------------------- -----------------------
  `add_key`                      key                     Add to Conversation

  `remove_key`                   key                     Remove from
                                                         Conversation

  `end_key`                      key                     End Conversation

  `add_companions_key`           key                     Add Companions to
                                                         Conversation

  `add_companions_radius_m`      float                   Add companions radius
                                                         (m); default **50**

  `autostart_companions`         bool                    Automatically start a
                                                         conversation with
                                                         Followers on load;
                                                         default **off**;
                                                         required with
                                                         `add_companions_key`
                                                         (Section 11.2)

  `earshot_m`                    float                   Earshot (m); default
                                                         **100**; `0` disables
                                                         distance-based removal

  `positions_hz`                 int                     Position updates per
                                                         second; 5--10

  `give_spells`                  bool                    Give ULANA spells, when
                                                         relevant

  `give_powers`                  bool                    Give ULANA lesser
                                                         powers, Skyrim only

  `target_mode`                  choice                  Target selection;
                                                         options are
                                                         game-specific

  `show_refusals`                bool                    Show refusals in game;
                                                         only while mod displays
                                                         its own result texts

  `vanilla_dialogue_blacklist`   text                    Vanilla dialogue
                                                         blacklist

  `look_at`                      bool                    Speakers face their
                                                         listener

  `debug_log`                    bool                    Debug log
  ------------------------------------------------------------------------------

Every entry follows the `mod_settings` rules of
the game profile format: an `id` matching `[a-z0-9_]{1,40}`, a required
`label`, `description` and `default`, optional `min` / `max` / `step`,
1--50 `options` for `choice`, and `pattern` for `file`. Types are
`bool`, `int`, `float`, `choice`, `text`, `key`, `folder` and `file`.
The mod has no settings file and no in-game settings menu of its own,
and it never reads ULANA's `config.ini`. Until the first `welcome` it
uses its declared defaults, then applies `welcome.mod_settings` and
`settings_changed.mod_settings` at once, without a restart.

Key settings are **not assigned** by default: declare `"default": ""`
for every `key` setting. The player assigns them in ULANA's Game Mod
tab, which refuses a key that ULANA already uses. ULANA ignores any
other declared key default and sends `""` until the player chooses a
key; until then the mod's key action does nothing, and the player still
reaches it through any spell, power or menu the mod also offers.

A key value is a W3C `KeyboardEvent.code` with optional modifiers, for
example `KeyK`, `Shift+KeyK` or `AltGr+KeyK`. `AltGr` is the right Alt
key, a modifier of its own: `AltGr+KeyK` is neither `Alt+KeyK` nor
`Ctrl+Alt+KeyK`. ULANA's own default keys are Alt Gr + a letter (U, I,
O, G, H, P).

Do not rename shared setting IDs casually. ULANA stores values under
`mod.<id>`; renaming an ID resets that value. If a rename is required,
do it once in a release that explicitly documents the migration.

The key settings' `id`, `label`, and description must match the
entry-point table in Section 11.2 exactly.

### 10.2 Event kinds

Use the shared event vocabulary when the game has the corresponding
situation:

  -------------------------------------------------------------------------
  Kind                              Suggested `react` Meaning
  ---------------------- ---------------------------- ---------------------
  `combat`                                       true A fight starts/ends
                                                      around the player or
                                                      a participant.

  `participant_hit`                             false Player or participant
                                                      is hit (throttled).

  `participant_death`                            true Participant dies and
                                                      leaves; include
                                                      killer where known.

  `participant_downed`                           true Participant is
                                                      knocked out and
                                                      leaves; include
                                                      attacker where known.

  `participant_kill`                            false Player or participant
                                                      kills a
                                                      non-participant.

  `spell`                                       false Player or participant
                                                      casts a spell.

  `item`                                        false An item is given
                                                      between player and
                                                      participant.

  `location`                                    false Player arrives
                                                      somewhere new.

  `vanilla_dialogue`                            false Experimental
                                                      forwarding of vanilla
                                                      dialogue lines.
  -------------------------------------------------------------------------

Game-specific event kinds MAY be added (for example `dialogue_choice`,
`long_rest`, `level_up`). Declare every kind in `capabilities.events`
with a one-sentence description, and send it as `game_event`.

`out_of_earshot` is **not** an event kind. Earshot is a membership rule.

A player-character switch is **never** a `game_event`. Use
`player_changed` or `characters_update`.

Never send `npc_reaction` for a declared kind. ULANA decides whether the
participants react, from the kind's `react` suggestion and the player's
`reacting_events` setting. Always put the `kind` in `game_event`.

`welcome.tracked_events` holds one boolean per declared kind. Send a
kind only while it is `true`; treat a missing kind as off.

`tracked_events` controls narration only. It must not turn off
membership management, death handling, unload handling, or other
mechanics.

### 10.3 Roleplay reasons

Reasons attached to mod-driven membership operations are roleplay text
for the characters, not diagnostics. Use a full sentence ending in a
period.

Examples:

-   `<Name> was killed by <Killer>.`
-   `<Name> died.`
-   `<Name> was knocked unconscious by <Attacker>.`
-   `<Name> is out of earshot.`
-   `<Name> has left.`
-   `<Player> died.`

For action failure, use a roleplay sentence such as
`<Name> cannot do that now.` Put technical detail in the log only.

The same rule applies to every text the characters receive: the
`reason` of `add_character`, `remove_character`, `end_conversation` and
`interrupt_speech`, `action_result.reason`, and `game_event.text`
(forwarded external events included). Never put technical text, error
messages, or the name of a key, spell or menu in them.

## 11. Conversation membership and player commands

### 11.1 Automatic membership

The `Membership` feature handles game-driven removal, including:

-   Death.
-   Downed/unconscious state where applicable.
-   Unload or disappearance, with an appropriate grace period if needed.
-   Earshot distance, controlled by `earshot_m` (`0` means distance
    removal is off).

The mod also sends `end_conversation` with a reason when the player
dies. Loads and the main menu need no `end_conversation`, because
`game_session` and `goodbye_ULANA` already end the conversation
(Section 7).

#### Fast travel

Fast travel MUST NOT end the conversation. Companions and followers
travel with the player, and the conversation with them goes on at the
destination. This applies to every travel that moves the player with a
loading screen inside the same session: fast travel, carriages,
teleports, doors to another area.

-   Do not send `end_conversation` for the travel.
-   While the travel runs, suspend the membership checks: participants
    are briefly unloaded or far away during the loading screen, and the
    unload and earshot rules would remove the companions.
-   Once the player has arrived and the world is ready, run the checks
    again. Participants who came along stay. Participants left behind
    (not loaded, or out of earshot) are removed one by one with
    `remove_character` and a reason. If none is left, ULANA ends the
    conversation once; the mod sends nothing more.
-   The loading screen is an input blocker (`input_state`) and, if the
    game stops its time, a `game_paused` period, as usual.
-   A tracked `location` event may tell the participants where they
    arrived.

These removals are mechanics and MUST NOT be gated by `tracked_events`.

Send a reason when the mod's own game logic initiates the membership
change.

#### Player-character switch

When the player becomes another character, ULANA swaps the roles in its
conversation itself and sends no `character_added` or
`character_removed`:

-   Switch to a participant: the old player character becomes an NPC
    participant, and the new player character stops being one.
-   Switch to a character nearby who is not a participant: the new
    character joins as the player, and the old player character stays as
    an NPC participant.
-   Switch to a character far away: ULANA ends the conversation and
    sends `conversation_ended`, which the mod already handles.

For a new player character who is not a participant, ULANA decides
between nearby and far away in this order:

1.  `distance_m` in `player_changed.new`, compared with ULANA's "Earshot
    distance (m)" setting (100 by default).
2.  `player_changed.near`, an optional boolean: `true` when the new
    character is within earshot of the conversation. Send it when the
    mod can tell but has no distance to give.
3.  ULANA's "Switch: unknown distance" setting (near by default).

``` json
{ "old": "0x00000014", "new": { "name": "Hilde", "gender": "female", "is_player": true }, "near": true }
```

A mod that updates its participant list only from `character_added`,
`character_removed` and `conversation_ended` falls out of step with
ULANA. It treats the character the player left as a bystander, and may
go on treating the new player character as a participant. Then:

-   The death of the character the player left is sent as
    `participant_kill`, which does not make the participants react by
    default, instead of `participant_death`, which does.
-   That character's hits, combat start and end, knock-downs, earshot and
    unload are not watched or reported.
-   Checks such as "is this actor a participant" can match the player
    character.

For example, in a conversation the player switches from Kenneth to
Talvir, then to Eleana, and Eleana kills Kenneth. A mod out of step
sends `participant_kill` "Eleana killed Kenneth." and Talvir does not
react at once. A mod in step sends `participant_death` "Kenneth was
killed by Eleana." and the participants react.

The participant list MUST follow the switch with one operation:

``` text
PlayerSwitched(oldAddress, newPlayerFacts):
  if no conversation is running: do nothing
  remove newPlayerFacts.name and newPlayerFacts.unique_id from the participants
  if oldAddress is not empty and differs from newPlayerFacts.name:
    add oldAddress to the participants (and remember its display name)
```

`oldAddress` is the value sent in `player_changed.old`: the old player
character's unique ID, or its name where the mod has no ID (Section 8.3).

-   Call it when the mod sends `player_changed`, just before sending it,
    so the next world events (a death, a hit) already use the new roles.
-   Send no `add_character` or `remove_character` for it. ULANA has
    already made the change; only the mod's own list follows.
-   ULANA applies a switch only once it has stayed the same for its
    switch delay (`welcome.switch_debounce_s`, in seconds; a
    `settings_changed` carries the new value when the player changes
    it). When the player switches several times within that delay, only
    the last switch applies. A mod that calls `PlayerSwitched` for every switch it
    sends can therefore add a character ULANA never added: after
    Kenneth → Hilde → Talvir in quick succession, Hilde is in the mod's
    list but not in the conversation. To avoid this, the mod MAY instead
    call `PlayerSwitched` only once the switch has stayed the same for
    the delay, with the player character from before the first switch
    as the old address and the current one as the new player, and
    nothing when the player is back on the character they started from.
    Until then the old roles hold, as they do in ULANA. Use the latest
    `switch_debounce_s`; `0` means a switch applies at once.
-   The membership rules (death, downed, unload, earshot) then apply to
    the character the player left like to any other participant. When
    one of them removes that character, send the usual
    `remove_character` with a reason.

A mod without the `player_changed` capability reports a switch through
`characters_update`: ULANA makes the same swap when an update marks a
different character as `is_player`. Call `PlayerSwitched` there, with
the address of the character previously marked `is_player` as the old
address and the facts of the newly marked one as the new player.

### 11.2 Player-initiated commands

Player actions initiated through a key, spell, lesser power, or other
documented entry point send no `reason`. ULANA then reports the outcome
to the player.

Use these exact names and descriptions wherever the corresponding entry
point exists:

  ----------------------------------------------------------------------------------------------------------------------------------
  Entry point    Spell / power name                        Setting ID             Setting label                      Description
  -------------- ----------------------------------------- ---------------------- ---------------------------------- ---------------
  Add            `ULANA: Add to conversation`              `add_key`              `Add to Conversation`              Start a
                                                                                                                     conversation
                                                                                                                     with the
                                                                                                                     target, or
                                                                                                                     bring them into
                                                                                                                     the current
                                                                                                                     one.

  Remove         `ULANA: Remove from conversation`         `remove_key`           `Remove from Conversation`         Remove the
                                                                                                                     target from the
                                                                                                                     current
                                                                                                                     conversation.
                                                                                                                     If the target
                                                                                                                     is the last
                                                                                                                     participant,
                                                                                                                     ends the
                                                                                                                     conversation.

  End            `ULANA: End conversation`                 `end_key`              `End Conversation`                 End the
                                                                                                                     conversation.

  Add companions `ULANA: Add Companions to Conversation`   `add_companions_key`   `Add Companions to Conversation`   Start a
                                                                                                                     conversation
                                                                                                                     with every
                                                                                                                     companion close
                                                                                                                     by, or bring
                                                                                                                     them into the
                                                                                                                     current one.
  ----------------------------------------------------------------------------------------------------------------------------------

For a game whose official term is not "companions", the visible label
may use the game's term, but the setting ID and behaviour stay the same.

Autostart with companions. A mod that implements `add_companions_key`
MUST also implement this toggleable setting:

  ---------------------------------------------------------------------------------------------------------------------
  Setting ID               Type    Default   Setting label                                                Description
  ------------------------ ------- --------- ------------------------------------------------------------ -------------
  `autostart_companions`   bool    off       `Automatically start a conversation with Followers on load`  After a game
                                                                                                          is loaded,
                                                                                                          start a
                                                                                                          conversation
                                                                                                          with every
                                                                                                          companion
                                                                                                          close by.
  ---------------------------------------------------------------------------------------------------------------------

-   When it is on, after every game load (including the first one after
    the game starts), once the world is ready and the `welcome` of the
    new `game_session` has been received, the mod runs **the same code**
    as the `add_companions_key` press: same companion selection, same
    `add_companions_radius_m`, same request. It is not a second
    implementation.
-   Like the key, it sends **no `reason`**: it is a player entry point,
    so ULANA reports the outcome to the player (Section 11.3).
-   At most once per load. When no companion is close by, it sends
    nothing. When it is off, nothing happens on load.
-   The visible label may use the game's term for followers (see above);
    the setting ID and behaviour stay the same.

Remove behaviour:

-   Target is a participant: send `remove_character` with that target.
    If it was the last participant, ULANA ends the conversation once.
-   Target is not a participant, there is no target, or no conversation
    is running: send **nothing**. Remove never ends a conversation on
    its own; End does that.

### 11.3 Notifications and result text

ULANA owns the player-facing outcome of every player-initiated command.
For an add, remove or end without a `reason`, it shows one notification
such as "Lydia joined the conversation." or "A character named Lydia is
already here.". Requests that carry a reason are never shown.

-   Declare `notifications: true` when the game can display messages,
    and show every `notification` as it arrives. ULANA then sends
    notifications to the game according to the player's "Notifications
    display" setting (`game_notifications`: `game_only` (default),
    `overlay_only`, `both`).
-   The mod does **not** also show its own text for a `result`. That
    would duplicate ULANA's notification. `show_refusals`, if offered,
    defaults to **off**.
-   The local `Texts` table covers only what ULANA cannot report, for
    example "ULANA is not running." when a key is pressed while
    disconnected. No request is sent in that case (Section 5.2).
-   While `input_state` says input is not allowed, ULANA shows nothing,
    even for its own keys.

## 12. Input state, pause, and key blocking

### 12.1 Input state

Report whether ULANA input is allowed using `input_state`.

Build a blocker stack from adapter events and/or polling. Typical
blockers include menus, dialogue, cutscenes, loading, and text entry.

Timing:

-   Send "not allowed" immediately when a blocker becomes active.
-   Send "allowed" only after the state has remained stable for 150 ms.

When input is not allowed, ULANA should not consume its hotkeys or type
into its UI; keys should reach the game. A key held when input becomes
disallowed must have its release handled consistently so the game does
not receive a half key.

### 12.2 Game pause

If `game_paused: true` is declared:

-   Send `game_paused { "paused": true }` as soon as game time stops.
-   Send `game_paused { "paused": false }` as soon as it resumes.
-   Send the current state again after each `welcome` if the game is
    already paused.
-   Report actual game pause, not merely blocked input. Vanilla dialogue
    can block input without pausing time.
-   Use a game-aware clock for mod-side subtitle, audio, and lip-sync
    timers; it must stop while the game is paused.

While paused, ULANA holds game-played voice-line timers and playback
coordination as described by the protocol. Do not conflate game pause
with `input_state`.

### 12.3 Pausing the game for ULANA

ULANA's text box, participants panel and history view MUST freeze the
game while they are open: the player reads or types, and the world must
not go on without them. If the game can pause at all, the mod MUST
declare `pause` and implement it.

-   `pause { "on": true, "reason": … }`: stop game time. `on: false`:
    resume it. ULANA sends one `on` and one `off`; the reason of an
    `on` tells what is open: `typing` (text box), `participants` or
    `history`.
-   Freeze the world without opening a game menu or a pause screen:
    ULANA's overlay must stay visible, and its keys must keep reaching
    ULANA.
-   A pause requested by ULANA is not an input blocker: do not report
    `input_state` "not allowed" because of it, or ULANA would close the
    text box it paused for.
-   It is a real pause of game time: if `game_paused` is declared,
    report it like any other pause, and the mod's own timers stop.
-   Resume only what ULANA paused: if the player opened a game menu
    meanwhile, the game stays paused until that menu closes.
-   ULANA always asks for this pause while the player types or has one
    of its windows open; the mod has no setting of its own for it.

### 12.4 Pause and block-keys safety

If `pause` or `block_keys` is supported, declare the corresponding
maximum duration. These operations must always be undone, including on
connection loss, shutdown, or SDK stop. The SDK's safety behaviour
should be used; do not implement an unbounded pause or key lock.

## 13. Positions, targeting, and nearby NPCs

### 13.1 Positions

If `positions` is declared:

-   Send `positions` at the configured rate (`positions_hz`, 5--10 Hz)
    while a conversation runs. Each entry is
    `{who, player: {x,y,z}, camera?: {x,y,z}, distance_m?}`, in metres.
-   `player` is the character's position relative to the player
    character. `camera` (only with `positions.camera: true`) is the same
    position expressed relative to the camera. The player character is
    the origin in both frames.
-   Declare the default frame in `capabilities.positions.reference`
    (`player` or `camera`). Send `set_spatial_reference` when the game
    changes it, and put the frame in use in `positions.reference`.
-   Send through `link.positions()`. It is coalesced, so only the latest
    report in each batch goes out.

### 13.2 Target query

If `target_query` is declared, handle `get_target` and answer with
`target` containing the character ID/name or `null`.

-   ULANA sends `get_target` only to a mod declaring `target_query`.
    No current ULANA feature sends it, but a mod declaring the
    capability must answer it whenever it arrives.
-   Send `target` only as the reply to a pending `get_target`
    (`reply_to` set to its ID). Any other `target` is refused with
    `refused:not_allowed` ("No get_target to answer.").

Keep target acquisition in its own `Target` feature; do not bury it
inside subtitles or another unrelated feature.

### 13.3 Nearby NPCs

**Not used yet.** The current ULANA never requests these reports and
ignores any it receives. The messages are reserved for a later version;
a mod does not need this feature today.

Only report nearby NPCs after ULANA requests it through `welcome` or
`settings_changed`.

-   ULANA's `nearby_npcs` request contains `npcs`, `interval_s`, and
    `radius_m`, the radius the mod should search.
-   Defaults when fields are absent: 6 NPCs, 30 seconds, 20 metres.
-   A `settings_changed` value of `null` stops reporting.
-   Send at most the requested number, within the requested radius,
    nearest first.
-   Do not include the player.
-   Do not include characters the game cannot make talk, such as dead,
    unconscious, in combat, in a cutscene, or in vanilla dialogue.
-   An empty list is valid.
-   Include each NPC's character facts and `distance_m`.
-   The report carries only `characters`; it does not repeat the
    radius.

This is a fact, not a request; it normally receives no `result` unless
refused. Coalesce file-bridge reports like `positions`.

## 14. Events and external mod integration

### 14.1 Game events

Send game events as `game_event`. Use shared event kinds when
applicable. Include meaningful, concise text suitable for the characters
to understand.

`react: true` means participants should react at once after the current
reply; otherwise the event waits for the next model call. The user's
per-kind tracking/reaction configuration is applied by ULANA for
ordinary events.

### 14.2 External events

A game mod MAY expose an API through which other mods can send events.
If it does:

-   Declare `external_events: true`.
-   Forward an event as `game_event` with `source` set to the external
    mod's name when known (`unknown` otherwise).
-   Include `react` according to the external event API's semantics.
-   Document the external API in the mod README.
-   Respect `link.state.external_events()`. When disabled, the mod
    SHOULD drop events instead of forwarding them.
-   Events with `source` are controlled by ULANA's global
    external-events setting, not by per-kind `tracked_events` or
    `reacting_events`.

Do not confuse `external_events` with ordinary event kinds.

## 15. Actions and context

### 15.1 Actions

If actions are declared, handle incoming `action` requests and answer
with `action_result` containing the action, actor, success state, and
optional roleplay reason.

-   Advertise only actions that the game mod can actually perform.
-   Check `link.state.action_enabled(id)` before offering or executing
    an action where appropriate.
-   Resolve actors through `GameAdapter.find()` and the shared address
    rules.
-   Keep technical failure details in logs.
-   Do not crash if an action is unavailable or the actor has become
    invalid.

### 15.2 Context

If `context` is declared:

-   Handle `request_context`.
-   Return `context_update` (with `reply_to` set) within ULANA's
    `context_wait_ms` (default 300 ms, at most 2000). A late answer is
    not waited for: ULANA uses the last blocks it received.
-   Support character-specific context and world context (empty
    character means world).
-   Use the core message builders and schema validation.

#### World context keys

Three world block keys (a `context_update` without `character`) also
fill variables of the prompts. Declare the ones the mod can send under
`capabilities.context.world`, as a key or as `{key, description}`
(ULANA has a description for each):

``` json
"context": {
  "world": ["location", "time", "weather"]
}
```

Send each declared key that is on whenever it changes, and again at
each conversation start:

  Key          Text                                  Fills
  ------------ ------------------------------------- --------------------------
  `location`   The current place, e.g. `Whiterun`.   `{location}`
  `time`       The game hour, 0-23: `14` or `14:30`. `{time}`, `{time_group}`
  `weather`    A sentence, e.g. `It is snowing.`     `{weather}`

-   Only `location`, `time` and `weather` are declared under `world`;
    other keys there are ignored. Other world blocks need no
    declaration and are never filtered.
-   The player switches each declared key on or off in the World
    context section of ULANA's Game Mod tab. `welcome` and
    `settings_changed` carry the choices, only to a mod that declared
    world keys, as `"world_context": { "location": true, "time": false }`.
    Every declared key appears in it; `settings_changed` carries the
    whole object whenever a choice changes.
-   The mod MUST NOT gather or send a key that is off. ULANA drops it
    anyway, and it drops a `location`, `time` or `weather` block the
    mod did not declare (one protocol log note per key and connection).
-   Check a key with `link.state.world_context_enabled(key)`, built on
    C `int ulana_world_context_enabled(ulana_t* u, const char* key)`
    and Lua `u:world_context_enabled(key)`. Both return on when the key
    is on or no `world_context` has been received yet.
-   Without a `location` block, `{location}` is the profile's
    `default_location` part; without a valid `time` block, the hour is
    12.
-   A block whose variable the main prompt already shows is not listed
    again under the world context. Otherwise `location` and `time` are
    listed through the `event_location` and `event_time` parts, and
    `weather` as it is.
-   A `time` that is not an hour is ignored for the variables and listed
    as it is.
-   Use `ttl: "conversation"` for them, and a high `priority`: like any
    block, the prompt budget may cut a low-priority one from the list
    (the variables keep its value).

``` json
{ "blocks": [
  { "key": "location", "text": "Dragonsreach", "priority": 90, "ttl": "conversation" },
  { "key": "time", "text": "21:15", "priority": 80, "ttl": "conversation" },
  { "key": "weather", "text": "It is snowing.", "priority": 60, "ttl": "conversation" }
] }
```

#### Character context keys

Declare every kind of character context the mod can send under
`capabilities.context.characters`, as a key or as `{key, description}`:

``` json
"context": {
  "characters": [
    "mood",
    { "key": "inventory", "description": "What the character carries that matters right now." }
  ]
}
```

-   `context: true` still supports `request_context` and world context,
    but declares no character keys and no `location`, `time` or
    `weather` key.
-   If a key appears twice, the first entry counts.
-   The player switches each declared key on or off, separately for the
    player character and for NPCs, in ULANA's Game Mod tab.
-   `welcome` and `settings_changed` carry the choices, only to a mod
    that declared character keys:

``` json
"character_context": {
  "player": { "mood": true, "inventory": false },
  "npcs":   { "mood": true, "inventory": true }
}
```

-   Every declared key appears in both objects. `settings_changed`
    carries the whole object whenever any choice changes.
-   The mod MUST NOT gather or send a block whose key is off for that
    kind of character. ULANA drops it anyway, and it drops every
    character block whose key was not declared.
-   These rules apply to character blocks wherever they are sent:
    `context_update` for a character, and the `context` of a character
    fact (Section 8.2). World blocks (`character` empty or absent)
    follow the World context keys rules above instead.
-   Check a key with `link.state.context_enabled(key, for_player)`,
    built on the SDK helpers: C
    `int ulana_context_enabled(ulana_t* u, const char* key, int for_player)`
    and Lua `u:context_enabled(key, for_player)`. Both return on (`1` /
    `true`) when the key is on for that role, or when no
    `character_context` has been received yet; off (`0` / `false`) when
    it is off.
-   In C, inline character context goes in `ulana_character.context_json`
    (a JSON array of blocks; `NULL` means none).

## 16. Speech, subtitles, and vanilla dialogue

These are optional, game-dependent capabilities. Implement only what the
game can support correctly.

### 16.1 Subtitles

If `subtitles` is declared, honour `welcome.game_subtitles`:

-   `game_only`: the mod shows subtitles; ULANA overlay does not.
-   `overlay_only`: the mod MUST NOT show its own subtitles. `npc_line`
    is still delivered for timing, lip sync, and other integrations.
-   `both`: both the game mod and ULANA overlay may show subtitles.

If `welcome.game_subtitles` is absent, treat it as `game_only`. Use the
configured line limits and the declared `max_chars`.

### 16.2 Audio playback and line lifecycle

If the mod plays ULANA audio, declare `plays_audio` with the audio
folder. Report the actual playback lifecycle:

-   `line_started` when the audio is heard, after any mod-side lip-sync
    preparation.
-   `line_finished` when playback ends.
-   `lip_ready` when lip-sync data is ready, before preparation time.
-   Use `line_audio`, `line_phonemes`, and `line_start` as specified by
    the protocol.
-   Stop playback when `stop_speech` is received.

Do not report a line as started merely because the mod received it or
queued it.

Voiced player lines follow the same lifecycle. When "Voice my own lines"
is on and the mod takes the audio, `player_line` carries `line_id`,
`audio`, `envelope` and `phonemes` exactly as `npc_line` does, even
outside a conversation. Play it on the player character and answer
`line_started` / `line_finished`.

`lipsync.formats` declares what the mod can consume:

-   `envelope`: `npc_line.envelope` `{rate_hz, values[]}`, mouth
    opening values from 0 to 1 (30 Hz).
-   `audio`: the mod analyses the clip (`line_audio`), then sends
    `lip_ready`.
-   `phonemes`: `line_phonemes` gives the line's `.ulana.ls` file
    (words, phonemes and silences in ms, 15 mouth shapes), or a `reason`
    (`no_model`, `failed`, `late`). Read it with the SDK reader
    (`ulana_ls.h` or `Ulana.read_ls`), not with a parser of your own.
    Format: `protocol/lipsync/ulana-ls.md`.

`lipsync.prepare_ms` is the time the mod needs between `lip_ready` and
playback. When the game needs its own lip files, the mod writes them in
the order the game requires (for example the lip file before the wav)
and never leaves a stale lip file in place.

### 16.3 Speech interruption

If `interrupt_speech` is declared, detect game conditions that prevent
ULANA speech (for example, the speaker entering vanilla dialogue). Send
`interrupt_speech`; do not send `line_started` for a line that could not
be played.

An interruption stops the current reply but does not end the
conversation. The history should contain only lines that were actually
heard. A line cut off after it starts is still heard history; a line
never started is not.

### 16.4 Vanilla lines

If `vanilla_lines` is declared, forward supported vanilla dialogue
through `vanilla_line`, with the speaker's address and the text.
Do not forward a speaker who is not in the conversation as though they
were a participant; ULANA may ignore it with `ignored:speaker_not_in`.

-   Without the `vanilla_lines` capability, ULANA refuses every
    `vanilla_line` with `refused:not_allowed`, and the line does not
    join the history.
-   `listener` is accepted but ignored for now: ULANA does not use it.

## 17. Reconnect and failure behaviour

A mod must remain safe and predictable when ULANA is killed, restarted,
or temporarily unreachable.

-   Poll the SDK from the game tick.
-   Do not send requests while disconnected.
-   Queue facts only through the SDK's `fact` mechanism where supported.
-   Clear or invalidate stale request state as appropriate.
-   Restore temporary pause/key-block state on disconnect or stop.
-   On reconnect, process the new `welcome` state and reapply
    settings/capability state.
-   Rebuild or update the participant roster from ULANA conversation
    messages.
-   Ensure a restarted ULANA can reconnect during an active game without
    crashing or duplicating persistent game effects.
-   Test ULANA termination and restart in the middle of a conversation.

Cover this with the reconnect tests (Section 18.3) and with
`fake_game --as-ulana` (Section 18.2).

## 18. Testing requirements

Every mod uses the same three levels of testing.

### 18.1 Unit tests (offline, CI)

Test:

-   All `core/*` modules.
-   Manifest-to-profile consistency: setting IDs, types, defaults,
    minimums, maximums, and required labels.
-   Message builders against `ULANA/protocol/schemas/*.schema.json`.
-   Character facts, address resolution, UTF-8-safe name handling, and
    result text mapping.
-   Session ID generation and message envelope sequencing.
-   The participant list after player-character switches (Section 11.1),
    in a conversation with Talvir and Eleana:
    -   Kenneth → Talvir: the list is Eleana, Kenneth.
    -   Then Talvir → Eleana: the list is Kenneth, Talvir.
    -   Then Eleana → Hilde, who is not a participant: Eleana is added
        and the list has three entries.
    -   A switch outside a conversation changes nothing.
    -   When the mod waits for the switch delay: Kenneth → Hilde →
        Talvir within the delay gives Eleana, Kenneth (Hilde is never
        added), and Kenneth → Hilde → Kenneth changes nothing.

### 18.2 Scenario tests

Run the real `Link` and feature modules with a stub `GameAdapter`
against ULANA's fake:

``` text
build\bench\tools\fake_game.exe --as-ulana                     # WebSocket
build\bench\tools\fake_game.exe --as-ulana --file <folder>     # file bridge
```

It answers like ULANA (an add starts a conversation, one NPC greets) and
prints `PASS` / `FAIL` for every message the mod sends, checked against
the schemas. A run passes with 0 invalid messages and the summary line
`PASS fake ULANA run`. In game, every message in both directions is in
ULANA's `user/logs/protocol.log`.

Test:

-   Handshake and refusal paths.
-   Every declared capability produces the expected messages and handles
    the expected incoming message.
-   Request/result correlation.
-   Membership and command outcomes.
-   Fast travel: no `end_conversation`; companions stay, participants
    left behind are removed.
-   Player-character switch: no `add_character` or `remove_character`
    is sent for it.
-   Pause/key-block safety.
-   Disconnection and reconnect behaviour.
-   Invalid and missing game entities.
-   Settings updates and feature state changes.

### 18.3 Reconnect tests

Kill and restart ULANA mid-conversation. Verify the game remains stable,
temporary controls are released, the SDK reconnects, and the mod returns
to a valid state.

### 18.4 In-game manual tests

A written procedure with reproducible steps (for example
`docs/in_game_test.md`) is optional. Before a release, test in the game:

-   Starting a new game and loading a save.
-   Connecting and disconnecting ULANA.
-   Adding/removing participants and ending a conversation.
-   Death, downed, unload, and earshot membership changes.
-   Fast travel with a companion in the conversation: it goes on at
    the destination; a participant left behind is removed.
-   Player-character switching. In a conversation, switch to a
    participant, then kill the character you left: the mod sends
    `participant_death` ("X was killed by Y.") and the other
    participants react at once.
-   Input blockers and game pause.
-   The game freezes while ULANA's text box, participants panel or
    history view is open, and resumes when it closes.
-   Position and target reporting.
-   Every optional feature the mod declares.
-   Main menu and game shutdown.

The single build entry point should run build, unit tests, scenario
tests, reconnect tests, and packaging (for example
`tools/build.ps1 -Test`).

## 19. Documentation and release requirements

The mod README must contain:

-   Player installation and usage instructions.
-   Supported game and game version(s).
-   ULANA version/protocol compatibility.
-   Transport choice and configuration.
-   Declared capabilities and limitations.
-   In-game entry points and settings.
-   External mod API, if offered.
-   Troubleshooting and log locations.
-   The display requirement: ULANA's overlay needs the game in windowed
    or borderless mode, not exclusive fullscreen.
-   A "For developers" section describing build and test steps.

### 19.1 Game profile contents

The profile (`profile/<game_id>/`) is shipped as a zip that the player
imports in ULANA (Settings > Game > Import game). It contains:

-   `game.json`: `format: 1`, `id`, `display_name`, `game_mod: true`,
    `window` (the game's executable names per platform, for the
    overlay), `transport_folders` (file bridge only: the folder the game
    can write, per platform, `${VAR}` allowed), `mod_settings`
    (Section 10.1), and `language` / `hotkeys` if useful. Format:
    `games/README.md`.
-   `characters.csv` with the header
    `name,unique_id,template_id,race,gender,voice,bio`: one row per
    notable character with a short bio (`voice`: the voice name, may be
    empty). Any other column is a `{csv_<column>}` prompt variable. Bios taken from a
    wiki need `characters_csv_attribution.txt` (source and licence).
-   `lore.txt`: a few paragraphs about the world.
-   `actions/*.json`: one per action the mod performs (`identifier`,
    `name`, `key`, `description`, `prompt`, `info_text`,
    `is_interrupting`, `one_on_one`, `multi_npc`, `radiant`,
    `builtin: false`).
-   No voices. ULANA makes or finds them.

`games/oblivion/` is a complete example profile for a game mod.

Also maintain `third_party/ulana_sdk/VERSION.txt`, recording the
protocol major. The SDK's commit and branch are optional, and so is a
written in-game test procedure (`docs/in_game_test.md`).

Do not silently work around a protocol or SDK gap. Report the exact
missing behaviour and its observed impact to the ULANA project.

## 20. Step-by-step checklist for a new game

1.  **Inspect the game integration options.** Identify the supported
    plugin/script environment, lifecycle callbacks, actor APIs, input
    APIs, pause state, targeting, positions, and transport options.
2.  **Choose transport.** Prefer WebSocket if the environment supports
    reliable sockets; otherwise use the file bridge.
3.  **Create the repository.** Copy the recommended layout and add the
    player/developer README and license.
4.  **Vendor the SDK.** Copy the official SDK unmodified into
    `third_party/ulana_sdk/` and record its protocol major.
5.  **Implement `GameAdapter`.** Provide the narrow port needed by
    generic features. Keep all game API calls behind it.
6.  **Map lifecycle callbacks.** Fill out the lifecycle table for this
    game, including load, save, menu, shutdown, pause, and resume.
7.  **Implement `core/`.** Add manifest, message builders/parsers,
    settings, facts, roster, address resolution, texts, key mapping, and
    session handling.
8.  **Implement `Link`.** Encapsulate SDK calls, transport polling,
    request callbacks, facts, replies, coalescing, and merged
    welcome/settings state.
9.  **Add generic features.** Install only features the adapter can
    support. Keep one module per contract item.
10. **Add game-only features.** Put engine-specific hooks, scripts,
    spells, powers, and listeners in `game/`.
11. **Build the manifest.** Define contract setting IDs, event kinds,
    actions, and constants. Generate or validate
    `profile/<game_id>/game.json`.
12. **Advertise capabilities from installed modules.** Do not declare a
    capability without its implementation and tests.
13. **Add player entry points.** Use the exact contract names, IDs,
    labels, and descriptions for Add, Remove, End, and Add Companions
    where supported. With Add Companions, also add the
    `autostart_companions` setting (default off), which runs the same
    code after every load.
14. **Implement protocol safety.** Validate messages, guard handlers,
    log failures, avoid blocking, and always undo pause/key-block state.
15. **Write tests.** Complete unit, scenario, and reconnect tests.
16. **Test in the game.** Verify every declared feature in the actual
    game (Section 18.4).
17. **Resolve contract gaps.** Raise unanswered questions with the ULANA
    project; do not invent protocol semantics.
18. **Build and package.** Produce the two standard release archives and
    verify their contents.

## 21. Definition of done

A game mod is ready for release when all of the following are true:

-   [ ] The mod is a thin reporter/command executor; ULANA retains
    dialogue, voices, memory, policy, and settings UI.
-   [ ] The SDK is vendored unmodified and its protocol major is
    recorded.
-   [ ] `core/` has no game API dependencies.
-   [ ] All generic game access goes through one `GameAdapter`.
-   [ ] Every contract item has a clearly owned module.
-   [ ] Capabilities are derived from installed feature modules.
-   [ ] Every declared capability has a working handler and tests.
-   [ ] Message builders and parsers are centralised and
    schema-validated.
-   [ ] Manifest and `game.json` are consistent.
-   [ ] Shared setting IDs and player entry-point wording are correct.
-   [ ] Lifecycle mapping is documented and tested.
-   [ ] Requests use per-request result callbacks; facts use the fact
    path.
-   [ ] Input, pause, and key-block safety are correct; the game
    freezes while ULANA's text box or panels are open.
-   [ ] Fast travel keeps the conversation and its companions.
-   [ ] Disconnect and reconnect do not crash the game or leave controls
    blocked.
-   [ ] Unit, scenario, reconnect, and in-game tests pass.
-   [ ] Contract gaps are reported rather than worked around.
-   [ ] README, developer docs, and release archives are
    complete.

------------------------------------------------------------------------

## Appendix A. Message and feature implementation rule of thumb

For every protocol message or capability, answer these questions before
coding:

1.  Which feature module owns it?
2.  Is it a fact, request, reply, or notification?
3.  Which exact protocol schema validates it?
4.  Which adapter method supplies the game data or performs the game
    action?
5.  What happens when the game entity is missing or invalid?
6.  What happens while disconnected?
7.  What is logged on failure?
8.  Which unit, scenario, reconnect, and in-game tests cover it?
9.  Is the corresponding capability declared only when the
    implementation is installed?

If any answer is unclear, ask the ULANA project.

## Appendix B. Compact implementation map

  Concern                                Owner
  -------------------------------------- ------------------------------------------
  Protocol JSON and schemas              ULANA protocol; mod validates against it
  SDK and transport                      `link/`
  Message construction/parsing           `core/Messages`
  Settings definitions and values        `core/Manifest`, `core/Settings`
  Character facts and names              `core/Facts`, `core/Address`
  Conversation participant state         `core/Roster`
  Game APIs                              `game/GameAdapter`
  Game lifecycle                         `features/Lifecycle` + `entry/`
  Membership rules                       `features/Membership`
  Player add/remove/end commands         `features/Commands`
  Input blockers                         `features/InputState`
  Pause and game-aware clock             `features/GamePause`
  Positions                              `features/Positions`
  Game event narration                   `features/Events`
  External mod events                    `features/ExternalEvents`
  Actions                                `features/Actions`
  Targeting                              `features/Target`
  Notifications                          `features/Notifications`
  Speech/subtitles                       `features/Speech`, `features/Subtitles`
  Game-specific hooks and entry points   `game/`
  Composition and tick                   `entry/`
  Tests and packaging                    `tests/`, `tools/`
