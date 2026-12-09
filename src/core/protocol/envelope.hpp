// Game protocol v1 envelope: every message, on every transport,
// is one JSON object { type, id, reply_to, session, time, data }. OS-free.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/expected.hpp"

namespace ulana::protocol {

inline constexpr int kProtocolVersion = 1;

struct Envelope {
  std::string type;
  std::string id;
  std::string reply_to;  // empty = not a reply
  std::string session;
  std::int64_t time = 0;  // sender's clock, ms since epoch (informative)
  nlohmann::json data = nlohmann::json::object();
};

// Parses one envelope (an object). The error names the first problem.
Expected<Envelope, std::string> parse_envelope(std::string_view text);
Expected<Envelope, std::string> envelope_from_json(const nlohmann::json& j);
nlohmann::json to_json(const Envelope& e);
std::string dump(const Envelope& e);

// A file bridge file holds a list of envelopes; a single object is accepted too.
Expected<std::vector<nlohmann::json>, std::string> parse_batch(std::string_view text);

// Ids that sort in sending order: "<prefix>_<6-digit seq>" (seq from 1).
class IdSequence {
 public:
  explicit IdSequence(std::string prefix = "u") : prefix_(std::move(prefix)) {}
  std::string next();
  std::uint64_t last() const { return seq_; }
  void reset(std::string prefix) {
    prefix_ = std::move(prefix);
    seq_ = 0;
  }

 private:
  std::string prefix_;
  std::uint64_t seq_ = 0;
};

// The sequence number of an id "<anything>_<digits>", or nullopt.
std::optional<std::uint64_t> id_seq(std::string_view id);

}  // namespace ulana::protocol
