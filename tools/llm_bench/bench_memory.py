#!/usr/bin/env python3
"""ULANA memory benchmark: conversation summaries and memory condensing on the model loaded in KoboldCpp.

Sends the same requests ULANA sends (src/core/memory/summarizer.cpp): system = the "summary" or "condense"
prompt part read from games/*/prompts, user = the transcript or the old memories, POST /v1/chat/completions,
not streamed, {"max_tokens": 400} by default (setting summary_llm_params). Then scores each answer with
automatic checks and writes a JSON result and a Markdown report with every answer, to read by hand.

  python3 tools/llm_bench/bench_memory.py                       # model loaded on http://localhost:5001
  python3 tools/llm_bench/bench_memory.py --thinking-off        # Qwen3 and other thinking models
  python3 tools/llm_bench/bench_memory.py --compare             # leaderboard of every saved result

Python 3.8+, standard library only.
"""
import argparse
import datetime
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))

# ---- ULANA prompt parts ---------------------------------------------------------------------------


def read_part(part, game, prompts_dir):
    """Override folder first, then the game's folder, then generic (like PromptParts)."""
    folders = ([prompts_dir] if prompts_dir else []) + [
        os.path.join(REPO, "games", game, "prompts"),
        os.path.join(REPO, "games", "generic", "prompts"),
    ]
    for d in folders:
        p = os.path.join(d, part + ".txt")
        if os.path.isfile(p):
            with open(p, encoding="utf-8") as f:
                return f.read()
    sys.exit(f"Prompt part '{part}' not found in {folders}")


def render(template, v):
    """{var} substitution, {{ and }} are literal braces, unknown variables are removed when sending."""
    out = template.replace("{{", "\x00").replace("}}", "\x01")
    out = re.sub(r"\{(\w+)\}", lambda m: str(v.get(m.group(1), "")), out)
    return out.replace("\x00", "{").replace("\x01", "}")


def character_identities(case, game, prompts_dir):
    words = [w.strip() for w in read_part("gender_words", game, prompts_dir).splitlines() if w.strip()]
    gender_word = {"male": words[0], "female": words[1]} if len(words) >= 2 else {}
    other = words[2] if len(words) > 2 else "person"
    sep = read_part("identity_separator", game, prompts_dir).strip("\r\n") or " "
    lines = []
    for p in case["participants"]:
        g = gender_word.get(p.get("gender", "").lower(), other)
        if p.get("race"):
            line = render(read_part("identity_line", game, prompts_dir).strip(), {"name": p["name"], "gender_word": g, "race": p["race"]})
        else:
            line = render(read_part("identity_line_no_race", game, prompts_dir).strip(), {"name": p["name"], "gender_word": g})
        if line not in lines:
            lines.append(line)
    return sep.join(lines)


def common_vars(case):
    game_json = os.path.join(REPO, "games", case["game"], "game.json")
    with open(game_json, encoding="utf-8") as f:
        g = json.load(f)
    return {
        # app_engine.cpp: {game} is the profile id (e.g. "skyrim_se"), {game_name} the readable name.
        "game": g.get("id", case["game"]),
        "game_name": g.get("game_name") or g.get("display_name", ""),
        "setting_sentence": g.get("setting_sentence", ""),
        "language": case.get("language", "English"),
    }


def transcript(case, prompts_dir):
    game = case["game"]
    markers = read_part("narration_markers", game, prompts_dir).splitlines()
    op, cl = (markers + ["", ""])[0], (markers + ["", ""])[1]
    line_tpl = read_part("summary_transcript_line", game, prompts_dir).strip("\r\n")
    out = []
    for l in case["lines"]:
        if "event" in l:
            out.append(op + l["event"] + cl)
        else:
            text = op + l["narration"] + cl if "narration" in l else l["text"]
            out.append(render(line_tpl, {"speaker": l["speaker"], "text": text}))
    for r in case.get("removed", []):
        if r.get("reason"):
            out.append(op + r["name"] + ": " + r["reason"] + cl)
    if case.get("end_reason"):
        out.append(op + case["end_reason"] + cl)
    return "\n".join(out)


def build_request(case, prompts_dir):
    v = common_vars(case)
    v["character_identities"] = character_identities(case, case["game"], prompts_dir)
    if case["kind"] == "summary":
        player = next((p["name"] for p in case["participants"] if p.get("player")), "the player")
        npc = next((p["name"] for p in case["participants"] if not p.get("player")), player)
        v.update(name=npc, player_name=player)
        system = render(read_part("summary", case["game"], prompts_dir), v)
        user = transcript(case, prompts_dir)
    else:
        npc, player = case["name"], case["player_name"]
        v.update(name=npc, player_name=player)
        system = render(read_part("condense", case["game"], prompts_dir), v)
        user = "\n".join(case["entries"])  # condenser.cpp: older entries joined by newlines
    return system, user, npc, player


def clean_summary(s, npc, player):
    """summarizer.cpp clean_summary()."""
    for a in ("The assistant", "the assistant", "an assistant", "an AI assistant"):
        s = s.replace(a, npc)
    s = s.replace("The user", player[:1].upper() + player[1:]).replace("the user", player)
    return " ".join(s.split())


# ---- KoboldCpp ------------------------------------------------------------------------------------


def http_json(url, body=None, timeout=600):
    data = json.dumps(body).encode("utf-8") if body is not None else None
    req = urllib.request.Request(url, data=data, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8"))


def server_info(base):
    root = re.sub(r"/v1/?$", "", base)
    info = {"url": base}
    for key, url in (("models", base + "/models"), ("version", root + "/api/extra/version"),
                     ("max_context", root + "/api/extra/true_max_context_length"), ("model", root + "/api/v1/model")):
        try:
            info[key] = http_json(url, timeout=10)
        except Exception as e:  # not KoboldCpp, or an older one
            info[key] = None
            if key == "models":
                sys.exit(f"No OpenAI-compatible server at {base} ({e}). Start KoboldCpp with the model first.")
    name = None
    if info.get("model") and isinstance(info["model"], dict):
        name = info["model"].get("result")
    if not name and info.get("models"):
        name = (info["models"].get("data") or [{}])[0].get("id")
    info["model_name"] = (name or "unknown").replace("koboldcpp/", "")
    mc = info.get("max_context")
    info["context"] = mc.get("value") if isinstance(mc, dict) else None
    return info


def perf(base):
    try:
        return http_json(re.sub(r"/v1/?$", "", base) + "/api/extra/perf", timeout=10)
    except Exception:
        return {}


class VramSampler:
    """Peak GPU memory while the benchmark runs (nvidia-smi, if present)."""

    def __init__(self):
        self.peak = None
        self.total = None
        self.ok = shutil.which("nvidia-smi") is not None
        self._stop = threading.Event()

    def sample(self):
        try:
            out = subprocess.run(["nvidia-smi", "--query-gpu=memory.used,memory.total", "--format=csv,noheader,nounits"],
                                 capture_output=True, text=True, timeout=5).stdout.strip().splitlines()[0]
            used, total = (int(x.strip()) for x in out.split(","))
            self.peak = max(self.peak or 0, used)
            self.total = total
        except Exception:
            self.ok = False

    def _run(self):
        while not self._stop.wait(0.5) and self.ok:
            self.sample()

    def __enter__(self):
        if self.ok:
            self.sample()
            threading.Thread(target=self._run, daemon=True).start()
        return self

    def __exit__(self, *a):
        self._stop.set()


def ask(base, system, user, params, thinking_suffix):
    body = dict(params)
    if thinking_suffix:  # curl_llm_client.cpp: appended to the system message after a newline
        system = system.rstrip("\n ") + "\n" + thinking_suffix
    body["messages"] = [{"role": "system", "content": system}, {"role": "user", "content": user}]
    body["stream"] = False
    t0 = time.monotonic()
    try:
        r = http_json(base + "/chat/completions", body)
    except urllib.error.HTTPError as e:
        return {"error": f"HTTP {e.code}: {e.read().decode('utf-8', 'replace')[:300]}", "seconds": time.monotonic() - t0}
    except Exception as e:
        return {"error": str(e), "seconds": time.monotonic() - t0}
    secs = time.monotonic() - t0
    choice = (r.get("choices") or [{}])[0]
    msg = choice.get("message") or {}
    return {
        "text": msg.get("content") or "",
        "reasoning": msg.get("reasoning_content") or msg.get("reasoning") or "",
        "finish_reason": choice.get("finish_reason"),
        "usage": r.get("usage") or {},
        "seconds": secs,
    }


# ---- checks ---------------------------------------------------------------------------------------

SENT_SPLIT = re.compile(r"(?<=[.!?…])[\"”»)]*\s+(?=[\"“«(]?[A-ZÀ-ÖØ-Þ0-9])")
EN_WORDS = {"the", "and", "of", "to", "he", "she", "they", "was", "with", "his", "her", "that", "is", "for"}


def sentences(text):
    return [s.strip() for s in SENT_SPLIT.split(text.strip()) if s.strip()]


def is_caps(sentence):
    letters = [c for c in sentence if c.isalpha()]
    words = re.findall(r"[^\W\d_]{2,}", sentence)
    return len(words) >= 3 and len(letters) > 0 and sum(c.isupper() for c in letters) / len(letters) >= 0.9


def caps_sentences(text):
    return [s for s in sentences(text) if is_caps(s)]


def norm(s):
    return re.sub(r"[^\w']+", " ", s).strip().upper()


def fact_found(fact, text):
    if "all" in fact:
        return all(re.search(r, text, re.I) for r in fact["all"])
    return any(re.search(r, text, re.I) for r in fact["any"])


def language_ok(case, text):
    words = case["expect"].get("language_words")
    if not words:
        return None
    toks = re.findall(r"[^\W\d_]+", text.lower())
    target = sum(t in set(words) for t in toks)
    en = sum(t in EN_WORDS for t in toks)
    return target > en


def score(case, raw, npc, player):
    """0-100 per answer, with the reasons. Weights: facts 50, format 15, major events 15, forbidden 20 (summary);
    facts 35, major events kept word for word 35, format 15, forbidden/shorter 15 (condense)."""
    exp = case["expect"]
    checks = {}
    if re.search(r"</?think>", raw, re.I):
        return 0, {"invalid": "thinking text in the answer (ULANA would store it as a memory)"}, raw
    text = clean_summary(raw, npc, player)
    if len(text) <= 5:
        return 0, {"invalid": "empty answer"}, text

    found = [f["label"] for f in exp["facts"] if fact_found(f, text)]
    missed = [f["label"] for f in exp["facts"] if f["label"] not in found]
    facts = len(found) / len(exp["facts"])
    checks["facts"] = f"{len(found)}/{len(exp['facts'])}" + (f" missed: {', '.join(missed)}" if missed else "")

    n_sent = len(sentences(text))
    one_par = "\n" not in raw.strip()
    lang = language_ok(case, text)
    fmt = (0.4 if n_sent <= 5 else 0.4 * max(0, 1 - (n_sent - 5) / 5)) + (0.3 if one_par else 0) + (0.3 if lang in (None, True) else 0)
    checks["format"] = f"{n_sent} sentences" + ("" if one_par else ", several paragraphs") + (", wrong language" if lang is False else "")

    bad = [r for r in exp.get("forbidden", []) if re.search(r, text, re.I)]
    bad += re.findall(r"\b(?:assistant|AI|user)\b", text)  # case-sensitive: French "j'ai" is fine
    forb = max(0.0, 1 - 0.34 * len(bad))
    if bad:
        checks["forbidden"] = ", ".join(bad)

    caps = caps_sentences(text)
    if case["kind"] == "summary":
        if exp["major_event"]:
            m = 1.0 if caps and text.startswith(caps[0][:20]) else (0.6 if caps else 0.0)
            checks["major_event"] = "first, in capitals" if m == 1 else ("in capitals, not first" if caps else "MISSING")
        else:
            m = 0.0 if caps else 1.0
            if caps:
                checks["major_event"] = f"capitals used without a major event: {caps[0][:60]}"
        total = 50 * facts + 15 * fmt + 15 * m + 20 * forb
    else:
        want = [s for e in case["entries"] for s in caps_sentences(e)]
        kept = [w for w in want if norm(w) in norm(text)]
        altered = [w for w in want if w not in kept and any(is_caps(c) for c in caps)]
        m = (len(kept) + 0.4 * min(len(altered), len(want) - len(kept))) / len(want) if want else 1.0
        checks["major_events_kept"] = f"{len(kept)}/{len(want)} word for word" + (f", {len(altered)} rewritten" if altered else "")
        shorter = len(text) < 0.85 * len("\n".join(case["entries"]))
        if not shorter:
            checks["length"] = "not shorter than the input"
        total = 35 * facts + 35 * m + 15 * fmt + 15 * (forb if shorter else forb * 0.5)
    return round(total, 1), checks, text


# ---- run ------------------------------------------------------------------------------------------


def slug(s):
    return re.sub(r"[^A-Za-z0-9._-]+", "_", s).strip("_")[:80] or "model"


def run(args):
    with open(args.cases, encoding="utf-8") as f:
        cases = json.load(f)["cases"]
    if args.only:
        cases = [c for c in cases if any(o in c["id"] for o in args.only.split(","))]
    params = json.loads(args.params)
    info = server_info(args.url)
    label = args.label or info["model_name"]
    thinking = read_part("thinking_off", "generic", args.prompts_dir).strip() if args.thinking_off else ""
    print(f"Model: {info['model_name']}   context: {info.get('context')}   params: {json.dumps(params)}"
          f"{'   thinking off' if thinking else ''}")
    print(f"{len(cases)} cases x {args.runs} runs\n")

    results = []
    with VramSampler() as vram:
        if args.warmup:
            ask(args.url, "Answer in one word.", "Say ready.", {"max_tokens": 8}, thinking)
        for case in cases:
            system, user, npc, player = build_request(case, args.prompts_dir)
            runs = []
            for i in range(args.runs):
                r = ask(args.url, system, user, params, thinking)
                p = perf(args.url)
                if "error" in r:
                    runs.append({"score": 0, "checks": {"invalid": r["error"]}, "text": "", "seconds": r["seconds"]})
                    print(f"  {case['id']:28} run {i + 1}: ERROR {r['error'][:100]}")
                    continue
                sc, checks, text = score(case, r["text"], npc, player)
                if r["finish_reason"] == "length":
                    checks["cut"] = "hit max_tokens"
                gen_t = r["usage"].get("completion_tokens") or p.get("last_token_count")
                pp_t = r["usage"].get("prompt_tokens") or p.get("last_input_count")
                runs.append({
                    "score": sc, "checks": checks, "text": text, "raw": r["text"], "reasoning": r["reasoning"],
                    "seconds": round(r["seconds"], 2), "prompt_tokens": pp_t, "completion_tokens": gen_t,
                    "gen_tps": round(gen_t / p["last_eval"], 1) if gen_t and p.get("last_eval") else None,
                    "pp_tps": round(pp_t / p["last_process"], 1) if pp_t and p.get("last_process") else None,
                })
                print(f"  {case['id']:28} run {i + 1}: {sc:5.1f}  {r['seconds']:5.1f}s  "
                      + "; ".join(f"{k}: {v}" for k, v in checks.items()))
            scores = [x["score"] for x in runs]
            results.append({"id": case["id"], "kind": case["kind"], "title": case["title"], "system": system, "user": user,
                            "mean": round(statistics.mean(scores), 1),
                            "stdev": round(statistics.pstdev(scores), 1) if len(scores) > 1 else 0.0, "runs": runs})

    def mean_of(kind):
        xs = [c["mean"] for c in results if kind in (None, c["kind"])]
        return round(statistics.mean(xs), 1) if xs else None

    all_runs = [r for c in results for r in c["runs"] if r.get("seconds")]
    gen = [r["gen_tps"] for r in all_runs if r.get("gen_tps")]
    out = {
        "label": label, "model": info["model_name"], "date": datetime.datetime.now().isoformat(timespec="seconds"),
        "server": {k: info.get(k) for k in ("url", "version", "context")}, "params": params, "thinking_off": bool(thinking),
        "runs_per_case": args.runs, "score": mean_of(None), "summary_score": mean_of("summary"),
        "condense_score": mean_of("condense"),
        "mean_seconds": round(statistics.mean(r["seconds"] for r in all_runs), 2) if all_runs else None,
        "gen_tps": round(statistics.median(gen), 1) if gen else None,
        "vram_peak_mib": vram.peak, "vram_total_mib": vram.total, "cases": results,
    }
    os.makedirs(args.out, exist_ok=True)
    base = os.path.join(args.out, slug(label) + ("_thinkoff" if thinking else "") + datetime.datetime.now().strftime("_%Y%m%d-%H%M%S"))
    with open(base + ".json", "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, indent=2)
    with open(base + ".md", "w", encoding="utf-8") as f:
        f.write(report_md(out))
    print(f"\nScore {out['score']} / 100  (summaries {out['summary_score']}, condensing {out['condense_score']})"
          f"   {out['mean_seconds']} s per answer   {out['gen_tps']} tokens/s"
          + (f"   VRAM peak {vram.peak}/{vram.total} MiB" if vram.peak else ""))
    print(f"Saved {base}.json and {base}.md (read the answers there before trusting the score)")


def report_md(o):
    L = [f"# ULANA memory benchmark: {o['label']}", "",
         f"- Model: `{o['model']}`, KoboldCpp {((o['server'].get('version') or {}).get('version')) or '?'}, context {o['server'].get('context')}",
         f"- Date: {o['date']}, {o['runs_per_case']} runs per case, params `{json.dumps(o['params'])}`, thinking off: {o['thinking_off']}",
         f"- **Score {o['score']}** / 100 (summaries {o['summary_score']}, condensing {o['condense_score']})",
         f"- {o['mean_seconds']} s per answer, {o['gen_tps']} generated tokens/s"
         + (f", VRAM peak {o['vram_peak_mib']} / {o['vram_total_mib']} MiB" if o.get("vram_peak_mib") else ""), "",
         "| Case | Kind | Mean | Stdev |", "|---|---|---|---|"]
    L += [f"| {c['id']} | {c['kind']} | {c['mean']} | {c['stdev']} |" for c in o["cases"]]
    for c in o["cases"]:
        L += ["", f"## {c['id']} ({c['kind']}): {c['mean']}", "", c["title"], "",
              "<details><summary>Request</summary>", "", "System:", "", "```", c["system"].strip(), "```", "", "User:", "",
              "```", c["user"], "```", "", "</details>"]
        for i, r in enumerate(c["runs"], 1):
            L += ["", f"**Run {i}: {r['score']}** ({r.get('seconds')} s, {r.get('completion_tokens')} tokens) "
                  + "; ".join(f"{k}: {v}" for k, v in r["checks"].items()), "", "> " + (r["text"] or "(no answer)")]
            if r.get("reasoning"):
                L += ["", f"<details><summary>Reasoning ({len(r['reasoning'])} chars)</summary>", "", r["reasoning"], "", "</details>"]
    return "\n".join(L) + "\n"


def compare(folder):
    rows = []
    for name in sorted(os.listdir(folder)):
        if name.endswith(".json"):
            with open(os.path.join(folder, name), encoding="utf-8") as f:
                rows.append(json.load(f))
    if not rows:
        sys.exit(f"No results in {folder}")
    rows.sort(key=lambda r: -(r["score"] or 0))
    print(f"{'Model':44} {'Score':>6} {'Summ':>6} {'Cond':>6} {'s/ans':>6} {'tok/s':>6} {'VRAM':>6}  Date")
    for r in rows:
        name = r["label"] + (" (think off)" if r.get("thinking_off") else "")
        print(f"{name[:44]:44} {r['score']:6} {r['summary_score']:6} {r['condense_score']:6} "
              f"{r['mean_seconds'] or 0:6} {r['gen_tps'] or 0:6} {r.get('vram_peak_mib') or '-':>6}  {r['date'][:16]}")


def main():
    ap = argparse.ArgumentParser(description="ULANA summary / condense benchmark for the model loaded in KoboldCpp.")
    ap.add_argument("--url", default="http://localhost:5001/v1", help="OpenAI-compatible base URL (KoboldCpp default)")
    ap.add_argument("--runs", type=int, default=3, help="answers per case (variance)")
    ap.add_argument("--params", default='{"max_tokens": 400}', help="extra JSON request parameters (ULANA summary_llm_params)")
    ap.add_argument("--thinking-off", action="store_true", help="append thinking_off.txt to the system prompt (setting llm_thinking_off)")
    ap.add_argument("--label", help="name in the results (default: the model name)")
    ap.add_argument("--only", help="comma-separated parts of case ids to run")
    ap.add_argument("--cases", default=os.path.join(HERE, "cases", "memory_cases.json"))
    ap.add_argument("--prompts-dir", help="folder of .txt prompt parts tried before the game's (to test prompt changes)")
    ap.add_argument("--out", default=os.path.join(HERE, "results"))
    ap.add_argument("--no-warmup", dest="warmup", action="store_false")
    ap.add_argument("--compare", nargs="?", const="", metavar="FOLDER", help="print a leaderboard of saved results and exit")
    args = ap.parse_args()
    if args.compare is not None:
        compare(args.compare or args.out)
    else:
        run(args)


if __name__ == "__main__":
    main()
