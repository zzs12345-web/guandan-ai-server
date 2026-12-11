# NiuMa modifications (this fork vs upstream `niuma-wj/server`)

The `niuma-server/` and `client/` trees are based on the open-source
[NiuMa](https://github.com/niuma-wj/server) project (MIT), with the following
fixes and features added for the DanLM self-hosted online-play stack. This is a
descriptive changelog (not a line-by-line diff); compare against upstream for
exact deltas.

## C++ server (`niuma-server/`)

### Rules / card-combination correctness
- **Mixed-joker pair bug** — big + small joker were treated as a valid pair
  (shared `Joker` point bucket). Fixed across validation + candidate generation
  (~13 sites, 5 files): `predicateCardGenre`, `makeOtherTable` (suit bucketing:
  2 small / 2 big pair, 2+2 joker bomb, mixed colors only single),
  `getCombinationCards`, `gatherOther`, plus a `getSameSuitJokerPair` helper.
- **Three-jokers-as-triple bug** — `gatherOther` only checked same-suit for
  `num==2`; `num>=3` now skips the joker bucket (3 jokers can never be legal).
- **Straight-flush wildcard suit-gap** — a straight flush needing the heart
  level card to fill a *suit* gap (not a rank gap) was never generated.
  Fixed `takeSameSuit` (allow suit-gap fill) + 3 call sites + `getCombinationCards`
  relaxation + `collectStraightFlush` hint sync (6 sites).

### Networking / protocol
- **HTTP partial-body bug** — single `recv` ignored `Content-Length`, dropping
  bodies on mobile TCP fragmentation. Now loops `recv` by `Content-Length` with
  `SO_RCVTIMEO` (5s). (`Framework/Network/HttpApiHandler`)
- **Signature timestamp tolerance** — client device clocks drifting > 60s caused
  "login expired" on room entry. `PlayerManager::verifySignature` tolerance
  raised 60s → 300s.

### Account / economy (added)
- Forced register/login (guest mode removed): `POST /player/register`,
  `/player/login`, `GET /player/capital/get`, `/personal/data`,
  `POST /admin/recharge`. Password `sha256(pwd+SALT)`; AES-ciphertext name as
  query key; idempotent schema migration on first request.
- Round settlement gold (win/lose, double-down bonus) in `GuanDanRoom::endRound`;
  per-round diamond table fee (`setDiamondNeed`); shop gold↔diamond routes.

### Configuration
- Hardcoded host IP moved toward configurable `/config.json` (`httpHost`,
  `serverHost`, `wsUrl`) to survive DHCP drift.

## Client (`client/`, Cocos Creator)
- **Hand-cards blank bug** — `CardLayout` "arrange in one column" left `null`
  slots (`columns.set(colId, null)`); `clear()` threw on `null`, permanently
  blanking the hand. Fixed to `delete` + null-guard (source + hot-patched h5/pc
  bundles).
- Tribute visibility: level-card animation `realTime` only on first round;
  tribute delayed 2s; practice-room `gameType` corrected to 1030.
- Card counter (记牌器) panel; shop UI re-enabled; account login/register UI;
  asset display enabled.

## Sidecar (`sidecar/`)
- New: DanLM brain (`danlm_adapter.py`) as the primary play-phase decision maker,
  with a minimal safe fallback. See `sidecar/server.py`.

## Notes
- Upstream NiuMa is MIT; these modifications are provided under the same MIT
  terms for the NiuMa-derived portions (see `niuma-server/LICENSE`,
  `client/LICENSE`). The DanLM inference portions carry their own non-commercial
  license (see `danlm/LICENSE` and the root `LICENSE`).

## DanLM 上下文集成（2026-12-10，sidecar 上下文 bit-exact 所需）
- `GuanDanSidecar::buildNotifyPlay` 增加 `rest` 数组（各家剩牌），供旁车检测「出完/接风/动态圈终阈值」。
- 新增 `GuanDanSidecar::buildTribute` + `GuanDanRoom::sidecarNotifyTribute`：还贡完成时把进贡/还贡记录 (giver,receiver,card) 发给旁车，DanLM 上下文补进贡 token。`GuanDanRoom` 增 `_sidecarBacks` 收集还贡。
- 配套 Python 侧（danlm/encoder.py、sidecar/danlm_adapter.py）：相对座位视角、finished/wind/tribute token、动态圈终阈值、含百搭牌序。探针 v10–v12 逐 token 对拍 87/87 + 进贡 4/4 全等，zhou 实测通过。

## 进贡/还贡亮牌（2026-12-11，规则对齐）
- 原版 NiuMa：进贡结果只发给进贡人、还贡提示只发给进贡人，其余玩家看不到牌面——不符合掼蛋规则（进贡牌须亮明全桌，线下当面交牌即公开）。
- 修复：进贡气泡在全部进贡完成、路由定出后由 `doPresentTribute` 完成分支广播「进贡黑桃K→玩家X」（挂进贡人头顶约 5 秒，箭头指向收贡人，文本不含自己名字——气泡位置即身份）；`doRefundTribute` 同构广播「还贡梅花3→玩家X」（指向原进贡人）。复用聊天通道（`MsgChatServer` type=3），全桌含观众可见；零客户端改动（客户端 `onChatServer`/`setChatText` 现成渲染）。
- 时机：单贡在唯一进贡完成时；双贡在两张全齐、比过大小路由定出后（去向依赖牌大小比较，首张进贡时接收方未定）；还贡在动作完成时。均含超时自动托管路径。文本 `toString` 牌名 + `fromUtf8` 昵称，Linux 下恒等 UTF-8。

## 第二套 AI 方案：残局偷看推演（2026-12-11，peek）

- `GuanDanRoom.cpp/.h`：新增 `_sidecarPlays`（本局出牌记录，含 PASS，`sidecarNotifyPlay` 里无论旁车是否启用都记）；
  `buildTributeRecordsJson()`（从 `sidecarNotifyTribute` 抽出）；`buildSidecarPeekContext()`（全桌手牌 / 出牌记录 /
  进贡记录 / 机器人座位），在 `autoPlayCardBySidecar` 的决策消息里带上。
- `GuanDanSidecar.cpp/.h`：`buildActPlay` 增加 `peekContext` 参数并合并进消息；
  `predict` 超时改读环境变量 `GUANDAN_SIDECAR_TIMEOUT`（默认 2 秒，不变）。
- 行为：默认方案（`GUANDAN_AI_SCHEME=danlm`）下这些字段只是多带、不被使用，决策路径与改动前一致。
  `./guandan.sh scheme peek18` 切换后服务端超时放到 20 秒。详见 `docs/peek-ai.md`。

