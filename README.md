# guandan-ai-server

**Self-hosted Guandan (掼蛋) AI online play — humans vs. DanLM, served entirely from Linux.**

Play the [DanLM](https://github.com/dashidhy/DanLM) `dansformer_v1` reinforcement-learning
Guandan model against real people in a browser, on your own Linux box. This project
bundles:

- 🐧 **DanLM Linux inference** — a pure-PyTorch reproduction of the model's inference
  path, so it runs on Linux **without the original macOS/arm64 `danzero` `.so`** binaries.
  Validated **bit-exact** against the original engine (60/60 decisions, max Q diff `4.4e-6`).
- 🎮 **NiuMa game platform** — the open-source [NiuMa](https://github.com/niuma-wj/server)
  C++ server + Cocos client (MIT), with bug fixes and an account/economy system added
  (see [`niuma-server/PATCHES.md`](niuma-server/PATCHES.md)).
- 🔌 **AI sidecar** — a FastAPI service that turns the server's protocol messages into
  DanLM decisions (`sidecar/`), with a safe fallback.
- 🚀 **Deployment** — management script, config samples, nginx, and a full setup guide
  (`deploy/`).

> **Non-commercial.** This project includes the DanLM inference reproduction, which
> inherits the upstream **non-commercial** license. Research / personal / educational /
> evaluation use only. **No model weights are redistributed** — download them from
> upstream DanLM. See [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE). Community project,
> not an official DanLM/NiuMa release.

## Architecture

```
Browser (Cocos H5 client)
   │  HTTP :18080 (login/room)   WS :9098 (game)
   ▼
NiuMa C++ server ──HTTP /predict──► AI sidecar (FastAPI :8800)
   (MySQL)                            └─ DanLM dansformer_v1 (PyTorch, Linux)
   ▲
   └─ nginx :80 serves client + proxies API/WS
```

The C++ server emits the OpenGuanDan protocol and asks the sidecar for each AI
decision. The sidecar keeps a per-(room, seat) token state machine, encodes the
server's authoritative `actionList`, and lets DanLM rank the candidates.

## Repository layout

```
danlm/            DanLM Linux inference: model.py, encoder.py, combos.py
sidecar/          server.py (FastAPI /predict) + danlm_adapter.py + requirements
niuma-server/     NiuMa C++ server source (MIT) + our fixes (PATCHES.md)
client/           NiuMa Cocos client source (MIT) + our fixes
deploy/           guandan.sh, setup.md, server.ini.example, nginx.conf
examples/         selfplay.py — four DanLM agents play a full game (no server)
docs/             architecture.md, danlm-encoding.md
models/           put dansformer_v1_best_eval.pt here (not included)
```

## Quickstart

```bash
# 1) Python env
python3 -m venv .venv && . .venv/bin/activate
pip install -r sidecar/requirements.txt

# 2) Weights (from upstream DanLM, non-commercial license)
mkdir -p models
#    download ckpts/DanLM_v1/dansformer_v1_best_eval.pt → models/
export DANLM_CKPT=$PWD/models/dansformer_v1_best_eval.pt

# 3) Watch four DanLM agents play (no server needed)
python examples/selfplay.py

# 4) Full online-play stack: see deploy/setup.md
./deploy/guandan.sh build      # build C++ server
./deploy/guandan.sh start      # server + sidecar
./deploy/guandan.sh status
```

Full deployment (MySQL, client build, nginx) is in **[`deploy/setup.md`](deploy/setup.md)**.

## The DanLM Linux reproduction

The original repo ships `danzero` as macOS/Python-3.12 `.so` files that cannot be
imported on Linux. `danlm/` reconstructs the inference path in pure PyTorch:

- `model.py` — Dansformer (SiLU MLPs, RoPE + per-head QK-norm, pre-norm); loads the
  original checkpoint with `strict=True` (53 tensors).
- `encoder.py` — 91-token vocabulary, 134-dim `[hand 54 | action 80]` features,
  `DanTokenizer` event→token state machine.
- `combos.py` — Guandan move enumeration + comparison rules.

Validation against the original engine: **60/60** decisions reproduce the original
Q-values (max abs diff `4.4e-6`), token stream 60/60 exact, feature round-trip
2242/2242 exact. Details in [`docs/danlm-encoding.md`](docs/danlm-encoding.md).

Also contributed upstream: [dashidhy/DanLM#7](https://github.com/dashidhy/DanLM/pull/7).

## Known limitations

- DanLM tribute / return-tribute / `<Finished>` / wind-intercept tokens are not yet
  replicated (core play phase is exact; multi-round context slightly degraded).
- Client requires Cocos Creator to build (or use a prebuilt H5 bundle).

## Credits

Built on [DanLM](https://github.com/dashidhy/DanLM) (model + training) and
[NiuMa](https://github.com/niuma-wj/server) (game platform). See [`NOTICE`](NOTICE).
