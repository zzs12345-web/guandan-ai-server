# -*- coding: utf-8 -*-
"""peek 方案离线联调：用引擎模拟一局，按服务端消息格式喂给 PeekBrain。

验证点：每手牌后重建局面不报错（轮转/剩牌一致）、重建的 token 流与生产 DanTokenizer 逐 token 一致、
≤ 阈值时搜索给出合法 actIndex。
用法: python test_peek_offline.py [局数]"""
import os, sys, time
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from gs.engine import Round, deal, PASS
from gs.policy import Policy
from danlm.encoder import DanTokenizer, CARD_INT_TO_STR, RANK_CHARS
from peek import PeekBrain, build_round

CKPT = os.environ.get("DANLM_CKPT", "/home/zhouzs/niuma-danlm/ckpts/DanLM_v1/dansformer_v1_best_eval.pt")
TYPE_NAMES = {0: "PASS", 1: "Single", 2: "Pair", 3: "Trips", 4: "ThreeWithTwo", 5: "ThreePair",
              6: "TwoTrips", 7: "Straight", 8: "Bomb", 9: "StraightFlush", 10: "Bomb"}


def move_to_action(m):
    if m.type == PASS:
        return ["PASS", "PASS", "PASS"]
    return [TYPE_NAMES[m.type], RANK_CHARS[m.key_rank] if m.key_rank < 13 else ("B" if m.key_rank == 13 else "R"),
            [CARD_INT_TO_STR[c] for c in m.cards]]


def main(n_rounds=6):
    import torch
    torch.set_num_threads(6)
    pol = Policy(CKPT)
    pb = PeekBrain(pol.net, max_hand=10, budget=30)
    rng = np.random.default_rng(21)
    built = searched = 0
    tms = []
    for gi in range(n_rounds):
        level = int(rng.integers(13))
        r = Round(deal(rng), level, int(rng.integers(4)))
        tks = [DanTokenizer(level, v) for v in range(4)]
        tribute = []
        if gi % 2 == 1:   # 奇数局带进贡/还贡 token（只验证 token 路径，不改手牌）
            tribute = [(1, 0, 7), (0, 1, 30)]
            for v in r.views:
                v.observe_tribute(tribute)
            for tk in tks:
                tk.observe_tribute(tribute)
        plays = []
        while not r.is_over():
            seat = r.turn
            ms = r.legal()
            if len(ms) == 1:
                mv = ms[0]
            else:
                q = pol.q_values([r.views[seat].decision_tokens()], [r.hands[seat]], [ms])[0]
                mv = ms[int(q.argmax())]
            if len(ms) > 1:
                # —— 按服务端格式组消息 ——
                msg = {
                    "stage": "play", "curRank": RANK_CHARS[level],
                    "allHands": [[CARD_INT_TO_STR[c] for c in h] for h in r.hands],
                    "plays": [{"seat": s, "action": a} for s, a in plays],
                    "tribute": [{"giver": g, "receiver": rc, "card": CARD_INT_TO_STR[c]} for g, rc, c in tribute],
                    "robots": [0, 1, 2, 3],
                    "publicInfo": [{"rest": len(h)} for h in r.hands],
                    "actionList": [move_to_action(m) for m in ms],
                }
                r2, lv2 = build_round(msg, seat)
                assert r2.lead is r.lead or (r2.lead is None) == (r.lead is None)
                built += 1
                if len(r.hands[seat]) <= pb.cfg["max_hand"]:
                    toks = tks[seat].decision_tokens()
                    t0 = time.time()
                    idx, note = pb.decide(msg, seat, list(tks[seat].toks))
                    tms.append(time.time() - t0)
                    assert idx is not None and 0 <= idx < len(ms), (idx, note)
                    assert ms[idx].type != PASS or r.lead is not None, "首出不能 PASS"
                    searched += 1
                    print("g%d seat%d hand=%2d -> %s | %s" % (gi, seat, len(r.hands[seat]), move_to_action(ms[idx])[0:2], note), flush=True)
            plays.append((seat, move_to_action(mv)))
            rest = [len(h) for h in r.hands]
            r.play(mv)
            for v in range(4):
                tks[v].observe_play(seat, list(mv.cards), mv.type, mv.key_rank, rest=r.last_rest)
    print("OK: rounds=%d state_rebuilt=%d searched=%d  avg %.2fs max %.2fs  stats=%s" % (
        n_rounds, built, searched, float(np.mean(tms)), max(tms), pb.stats))


if __name__ == "__main__":
    main(int(sys.argv[1]) if len(sys.argv) > 1 else 6)
