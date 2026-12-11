# -*- coding: utf-8 -*-
"""DanLM 批量推理（无缓存，整段重算）。输入若干局面的 token 流+候选，一次前向出全部 Q。"""
from __future__ import annotations

import numpy as np
import torch

from danlm.model import load_dansformer
from danlm.encoder import play_to_feat

from .engine import hand_vec


class Policy:
    def __init__(self, ckpt):
        self.net = load_dansformer(ckpt)
        self.net.eval()
        self.calls = 0
        self.samples = 0

    @torch.no_grad()
    def q_values(self, tokens, hands, moves_list):
        """tokens: list[np.ndarray]；hands: list[list[int]]；moves_list: list[list[Move]]（含 PASS_MOVE）。
        返回 list[np.ndarray]，与 moves_list 逐项等长。"""
        B = len(tokens)
        T = max(1, max(len(t) for t in tokens))
        tt = np.zeros((B, T), dtype=np.int64)
        ln = np.zeros(B, dtype=np.int64)
        for i, t in enumerate(tokens):
            tt[i, :len(t)] = t
            ln[i] = len(t)
        rows, counts = [], []
        for h, ms in zip(hands, moves_list):
            hv = hand_vec(h)
            for m in ms:
                rows.append(np.concatenate([hv, play_to_feat(m.cards, m.type, m.key_rank)]))
            counts.append(len(ms))
        F = torch.from_numpy(np.stack(rows))
        ctx = self.net.encode_seq(torch.from_numpy(tt), torch.from_numpy(ln))
        c = ctx.repeat_interleave(torch.tensor(counts), dim=0)
        q = self.net.q_head(torch.cat([c, self.net.hand_mlp(F)], dim=-1)).squeeze(-1)
        self.calls += 1
        self.samples += B
        return [x.numpy() for x in q.split(counts)]
