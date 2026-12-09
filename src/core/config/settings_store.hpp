// SettingsStore: one settings file (a game's config.ini or app.ini).
// Typed values from the catalog, unknown keys kept, atomic save, corrupt
// file quarantined, external edits merged before saving.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "core/config/ini_codec.hpp"
#include "core/fs/fs.hpp"

namespace ulana {

class SettingsStore {
 public:
  struct LoadReport {
    bool created = false;
    bool quarantined = false;
    std::filesystem::path quarantined_to;
    std::string corrupt_reason;
    std::vector<std::string> unknown_keys;    // "Section.key"
    std::vector<std::string> invalid_values;  // reasons
    bool save_failed = false;
    bool migrated = false;  // an old value was converted: the file is saved again
  };

  SettingsStore(IFileSystem& fs, const IClock& clock, const Catalog& catalog, Scope scope, std::filesystem::path file,
                std::string header_comment);

  // Loads the file (creating it from defaults when missing). `profile_defaults`: id -> text,
  // used instead of catalog defaults (game profiles' default_settings; ignored for unknown ids).
  LoadReport load(const std::map<std::string, std::string>& profile_defaults = {});

  const SettingValue& get(std::string_view id) const;
  bool get_bool(std::string_view id) const;
  std::int64_t get_int(std::string_view id) const;
  double get_float(std::string_view id) const;
  const std::string& get_string(std::string_view id) const;
  const SettingValue& default_of(std::string_view id) const;

  bool set(std::string_view id, SettingValue value, std::string* error = nullptr);
  void reset(std::string_view id);

  // Values of a section the catalog does not define ([GameMod] mod.<id>), kept as text. set_extra
  // notifies the listeners with the key.
  std::optional<std::string> extra(std::string_view section, std::string_view key) const;
  void set_extra(std::string_view section, std::string_view key, const std::string& value);
  void reset_extra(std::string_view section, std::string_view key);

  bool dirty() const { return dirty_; }
  FsResult<void> save();

  using Listener = std::function<void(std::string_view id)>;
  int subscribe(Listener listener);
  void unsubscribe(int token);

  const std::filesystem::path& file() const { return file_; }
  Scope scope() const { return scope_; }
  const Catalog& catalog() const { return catalog_; }
  std::string render() const;

 private:
  const SettingDefinition& def(std::string_view id) const;
  std::string check_cross_field(std::string_view id, const SettingValue& value) const;
  void apply_document(const IniDocument& doc, bool only_unchanged, LoadReport* report);
  void notify(std::string_view id);

  IFileSystem& fs_;
  const IClock& clock_;
  const Catalog& catalog_;
  Scope scope_;
  std::filesystem::path file_;
  std::string header_;

  std::map<std::string, SettingValue, std::less<>> values_;
  std::map<std::string, SettingValue, std::less<>> defaults_;
  struct Unknown {
    std::string section, key, raw;
  };
  std::vector<Unknown> unknown_entries_;          // unknown keys of known sections
  std::vector<IniSection> unknown_sections_;      // whole unknown sections (raw values kept)
  std::set<std::string, std::less<>> changed_;    // ids changed in this session (since last save)
  std::filesystem::file_time_type loaded_write_time_{};
  bool have_write_time_ = false;
  bool dirty_ = false;
  std::map<int, Listener> listeners_;
  int next_token_ = 1;
};

}  // namespace ulana
