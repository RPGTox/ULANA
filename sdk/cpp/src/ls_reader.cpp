// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// .ulana.ls reader (ulana_ls.h), written from the published format.
#include "ulana_ls.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <filesystem>
#endif

const char* const ulana_ls_visemes[ULANA_LS_VISEME_COUNT] = {"sil", "PP", "FF", "TH", "DD", "kk", "CH", "SS",
                                                            "nn",  "RR", "aa", "E",  "ih", "oh", "ou"};

int ulana_ls_viseme_index(const char* v) {
  if (!v) return -1;
  for (int i = 0; i < ULANA_LS_VISEME_COUNT; ++i)
    if (std::strcmp(v, ulana_ls_visemes[i]) == 0) return i;
  return -1;
}

namespace {

struct Owned {
  ulana_ls_file file{};
  std::string language, phoneset, visemes, audio, text;
  std::vector<std::string> labels, classes;
  std::vector<ulana_ls_entry> entries;
};

std::vector<std::string> split(const std::string& line, char sep) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  for (;;) {
    const auto t = line.find(sep, pos);
    out.push_back(line.substr(pos, t == std::string::npos ? std::string::npos : t - pos));
    if (t == std::string::npos) break;
    pos = t + 1;
  }
  return out;
}

bool number(const std::string& s, long long& v) {
  if (s.empty()) return false;
  char* end = nullptr;
  v = std::strtoll(s.c_str(), &end, 10);
  return end && *end == '\0';
}

void set_error(char* error, std::size_t size, const std::string& msg) {
  if (!error || size == 0) return;
  std::snprintf(error, size, "%s", msg.c_str());
}

struct Raw {
  char kind;
  long long s, e;
  std::string label, viseme;
};

// The rules of the format; empty when the file is valid.
std::string check(long long duration, const std::vector<Raw>& v) {
  long long tiled = 0;
  bool in_word = false, any = false;
  long long word_end = 0, phone_end = 0;
  for (std::size_t i = 0; i < v.size(); ++i) {
    const auto& r = v[i];
    const std::string at = "entry " + std::to_string(i + 1);
    if (r.s < 0 || r.e > duration) return at + " is outside the clip";
    if (r.s >= r.e) return at + " has start >= end";
    if (r.kind == 's' || r.kind == 'w') {
      if (in_word && phone_end != word_end) return "the phonemes of the word before " + at + " do not cover it";
      if (r.s != tiled) return at + " does not start where the previous entry ends";
      tiled = r.e;
      any = true;
      in_word = r.kind == 'w';
      if (r.kind == 's' && r.viseme != "sil") return at + ": a silence has viseme sil";
      if (in_word) {
        if (r.label.empty()) return at + ": a word has a text";
        word_end = r.e;
        phone_end = r.s;
      }
    } else {
      if (!in_word) return at + ": a phoneme outside a word";
      if (r.s != phone_end) return at + " does not start where the previous phoneme ends";
      if (r.label.empty()) return at + ": a phoneme has a symbol";
      if (ulana_ls_viseme_index(r.viseme.c_str()) < 0) return at + ": unknown viseme '" + r.viseme + "'";
      phone_end = r.e;
    }
  }
  if (in_word && phone_end != word_end) return "the phonemes of the last word do not cover it";
  if (!any) return "no entries";
  if (tiled != duration) return "the entries do not reach duration_ms";
  return {};
}

}  // namespace

extern "C" ulana_ls_file* ulana_ls_parse(const char* text, size_t len, char* error, size_t error_size) {
  if (!text) {
    set_error(error, error_size, "no text");
    return nullptr;
  }
  std::vector<std::string> lines = split(std::string(text, len), '\n');
  for (auto& l : lines)
    if (!l.empty() && l.back() == '\r') l.pop_back();
  if (!lines.empty() && lines[0].rfind("\xEF\xBB\xBF", 0) == 0) lines[0].erase(0, 3);
  const auto first = lines.empty() ? std::vector<std::string>{} : split(lines[0], '\t');
  long long version = 0;
  if (first.size() < 2 || first[0] != "ulana-ls" || !number(first[1], version)) {
    set_error(error, error_size, "line 1: not a .ulana.ls file");
    return nullptr;
  }
  if (version != 1) {
    set_error(error, error_size, "unsupported version " + first[1]);
    return nullptr;
  }
  std::map<std::string, std::string> header;
  std::size_t i = 1;
  for (; i < lines.size() && !lines[i].empty(); ++i) {
    const auto tab = lines[i].find('\t');
    if (tab == std::string::npos) {
      set_error(error, error_size, "line " + std::to_string(i + 1) + ": header line without a tab");
      return nullptr;
    }
    header[lines[i].substr(0, tab)] = lines[i].substr(tab + 1);
  }
  for (const char* k : {"duration_ms", "language", "phoneset", "visemes"})
    if (!header.count(k)) {
      set_error(error, error_size, std::string("header key '") + k + "' missing");
      return nullptr;
    }
  long long duration = 0, line_id = -1;
  if (!number(header["duration_ms"], duration) || duration <= 0) {
    set_error(error, error_size, "duration_ms is not a positive integer");
    return nullptr;
  }
  if (header.count("line_id") && (!number(header["line_id"], line_id) || line_id < 0)) {
    set_error(error, error_size, "line_id is not a non-negative integer");
    return nullptr;
  }
  std::vector<Raw> raw;
  for (++i; i < lines.size(); ++i) {
    if (lines[i].empty()) continue;
    const auto c = split(lines[i], '\t');
    if (c[0] != "s" && c[0] != "w" && c[0] != "p") continue;  // unknown kind: skipped
    Raw r{c[0][0], 0, 0, c.size() > 3 ? c[3] : std::string(), c.size() > 4 ? c[4] : std::string()};
    if (c.size() < 3 || !number(c[1], r.s) || !number(c[2], r.e)) {
      set_error(error, error_size, "line " + std::to_string(i + 1) + ": bad entry");
      return nullptr;
    }
    raw.push_back(std::move(r));
  }
  if (header["visemes"] != "ulana15") {
    set_error(error, error_size, "unknown viseme set '" + header["visemes"] + "'");
    return nullptr;
  }
  if (const auto err = check(duration, raw); !err.empty()) {
    set_error(error, error_size, err);
    return nullptr;
  }
  auto o = std::make_unique<Owned>();
  o->language = header["language"];
  o->phoneset = header["phoneset"];
  o->visemes = header["visemes"];
  o->audio = header.count("audio") ? header["audio"] : "";
  o->text = header.count("text") ? header["text"] : "";
  o->labels.reserve(raw.size());
  o->classes.reserve(raw.size());
  for (const auto& r : raw) {
    o->labels.push_back(r.label);
    o->classes.push_back(r.viseme);
  }
  for (std::size_t k = 0; k < raw.size(); ++k)
    o->entries.push_back({raw[k].kind, static_cast<int>(raw[k].s), static_cast<int>(raw[k].e), o->labels[k].c_str(),
                          o->classes[k].c_str()});
  o->file.version = 1;
  o->file.duration_ms = static_cast<int>(duration);
  o->file.language = o->language.c_str();
  o->file.phoneset = o->phoneset.c_str();
  o->file.visemes = o->visemes.c_str();
  o->file.audio = o->audio.c_str();
  o->file.text = o->text.c_str();
  o->file.line_id = line_id;
  o->file.entries = o->entries.data();
  o->file.entry_count = static_cast<int>(o->entries.size());
  o->file.owner_ = o.get();
  return &o.release()->file;
}

extern "C" ulana_ls_file* ulana_ls_load(const char* path, char* error, size_t error_size) {
  if (!path) {
    set_error(error, error_size, "no path");
    return nullptr;
  }
#if defined(_WIN32)
#if __cplusplus >= 202002L
  std::ifstream in(std::filesystem::path(reinterpret_cast<const char8_t*>(path)), std::ios::binary);
#else
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);  // C++17 mods
#endif
#else
  std::ifstream in(path, std::ios::binary);
#endif
  if (!in) {
    set_error(error, error_size, std::string("cannot read ") + path);
    return nullptr;
  }
  std::stringstream s;
  s << in.rdbuf();
  const std::string text = s.str();
  return ulana_ls_parse(text.data(), text.size(), error, error_size);
}

extern "C" void ulana_ls_free(ulana_ls_file* f) {
  if (f) delete static_cast<Owned*>(f->owner_);
}

extern "C" const ulana_ls_entry* ulana_ls_at(const ulana_ls_file* f, char kind, int time_ms) {
  if (!f) return nullptr;
  for (int i = 0; i < f->entry_count; ++i) {
    const auto& e = f->entries[i];
    if (e.kind == kind && time_ms >= e.start_ms && time_ms < e.end_ms) return &e;
  }
  return nullptr;
}
