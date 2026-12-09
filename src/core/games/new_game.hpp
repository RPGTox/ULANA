// "New game...": a game profile made in ULANA, for a game without a ULANA game mod. It is a
// copy of Generic's game.json with the user's names, written to user/profiles/<id>/game.json (ULANA only writes
// in the user folder); the prompts, actions and voices are Generic's until the user adds their own next to it
// (characters.csv, lore.txt, prompts/, actions/, voices/). OS-free.
#pragma once

#include <string>
#include <string_view>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile_registry.hpp"
#include "core/paths.hpp"

namespace ulana {

struct NewGame {
  std::string name;        // the game's name: in the game selector and, for the model, {game_name} ("The Witcher 3")
  std::string world_name;  // where the story takes place ("the Continent"); empty: "the world of <name>"
};

// Folder id for a name: lower-case ASCII letters, digits and '_' ("The Witcher 3" -> "the_witcher_3"); accents are
// dropped ("Élden" -> "elden"); empty -> "game".
std::string game_id_from_name(std::string_view name);

// A free game id from `base`: `base`, else `base_2`, `base_3`... skipping ids used by a loaded profile, a shipped
// folder, a user/profiles folder or a user/games settings folder (shared by "New game..." and import).
std::string unique_game_id(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles, const std::string& base);

// Creates the profile; returns its id, or why it was refused (empty name, a name already used, a write error).
// The id gets "_2", "_3"... when a game or a settings folder already has it.
Expected<std::string, std::string> create_user_game(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles,
                                                    const NewGame& game);

// Removes a game made in ULANA or imported for good: its profile (user/profiles/<id>) and everything ULANA keeps for
// it (user/games/<id>: settings, memories, own characters, voices, prompts). An imported game that replaced a shipped
// one (replaces_shipped) only loses user/profiles/<id>: the shipped game comes back with the user's data kept.
// Shipped games are never removed.
// Empty string = done, else why not.
std::string remove_user_game(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles, std::string_view id);

}  // namespace ulana
