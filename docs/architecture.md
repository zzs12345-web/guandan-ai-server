# Architecture

## Components

| Component | Tech | Port | Role |
|---|---|---|---|
| C++ game server | NiuMa (modified), MySQL | 10086 / WS 9098 / HTTP 18080 | rooms, rules, dealing, settlement, account |
| AI sidecar | Python FastAPI + PyTorch | 8800 | DanLM decisions via `/predict` |
| H5 client | Cocos Creator build | nginx 80/81 | browser UI for humans |
| nginx | reverse proxy | 80/81 | serve client, proxy API/WS |

## Decision flow

1. A human or robot seat must act → C++ server builds an OpenGuanDan `act` message
   (`handCards`, authoritative `actionList` with PASS at index 0, `curRank`,
   `greaterAction`, `publicInfo`) and POSTs `{room_id, seat, msg}` to the sidecar.
2. Sidecar `DanLMBrain`:
   - feeds `beginning` / `play` notifications into a per-(room, seat) `DanTokenizer`;
   - for `play` acts: encodes each `actionList` entry into an 80-dim row, builds
     `[hand 54 | action 80]` features, appends the seat marker to the token stream,
     runs the Dansformer, returns `argmax Q` as `actIndex`.
3. C++ server executes the chosen action and broadcasts a `play` notification to all
   seats (which the sidecar also consumes to advance every seat's token state).

## Why a sidecar (not in-process)

The C++ server stays language-agnostic; any AI brain (DanLM, a baseline bot, a rule
bot) can be swapped behind the same HTTP contract. The sidecar holds all Python/torch
state. If the sidecar is unreachable, the C++ server falls back to its built-in
heuristic, so a game never hard-stalls.

## Fallback chain (sidecar)

`DanLM` → safe rule fallback (pass when following, smallest single when leading).
Optional stronger fallbacks (competition baselines) can be wired from upstream
DanLM `baselines/` if desired; they are not bundled here (license clarity).

## State & scaling

- One shared Dansformer instance serves all rooms; each (room, seat) adds only a
  lightweight `DanTokenizer`. Inference is ~1–7 ms/decision (CPU), serialized by a lock.
- Sessions idle > 1 h are cleaned up.
