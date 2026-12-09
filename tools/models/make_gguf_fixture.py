#!/usr/bin/env python3
"""Fixtures for the Qwen3 conversion unit tests, made with the real tools in the Qwen3 dev venv:
  - tests/data/models/tiny.gguf: a small file written by gguf-py (keys of every type used, F32 / F16 / Q8_0 tensors);
  - tests/data/models/qwen3_names.json: every tensor name of the official safetensors (headers only) with the GGUF
    name the Python converters give it (or null when they skip it).
Usage: python -I tools/models/make_gguf_fixture.py <folder of the official models, one <org>--<name> folder each>"""
import importlib.util
import json
import re
import struct
import sys
from pathlib import Path

import numpy as np
import gguf

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tests" / "data" / "models"


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "third_party" / "qwen3-tts.cpp" / "scripts" / f"{name}.py")
    m = importlib.util.module_from_spec(spec)
    sys.argv = [name]
    spec.loader.exec_module(m)
    return m


def header_names(path):
    with open(path, "rb") as f:
        n = struct.unpack("<Q", f.read(8))[0]
        h = json.loads(f.read(n))
    return sorted(k for k in h if k != "__metadata__")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    hf = Path(sys.argv[1])  # read before load(), which replaces sys.argv
    OUT.mkdir(parents=True, exist_ok=True)
    w = gguf.GGUFWriter(path=None, arch="tiny")
    w.add_name("Tiny")
    w.add_type(gguf.GGUFType.MODEL)
    w.add_file_type(gguf.LlamaFileType.MOSTLY_Q8_0)
    w.add_uint32("tiny.count", 7)
    w.add_float32("tiny.rate", 12.5)
    w.add_array("tiny.ints", [8, 5, 4, 3])
    w.add_array("tiny.words", ["a", "bé", "<|x|>"])
    w.add_string("tiny.empty", "")  # skipped by gguf-py
    w.add_uint32("tiny.count", 9)    # overwritten in place
    rng = np.random.default_rng(7)
    a = rng.normal(0, 1, 3).astype(np.float32)
    b = rng.normal(0, 1, (2, 4)).astype(np.float32)
    c = rng.normal(0, 0.1, (2, 64)).astype(np.float32)
    w.add_tensor("a.bias", a)
    w.add_tensor("b.weight", b.astype(np.float16))
    w.add_tensor("c.weight", gguf.quants.quantize(c, gguf.GGMLQuantizationType.Q8_0), raw_dtype=gguf.GGMLQuantizationType.Q8_0)
    w.write_header_to_file(path=OUT / "tiny.gguf")
    w.write_kv_data_to_file()
    w.write_tensors_to_file()
    w.close()
    (OUT / "tiny_gguf_inputs.json").write_text(json.dumps({"a": a.tolist(), "b": b.tolist(), "c": c.tolist()}) + "\n")

    tts = load("convert_tts_to_gguf").Qwen3TTSConverter
    tok = load("convert_tokenizer_to_gguf").Qwen3TTSTokenizerConverter
    names = {}
    for repo, cls, target in (("Qwen--Qwen3-TTS-12Hz-0.6B-Base", tts, "tts"), ("Qwen--Qwen3-TTS-12Hz-1.7B-VoiceDesign", tts, "tts"),
                              ("Qwen--Qwen3-TTS-Tokenizer-12Hz", tok, "tokenizer")):
        obj = cls.__new__(cls)  # only the name mapping is used (no config, no weights)
        entries = []
        for n in header_names(hf / repo / "model.safetensors"):
            g = obj._map_tensor_name(n)
            q = None
            if g is not None and target == "tts":
                q = obj._should_quantize(g)
            entries.append({"hf": n, "gguf": g, "quantize": q})
        names[repo] = {"target": target, "tensors": entries}
    (OUT / "qwen3_names.json").write_text(json.dumps(names) + "\n", encoding="utf-8", newline="\n")
    print("tiny.gguf and qwen3_names.json written")


if __name__ == "__main__":
    main()
