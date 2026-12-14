# 算法代码指标（2026-12-14）

范围：`src/{purify,skeleton,measure,writers,cli,recognition,common}` 非测试、非生成模板的 `.cpp/.hpp`（315 个文件 / 43,159 行；排除 `tests/` 与 `*template*` 数据文件）。脚本：`build/tmp/audit/scripts/scan_metrics.py`；原始输出：`build/tmp/audit/probes/lead/metrics.txt`。

## 1. 分层指标

| 层 | 文件 | 行 | 浮点字面量 | 含浮点代码行 | `constexpr` | 样本/实测引用行 | `getenv` 调试行 |
|---|---:|---:|---:|---:|---:|---:|---:|
| cli | 35 | 3,781 | 30 | 26 | 1 | 2 | 1 |
| common | 14 | 1,175 | 39 | 29 | 2 | 1 | 0 |
| measure | 83 | 11,969 | 724 | 611 | 94 | 75 | 14 |
| purify | 88 | 11,884 | 505 | 438 | 118 | 18 | 0 |
| recognition | 27 | 1,957 | 12 | 8 | 4 | 0 | 1 |
| skeleton | 53 | 9,601 | 298 | 267 | 43 | 24 | 0 |
| writers | 15 | 2,792 | 15 | 11 | 3 | 0 | 0 |
| **合计** | **315** | **43,159** | **1,623** | **1,390** | **265** | **120** | **16** |

口径：
- “浮点字面量”：非注释代码中匹配 `\d+\.\d+`；包含常量/阈值/初值，不等于“魔数个数”。
- “含浮点代码行”：至少含一个浮点字面量的非注释代码行。
- “`constexpr`”：`constexpr double|float|int|std::size_t|int64_t|auto` 声明 265 个，均以 `k*` 命名（含 `kPi`、`kTicksPerQuarter` 等结构/格式常量，不全是可调阈值）。
- “样本/实测引用行”：注释/代码行匹配 `gallery|da_shi|hanabi|stay|yuai|kletka|night|old_man|parade|实测|cellNN|barNN|task-NN|M-NN`；含样本名 33 行、`实测` 65 行、`M-` 20 行（有重叠）。
- “`if/while` 条件含浮点”：按 `if/while` 条件表达式匹配约 189 行（不同正则/多行条件会得到 178–190 的范围；数量级不变）。
- 调试 `getenv`：10 个生产文件、16 行，均 env-gated。
- 这些是**方向性指标**，用于说明“阈值/样本拟合密集”；不等于每个常量都需要重构。分类见算法报告 §4：格式/几何不变量、域校准、样本级补丁。

## 2. 评估语料与 truth

| 单元 | class | GP5 truth | 其他 truth | split | 备注 |
|---|---|---:|---|---|---|
| P/kletka | P | 有 | staff truth | dev | 真实扫描 |
| P/night_dancer | P | 有 | staff truth | dev | 真实扫描；6 条跨小节 tie |
| P/old_man_and_sea | P | 有 | staff truth | dev | 真实扫描 |
| P/staff_gallery | P | 有 | staff truth | dev | GP8 合成；88 小节 |
| P/parade | P | 无 | 无 | dev | 钢琴双谱表 smoke |
| V/hanabi | V | 有 | staff truth | dev | 唯一 V GP5 truth |
| V/da_shi_sui_xiong_kou | V | 无 | audit_truth 26 cells、stitch_truth | holdout | 无 GP5 truth |
| V/stay_with_me | V | 无 | audit_truth 16 cells | holdout | 无 GP5 truth |
| V/yuai | V | 无 | audit_truth 16 cells | holdout | 无 GP5 truth |
| S | — | 无 | 无 | — | 无评估单元 |

- 5 个 GP5 truth 全部 `split=dev`；3 个 holdout 无 GP5 truth，但有 audit/stitch 最小 truth（harness 评分）。
- `HOLDOUT_UNITS` 与 `DEV_UNITS` 清单重叠（yuai/stay）；`split_of` 优先 holdout，当前不污染；属清单自矛盾/误用风险。
- 结论：**无 GP5 音符级/端到端样本外指标**；有最小 audit/stitch 样本外指标；S 无覆盖；V 仅 1 个 GP5 truth。

## 3. 实跑耗时基线（单次，非 A/B）

kletka，`--until write --json`，8 线程默认，含 decode/gp5：total 2.12 s（原始事件归档 `probes/lead/kletka_run/`，复测 wall 2.08 s）；staff 0.735 s；measure wall 0.305 s；`measure_rests_sum=1.895 s`（逐格耗时和，非 wall）；audit 未跑。`staff.done.timings_ms` 模板族（solid 276.6 + hollow_small 184.4 + hollow_large 286.9）合计约 748 ms（逐格和）。收益评估见算法报告 §7，均需 A/B 复测。
