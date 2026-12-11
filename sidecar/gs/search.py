# -*- coding: utf-8 -*-
"""抽样平行世界 + 推演的搜索型 AI（不看牌）。

决策时：只在自己手牌 ≤ max_hand 时启用；根节点按 DanLM 的 Q 取前 top_m 个候选；
把「自己没见过、也没打出过」的牌随机分给其他三家，生成 n_worlds 个平行世界；
每个候选在每个世界里用默认 DanLM 策略（加温度）推演到本局结束（或 horizon 步），
按结果给候选打分，取平均最高者。所有候选共用同一组世界（公共随机数）。
"""
from __future__ import annotations

import os as _os
import time

import numpy as np

from .engine import Round, team
from .kvnet import view_tokens, view_new_tokens

# 相对头游队的局分（进升数）：双下 / 单下 / 平
LEVEL_SCORE = {"dd": 3, "sd": 2, "tie": 1}


def outcome_score(st: Round, seat):
    o = st.outcome()           # 相对 finished[0]
    s = LEVEL_SCORE[o]
    return s if team(st.finished[0]) == team(seat) else -s


class SearchAgent:
    def __init__(self, kv, rng, n_worlds=4, reps=1, top_m=6, max_hand=12,
                 horizon=None, temp=1.0, bootstrap=True, oracle=False, know_partner=False,
                 budget=None):
        self.kv = kv
        self.budget = budget   # 秒；推演超时则截断并自举
        self.oracle = oracle   # 诊断用：推演时用真实手牌（作弊），不上线
        self.know_partner = know_partner   # 灰色：队友（对家）手牌取真实值，只抽对手的牌
        self.rng = rng
        self.n_worlds = n_worlds
        self.reps = reps
        self.top_m = top_m
        self.max_hand = max_hand
        self.horizon = horizon
        self.temp = temp
        self.bootstrap = bootstrap
        self.stats = dict(decisions=0, skipped=0, time_ms=0.0, changed=0,
                          steps=0, rollouts=0, max_tail=0, bootstrapped=0)

    # ---------- 工具 ----------
    def _sample_worlds(self, r: Round, seat):
        cnt = [2] * 54
        for c in r.hands[seat]:
            cnt[c] -= 1
        for ev in r.events:
            for c in ev[1]:
                cnt[c] -= 1
        unseen = [c for c in range(54) for _ in range(cnt[c])]
        assert len(unseen) == sum(len(r.hands[j]) for j in range(4) if j != seat), "unseen 数与别家手牌数不符"
        others = [j for j in range(4) if j != seat]
        if self.oracle:
            return [{j: list(r.hands[j]) for j in others} for _ in range(self.n_worlds)]
        if self.know_partner:
            mate = (seat + 2) % 4
            # 把队友真实手牌从未知牌里扣除
            real = list(r.hands[mate])
            pool_unseen = list(unseen)
            for c in real:
                pool_unseen.remove(c)
            others = [j for j in others if j != mate]
            worlds = []
            for _ in range(self.n_worlds):
                self.rng.shuffle(pool_unseen)
                w = {mate: list(real)}
                k = 0
                for j in others:
                    n = len(r.hands[j])
                    w[j] = pool_unseen[k:k + n]
                    k += n
                worlds.append(w)
            return worlds
        worlds = []
        for _ in range(self.n_worlds):
            pool = list(unseen)
            self.rng.shuffle(pool)
            w, k = {}, 0
            for j in others:
                n = len(r.hands[j])
                w[j] = pool[k:k + n]
                k += n
            worlds.append(w)
        return worlds

    def _root_q(self, r, seat, moves):
        kv = self.kv
        kv.set_prefix([view_tokens(v) for v in r.views])
        kv.reset_tails(1)
        valid = np.array([1 if v == seat else 0 for v in range(4)], dtype=np.int64)
        ctx = kv.feed(np.ones((4, 1), dtype=np.int64), valid)
        q = kv.q_values(ctx, [seat], [moves], [r.hands[seat]])[0]
        kv.rollback(valid)
        return q

    # ---------- 主入口 ----------
    def choose(self, r: Round, seat, root_moves=None):
        """返回 Move；不满足启用条件返回 None（调用方用默认策略）。
        root_moves: 可选，根节点候选（服务端权威合法集，首出时不含 PASS）；缺省用引擎枚举。"""
        moves = root_moves if root_moves is not None else r.legal()
        if len(moves) <= 1:
            return None
        if len(r.hands[seat]) > self.max_hand:
            self.stats["skipped"] += 1
            return None
        t0 = time.time()
        kv = self.kv
        root_q = self._root_q(r, seat, moves)
        greedy_i = int(root_q.argmax())
        order = np.argsort(-root_q, kind="stable")
        cands, seen = [], set()
        for i in order:
            m = moves[i]
            k = (m.type, tuple(sorted(m.cards)))
            if k in seen:
                continue
            seen.add(k)
            cands.append(int(i))
            if len(cands) >= self.top_m:
                break
        worlds = self._sample_worlds(r, seat)

        roll = []   # [state, cand_idx, alive]
        for ci in cands:
            for w in worlds:
                for _ in range(self.reps):
                    st = r.copy()
                    for j, h in w.items():
                        st.hands[j] = list(h)
                    roll.append([st, ci, True])
        B = len(roll)
        kv.free_tails()
        # 尾缓存容量：按推演步数上界估计（每步最多 ~16 token），全推演给足
        kv.tail_cap = 192 if self.horizon is not None else 1180
        kv.reset_tails(B)
        N = B * 4

        # 第 0 步：各推演打出根候选
        first = {}
        nmax = 1
        for i, (st, ci, _) in enumerate(roll):
            before = [len(v.parts) for v in st.views]
            st.play(moves[ci])
            row = [view_new_tokens(st.views[v], before[v]) for v in range(4)]
            first[i] = row
            nmax = max(nmax, max(len(a) for a in row))
        toks = np.zeros((N, nmax), dtype=np.int64)
        validN = np.zeros(N, dtype=np.int64)
        for i, row in first.items():
            for v in range(4):
                toks[i * 4 + v, :len(row[v])] = row[v]
                validN[i * 4 + v] = len(row[v])
        kv.feed(toks, validN)
        _dbg = bool(_os.environ.get("GS_DEBUG"))
        if _dbg:
            print("  [search] B=%d cands=%d root prefix=%d setup %.2fs" % (B, len(cands), kv.P, time.time() - t0), flush=True)
        steps = 0
        while True:
            alive = [i for i in range(B) if roll[i][2]]
            if not alive:
                break
            if self.horizon is not None and steps >= self.horizon:
                break
            if self.budget is not None and time.time() - t0 > self.budget:
                break
            # 决策
            _t = time.time()
            need, chosen = [], {}
            for i in alive:
                st = roll[i][0]
                ms = st.legal()
                if len(ms) == 1:
                    chosen[i] = ms[0]
                else:
                    need.append(i)
            if need:
                valid = np.zeros(N, dtype=np.int64)
                sels = []
                for i in need:
                    s = i * 4 + roll[i][0].turn
                    valid[s] = 1
                    sels.append(s)
                ctx = kv.feed(np.ones((N, 1), dtype=np.int64), valid)
                qs = kv.q_values(ctx, sels, [roll[i][0].legal() for i in need],
                                 [roll[i][0].hands[roll[i][0].turn] for i in need])
                kv.rollback(valid)
                for i, q in zip(need, qs):
                    ms = roll[i][0].legal()
                    if self.temp > 0:
                        p = np.exp((q - q.max()) / self.temp)
                        p /= p.sum()
                        k = int(self.rng.choice(len(q), p=p))
                    else:
                        k = int(q.argmax())
                    chosen[i] = ms[k]
            # 落牌 + 喂 token
            arrs = {}
            nmax = 1
            for i in alive:
                st = roll[i][0]
                before = [len(v.parts) for v in st.views]
                st.play(chosen[i])
                row = [view_new_tokens(st.views[v], before[v]) for v in range(4)]
                arrs[i] = row
                nmax = max(nmax, max(len(a) for a in row))
            toks = np.zeros((N, nmax), dtype=np.int64)
            validN = np.zeros(N, dtype=np.int64)
            for i, row in arrs.items():
                for v in range(4):
                    toks[i * 4 + v, :len(row[v])] = row[v]
                    validN[i * 4 + v] = len(row[v])
            if int(kv.lens.max()) + nmax - kv.P > kv.tail_cap:
                break   # 超出尾缓存容量：提前截断，交给自举
            kv.feed(toks, validN)
            steps += 1
            for i in alive:
                roll[i][2] = not roll[i][0].is_over()
            if _dbg:
                print("  [search] step %d alive=%d need=%d nmax=%d %.2fs lens0=%d" % (
                    steps, len(alive), len(need), nmax, time.time() - _t, int(kv.lens[0])), flush=True)
        # 截断局面用 max Q 自举
        open_ = [i for i in range(B) if not roll[i][0].is_over()]
        if open_:
            if not self.bootstrap:
                raise RuntimeError("horizon 截断但未开 bootstrap")
            valid = np.zeros(N, dtype=np.int64)
            sels = []
            for i in open_:
                s = i * 4 + roll[i][0].turn
                valid[s] = 1
                sels.append(s)
            ctx = kv.feed(np.ones((N, 1), dtype=np.int64), valid)
            qs = kv.q_values(ctx, sels, [roll[i][0].legal() for i in open_],
                             [roll[i][0].hands[roll[i][0].turn] for i in open_])
            for i, q in zip(open_, qs):
                sign = 1.0 if team(roll[i][0].turn) == team(seat) else -1.0
                roll[i].append(sign * float(q.max()))
        scores = np.zeros(len(cands))
        cnt = np.zeros(len(cands))
        max_tail = int(kv.lens.max()) - kv.P
        for i, (st, ci, *boot) in enumerate(roll):
            k = cands.index(ci)
            sc = outcome_score(st, seat) if st.is_over() else boot[0]
            scores[k] += sc
            cnt[k] += 1
        scores /= np.maximum(cnt, 1)
        best = cands[int(scores.argmax())]
        kv.free_tails()
        self.stats["decisions"] += 1
        self.stats["time_ms"] += (time.time() - t0) * 1000
        self.stats["steps"] += steps
        self.stats["rollouts"] += B
        self.stats["max_tail"] = max(self.stats["max_tail"], max_tail)
        self.stats["last_ms"] = (time.time() - t0) * 1000.0
        self.stats["bootstrapped"] += len(open_)
        if (moves[best].type, tuple(sorted(moves[best].cards))) != \
                (moves[greedy_i].type, tuple(sorted(moves[greedy_i].cards))):
            self.stats["changed"] += 1
        return moves[best]
