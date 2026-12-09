# tools/models

Developer scripts (run once by the developer; the user never needs Python):

| Script | Python environment | What |
|---|---|---|
| `make_catalog.py` | any Python 3 | builds `model_recipes/catalog.json` from `models/*/manifest.json` |
| `make_pocket_templates.py` | pocket-tts 3 export (torch, safetensors) | templates + hole maps from the reference export; FAILS if a weight byte would ship |
| `make_gguf_fixture.py` | Qwen3-TTS export (gguf, numpy) | small gguf-py file + numerics vectors for the tests |

Run with `python -I` (isolated mode). Check script: `check_models.ps1` (SHA-256 of installed models vs the
catalog, PASS / FAIL).
