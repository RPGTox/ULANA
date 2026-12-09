#!/usr/bin/env python3
"""Pocket TTS weight-less templates.

Developer only, once, in the reference export venv: for every graph of that export (fp32 and
int8), cut out the bytes of every weight and write
    model_recipes/pocket_tts/<graph>.onnxt     the graph bytes outside the holes, concatenated
    model_recipes/pocket_tts/<graph>.map.json  the holes: offset in the output, length, source tensor, transform, type
Proofs, or the script fails and writes nothing:
  1. every float / int8 initializer of a graph is a hole whose bytes come from the language's model.safetensors
     (copy, transpose or reshape; int8 = ONNX Runtime's dynamic quantization of it; its scale too);
  2. no initializer left in a template holds weight data (each one is checked against the weights);
  3. filling the template from each of the seven languages' weights gives the reference file byte for byte, and the seven
     languages share one template per graph.

Usage: python -I tools/models/make_pocket_templates.py [--root .] --pocket <folder holding weights/<language>>
"""
import argparse
import json
import sys
from pathlib import Path

import numpy as np
from safetensors.numpy import load_file as load_np

LANGUAGES = ["english", "french", "german", "spanish", "italian", "portuguese", "dutch"]
GRAPHS = ["text_conditioner", "mimi_encoder", "flow_lm_main", "flow_lm_flow", "mimi_decoder",
          "flow_lm_main_int8", "flow_lm_flow_int8", "mimi_decoder_int8"]
FLOAT, INT8 = 1, 3  # TensorProto data types


# ---- minimal protobuf walk: offsets of every initializer's raw_data ----------------------------------------------
def varint(b, i):
    v = s = 0
    while True:
        c = b[i]
        i += 1
        v |= (c & 0x7F) << s
        s += 7
        if c < 0x80:
            return v, i


def fields(b, start, end):
    i = start
    while i < end:
        key, i = varint(b, i)
        num, wt = key >> 3, key & 7
        if wt == 0:
            v, i = varint(b, i)
            yield num, wt, v, None
        elif wt == 1:
            yield num, wt, None, (i, i + 8)
            i += 8
        elif wt == 2:
            n, i = varint(b, i)
            yield num, wt, None, (i, i + n)
            i += n
        elif wt == 5:
            yield num, wt, None, (i, i + 4)
            i += 4
        else:
            raise SystemExit(f"unsupported wire type {wt}")


def parse_tensor(b, span, default_name):
    """(name, data_type, dims, raw_start, raw_end) of a TensorProto; only raw_data is supported for data."""
    name, dt, dims, raw = default_name, None, [], None
    for tnum, twt, tv, tspan in fields(b, *span):
        if tnum == 1:
            if twt == 0:
                dims.append(tv)
            else:  # packed dims
                j = tspan[0]
                while j < tspan[1]:
                    d, j = varint(b, j)
                    dims.append(d)
        elif tnum == 2:
            dt = tv
        elif tnum == 8:
            name = b[tspan[0]:tspan[1]].decode("utf-8") or default_name
        elif tnum == 9:
            raw = tspan
        elif tnum == 4 and twt == 2 and dt == 1:
            raw = tspan  # packed float_data: little-endian float32, the same bytes as raw_data (int8 scales)
        elif tnum in (4, 5, 6, 7, 10, 11, 12, 13, 14):
            if twt == 2 and tspan[1] > tspan[0]:
                if dt in (1, 3) and len(dims) and all(dims):
                    raise SystemExit(f"tensor {name}: typed data field {tnum} (only raw_data is supported)")
    if raw is None:
        raw = (span[1], span[1])  # no raw data (empty, or small typed data left in the template)
    return name, dt, dims, raw[0], raw[1]


def initializers(b):
    """Every tensor with data in the graph: ModelProto.graph(7).initializer(5) and the tensors held by node
    attributes (Constant nodes), as (name, data_type, dims, raw_start, raw_end). Subgraphs are refused."""
    out = []
    for num, wt, _, span in fields(b, 0, len(b)):
        if num != 7 or wt != 2:
            continue
        node_no = 0
        for gnum, gwt, _, gspan in fields(b, *span):
            if gnum == 1 and gwt == 2:
                node_no += 1
                for anum, awt, _, aspan in fields(b, *gspan):
                    if anum == 5 and awt == 2:
                        for f, w, _, sp in fields(b, *aspan):
                            if f in (6, 11) and w == 2:
                                raise SystemExit("a node attribute holds a graph: not supported")
                            if f in (5, 10) and w == 2:
                                out.append(parse_tensor(b, sp, f"constant_{node_no}"))
            elif gnum == 5 and gwt == 2:
                out.append(parse_tensor(b, gspan, "initializer"))
    return out


# ---- numerics, as ONNX Runtime's quantize_dynamic(QInt8, MatMul) and numpy --------------------------------------
def ort_scale(w):
    w = w.astype(np.float32)
    rmin = np.minimum(w.min(), np.float32(0))
    rmax = np.maximum(w.max(), np.float32(0))
    absmax = np.maximum(np.abs(rmin), np.abs(rmax))
    scale = np.array((np.float64(absmax) - np.float64(-absmax)) / np.float64(254.0))
    if scale < np.finfo(np.float32).tiny:
        return np.float32(1.0)
    return scale.astype(np.float32)


def ort_quant(w, scale):
    q = (w.astype(np.float32) / scale).round()
    np.clip(q, -128, 127, out=q)
    return q.astype(np.int8)


def transformed(src, transform, shape):
    if transform == "copy":
        return src
    if transform == "transpose":
        return src.T
    return src.reshape(shape)


def find_source(a, weights, by_size):
    """(tensor, transform) such that transform(weights[tensor]) == a (float32), or None."""
    for name in by_size.get(a.size, []):
        s = weights[name]
        if s.shape == a.shape and np.array_equal(s, a):
            return name, "copy"
        if s.ndim == 2 and s.T.shape == a.shape and np.array_equal(s.T, a):
            return name, "transpose"
        if np.array_equal(s.reshape(-1), a.reshape(-1)):
            return name, "reshape"
    return None


def build(graph_bytes, weights):
    """Holes of one graph, the template, and the non-hole initializers (for proof 2)."""
    from onnx import TensorProto  # noqa
    by_size = {}
    for k, v in weights.items():
        by_size.setdefault(v.size, []).append(k)
    inits = initializers(graph_bytes)
    by_name = {n: (dt, dims, s, e) for n, dt, dims, s, e in inits}
    holes, kept = [], []
    for name, dt, dims, s, e in inits:
        raw = graph_bytes[s:e]
        shape = tuple(dims)
        hole = None
        if dt == FLOAT and e > s:
            a = np.frombuffer(raw, dtype="<f4").reshape(shape)
            hit = find_source(a, weights, by_size)
            if hit:
                hole = {"tensor": hit[0], "transform": hit[1], "out_type": "f32"}
            elif name.endswith("_scale") and name[:-6] + "_quantized" in by_name:
                hole = {"scale_of": name[:-6] + "_quantized"}  # resolved below
        elif dt == INT8 and e > s and name.endswith("_quantized"):
            q = np.frombuffer(raw, dtype=np.int8).reshape(shape)
            for cand in by_size.get(q.size, []):
                src = weights[cand]
                for tr in ("copy", "transpose", "reshape"):
                    if tr == "transpose" and src.ndim != 2:
                        continue
                    t = transformed(src, tr, shape)
                    if t.shape != shape and tr != "reshape":
                        continue
                    if np.array_equal(ort_quant(t.reshape(shape), ort_scale(t)), q):
                        hole = {"tensor": cand, "transform": tr, "out_type": "int8"}
                        break
                if hole:
                    break
        if hole:
            hole.update({"name": name, "out_offset": s, "length": e - s, "shape": list(shape)})
            holes.append(hole)
        else:
            kept.append((name, dt, shape, raw))
    # Scales: the scale of their quantized weight.
    q_holes = {h["name"]: h for h in holes if h.get("out_type") == "int8"}
    for h in holes:
        if "scale_of" in h:
            q = q_holes.get(h.pop("scale_of"))
            if not q:
                raise SystemExit(f"{h['name']}: scale without its quantized weight")
            h.update({"tensor": q["tensor"], "transform": q["transform"], "out_type": "int8_scale",
                      "weight_shape": q["shape"]})
    holes.sort(key=lambda h: h["out_offset"])
    template = bytearray()
    at = 0
    for h in holes:
        template += graph_bytes[at:h["out_offset"]]
        at = h["out_offset"] + h["length"]
    template += graph_bytes[at:]
    return holes, bytes(template), kept


def fill(template, holes, total, weights):
    """The reference filler (the C++ converter does the same)."""
    out = bytearray()
    t_at = 0
    o_at = 0
    for h in holes:
        n = h["out_offset"] - o_at
        out += template[t_at:t_at + n]
        t_at += n
        src = weights[h["tensor"]]
        if h["out_type"] == "f32":
            data = np.ascontiguousarray(transformed(src, h["transform"], tuple(h["shape"])), dtype="<f4").tobytes()
        else:
            shape = tuple(h["weight_shape"] if h["out_type"] == "int8_scale" else h["shape"])
            w = transformed(src, h["transform"], shape).reshape(shape)
            scale = ort_scale(w)
            data = (np.array(scale, dtype="<f4").tobytes() if h["out_type"] == "int8_scale"
                    else np.ascontiguousarray(ort_quant(w, scale)).tobytes())
        if len(data) != h["length"]:
            raise SystemExit(f"{h['name']}: {len(data)} bytes made, {h['length']} expected")
        out += data
        o_at = h["out_offset"] + h["length"]
    out += template[t_at:]
    if len(out) != total:
        raise SystemExit(f"filled size {len(out)} != {total}")
    return bytes(out)


def load_weights(path):
    import torch
    from safetensors.torch import load_file
    return {k: v.to(torch.float32).numpy() for k, v in load_file(str(path)).items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    ap.add_argument("--pocket", required=True)
    a = ap.parse_args()
    root = Path(a.root).resolve()
    models = root / "models" / "pocket_tts"
    out_dir = root / "model_recipes" / "pocket_tts"
    weights = {lang: load_weights(Path(a.pocket) / "weights" / lang / "model.safetensors") for lang in LANGUAGES}
    results = {}
    for g in GRAPHS:
        ref = None
        for lang in LANGUAGES:
            data = (models / lang / f"{g}.onnx").read_bytes()
            holes, template, kept = build(data, weights[lang])
            # Proof 2: what stays in the template holds no weight data.
            blob = b"".join(np.ascontiguousarray(v, dtype="<f4").tobytes() for v in weights[lang].values())
            for name, dt, shape, raw in kept:
                if len(raw) >= 16 and blob.find(raw) >= 0:
                    raise SystemExit(f"{g}/{lang}: {name} {shape} holds weight bytes")
            # Proof 3: the filled template is the reference file.
            if fill(template, holes, len(data), weights[lang]) != data:
                raise SystemExit(f"{g}/{lang}: filling the template does not give the reference file")
            key = [(h["name"], h["out_offset"], h["length"], h["tensor"], h["transform"], h["out_type"]) for h in holes]
            if ref is None:
                ref = (template, holes, key, len(data), kept)
            elif ref[0] != template or ref[2] != key:
                raise SystemExit(f"{g}: {lang} does not share {LANGUAGES[0]}'s template")
            print(f"  {g:20s} {lang:10s} {len(holes):4d} holes, template {len(template):9d} bytes: OK", flush=True)
        results[g] = ref
    out_dir.mkdir(parents=True, exist_ok=True)
    for g, (template, holes, _, total, kept) in results.items():
        (out_dir / f"{g}.onnxt").write_bytes(template)
        doc = {"format": 1, "graph": g, "output_bytes": total,
               "kept_initializers": [{"name": n, "bytes": len(r)} for n, _, _, r in kept],
               "holes": [{k: h[k] for k in ("name", "out_offset", "length", "tensor", "transform", "out_type", "shape",
                                            "weight_shape") if k in h} for h in holes]}
        (out_dir / f"{g}.map.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8", newline="\n")
    print(f"templates written to {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
