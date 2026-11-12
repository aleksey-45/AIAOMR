# correction / route 离线回放 fixture（I1）

这里放 AI 决策层两类接口的**回放响应**，给 `--provider stub` 与 `tests/measure/test_*_replay.py`
使用；纯 JSON、无网络、零计费。

## 命名与放置

- 每个场景一个目录，目录里只放一个 `<callId>.resp.json`：
  - correction 的 callId 固定为 `correction` → `correction.resp.json`；
  - route 的 callId 固定为 `route` → `route.resp.json`。
- 目录名是场景语义（`r1_rest_with_notes`、`r2_tie_cross_measure_self`、`r3_string_out_of_range`、
  `e2e_dots_fix`…），测试按目录名取用；不要改 `<callId>` 文件名，stub 按它查回放。
- 响应体两种写法（stub 查找规则，见 `providers/deepseek_flash/client.py::StubClient`）：
  1. 顶层 `content`（字符串，内容必须是模型的 JSON 文本）；
  2. 回退 `raw.choices[0].message.content`（真实 API 响应形状）。
  stub 优先用顶层 `content`，为空时回退 `raw`；content 为空字符串会抛 `E_VLM_EMPTY`，
  文件不存在会抛 `E_VLM_HTTP`。
- 本目录**不会被 bench 自动启用**：`tools/bench_songs.py` 的 `SONGS[*].replay` 列表不含这里，
  四曲离线基线不因 fixture 改变（是否把真实语料回放加入 bench 由 Lead 决定）。

## 零计费口径

所有回放文件写 `"usage": {}`；`--provider stub` 的 `StubClient` 没有 `cost_cny`，
`CostGuard.charge` 不会调用 → 回放调用不产生任何费用，也不进预算累计。
测试里用 `monkeypatch` 把 `CostGuard.charge` 换成断言炸弹来证明这一点。

## 场景清单

| 场景 | 期望 |
|---|---|
| `correction/r1_rest_with_notes` | 非空拍设 `rest=True` → 拒绝 `rest_with_notes` |
| `correction/r1_rest_without_notes` | 空拍设 `rest=False` → 拒绝 `rest_without_notes` |
| `correction/r2_tie_no_evidence` | 无 tied 块/无 A4b 证据 → 拒绝 `tie_no_evidence` |
| `correction/r2_tie_onset_other_beat` | 同小节别的拍的 tied 块 → 仍 `tie_no_evidence` |
| `correction/r2_tie_cross_measure_self` | 同批先改 m2 末拍 fret 再给 m3 首拍加 tie → m3 `tie_no_adjacent_source` |
| `correction/r2_tie_paired_evidence` | 配对 tied 块 + 紧邻源 → 采纳 |
| `correction/r3_string_out_of_range` / `r3_fret_out_of_range` | 越界 → `string_out_of_range` / `fret_out_of_range` |
| `correction/i2_mute_evidence` | mute=True + 该音配对块 X 证据 → 采纳、dead note（I2/C） |
| `correction/i2_mute_no_evidence` | mute=True 但无 X 证据 → `mute_no_evidence` 拒绝 |
| `correction/e2e_dots_fix` | 4 拍 dots=1 → 0，端到端清 A1 |
| `correction/raw_fallback` | content 只在 raw 里 → 仍可解析（空 corrections） |
| `correction/empty_content` | 空 content → `E_VLM_EMPTY` |
| `route/top_level` / `route/raw_fallback` | route 决定可解析、走缓存、零计费 |

## 真实语料回放（不入库）

`out/tmp/correction-replay/<scenario>/correction.resp.json` 放真实曲目的回放（例如六兆年
`empty` 空回答、`m147_fret` 一条 fret 修正）。用法：把 bench 的 `calls/` 连同该文件拷进一个临时
`out` 目录再跑 CLI（`--provider stub`），端到端看 `judgements.correction`/报警增量；`out/` 不入库。
