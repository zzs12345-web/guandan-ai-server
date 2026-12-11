# guandan-ai-server

**Self-hosted Guandan (掼蛋) AI online play — a full 4-player graphical card game in your browser, humans + SOTA AI together on your own LAN / server, served entirely from Linux.**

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

## Highlights

- 🎮 **Full 4-player Guandan, humans + AI at one table** — real people and DanLM AI
  share a 2v2 game; friends join from a browser over **LAN or the internet**. Practice
  rooms auto-fill empty seats with AI robots.
- 🖼️ **Graphical browser UI** — a Cocos-powered card table: hand cards, play area,
  animations, card counter (记牌器), shop — a real game interface, not a text demo.
- 🧠 **SOTA AI opponent** — DanLM `dansformer_v1`, **#1 on the Botzone Guandan
  leaderboard**, learned purely from self-play RL with zero hand-crafted features.
- 🐧 **Runs on pure Linux** — no macOS/arm64 `.so` needed; the inference reproduction
  is **bit-exact** against the original engine (60/60 decisions, max Q diff `4.4e-6`).
- 🏠 **Your server, your rules** — self-hosted with accounts, gold/diamond economy,
  practice & friend rooms; nothing leaves your machine.
- 🔧 **Correct rules** — NiuMa with fixes for mixed-joker pairs, straight-flush
  wildcard gaps, three-joker triples, and more (see [`PATCHES.md`](niuma-server/PATCHES.md)).

> 一句话：在局域网/自己的服务器上，用浏览器开一桌掼蛋，真人和顶级 AI 混战，图形界面，开箱即用。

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


## Second AI scheme: endgame peek search (2026-12-11)

A second decision scheme lives beside the default DanLM brain and is selected at
startup — the default is unchanged pure DanLM.

```bash
./deploy/guandan.sh scheme          # show current scheme
./deploy/guandan.sh scheme peek18   # AI seats with <=18 cards search using all hands
./deploy/guandan.sh scheme danlm    # back to pure DanLM (default)
```

`peekN`: when the deciding AI seat holds **≤ N cards**, DanLM nominates its top-6
candidates, each is simulated to the end of the round with the **real hands of all
four seats** (deterministic DanLM continuation), and the best outcome is played.
Self-play A/B (search team vs default DanLM, single rounds): ≤18 cards → 85.0%
(120 rounds), ≤12 → 77.5%, ≤8 → 64.0%; the same search over *sampled* hidden hands
(no peeking) scores 42.5%, so the gain comes from the information, not the search.
Any missing data, state mismatch or exception falls back to the default DanLM path.
Every AI seat peeks by default, including the AI partner of a human seat
(`GUANDAN_PEEK_PARTNER=0` restores the old exemption). See `docs/peek-ai.md`.

## Known limitations

- DanLM tribute / return-tribute / `<Finished>` / wind-intercept tokens are not yet
  replicated (core play phase is exact; multi-round context slightly degraded).
- Client requires Cocos Creator to build (or use a prebuilt H5 bundle).

## Credits

Built on [DanLM](https://github.com/dashidhy/DanLM) (model + training) and
[NiuMa](https://github.com/niuma-wj/server) (game platform). See [`NOTICE`](NOTICE).
