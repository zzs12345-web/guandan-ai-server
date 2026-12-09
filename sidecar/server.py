# -*- coding: utf-8 -*-
"""Guandan AI sidecar — DanLM (dansformer) brain over HTTP.

The NiuMa C++ server POSTs each OpenGuanDan protocol message here; this service
maintains a per-(room, seat) DanLM token state machine and returns the chosen
action index for `play` decisions.

Primary brain: DanLM `dansformer_v1` (Linux PyTorch reproduction, see ../danlm).
Fallback: a minimal safe rule (pass when following; smallest single when leading)
used only if the model errors. Optional stronger fallbacks (competition baselines)
can be wired in from the upstream DanLM repo's `baselines/` if desired.

Env:
  DANLM_CKPT   path to dansformer_v1_best_eval.pt (download from dashidhy/DanLM)
  GUANDAN_DANLM=0  disable the model (use safe fallback only)

Run:
  pip install -r requirements.txt
  DANLM_CKPT=/path/to.pt python server.py --port 8800
"""
import argparse
import logging
import os
import sys
import threading
import time

# make the repo-root `danlm` package importable
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

logging.basicConfig(level=logging.INFO,
                    format="%(asctime)s %(levelname)s %(name)s: %(message)s")
logger = logging.getLogger("guandan.sidecar")

DANLM_ENABLED = os.environ.get("GUANDAN_DANLM", "1") != "0"
_brain = None
if DANLM_ENABLED:
    try:
        from danlm_adapter import get_brain
        _brain = get_brain()
    except Exception as e:  # pragma: no cover
        logger.warning("DanLM unavailable, using safe fallback only: %s", e)

_sessions_lock = threading.Lock()
_last_access = {}
SESSION_TTL = 3600.0


def safe_fallback(msg):
    """Minimal legal action without the model: pass when following, single when leading."""
    actions = msg.get("actionList", [])
    if not actions:
        return 0
    ga = msg.get("greaterAction")
    leading = (ga is None) or (isinstance(ga, list) and ga and ga[0] == "PASS")
    if not leading:
        return 0  # PASS is index 0
    for i, a in enumerate(actions):
        if a and a[0] == "Single":
            return i
    for i, a in enumerate(actions):
        if a and a[0] != "PASS":
            return i
    return 0


def handle_message(room_id, seat, msg):
    if not isinstance(msg, dict):
        return {"error": "msg must be a JSON object"}
    with _sessions_lock:
        _last_access[(room_id, int(seat))] = time.time()

    if _brain is not None:
        try:
            _brain.on_message(room_id, seat, msg)
        except Exception as e:
            logger.warning("on_message failed (non-fatal): %s", e)

    if "actionList" not in msg:
        return {"ok": True}

    if _brain is not None and msg.get("stage") == "play" and len(msg.get("actionList", [])) > 1:
        try:
            idx = _brain.decide(room_id, seat, msg)
            logger.info("predict room=%s seat=%s actIndex=%d [danlm]", room_id, seat, int(idx))
            return {"actIndex": int(idx)}
        except Exception as e:
            logger.exception("danlm decide failed, safe fallback: %s", e)

    idx = safe_fallback(msg)
    logger.info("predict room=%s seat=%s actIndex=%d [fallback]", room_id, seat, int(idx))
    return {"actIndex": int(idx)}


def cleanup_sessions():
    with _sessions_lock:
        now = time.time()
        stale = [k for k, t in _last_access.items() if now - t > SESSION_TTL]
        for k in stale:
            _last_access.pop(k, None)
        if stale and _brain is not None:
            for k in stale:
                _brain.tokenizers.pop(k, None)


def build_app():
    from fastapi import FastAPI, Request
    from fastapi.responses import JSONResponse

    app = FastAPI(title="Guandan AI Sidecar (DanLM)")

    @app.post("/predict")
    async def predict(req: Request):
        try:
            body = await req.json()
        except Exception as e:
            return JSONResponse({"error": f"bad json: {e}"}, status_code=400)
        room_id, seat, msg = body.get("room_id"), body.get("seat"), body.get("msg")
        if room_id is None or seat is None or msg is None:
            return JSONResponse({"error": "room_id/seat/msg required"}, status_code=400)
        return handle_message(room_id, seat, msg)

    @app.get("/health")
    async def health():
        return {"ok": True, "danlm": _brain is not None, "sessions": len(_last_access)}

    @app.post("/reset")
    async def reset(req: Request):
        body = await req.json()
        key = (body.get("room_id"), int(body.get("seat", 0)))
        with _sessions_lock:
            _last_access.pop(key, None)
        if _brain is not None:
            _brain.tokenizers.pop(key, None)
        return {"ok": True}

    return app


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8800)
    args = parser.parse_args()
    logger.info("starting sidecar on %s:%d (danlm=%s)", args.host, args.port, _brain is not None)
    import uvicorn

    def _cleanup_loop():
        while True:
            time.sleep(300)
            cleanup_sessions()

    threading.Thread(target=_cleanup_loop, daemon=True).start()
    uvicorn.run(build_app(), host=args.host, port=args.port, log_level="warning")


if __name__ == "__main__":
    main()
