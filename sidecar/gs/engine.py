# -*- coding: utf-8 -*-
"""掼蛋单局推进器（离线评测用）— 皮皮虾 2026-12-11。

牌 = DanLM 54 型整数 0..53，每种两张（两副牌）。组合/比大小用 danlm/combos.py。
每个 Round 自带 4 个视角的 token 流（views），与 sidecar 的 DanTokenizer 同语义：
  相对座位（决策者恒 P0）、<Finished>、<sub>/<wind>、动态圈终阈值。
"""
from __future__ import annotations

import numpy as np

from danlm.combos import gen_moves, PASS, PASS_MOVE
from danlm.encoder import (CARD_OFFSET, PLAYER_OFFSET, PTYPE_OFFSET, PTYPE_FINISHED,
                           RANK_OFFSET, FLAG_SUB, FLAG_WIND, order_play_cards,
                           TRI_GIVE, TRI_BACK, TRI_OPPO,
                           card_rank, card_suit)

DECK = np.array([c for c in range(54) for _ in range(2)], dtype=np.int64)


def team(s):
    return s % 2


def partner(s):
    return (s + 2) % 4


def deal(rng):
    d = DECK.copy()
    rng.shuffle(d)
    d = d.tolist()
    key = lambda c: (card_rank(c), card_suit(c))
    return [sorted(d[i * 27:(i + 1) * 27], key=key) for i in range(4)]


def hand_vec(hand):
    v = np.zeros(54, dtype=np.float32)
    for c in hand:
        v[c] += 1.0
    return v


class TokenView:
    """单个座位视角的 token 流（增量）。parts: list[np.ndarray]，length: token 数。"""
    __slots__ = ("level", "viewer", "parts", "length")

    def __init__(self, level, viewer, parts=None, length=None):
        self.level = level
        self.viewer = viewer
        if parts is None:
            self.parts = [np.array([RANK_OFFSET + level], dtype=np.int64)]
            self.length = 1
        else:
            self.parts = parts
            self.length = length

    def copy(self):
        return TokenView(self.level, self.viewer, list(self.parts), self.length)

    def _append(self, seat, body):
        rel = (seat - self.viewer) % 4
        if len(body):
            self.parts.append(np.concatenate(([PLAYER_OFFSET + rel], body)))
            self.length += 1 + len(body)
        else:
            self.parts.append(np.array([PLAYER_OFFSET + rel], dtype=np.int64))
            self.length += 1

    def observe(self, ev):
        seat, cards, ptype, key, rest, flags = ev
        body = []
        if ptype != PASS:
            body.append(PTYPE_OFFSET + ptype)
            body.append(RANK_OFFSET + key)
            for c in order_play_cards(cards, ptype, key, self.level):
                body.append(CARD_OFFSET + c)
        else:
            body.append(PTYPE_OFFSET + PASS)
        self._append(seat, np.array(body, dtype=np.int64))
        for f in flags:
            if f == PTYPE_FINISHED:
                self._append(seat, np.array([PTYPE_FINISHED], dtype=np.int64))
            else:
                self.parts.append(np.array([f], dtype=np.int64))
                self.length += 1

    def observe_tribute(self, records):
        """进贡/还贡 token（与 DanTokenizer.observe_tribute 同语义）。records=[(giver,receiver,card)]，
        前半 give 后半 back。必须在首手牌之前调用。"""
        n = len(records) // 2
        for i, (giver, receiver, card) in enumerate(records):
            grel = (giver - self.viewer) % 4
            if i < n:
                arr = np.array([TRI_GIVE, TRI_OPPO, PLAYER_OFFSET + grel, CARD_OFFSET + card], dtype=np.int64)
            else:
                rrel = (receiver - self.viewer) % 4
                arr = np.array([TRI_BACK, PLAYER_OFFSET + rrel, PLAYER_OFFSET + grel, CARD_OFFSET + card], dtype=np.int64)
            self.parts.append(arr)
            self.length += len(arr)

    def decision_tokens(self):
        return np.concatenate(self.parts + [np.array([PLAYER_OFFSET], dtype=np.int64)])


class Round:
    """一局牌。hands: 4×list[int]；events: 绝对座位事件（含 flags）。"""

    def __init__(self, hands, level, first):
        self.level = level
        self.hands = [list(h) for h in hands]
        self.first = first
        self.turn = first
        self.lead = None          # 需要压过的 Move；None = 首出
        self.lead_seat = -1
        self.passes = 0
        self.finished = []        # 出完顺序
        self.done = set()
        self.events = []
        self.views = [TokenView(level, v) for v in range(4)]
        self._legal = None
        self.last_rest = None

    # ---------- 状态 ----------
    def is_over(self):
        f = self.finished
        if len(f) >= 2 and team(f[0]) == team(f[1]):
            return True
        return len(f) >= 3

    def outcome(self):
        """相对 finished[0]（头游）所在队：'dd' 双下 / 'sd' 单下 / 'tie' 平。"""
        f = self.finished
        a, b = f[0], f[1]
        if team(a) == team(b):
            return "dd"
        return "sd" if team(f[2]) == team(a) else "tie"

    def legal(self):
        if self._legal is None:
            self._legal = gen_moves(self.hands[self.turn], self.level, self.lead)
        return self._legal

    def copy(self):
        r = Round.__new__(Round)
        r.level = self.level
        r.hands = [list(h) for h in self.hands]
        r.first = self.first
        r.turn = self.turn
        r.lead = self.lead
        r.lead_seat = self.lead_seat
        r.passes = self.passes
        r.finished = list(self.finished)
        r.done = set(self.done)
        r.events = list(self.events)
        r.views = [v.copy() for v in self.views]
        r._legal = None
        r.last_rest = self.last_rest
        return r

    # ---------- 推进 ----------
    def _next_alive(self, s):
        for _ in range(4):
            s = (s + 1) % 4
            if s not in self.done:
                return s
        return -1

    def play(self, move):
        seat = self.turn
        hand = self.hands[seat]
        flags = []
        if move.type == PASS:
            self.passes += 1
            active = 4 - len(self.done)
            max_alive = self.lead_seat not in self.done
            if self.passes >= active - (1 if max_alive else 0):
                flags.append(FLAG_WIND if not max_alive else FLAG_SUB)
                self.passes = 0
                self.lead = None
                # 接风：出最大牌者已出完 → 其对家获得出牌权
                nxt = self.lead_seat if max_alive else partner(self.lead_seat)
                self.lead_seat = -1
                self.turn = nxt
                self._emit(seat, move, flags)
                self._legal = None
                return
        else:
            for c in move.cards:
                hand.remove(c)
            self.passes = 0
            self.lead = move
            self.lead_seat = seat
            if not hand:
                self.finished.append(seat)
                self.done.add(seat)
                flags.append(PTYPE_FINISHED)
                if self.is_over():
                    self.turn = -1
                    self._emit(seat, move, flags)
                    self._legal = None
                    return
        self.turn = self._next_alive(seat)
        self._emit(seat, move, flags)
        self._legal = None

    def _emit(self, seat, move, flags):
        rest = [len(h) for h in self.hands]
        ev = (seat, list(move.cards), move.type, move.key_rank, rest, flags)
        self.events.append(ev)
        for v in self.views:
            v.observe(ev)
        self.last_rest = rest
