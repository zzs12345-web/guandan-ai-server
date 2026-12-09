# Setup & Deployment

Self-hosted Guandan AI online play: humans (browser) vs DanLM (Linux).

## Architecture

```
Browser (Cocos H5 client)
   │  HTTP 18080 (login/room)  +  WS 9098 (game)
   ▼
NiuMa C++ server ──HTTP /predict──► AI sidecar (FastAPI :8800)
   (niuma-server, MySQL)              └─ DanLM dansformer_v1 (PyTorch)
   ▲
   └─ nginx :80/:81 serves the built client + proxies API/WS
```

## Prerequisites

- Linux x86_64, build tools (`cmake`, `make`, `g++`), MySQL server.
- Python 3.10+ with a venv; `pip install -r sidecar/requirements.txt`
  (torch CPU is enough).
- DanLM weights: download `dansformer_v1_best_eval.pt` from
  [dashidhy/DanLM](https://github.com/dashidhy/DanLM) (`ckpts/DanLM_v1/`),
  put it at `models/dansformer_v1_best_eval.pt` (or set `DANLM_CKPT`).
  **Non-commercial license — comply with upstream terms.**
- Cocos Creator (to build the client) — or use a prebuilt H5 bundle.

## 1. Build the C++ server

```bash
./deploy/guandan.sh build      # cmake + make → niuma-server/build/Server/Server
```

Third-party deps are vendored in `niuma-server/3rdpart`. If cmake misses system
libs, install the usual build deps (e.g. `libmysqlclient-dev`, `libssl-dev`).

## 2. Configure

Copy and edit the server config (created under `niuma-server/build/Server/`):

```bash
cp deploy/server.ini.example niuma-server/build/Server/server.ini
```

Key fields: `[Mysql] host` (note the `tcp://` prefix), `[Http] port=18080`,
`[Websocket] port=9098`, `[Server] port=10086`, `[Admin] key`. The schema is
auto-created/migrated on first request. Set the client-facing host in
`/config.json` (`httpHost`/`serverHost`/`wsUrl`) to your reachable address.

## 3. Run server + sidecar

```bash
export DANLM_CKPT=$PWD/models/dansformer_v1_best_eval.pt
export PYTHON=$PWD/.venv/bin/python        # your venv with torch+fastapi
./deploy/guandan.sh start                  # server + sidecar
./deploy/guandan.sh status
```

## 4. Build & serve the client

Open `client/` in Cocos Creator, build for Web (H5). Point the client bootstrap
(`assets/.../Load.ts`) at your server address. Serve the built bundle with nginx
(see `deploy/nginx.conf`), proxying `/config.json`, the HTTP API (18080) and the
WebSocket (9098) to the C++ server.

## 5. Play

Register an account in the browser, create a practice room — the AI seats are
filled by robots driven by the sidecar's DanLM brain. Watch the sidecar log:

```bash
tail -f /tmp/guandan-sidecar.log     # ... actIndex=N [danlm]
```

## Troubleshooting

- **Sidecar falls back to `[fallback]`**: DanLM not loaded — check `DANLM_CKPT`,
  torch install, and `/health` (`"danlm": true` expected).
- **"login expired" on room entry**: client device clock drift; the server
  signature tolerance is 300s (see PATCHES.md). Sync the device clock.
- **Blank hand cards**: ensure you use this fork's client (the `CardLayout`
  null-slot fix), not upstream.
- **Port conflicts**: only manage services via `deploy/guandan.sh` (no bare
  `nohup`/`systemctl`), so stale processes don't hold ports.
