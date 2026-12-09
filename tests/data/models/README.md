# Test fixtures for model downloads and conversions

Small files only; none contains real model weights.

- `tiny.gguf`, `tiny_gguf_inputs.json`: a small file written by gguf-py and its input values, for the GGUF writer
  test (`tools/models/make_gguf_fixture.py`).
- `qwen3_names.json`: tensor names of the official Qwen3-TTS safetensors (headers only) and their GGUF names, for the
  mapping test (same script).
- `numerics_vectors.json`: inputs and reference outputs of the f16, int8 and Q8_0 numerics tests
  (`tools/models/make_numerics_fixture.py`).
