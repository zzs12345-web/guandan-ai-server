# -*- coding: utf-8 -*-
"""第二套 AI 方案（peek）：手牌 ≤ 阈值时，用全桌真实手牌做确定性推演选牌。

输入 = 服务端 play act 消息，需含：
  allHands  4 家当前手牌（牌串）
  plays     本局出牌记录 [{seat, action}]（含 PASS）
  tribute   本局进贡/还贡记录 [{giver, receiver, card}]
  robots    机器人座位列表
  curRank / actionList / publicInfo（原有字段）
做法：由「当前手牌 + 出牌记录」重建本局状态（与 sidecar 的 token 流逐 token 核对），
再用 gs.search.SearchAgent（真实手牌、温度 0、推演到本局结束）在服务端候选里选一个。
任何异常向上抛，由 server.py 退回默认 DanLM。
"""
from __future__ import annotations

import logging
import os
import threading
import time

import numpy as np

from danlm.encoder import CARD_STR_TO_INT, card_rank, card_suit, order_of_rank
from danlm.combos import Move, PASS, PASS_MOVE
from danlm_adapter import action_to_play, RANK_CHAR_TO_IDX

from gs.engine import Round
from gs.kvnet import KVNet, view_tokens
from gs.search import SearchAgent

logger = logging.getLogger("guandan.peek")


class StateMismatch(Exception):
    """重建的局面与服务端轮转不一致——说明引擎规则与服务端有出入，退回 DanLM。"""


def make_move(cards, ptype, key, level):
    if ptype == PASS:
        return PASS_MOVE
    return Move(ptype, key, order_of_rank(key, level), list(cards), [])


def build_round(msg, seat):
    level = RANK_CHAR_TO_IDX.get(str(msg.get("curRank", "2")), 0)
    hands = [[CARD_STR_TO_INT[s] for s in h] for h in msg["allHands"]]
    plays = [(int(p["seat"]), action_to_play(p["action"])) for p in msg["plays"]]
    tribute = [(int(r["giver"]), int(r["receiver"]), CARD_STR_TO_INT[r["card"]])
               for r in (msg.get("tribute") or [])]
    init = [list(h) for h in hands]
    for s, (cards, _pt, _k) in plays:
        init[s].extend(cards)
    keyf = lambda c: (card_rank(c), card_suit(c))
    for h in init:
        h.sort(key=keyf)
    r = Round(init, level, plays[0][0] if plays else int(seat))
    if tribute:
        for v in r.views:
            v.observe_tribute(tribute)
    for s, (cards, pt, key) in plays:
        if r.turn != s:
            raise StateMismatch("turn mismatch: engine %d, server %d (after %d plays)" % (r.turn, s, len(r.events)))
        r.play(make_move(cards, pt, key, level))
    if r.turn != int(seat):
        raise StateMismatch("deciding seat mismatch: engine %d, server %d" % (r.turn, seat))
    rests = [int(p["rest"]) for p in msg.get("publicInfo", [])]
    if rests and rests != [len(h) for h in r.hands]:
        raise StateMismatch("rest mismatch: engine %s, server %s" % ([len(h) for h in r.hands], rests))
    return r, level


class PeekBrain:
    def __init__(self, net, max_hand=18, top_m=6, budget=None, tail_cap=800, team_guard=True):
        self.kv = KVNet(net)
        self.team_guard = team_guard and os.environ.get("GUANDAN_TEAM_GUARD", "1") != "0"
        self.tail_cap = tail_cap
        self.cfg = dict(n_worlds=1, reps=1, top_m=top_m, max_hand=max_hand, horizon=None,
                        temp=0.0, bootstrap=True, oracle=True, budget=budget)
        self.rng = np.random.default_rng()
        self.lock = threading.Lock()
        self.stats = dict(calls=0, searched=0, changed=0, ms=0.0, max_ms=0.0)

    def decide(self, msg, seat, brain_tokens=None):
        """返回 (actIndex 或 None, 说明)。None = 不启用搜索，调用方走默认 DanLM。"""
        t0 = time.time()
        seat = int(seat)
        r, level = build_round(msg, seat)
        toks = view_tokens(r.views[seat]).tolist()   # 不含决策标记，与 DanTokenizer.toks 对齐
        if brain_tokens is not None and toks != brain_tokens:
            raise StateMismatch("token stream mismatch with DanLM tokenizer (%d vs %d tokens)" % (len(toks), len(brain_tokens)))
        self.stats["calls"] += 1
        n = len(r.hands[seat])
        if n > self.cfg["max_hand"]:
            return None, "hand %d > %d" % (n, self.cfg["max_hand"])
        leading = r.lead is None
        pairs = []
        for i, a in enumerate(msg["actionList"]):
            cards, pt, key = action_to_play(a)
            if pt == PASS and leading:
                continue
            pairs.append((i, make_move(cards, pt, key, level)))
        if len(pairs) <= 1:
            return None, "forced"
        with self.lock:
            self.kv.tail_cap = self.tail_cap
            sa = SearchAgent(self.kv, self.rng, **self.cfg)
            mv = sa.choose(r, seat, root_moves=[m for _, m in pairs])
        if mv is None:
            return None, "not searched"
        # 队伍护栏（与 DanLM 路径的 GUANDAN_TEAM_GUARD 同规则）：对家是当前圈最大出牌者时，
        # 非出完牌一律不压对家——交回 DanLM（它自带同一护栏，通常会过牌）。
        # 2026-12-14 zhou 反馈 AI 炸对家：离线统计 peek18 炸对家 0.33 次/局 vs 纯 DanLM 0.06。
        if (self.team_guard and r.lead is not None and r.lead_seat == (seat + 2) % 4
                and mv.type != PASS and len(mv.cards) < n):
            self.stats["guarded"] = self.stats.get("guarded", 0) + 1
            return None, "team-guard: partner leading, hand=%d" % n
        idx = next(i for i, m in pairs if m is mv)
        ms = (time.time() - t0) * 1000.0
        self.stats["searched"] += 1
        self.stats["changed"] += int(sa.stats["changed"] > 0)
        self.stats["ms"] += ms
        self.stats["max_ms"] = max(self.stats["max_ms"], ms)
        return idx, "hand=%d cands=%d changed=%d %.0fms" % (
            n, len(pairs), sa.stats["changed"], ms)
