# 横梁 truth 规范（expected/beams.json）

独立 truth 只从谱面真值时值派生，不读横梁检测结果。当前来源是 `expected/measure.json`
的 `beats[].duration_ticks`；后续可把 GP5 的 voice/breakBeam 补进来而不改 schema。

## 1. 文件位置

```text
assessment/<unit>/expected/beams.json
```

生成：

```powershell
$env:PYTHONPATH = "python"
.venv\Scripts\python.exe -m aiaomr_assess.staff.beam_truth assessment/P/night_dancer assessment/V/hanabi
```

## 2. schema

```json
{
  "schema_version": 1,
  "layer": "staff",
  "unit": "night_dancer",
  "source": "expected/measure.json#duration_ticks",
  "rules": { "...": "见 §3" },
  "cells": [
    {
      "index": 2,
      "notes": [
        {
          "tick": 0,
          "duration_ticks": 360,
          "voice": 0,
          "beat": 0,
          "group": 1,
          "beamed": true,
          "expected_layers": 1
        }
      ]
    }
  ],
  "warnings": []
}
```

- `notes` 按 beat 时间顺序，一个非休止 beat = 一根 stem；
- `group` 是梁组编号，0 表示未成组；
- `expected_layers` 是 0..3；
- `beat` 是 `tick // 480`，用于阻止跨拍合并；
- `unit` 只用于展示，评估按 cell index 对齐。

## 3. 派生规则

1. 只取非休止且有 notes 的 beat；
2. 时值 → 层数：
   - 四分及更长 = 0；
   - 8 分 = 1，16 分 = 2，32 分 = 3；
   - 附点按 ×1.5 处理；
3. 梁组条件（全部满足才继续同组）：
   - 同 voice；
   - 同一 beat；
   - 前一个 beat 的结束 tick 等于后一个 beat 的起始 tick；
   - 两个 beat 都是短音；
4. 组内 ≥2 个音：各音按自己的时值给层数；
5. 单独一个短音是符尾，不是梁：`beamed=false, expected_layers=0`。

## 4. 评估

`beam_truth.evaluate_staff_dump(staff_json, truth)`：

- 按 cell 内非休止 beat 顺序 ↔ stem x 顺序对齐；
- beat 数和 stem 数不一致的 cell 显式跳过，并写入 `skipped_cells`；
- 输出：
  - `exact_layers`：`beam_layers` 完全相等的比例；
  - `has_beam`：是否有梁的二分一致率；
  - `precision` / `recall`：以 `expected_layers>0` 为正类；
  - `confusion`：`expected->actual` 计数。

当前基线（ND/Hanabi 当前检测器）：

```text
ND:    exact 1.000, has_beam 1.000, precision 1.000, recall 1.000, skipped 1
Hanabi exact 0.986, has_beam 1.000, precision 1.000, recall 1.000, skipped 2
```

Hanabi 的 4 个 `2->1` 是下一步要抽检的局部第二层。

## 5. 测试

`python/aiaomr_assess/tests/test_beam_truth.py` 覆盖：

- 时值到层数；
- 同拍梁组、跨拍断开、单音短音=0；
- truth JSON round-trip；
- evaluator 对齐、计数不一致跳过；
- 冻结文件与 `derive_from_expected` 一致。

## 6. 限制

- 当前 `expected/measure.json` 没有 voice/breakBeam；所有 beat 视为 voice 0，靠同拍/相邻分组。
- 跨拍梁、显式强制断梁、多 voice 重叠尚未建模。
- 独立 truth 目前是“由时值/拍位派生”，不是人工四角标注；几何 precision/recall 还需要少量人工像素 truth。
