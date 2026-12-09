/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) ULANA SDK contributors
 *
 * Reader of ULANA's phoneme timing files (.ulana.ls, version 1), the "phonemes" lip data format: a mod that
 * declares "lipsync": {"formats": ["phonemes"]} receives line_phonemes {line_id, file} (or {line_id, reason})
 * through on_message, and the same {file} / {reason} as "phonemes" in npc_line / player_line. Written from the
 * published format only.
 *
 * File: UTF-8 text, TAB separated, LF (CRLF accepted). First line "ulana-ls<TAB>1", then "key<TAB>value" header
 * lines until an empty line, then entries "kind<TAB>start_ms<TAB>end_ms<TAB>label<TAB>viseme", kinds:
 *   's' silence (viseme "sil"), 'w' word (label = the word), 'p' phoneme of the preceding word
 *   (label = phone symbol, viseme = one of the 15 ulana15 mouth shapes).
 * Silences and words tile 0..duration_ms; the phonemes of a word tile that word. Unknown header keys and entry
 * kinds are skipped. The parser checks every rule and refuses the file with a message otherwise.
 */
#ifndef ULANA_LS_H
#define ULANA_LS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  char kind;           /* 's', 'w' or 'p' */
  int start_ms;
  int end_ms;
  const char* label;   /* word text, phone symbol, "" for a silence */
  const char* viseme;  /* ulana15 class for 'p', "sil" for 's', "" for 'w' */
} ulana_ls_entry;

typedef struct {
  int version;         /* 1 */
  int duration_ms;
  const char* language;
  const char* phoneset;
  const char* visemes; /* "ulana15" */
  const char* audio;   /* the clip's file name, "" when absent */
  const char* text;    /* the line's text, "" when absent */
  long long line_id;   /* -1 when absent */
  const ulana_ls_entry* entries;
  int entry_count;
  void* owner_;        /* internal: the storage freed by ulana_ls_free */
} ulana_ls_file;

/* The 15 mouth shape classes of ulana15, in this order: sil PP FF TH DD kk CH SS nn RR aa E ih oh ou. */
#define ULANA_LS_VISEME_COUNT 15
extern const char* const ulana_ls_visemes[ULANA_LS_VISEME_COUNT];
/* Index of a class in ulana_ls_visemes, -1 when unknown. */
int ulana_ls_viseme_index(const char* viseme);

/* Parses `len` bytes. NULL on a bad file, with the reason in `error` (when not NULL, `error_size` bytes).
 * The result owns its strings; free it with ulana_ls_free. */
ulana_ls_file* ulana_ls_parse(const char* text, size_t len, char* error, size_t error_size);
/* Reads and parses a file (UTF-8 path). */
ulana_ls_file* ulana_ls_load(const char* path, char* error, size_t error_size);
void ulana_ls_free(ulana_ls_file* f);

/* The entry of `kind` ('p' phoneme, 'w' word) at `time_ms`, or NULL (a silence there, or out of the clip).
 * For animation: call each frame with the playback time. */
const ulana_ls_entry* ulana_ls_at(const ulana_ls_file* f, char kind, int time_ms);

#ifdef __cplusplus
}
#endif

#endif /* ULANA_LS_H */
