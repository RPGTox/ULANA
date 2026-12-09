#!/usr/bin/env python3
"""Builds model_recipes/catalog.json.

Developer only, run once (and again when a pin changes). Inputs:
  - models/<engine>/manifest.json and models/pocket_tts/languages_manifest.json: pinned sources and
    the produced files;
  - the developer folders holding the exact source files at the pinned revisions (sizes and SHA-256 of the
    sources are computed from them): <qwen-hf>/<repo>, <pocket>/weights/<lang>;
  - pocket-tts's language YAML files (pinned Hugging Face revisions), in the pocket-tts export venv.
Every output's size and SHA-256 come from the files in models/ (the reference results the conversions must equal).

Usage: python -I tools/models/make_catalog.py [--root .] --qwen-hf <folder> --pocket <folder>
"""
import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

LANGUAGES = ["english", "french", "german", "spanish", "italian", "portuguese", "dutch"]
POCKET_FP32 = ["text_conditioner.onnx", "mimi_encoder.onnx", "flow_lm_main.onnx", "flow_lm_flow.onnx", "mimi_decoder.onnx"]
POCKET_INT8 = ["flow_lm_main_int8.onnx", "flow_lm_flow_int8.onnx", "mimi_decoder_int8.onnx"]
POCKET_SUPPORT = ["tokenizer.model", "language.json", "language.tsv"]


def sha256(p: Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 24), b""):
            h.update(chunk)
    return h.hexdigest()


def manifest(p: Path):
    return json.loads(p.read_text(encoding="utf-8-sig"))


def file_entry(path_in_models: str, file: Path):
    return {"path": path_in_models, "bytes": file.stat().st_size, "sha256": sha256(file)}


def source(repo, rev, path, file: Path, gated=False):
    return {"repo": repo, "revision": rev, "path": path, "bytes": file.stat().st_size, "sha256": sha256(file),
            "gated": gated}


def split_source(s: str):
    repo, rev = s.split("@")
    return repo, rev


# What ULANA loads (src/core/tts/model_catalog.cpp): the other files of the repositories are never downloaded.
KOKORO_SKIP = {"onnx/model.onnx", "onnx/model_q8f16.onnx"}


def kokoro(models: Path):
    entries = [e for e in manifest(models / "kokoro" / "manifest.json") if e["file"] not in KOKORO_SKIP]
    sources, outputs = [], []
    for e in entries:
        repo, rev = split_source(e["source"])
        sources.append({"repo": repo, "revision": rev, "path": e["file"], "bytes": e["bytes"], "sha256": e["sha256"],
                        "gated": False})
        outputs.append({"path": "kokoro/" + e["file"], "bytes": e["bytes"], "sha256": e["sha256"]})
    return {"id": "kokoro", "role": "voice_design", "kind": "download", "display_name": "Kokoro-82M",
            "licence": "apache-2.0-kokoro", "recommended": True, "needs": [], "sources": sources,
            "variants": {"default": {"default": True, "outputs": outputs}},
            "manifest": {"file": "kokoro/manifest.json", "entries": entries}}


def whisper(models: Path):
    out = []
    for e in manifest(models / "whisper" / "manifest.json"):
        repo, rev = split_source(e["source"])
        name = e["file"].replace("ggml-", "").replace(".bin", "")  # base-q5_1
        mid = "whisper_" + name.split("-")[0]
        src = {"repo": repo, "revision": rev, "path": e["file"], "bytes": e["bytes"], "sha256": e["sha256"], "gated": False}
        out.append({"id": mid, "role": "speech_recognition", "kind": "download",
                    "display_name": f"Whisper {name.split('-')[0]} ({name.split('-')[1]})", "licence": "mit-whisper",
                    "recommended": mid == "whisper_small", "needs": [], "setting_value": name, "sources": [src],
                    "variants": {"default": {"default": True, "outputs": [{"path": "whisper/" + e["file"],
                                                                          "bytes": e["bytes"], "sha256": e["sha256"]}]}},
                    "manifest": {"file": "whisper/manifest.json", "entries": [e]}})
    return out


QWEN = {
    "qwen3_tokenizer": ("support", "Qwen3-TTS speech tokenizer", "tokenizer", ["model.safetensors", "config.json"]),
    "qwen3_base_0_6b": ("voice_cloning", "Qwen3-TTS Base 0.6B", "base-0.6b",
                        ["model.safetensors", "config.json", "vocab.json", "merges.txt", "tokenizer_config.json"]),
    "qwen3_voicedesign_1_7b": ("voice_design", "Qwen3-TTS VoiceDesign 1.7B", "voicedesign-1.7b",
                               ["model.safetensors", "config.json", "vocab.json", "merges.txt", "tokenizer_config.json"]),
}
# The files ULANA loads (model_catalog.hpp): Q8_0 models and the F16 speech tokenizer.
QWEN_TYPE = {"qwen3_tokenizer": "f16"}


def qwen(models: Path, hf: Path):
    entries = manifest(models / "qwen3_tts" / "manifest.json")
    out = []
    for mid, (role, display, model_key, files) in QWEN.items():
        rows = [e for e in entries if e["model"] == model_key and e["type"] == QWEN_TYPE.get(mid, "q8_0")]
        if not rows:
            print(f"warning: no {model_key} in the qwen3 manifest", file=sys.stderr)
            continue
        repo, rev = split_source(rows[0]["source"])
        folder = hf / repo.replace("/", "--")
        sources = [source(repo, rev, f, folder / f) for f in files]
        variants = {}
        for e in rows:
            variants[e["type"]] = {"default": True,
                                   "outputs": [file_entry("qwen3_tts/" + e["file"], models / "qwen3_tts" / e["file"])]}
        out.append({"id": mid, "role": role, "kind": "qwen3_convert", "display_name": display,
                    "licence": "apache-2.0-qwen", "recommended": False,
                    "needs": [] if mid == "qwen3_tokenizer" else ["qwen3_tokenizer"],
                    "convert": {"target": "tokenizer" if mid == "qwen3_tokenizer" else "tts"},
                    "sources": sources, "variants": variants,
                    "manifest": {"file": "qwen3_tts/manifest.json", "entries": rows}})
    return out


def pocket_pins(venv_site: Path, lang: str):
    text = (venv_site / "pocket_tts" / "config" / f"{lang}.yaml").read_text(encoding="utf-8")
    w = re.search(r"^weights_path: hf://([^/]+/[^/]+)/(\S+)@([0-9a-f]{40})", text, re.M)
    t = re.search(r"tokenizer_path: hf://([^/]+/[^/]+)/(\S+)@([0-9a-f]{40})", text)
    return w.groups(), t.groups()


def pocket(root: Path, models: Path, pocket_dir: Path):
    site = pocket_dir / ".venv" / "Lib" / "site-packages"
    langs = {e["language"]: e for e in manifest(models / "pocket_tts" / "languages_manifest.json")}
    out = []
    for lang in LANGUAGES:
        (wrepo, wpath, wrev), (trepo, tpath, trev) = pocket_pins(site, lang)
        weights = pocket_dir / "weights" / lang / "model.safetensors"
        tok_json = pocket_dir / "weights" / lang / "tokenizer.json"
        if sha256(weights) != langs[lang]["weights_sha256"]:
            raise SystemExit(f"{lang}: local weights differ from the reference manifest")
        sources = [source(wrepo, wrev, wpath, weights, gated=True), source(trepo, trev, tpath, tok_json)]
        d = models / "pocket_tts" / lang
        fp32 = [file_entry(f"pocket_tts/{lang}/{f}", d / f) for f in POCKET_FP32 + POCKET_SUPPORT]
        int8 = [file_entry(f"pocket_tts/{lang}/{f}", d / f) for f in POCKET_INT8]
        templates = [{"graph": Path(g).stem, "template": f"pocket_tts/{Path(g).stem}.onnxt",
                      "map": f"pocket_tts/{Path(g).stem}.map.json"} for g in POCKET_FP32 + POCKET_INT8]
        out.append({"id": f"pocket_tts:{lang}", "role": "voice_cloning", "kind": "pocket_convert",
                    "display_name": f"Pocket TTS ({lang.capitalize()})", "language": lang,
                    "licence": "cc-by-4.0-kyutai", "recommended": True, "needs": [], "sources": sources,
                    "variants": {"fp32": {"default": True, "outputs": fp32},
                                 "int8": {"default": False, "adds_to": "fp32", "outputs": int8}},
                    "templates": templates,
                    "manifest": {"file": "pocket_tts/languages_manifest.json", "key": "language",
                                 "entries": [langs[lang]]}})
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    ap.add_argument("--qwen-hf", required=True)
    ap.add_argument("--pocket", required=True)
    a = ap.parse_args()
    root = Path(a.root).resolve()
    models = root / "models"
    catalog = {"format": 1, "models": [kokoro(models)] + pocket(root, models, Path(a.pocket)) +
               qwen(models, Path(a.qwen_hf)) + whisper(models)}
    out = root / "model_recipes" / "catalog.json"
    out.write_text(json.dumps(catalog, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    print(f"{out}: {len(catalog['models'])} models")
    return 0


if __name__ == "__main__":
    sys.exit(main())
