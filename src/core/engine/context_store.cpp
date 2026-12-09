#include "core/engine/context_store.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace ulana::engine {

const ContextStore::Owner* ContextStore::find(std::string_view folded) const {
  for (const auto& o : owners_)
    if (o.id == folded) return &o;
  return nullptr;
}

void ContextStore::update(const std::string& character, const std::vector<ContextBlock>& blocks) {
  const std::string id = fold_name(trim(character));
  auto it = std::find_if(owners_.begin(), owners_.end(), [&](const Owner& o) { return o.id == id; });
  if (it == owners_.end()) {
    owners_.push_back({id, {}});
    it = owners_.end() - 1;
  }
  for (const auto& b : blocks) {
    const std::string key(trim(b.key));
    if (key.empty()) continue;
    auto& list = it->blocks;
    auto same = std::find_if(list.begin(), list.end(), [&](const ContextBlock& x) { return x.key == key; });
    if (trim(b.text).empty()) {  // An empty text removes the block
      if (same != list.end()) list.erase(same);
      continue;
    }
    ContextBlock nb = b;
    nb.key = key;
    nb.priority = std::clamp(nb.priority, 0, 100);
    if (same != list.end()) *same = std::move(nb);
    else list.push_back(std::move(nb));
  }
  std::erase_if(owners_, [](const Owner& o) { return o.blocks.empty(); });
}

std::vector<ContextBlock> ContextStore::for_character(std::string_view unique_id, std::string_view name) const {
  if (!trim(unique_id).empty())
    if (const Owner* o = find(fold_name(trim(unique_id)))) return o->blocks;
  if (!trim(name).empty())
    if (const Owner* o = find(fold_name(trim(name)))) return o->blocks;
  return {};
}

std::vector<ContextBlock> ContextStore::world() const {
  const Owner* o = find("");
  return o ? o->blocks : std::vector<ContextBlock>{};
}

void ContextStore::reply_done() {
  for (auto& o : owners_) std::erase_if(o.blocks, [](const ContextBlock& b) { return b.ttl == ContextBlock::Ttl::Line; });
  std::erase_if(owners_, [](const Owner& o) { return o.blocks.empty(); });
}

void ContextStore::clear() { owners_.clear(); }

}  // namespace ulana::engine
