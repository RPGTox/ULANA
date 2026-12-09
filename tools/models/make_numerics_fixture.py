#!/usr/bin/env python3
"""Reference vectors for the conversion numerics tests (tests/data/models/numerics_vectors.json).

Run twice (each venv has one of the libraries; the file is merged):
  <pocket-tts export venv>/Scripts/python.exe -I tools/models/make_numerics_fixture.py ort
  <Qwen3-TTS export venv>/Scripts/python.exe -I tools/models/make_numerics_fixture.py gguf
"""
import json
import sys
from pathlib import Path

import numpy as np

OUT = Path(__file__).resolve().parents[2] / "tests" / "data" / "models" / "numerics_vectors.json"


def inputs():
    rng = np.random.default_rng(20261122)
    vals = list(rng.normal(0, 0.05, 96).astype(np.float32))
    # Edge values: ties, tiny, subnormal halves, large, zeros, negatives.
    edge = [0.0, -0.0, 0.5, 1.5, 2.5, -2.5, 65504.0, 65519.0, 65520.0, 1e-8, 5.96e-8, 2.98e-8, 6.1e-5, 6.0e-5,
            1.0 / 3, -1.0 / 3, 3.0e-5, 1e-30, 123.456, -0.0001]
    return [float(x) for x in vals + [np.float32(e) for e in edge]]


def main():
    doc = json.loads(OUT.read_text()) if OUT.exists() else {}
    x = np.array(inputs(), dtype=np.float32)
    doc["input"] = [float(v) for v in x]
    doc["input_bits"] = [int(v) for v in x.view(np.uint32)]
    doc["f16_bits"] = [int(v) for v in x.astype(np.float16).view(np.uint16)]
    if sys.argv[1] == "ort":
        from onnxruntime.quantization.quant_utils import compute_scale_zp, quantize_nparray, get_qmin_qmax_for_qType
        from onnx import TensorProto
        w = x[:96].reshape(3, 32)
        qmin, qmax = get_qmin_qmax_for_qType(TensorProto.INT8, reduce_range=False, symmetric=True)
        zp, scale = compute_scale_zp(np.array(w.min(), dtype=np.float32), np.array(w.max(), dtype=np.float32), qmin, qmax,
                                     symmetric=True)
        q = quantize_nparray(TensorProto.INT8, w, scale, zp)
        doc["ort_scale_bits"] = int(np.array(scale, dtype=np.float32).view(np.uint32))
        doc["ort_q"] = [int(v) for v in q.reshape(-1)]
    else:
        from gguf.quants import quantize
        from gguf import GGMLQuantizationType
        blocks = x[:(len(x) // 32) * 32].reshape(-1, 32)
        q = quantize(blocks, GGMLQuantizationType.Q8_0)
        doc["q8_0_input_count"] = int(blocks.size)
        doc["q8_0_bytes"] = list(np.asarray(q).reshape(-1).view(np.uint8).tolist())
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(doc) + "\n", encoding="utf-8", newline="\n")
    print(f"{OUT}: {sys.argv[1]} vectors written")


if __name__ == "__main__":
    main()
