# DanLM inference encoding (recovered specification)

The original `danzero` engine ships as closed macOS/arm64 `.so` binaries. This
specification was recovered by capturing activations/decisions from the original
engine on its native platform and reproducing them bit-exact in PyTorch. It is
what `danlm/encoder.py` and `danlm/model.py` implement.

> **2026-12-10 — full-context bit-exact.** Beyond the play phase, the event context is
> now fully replicated and verified (probes v10–v12): **relative seat perspective**
> (decider always `P0`, others `(seat-my_seat)%4` — the fix for non-0 seats bombing their
> own partner), `<Finished>` / wind `<wind>` / trick-end `<sub>`, a **dynamic** trick-end
> pass threshold (`alive - (max_player_alive?1:0)`), tribute/return tokens
> (give `[86,88,P_giver,card]`, back `[87,P_recv,P_giver,card]`), and per-type card order
> (full-house trips first; sequences by declared rank with wildcards filling gaps).
> Token-stream replay: **87/87** decisions exact across all four seats; tribute **4/4**.

## Card representation

- 54 card types, integer `0..53`:
  `H2..HA = 0..12`, `S2..SA = 13..25`, `C2..CA = 26..38`, `D2..DA = 39..51`,
  `SB (small joker) = 52`, `HR (big joker) = 53`.
- `card_rank(c) = c % 13` for `c < 52` (rank index `0..12` = `2..A`); `52→13`, `53→14`.
- `card_suit(c) = c // 13` (`H=0, S=1, C=2, D=3`); jokers `-1`.
- **Wildcard (逢人配) = the heart level card** only. Level is given as a face value
  (`'2'..'A'`); its rank index is `face - 2` (e.g. level `'2'` → index `0`).
- Comparison order: natural `2..A`, level card pulled above `A`, jokers on top.

## 134-dim feature = `[ hand 54 | action 80 ]`

- **hand 54**: count vector of the deciding player's cards (physical cards).
- **action 80** = `[ card-count 54 | play-type one-hot 11 | key-rank one-hot 15 ]`
  - card-count 54: physical cards played (wildcard counted as its face card).
  - play-type one-hot 11, in order:
    `pass, single, double, triple, fullhouse, tube(连对), plate(钢板), straight,
    normalbomb, flushbomb, jokerbomb`.
    (Note: `tube` = three consecutive pairs; `plate` = two consecutive triples.)
  - key-rank one-hot 15: the comparison rank's natural index (`2=0 .. A=12, SB=13,
    HR=14`). For sequences the top rank; for fullhouse the triple's rank.
  - **PASS row**: only the play-type bit set (`f[54]=1`), everything else zero.

## Token vocabulary (91)

```
0        <pad>
1..4     <P0> <P1> <P2> <P3>          (PLAYER_OFFSET=1)
5..58    54 cards H2..DA, SB, HR      (CARD_OFFSET=5)
59..70   play types + <Finished>      (PTYPE_OFFSET=59, Finished=70)
71..85   ranks <2>..<A>, <SB>, <HR>   (RANK_OFFSET=71)
86..88   <tri_give> <tri_back> <tri_oppo>
89       <sub>   (three-pass trick end)
90       <wind>  (wind intercept)
```

## Token stream

```
[ level_rank_token ]
then per event:  [ player_token, play_type_token, key_rank_token, card_tokens… ]
  - cards sorted by (physical rank, suit) ascending
  - pass = [ player_token, <Pass> ]
  - three consecutive passes append <sub> (trick ends)
at decision time: append [ my_seat_player_token ]
```

## Model forward

- Embedding (91×128) → 3 pre-norm Transformer blocks (3 heads, qk_dim 64, v_dim 128,
  SwiGLU FFN 384, RoPE half-split + per-head QK-RMSNorm applied **before** RoPE)
  → final RMSNorm → context = hidden state at position `length-1`.
- `hand_mlp`: 134 → 512 → 512 → 512 → 128, **SiLU** activations.
- `q_head`: concat `[context, hand_emb]` (256) → 1024 → 1024 → 1024 → 1, SiLU.
- Action = argmax Q over the legal candidate rows. (Inference is greedy.)

## Validation

| Check | Result |
|---|---|
| Per-decision Q-values (60 decisions) | 60/60, max abs diff 4.4e-6 |
| Token stream | 60/60 exact |
| Feature round-trip (2242 rows) | 2242/2242 exact |
| Full local pipeline → action | 60/60 |

## Not yet replicated (v1)

Tribute / return-tribute (`<tri_give>`/`<tri_back>`/`<tri_oppo>`), `<Finished>`,
and `<wind>` events lack captured samples; the core play phase is exact.
