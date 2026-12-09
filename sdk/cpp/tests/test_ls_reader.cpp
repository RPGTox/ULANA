// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// Tests of the .ulana.ls reader (ulana_ls.h) on the published example (protocol/lipsync/example.ulana.ls) and on
// broken files. Self-contained assertion harness. Optional arguments: more .ulana.ls files that must parse.
#include "ulana_ls.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    if (cond) {                                                         \
      ++g_pass;                                                         \
    } else {                                                            \
      ++g_fail;                                                         \
      std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                   \
  } while (0)

static std::string read_file(const char* path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream s;
  s << in.rdbuf();
  return s.str();
}

static std::string replace(std::string s, const std::string& from, const std::string& to) {
  const auto p = s.find(from);
  if (p == std::string::npos) return s + "<not found: " + from + ">";
  return s.replace(p, from.size(), to);
}

static bool parses(const std::string& text) {
  char err[256] = {0};
  ulana_ls_file* f = ulana_ls_parse(text.data(), text.size(), err, sizeof err);
  if (f) ulana_ls_free(f);
  return f != nullptr;
}

int main(int argc, char** argv) {
  const std::string example = read_file(ULANA_LS_EXAMPLE);
  CHECK(!example.empty());

  {  // the example
    char err[256] = {0};
    ulana_ls_file* f = ulana_ls_load(ULANA_LS_EXAMPLE, err, sizeof err);
    CHECK(f != nullptr);
    if (f) {
      CHECK(f->version == 1);
      CHECK(f->duration_ms == 1240);
      CHECK(std::strcmp(f->language, "en") == 0);
      CHECK(std::strcmp(f->phoneset, "arpabet") == 0);
      CHECK(std::strcmp(f->audio, "line_12.wav") == 0);
      CHECK(std::strcmp(f->text, "Hello, Astarion.") == 0);
      CHECK(f->line_id == 12);
      CHECK(f->entry_count == 17);
      CHECK(f->entries[1].kind == 'w' && std::strcmp(f->entries[1].label, "Hello") == 0);
      const ulana_ls_entry* p = ulana_ls_at(f, 'p', 250);  // inside "L" of Hello
      CHECK(p && std::strcmp(p->label, "L") == 0 && std::strcmp(p->viseme, "nn") == 0);
      CHECK(ulana_ls_at(f, 'p', 450) == nullptr);           // a silence
      const ulana_ls_entry* w = ulana_ls_at(f, 'w', 600);
      CHECK(w && std::strcmp(w->label, "Astarion") == 0);
      CHECK(ulana_ls_at(f, 'p', 5000) == nullptr);
      ulana_ls_free(f);
    } else {
      std::printf("example: %s\n", err);
    }
  }
  CHECK(ulana_ls_viseme_index("sil") == 0 && ulana_ls_viseme_index("ou") == 14 && ulana_ls_viseme_index("zz") == -1);

  // Accepted: CRLF, BOM, unknown keys and kinds, no optional keys.
  std::string crlf;
  for (char c : example) {
    if (c == '\n') crlf += '\r';
    crlf += c;
  }
  CHECK(parses(crlf));
  CHECK(parses("\xEF\xBB\xBF" + example));
  CHECK(parses(replace(example, "visemes\tulana15\n", "visemes\tulana15\nnew_key\tx\n") + "z\t0\t10\tnew\tkind\n"));
  CHECK(parses(replace(replace(replace(example, "audio\tline_12.wav\n", ""), "line_id\t12\n", ""), "text\tHello, Astarion.\n", "")));

  // Refused.
  CHECK(!parses(""));
  CHECK(!parses("hello\n"));
  CHECK(!parses(replace(example, "ulana-ls\t1", "ulana-ls\t2")));
  CHECK(!parses(replace(example, "language\ten\n", "")));
  CHECK(!parses(replace(example, "duration_ms\t1240", "duration_ms\t-5")));
  CHECK(!parses(replace(example, "visemes\tulana15", "visemes\tother")));
  CHECK(!parses(replace(example, "s\t420\t510", "s\t400\t510")));
  CHECK(!parses(replace(example, "s\t1160\t1240", "s\t1160\t1200")));
  CHECK(!parses(replace(example, "s\t1160\t1240", "s\t1160\t1300")));
  CHECK(!parses(replace(example, "p\t300\t420\tOW", "p\t300\t400\tOW")));
  CHECK(!parses(replace(example, "p\t230\t300\tL\tnn", "p\t230\t300\tL\tqq")));
  CHECK(!parses(replace(example, "s\t0\t90\t\tsil", "s\t0\t90\t\tPP")));
  CHECK(!parses(replace(example, "w\t90\t420\tHello", "w\t90\tx\tHello")));
  {
    char err[128] = {0};
    const std::string bad = replace(example, "w\t90\t420\tHello", "w\t95\t420\tHello");
    CHECK(ulana_ls_parse(bad.data(), bad.size(), err, sizeof err) == nullptr);
    CHECK(std::strstr(err, "entry 2") != nullptr);
  }
  ulana_ls_free(nullptr);  // allowed

  for (int i = 1; i < argc; ++i) {  // files made by ULANA (tools/lipsync_bench output)
    char err[256] = {0};
    ulana_ls_file* f = ulana_ls_load(argv[i], err, sizeof err);
    if (!f) std::printf("%s: %s\n", argv[i], err);
    CHECK(f != nullptr);
    ulana_ls_free(f);
  }

  std::printf("ulana_ls tests: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail == 0 ? 0 : 1;
}
