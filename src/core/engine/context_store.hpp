// Context blocks: what the game tells about a
// character or the world. Same key replaces (keeping its place), empty text removes; "line" blocks
// last for the next reply only, "conversation" blocks until the conversation ends. No audience: the
// prompt lists each block under the name of the character it is about.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/engine/requests.hpp"

namespace ulana::engine {

class ContextStore {
 public:
  // `character`: unique id or name ("" = the world).
  void update(const std::string& character, const std::vector<ContextBlock>& blocks);
  // Blocks of a character, found by unique id first, else by name (any case), in arrival order.
  std::vector<ContextBlock> for_character(std::string_view unique_id, std::string_view name) const;
  std::vector<ContextBlock> world() const;
  // A reply was given: "line" blocks are used up.
  void reply_done();
  // The conversation ended: every block goes (the game sends them again at the next start).
  void clear();
  bool empty() const { return owners_.empty(); }

 private:
  struct Owner {
    std::string id;  // folded unique id or name; "" = world
    std::vector<ContextBlock> blocks;
  };
  const Owner* find(std::string_view folded) const;
  std::vector<Owner> owners_;
};

}  // namespace ulana::engine
