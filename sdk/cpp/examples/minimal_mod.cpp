/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) ULANA SDK contributors
 *
 * The smallest ULANA game mod: a "game" with a player and one NPC. It connects, tells ULANA who is
 * there, adds the targeted NPC when the player presses Talk, prints the NPC's line, then ends the conversation and
 * says goodbye. A real mod replaces the stub functions marked GAME with the game's own API.
 *
 *   minimal_mod [--file <transport folder>] [--seconds N]
 *
 * Exit code 0 when the conversation started, a line came and it ended.
 */
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "ulana.h"

namespace {

struct ModState {
  bool connected = false;
  bool started = false;
  bool got_line = false;
  bool ended = false;
  bool paused = false;
  bool blocked = false;
  bool was_paused = false;   // --safety: ULANA paused the game at least once
  bool was_blocked = false;
};

/* GAME: the characters the game knows. */
const ulana_character kPlayer = {"Tav", "female", "player_tav", "Half-Elf", nullptr, 1, 0.0, nullptr};
const ulana_character kTargeted = {"Mira", "female", "npc_mira", "Human", nullptr, 0, 2.5, nullptr};

/* GAME: pause / resume the game (here: remember it). The SDK undoes it itself on loss. */
void on_pause(int on, const char* reason, void* user) {
  auto* s = static_cast<ModState*>(user);
  s->paused = on != 0;
  s->was_paused = s->was_paused || s->paused;
  std::printf("game %s (%s)\n", on ? "paused" : "resumed", reason ? reason : "");
  std::fflush(stdout);
}

/* GAME: block / unblock the game's keys. */
void on_block_keys(int on, const char* reason, const char* const*, void* user) {
  auto* s = static_cast<ModState*>(user);
  s->blocked = on != 0;
  s->was_blocked = s->was_blocked || s->blocked;
  std::printf("keys %s (%s)\n", on ? "blocked" : "unblocked", reason ? reason : "");
  std::fflush(stdout);
}

void on_state(int connected, const char* detail, void* user) {
  static_cast<ModState*>(user)->connected = connected != 0;
  std::printf("ULANA %s: %s\n", connected ? "connected" : "not connected", detail ? detail : "");
}

void on_message(const char* type, const char* data, void* user) {
  auto* s = static_cast<ModState*>(user);
  if (std::strcmp(type, "conversation_started") == 0) s->started = true;
  if (std::strcmp(type, "conversation_ended") == 0) s->ended = true;
  if (std::strcmp(type, "npc_line") == 0) s->got_line = true;  // GAME: show it as a subtitle
  std::printf("%s %s\n", type, data);
}

}  // namespace

int main(int argc, char** argv) {
  const char* folder = nullptr;
  int seconds = 30;
  bool safety = false;  // safety runs: wait to be paused and blocked, then for the SDK to undo both
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--file") == 0 && i + 1 < argc) folder = argv[++i];
    else if (std::strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) seconds = std::atoi(argv[++i]);
    else if (std::strcmp(argv[i], "--safety") == 0) safety = true;
  }
  ModState state;
  ulana_config cfg{};
  cfg.game_id = "minimal";
  cfg.mod_version = "1.0";
  cfg.game_session = "minimal_session_1";  // GAME: new on each game load
  cfg.transport = folder ? "file" : "ws";
  cfg.bridge_folder = folder;
  cfg.capabilities_json = R"({"pause": {"max_s": 30}, "block_keys": {"max_s": 30}, "subtitles": {"max_chars": 120}})";
  cfg.on_pause = on_pause;
  cfg.on_block_keys = on_block_keys;
  cfg.on_message = on_message;
  cfg.on_state = on_state;
  cfg.user = &state;
  ulana_t* u = ulana_start(&cfg);
  if (!u) {
    std::printf("FAIL invalid configuration\n");
    return 2;
  }

  // GAME: the game's tick. Here 20 ms steps.
  const ulana_character present[] = {kPlayer, kTargeted};
  bool told = false, talked = false, asked_end = false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
  if (safety) {
    // Paused and blocked by ULANA, then ULANA goes away: the SDK must give the game back.
    while (std::chrono::steady_clock::now() < deadline) {
      ulana_poll(u);
      if (state.was_paused && state.was_blocked && !state.paused && !state.blocked) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const bool ok = state.was_paused && state.was_blocked && !state.paused && !state.blocked;
    ulana_stop(u, "mod closing");
    std::printf("%s safety\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
  }
  while (std::chrono::steady_clock::now() < deadline && !state.ended) {
    ulana_poll(u);
    if (state.connected && !told) {
      ulana_update_characters(u, present, 2);  // who is there, exactly one player
      told = true;
    }
    if (told && !talked) {
      ulana_add(u, &kTargeted, 1, "Tav greets Mira.");  // the Add key on the targeted NPC
      talked = true;
    }
    if (state.got_line && !asked_end) {
      ulana_end(u, "Tav walks away.");  // the End key
      asked_end = true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  ulana_stop(u, "mod closing");
  const bool ok = state.started && state.got_line && state.ended && !state.paused;
  std::printf("%s minimal mod\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
