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
import asyncio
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

# ------------------------------------------------------------------
# AI 方案：danlm（默认，纯 DanLM）| peekN（手牌 ≤N 张时用全桌真实手牌推演）
# 由 guandan.sh 通过环境变量 GUANDAN_AI_SCHEME 设置；消息里的 aiScheme 可按房间覆盖。
# ------------------------------------------------------------------
AI_SCHEME = os.environ.get("GUANDAN_AI_SCHEME", "danlm").strip().lower()
PEEK_SCHEMES = {"peek12": 12, "peek18": 18, "peek27": 27}
# 真人搭子的 AI 对家是否也偷看：默认是（2026-12-11 zhou：取消「搭子用原 DanLM」，全部 AI 默认偷看）。
# 设 GUANDAN_PEEK_PARTNER=0 可恢复为「真人座位的 AI 对家不偷看」。
PEEK_PARTNER = os.environ.get("GUANDAN_PEEK_PARTNER", "1") != "0"
# 单次搜索的时间预算（秒），超时截断推演并用 DanLM 的 max Q 自举
PEEK_BUDGET = float(os.environ.get("GUANDAN_PEEK_BUDGET", "10"))
_peek = None
_peek_exec = None
if AI_SCHEME in PEEK_SCHEMES and _brain is not None:
    try:
        import numpy as np
        import concurrent.futures
        from peek import PeekBrain
        _peek = PeekBrain(_brain.net, max_hand=PEEK_SCHEMES[AI_SCHEME], top_m=6, budget=PEEK_BUDGET)
        _peek_exec = concurrent.futures.ThreadPoolExecutor(max_workers=1)
        logger.info("peek brain ready: scheme=%s (hand<=%d, budget=%.0fs)", AI_SCHEME, PEEK_SCHEMES[AI_SCHEME], PEEK_BUDGET)
    except Exception as e:
        logger.exception("peek brain unavailable, danlm only: %s", e)


def scheme_for(msg, seat):
    """这个 (消息, 座位) 用哪套方案。拿不到推演所需数据、或座位是真人搭子时 → danlm。"""
    s = str(msg.get("aiScheme") or AI_SCHEME).strip().lower()
    if s not in PEEK_SCHEMES or _peek is None:
        return "danlm"
    if msg.get("stage") != "play" or not msg.get("allHands") or "plays" not in msg:
        return "danlm"
    if not PEEK_PARTNER:
        robots = set(int(x) for x in msg.get("robots", []))
        if ((int(seat) + 2) % 4) not in robots:
            return "danlm"
    return s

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


async def handle_message(room_id, seat, msg):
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

    if msg.get("stage") == "play" and len(msg.get("actionList", [])) > 1 and scheme_for(msg, seat) != "danlm":
        # 搜索在线程里跑，事件循环继续处理别桌的 notify，不丢上下文
        try:
            toks = _brain.peek_tokens(room_id, seat)
            loop = asyncio.get_running_loop()
            idx, note = await loop.run_in_executor(_peek_exec, _peek.decide, msg, int(seat), toks)
            if idx is not None:
                logger.info("predict room=%s seat=%s actIndex=%s [peek %s]", room_id, seat, int(idx), note)
                return {"actIndex": int(idx)}
            logger.info("predict room=%s seat=%s peek skipped (%s) -> danlm", room_id, seat, note)
        except Exception as e:
            logger.exception("peek decide failed, fallback danlm: %s", e)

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
        return {"ok": True, "danlm": _brain is not None, "sessions": len(_last_access),
                "scheme": AI_SCHEME, "peek_ready": _peek is not None,
                "peek": dict(_peek.stats) if _peek is not None else None}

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
