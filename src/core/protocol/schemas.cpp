#include "core/protocol/schemas.hpp"

#include <nlohmann/json-schema.hpp>

#include "core/text.hpp"

namespace ulana::protocol {

namespace {
// Collects the first error instead of throwing (so a message reports where it is wrong).
class FirstError final : public nlohmann::json_schema::basic_error_handler {
 public:
  void error(const nlohmann::json::json_pointer& ptr, const nlohmann::json& /*instance*/, const std::string& message) override {
    nlohmann::json_schema::basic_error_handler::error(ptr, {}, message);
    if (first.empty()) first = (ptr.empty() ? std::string("data") : ptr.to_string()) + ": " + message;
  }
  std::string first;
};
}  // namespace

struct SchemaSet::Impl {
  std::map<std::string, std::unique_ptr<nlohmann::json_schema::json_validator>> by_type;
  std::unique_ptr<nlohmann::json_schema::json_validator> envelope;
};

SchemaSet::SchemaSet() : impl_(std::make_unique<Impl>()) {}
SchemaSet::~SchemaSet() = default;
SchemaSet::SchemaSet(SchemaSet&&) noexcept = default;
SchemaSet& SchemaSet::operator=(SchemaSet&&) noexcept = default;

Expected<SchemaSet, std::string> SchemaSet::load(IFileSystem& fs, const std::filesystem::path& dir) {
  auto entries = fs.list(dir);
  if (!entries) return unexpected("No protocol schemas in " + to_utf8(dir) + ".");
  SchemaSet set;
  for (const auto& e : *entries) {
    const std::string name = to_utf8(e.path.filename());
    if (e.is_directory || !name.ends_with(".schema.json")) continue;
    const std::string type = name.substr(0, name.size() - std::string_view(".schema.json").size());
    auto text = fs.read_text(e.path);
    if (!text) return unexpected("Cannot read " + to_utf8(e.path) + ".");
    auto j = nlohmann::json::parse(*text, nullptr, false);
    if (j.is_discarded()) return unexpected(name + " is not valid JSON.");
    auto v = std::make_unique<nlohmann::json_schema::json_validator>();
    try {
      v->set_root_schema(j);
    } catch (const std::exception& ex) {
      return unexpected(name + ": " + ex.what());
    }
    if (type == "envelope") set.impl_->envelope = std::move(v);
    else if (type != "character") set.impl_->by_type[type] = std::move(v);
  }
  if (!set.impl_->envelope) return unexpected("envelope.schema.json is missing in " + to_utf8(dir) + ".");
  return set;
}

bool SchemaSet::has(const std::string& type) const { return impl_->by_type.contains(type); }

std::vector<std::string> SchemaSet::types() const {
  std::vector<std::string> out;
  for (const auto& [t, v] : impl_->by_type) out.push_back(t);
  return out;
}

std::string SchemaSet::validate_envelope(const nlohmann::json& j) const {
  if (!impl_->envelope) return "no envelope schema";
  FirstError err;
  impl_->envelope->validate(j, err);
  return err.first.empty() ? std::string() : "envelope: " + err.first;
}

std::string SchemaSet::validate_data(const std::string& type, const nlohmann::json& data) const {
  auto it = impl_->by_type.find(type);
  if (it == impl_->by_type.end()) return {};
  FirstError err;
  it->second->validate(data, err);
  return err.first.empty() ? std::string() : type + ": " + err.first;
}

std::string SchemaSet::validate(const Envelope& e) const {
  if (std::string err = validate_envelope(to_json(e)); !err.empty()) return err;
  return validate_data(e.type, e.data);
}

}  // namespace ulana::protocol
