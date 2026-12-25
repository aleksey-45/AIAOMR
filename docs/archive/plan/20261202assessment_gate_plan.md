# assessment 门禁与覆盖细化计划

## 背景

assessment 现在能一键跑全量单元、出 report/review，但**门禁覆盖**和**回归检测**不足：

- 9 个单元里只有 5 个有真值（P/kletka、night_dancer、old_man_and_sea、staff_gallery、V/hanabi）；
  V 的 da_shi/stay/yuai 是 dev-only smoke，只验 exit/schema/页语义/计数非零。
- 指标以集合级/计数级为主（tab_note_f1、per-bar heads/beams/flags 计数），没有序列级
  （行序、小节完整性）和位置级（符号坐标/几何）；横梁位置错但数量对会漏。
- review PNG 只给人看，没有机器校验；没有基线快照 diff，“改了是变好还是退化”靠人眼。
- audit（residual ink）是 record-only，已知 `true_miss` 不进 fail。
- ctest / assessment / check_format 三个入口分开，没有一条命令或 CI 门。

本轮 T1/T2/T3 暴露的三个问题（yuai 行序错乱、丢 64-68；yuai 横梁漏检；da_shi 品数字 1）
在现有门里 **1 个有 P 门可抓、2 个完全静默**。

## 目标（按性价比排序）

### G1 序列真值（新增，最高优先级）

`assessment/<cls>/<instrument>/<unit>/expected/sequence.json`：不存谱面图像，只存“哪些小节、按什么顺序”：

```json
{"schema_version": 1, "rows": [{"printed_from": 1, "measures": 9}, ...]}
```

门：行序单调（印刷号非降）、无丢行（序列覆盖声明的全部小节号）、无重复行
（相邻行 (printed_from, measures) 不重复）、行内小节数一致。覆盖 yuai/da_shi/stay 这类
**无序帧拼接**单元，成本是人工标几十个数字，不涉及版权内容。

### G2 基线快照 diff（新增）

assessment 增加 `--baseline <report.json>`：对比稳定字段并输出 `regressions[]`：

- 单元级：status/cells/systems/dropped_frames/page_count/page_sources；
- cell 级：每格 symbols 计数、TAB (cell,string,fret) 集合、rest 类型；
- 位置级：每格 heads/stems/beams/flags/accidentals 的 bbox 排序后 sha256（位置变即 diff）。

任何 diff 默认列入 `regressions` 并让退出码非 0；`--allow-regression <unit:field>` 显式放行。
提交前跑一次，替代“人肉 review 记忆”。

### G3 truth-free 自洽不变量（升 fail）

不需要真值、只看输出前后一致性，命中即 fail：

- skeleton：每个 system 的 `printed` 序列单调不减（可读的号之间）；measure 数 = 印刷号差（含多小节休止）；
- review：annotations 里 measure 标签必须 M1..Mn 连续、每行 cell 数与 skeleton 一致、行序单调；
- staff：`beam.stems ⊆ stems`、beam 层数与 flags/hooks 对账、TAB 列覆盖数字 ink；
- purify：page_sources 单调、page 数+冗余帧 ≥ 输入帧数（已有）。

### G4 audit 回归化

不全局开阈值：用现有 `audit_truth` 做“新增 true_miss 必须为 0”的回归门；新语料先 record，
标定后再进门。da_shi 的 22 条 `true_miss` 从“记录”变成“不得增加”。

### G5 一条命令 + 性能预算

`tools/preflight.py`：check_format → ctest → assessment P → assessment V → baseline diff，
任一步失败即停（退出码透传）。再加性能门：每单元 duration > 基线 ×1.3 即 fail
（数据来自现有 timings）。

## 非目标

- 不做像素级 golden（JPEG 语料太脆）；不做 CV/视觉模型比对。
- 不改现有硬门阈值；新门先 record 一个基线周期再开 fail。
- 不给 V 语料补完整 GP5 truth（版权与工作量都不现实），只补轻量序列真值。

## 执行顺序（放在目录收敛之前或并行）

1. G3 自洽不变量（纯新增断言，零真值依赖）→ 先抓“今天的类别”。
2. G1 序列真值 + 门（先 yuai/da_shi/stay）→ 抓行序/丢行。
3. G2 基线快照（先只比单元级 + cell 计数）→ 后续再加位置 hash。
4. G4 audit 回归门（先只对已有 audit_truth 单元）。
5. G5 preflight + 性能预算。

每步独立提交，`docs/architecture/assessment.md` 同步门表；新增门在 report.md 里单列一节
“regressions / invariants failed”，方便直接贴进提交说明。