# ULANA memory benchmark (summaries and condensing)

Picks the best small model for ULANA's **conversation summaries** (`summary` part) and **memory
condensing**, the rewriting step (`condense` part). The script sends exactly what ULANA sends
(`src/core/memory/summarizer.cpp`): the real prompt parts from `games/*/prompts`, the same
transcript format, the same character identities, and `{"max_tokens": 400}`, to
`/v1/chat/completions`, not streamed.

9 cases in `cases/memory_cases.json`: 6 summaries (Skyrim and BG3, one-on-one and groups of 3–4,
a betrayal, a death, a confession, small talk with no major event, a speech-to-text mishearing, one in
French) and 3 condensings (one with two major events to keep word for word, one in French).

## Run (Linux, one model at a time)

```bash
# 1. Start KoboldCpp with the model (8192 context, like ULANA's default; everything on the GPU if it fits)
./koboldcpp --model ~/models/Qwen3-4B-Q4_K_M.gguf --contextsize 8192 --gpulayers 99 --usecublas --flashattention

# 2. In another terminal, from the repo clone
python3 tools/llm_bench/bench_memory.py                  # 3 runs per case
python3 tools/llm_bench/bench_memory.py --thinking-off   # thinking models (Qwen3...): same as llm_thinking_off

# 3. After several models: the leaderboard
python3 tools/llm_bench/bench_memory.py --compare
```

Use `--usevulkan` instead of `--usecublas` on an AMD card. If the model does not fit in 4 GB, lower
`--gpulayers` and note it, because speed then drops a lot. Each run writes `results/<model>_<date>.json` and
`.md`. The `.md` holds every answer: **read it**, because the automatic score only catches missing facts,
mentions of gender or race, mixed-up names, capitals misused, length and language.

Other options: `--runs 5`, `--only fr,cond` (case id parts), `--params '{"max_tokens":400,"temperature":0.3}'`,
`--prompts-dir my_parts/` (test a modified `summary.txt` / `condense.txt` without touching the game
folders), `--label "Qwen3-4B Q4_K_M partial offload"`, `--url http://host:5001/v1`.

## Score (0–100 per answer, mean of the runs)

| | Summary | Condense |
|---|---|---|
| Facts kept (case regexes) | 50 | 35 |
| Major events: CAPITALS first when one happened, none otherwise / kept word for word | 15 | 35 |
| Format: ≤ 5 sentences, one paragraph, right language | 15 | 15 |
| No forbidden text (gender/race, mishearings, wrong person, "assistant"/"user") | 20 | 15 (halved if not shorter than the input) |

An answer with `<think>` text, or an empty one, scores 0, because ULANA would store it as is.
