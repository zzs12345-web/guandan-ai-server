# -*- coding: utf-8 -*-
"""DanLM 带 KV 缓存的批量推理。

- 前缀：4 个座位视角的 token 流（等长，仅玩家 token 不同）整段编码一次。
- 尾缓存：每个推演分支 × 4 视角一份，每步只喂新增 token。
- 决策标记 [P0] 只喂给「行动者视角」那一条序列，取末位 ctx 后回滚。
"""
from __future__ import annotations

import math

import numpy as np
import torch

from danlm.model import load_dansformer
from danlm.encoder import play_to_feat


def _rope(x, cos, sin):
    # x [B,H,T,D]; cos/sin [B,T,D/2]
    c, s = cos[:, None], sin[:, None]
    d = x.shape[-1] // 2
    x1, x2 = x[..., :d], x[..., d:]
    return torch.cat([x1 * c - x2 * s, x1 * s + x2 * c], dim=-1)


class KVNet:
    def __init__(self, net_or_ckpt, tail_cap=512):
        self.net = load_dansformer(net_or_ckpt) if isinstance(net_or_ckpt, str) else net_or_ckpt
        self.net.eval()
        self._pool = {}   # (B, tail_cap) -> tails，复用避免每次决策分配上百 MB
        self.cfg = self.net.cfg
        self.tail_cap = tail_cap
        self.H = self.cfg.n_heads
        self.pre = None
        self.P = 0

    def _qkv(self, blk, xn, pos):
        B, n, _ = xn.shape
        a = blk.attn
        q = a.q_proj(xn).view(B, n, self.H, a.qk).transpose(1, 2)
        k = a.k_proj(xn).view(B, n, self.H, a.qk).transpose(1, 2)
        v = a.v_proj(xn).view(B, n, self.H, a.v).transpose(1, 2)
        q, k = a.q_norm(q), a.k_norm(k)
        cos, sin = self.net.rope_cos[pos], self.net.rope_sin[pos]
        return _rope(q, cos, sin), _rope(k, cos, sin), v

    # ---------- 前缀 ----------
    @torch.no_grad()
    def set_prefix(self, tokens4):
        lengths = [len(t) for t in tokens4]
        assert len(set(lengths)) == 1, "4 个视角的前缀必须等长"
        T = lengths[0]
        tt = np.zeros((4, T), dtype=np.int64)
        for i, t in enumerate(tokens4):
            tt[i, :len(t)] = t
        x = self.net.token_emb(torch.from_numpy(tt))
        pos = torch.arange(T)[None].expand(4, -1)
        mask = torch.triu(torch.ones(T, T, dtype=torch.bool), 1)
        pre = []
        for blk in self.net.blocks:
            xn = blk.attn_norm(x)
            q, k, v = self._qkv(blk, xn, pos)
            pre.append((k.clone(), v.clone()))
            att = ((q @ k.transpose(-1, -2)) / math.sqrt(blk.attn.qk)).masked_fill(mask, float("-inf")).softmax(-1)
            x = x + blk.attn.out_proj((att @ v).transpose(1, 2).reshape(4, T, -1))
            x = x + blk.ffn(blk.ffn_norm(x))
        self.pre = pre
        self.P = T
        self._prefix_x = self.net.final_norm(x)

    def reset_tails(self, B):
        N = B * 4
        self.B, self.N = B, N
        key = (B, self.tail_cap)
        if key not in self._pool:
            self._pool[key] = [[torch.zeros(N, self.H, self.tail_cap, self.cfg.qk_dim),
                                torch.zeros(N, self.H, self.tail_cap, self.cfg.v_dim)] for _ in self.pre]
        self.tails = self._pool[key]
        self.lens = torch.full((N,), self.P, dtype=torch.long)
        self.viewer = torch.arange(N) % 4
        self._pre_gathered = [(kp[self.viewer], vp[self.viewer]) for (kp, vp) in self.pre]

    def free_tails(self):
        self.tails = None
        self._pre_gathered = None

    # ---------- 增量喂入 ----------
    @torch.no_grad()
    def feed(self, toks, valid=None):
        """toks: int64 [N,n]；valid: [N] 每序列本块有效 token 数 (None=全部 n)。
        返回 ctx [N,d]（每序列最后一个有效 token）。valid=0 的序列 ctx 无意义。"""
        tt = torch.as_tensor(toks, dtype=torch.long)
        N, n = tt.shape
        assert N == self.N
        valid = torch.full((N,), n, dtype=torch.long) if valid is None else torch.as_tensor(valid, dtype=torch.long)
        start = self.lens.clone()
        pos = (start[:, None] + torch.arange(n)[None]).clamp(max=self.cfg.max_seq - 1)
        rows = torch.arange(N)[:, None].expand(-1, n)
        ok = (torch.arange(n)[None] < valid[:, None]) & (pos < self.P + self.tail_cap)
        tail_idx = (pos - self.P).clamp(min=0, max=self.tail_cap - 1)
        x = self.net.token_emb(tt)
        for bi, blk in enumerate(self.net.blocks):
            xn = blk.attn_norm(x)
            q, k, v = self._qkv(blk, xn, pos)
            Kt, Vt = self.tails[bi]
            # 写入尾缓存（仅有效位置）
            kt = k.transpose(1, 2)  # [N,n,H,qk]
            vt = v.transpose(1, 2)
            Kt[rows, :, tail_idx] = torch.where(ok[..., None, None], kt, Kt[rows, :, tail_idx])
            Vt[rows, :, tail_idx] = torch.where(ok[..., None, None], vt, Vt[rows, :, tail_idx])
            kp, vp = self._pre_gathered[bi]
            scale = math.sqrt(blk.attn.qk)
            s_pre = q @ kp.transpose(-1, -2)                                    # [N,H,n,P]
            s_tail = q @ Kt.transpose(-1, -2)                                    # [N,H,n,cap]
            tvalid = torch.arange(self.tail_cap)[None] < (start - self.P)[:, None]
            s_tail = s_tail.masked_fill(~tvalid[:, None, None, :], float("-inf"))
            s_self = q @ k.transpose(-1, -2)
            causal = torch.arange(n)[None, :] <= torch.arange(n)[:, None]
            s_self = s_self.masked_fill(~causal, float("-inf"))
            att = torch.cat([s_pre, s_tail, s_self], -1).div(scale).softmax(-1)
            Pc = self.P
            o = att[..., :Pc] @ vp + att[..., Pc:Pc + self.tail_cap] @ Vt + att[..., Pc + self.tail_cap:] @ v
            x = x + blk.attn.out_proj(o.transpose(1, 2).reshape(N, n, -1))
            x = x + blk.ffn(blk.ffn_norm(x))
        self.lens = start + valid
        x = self.net.final_norm(x)
        idx = (valid - 1).clamp(min=0)
        return x[torch.arange(N), idx]

    def rollback(self, valid):
        """回滚一次 feed：只对当时有效喂入的序列减回去。valid 与那次 feed 相同。"""
        self.lens -= torch.as_tensor(valid, dtype=torch.long)

    # ---------- 打分 ----------
    @torch.no_grad()
    def q_values(self, ctx, sel, moves_list, hands):
        """sel: 行动者序列下标列表；返回 list[np.ndarray]。"""
        if not sel:
            return []
        c = ctx[list(sel)]
        rows, counts = [], []
        for h, ms in zip(hands, moves_list):
            hv = np.zeros(54, dtype=np.float32)
            for x in h:
                hv[x] += 1.0
            for m in ms:
                rows.append(np.concatenate([hv, play_to_feat(m.cards, m.type, m.key_rank)]))
            counts.append(len(ms))
        F = torch.from_numpy(np.stack(rows))
        c = c.repeat_interleave(torch.tensor(counts), dim=0)
        q = self.net.q_head(torch.cat([c, self.net.hand_mlp(F)], dim=-1)).squeeze(-1)
        return [x.numpy() for x in q.split(counts)]


def view_tokens(view):
    """TokenView → np array（不含决策标记）。"""
    return np.concatenate(view.parts) if len(view.parts) > 1 else view.parts[0]


def view_new_tokens(view, before):
    """TokenView 自 before (parts 长度快照) 之后新增的 token → np array。"""
    new = view.parts[before:]
    return np.concatenate(new) if len(new) > 1 else (new[0] if new else np.zeros(0, dtype=np.int64))
