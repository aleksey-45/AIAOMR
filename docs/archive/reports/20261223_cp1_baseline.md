# CP1 / T00 基线冻结与样本盘点（2026-12-23）

状态：CP1 基线记录。不改 `src/include/assessment`。原始产物在 `build/tmp/cp1_baseline/`。

## 1. 冻结对象

- HEAD：`e348297d6564ecf67f52d1590c3324c08ef82d3a`（commit 18:28:40）。
- CLI 二进制快照：`build/tmp/cp1_baseline/bin/aiaomr_e348297d.exe`，SHA-256
  `D41748B73A862F4C682F5892661AC9A9E4E1B0FAF3D33877533B04C48FD83588`（mtime 18:28:13）。
- 8 个 C++ 测试 exe 同时快照至 `build/tmp/cp1_baseline/bin/`（mtime 17:43–17:47，
  **早于最近三个提交** `42e92f3f` / `dfae56e6` / `e348297d`；因此下面的测试计数是这些冻结
  exe 的结果，不能替代 HEAD 重建后的最终门禁）。
- 基线目录：`build/tmp/cp1_baseline/`（cpp_*/out/err/exit、health.log、pytest.log、
  gp5_check.py、gp5_runs_summary.json、run_*.cmd、probe_kletka_noreview.*）。

## 2. 冻结门禁结果

### C++ 测试（8 套冻结 exe；`cpp_tests_summary.txt`）

| 套件 | exit | cases / assertions | wall ms |
|---|---|---:|---:|
| common | 0 | 4 / 25 | 188 |
| recognition | 0 | 17 / 131 | 179 |
| purify | 0 | 32 / 683 | 595 |
| skeleton | 0 | 21 / 259 | 752 |
| measure | 0 | 85 / 11,879 | 7,572 |
| assemble | 0 | 44 / 442 | 112 |
| writers | 0 | 21 / 212 | 157 |
| cli | 0 | 28 / 500 | 553 |
| **合计** | **8/8** | **252 cases / 14,131 assertions** | — |

### pytest

`PYTHONPATH=python .venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`
（实际命令见 `run_pytest.cmd`）：**82 passed**，exit 0（1.85 s）。

### health

`ctest --test-dir build/ninja -L health`：**6/7 pass**；`health_calibration_registry`
**FAIL**（既有漂移，不是本轮引入）：

- `constexpr` 规则 `cal.ce.skeleton.system.preprocess.kLineMinRunFraction` 源码行号
  `204→203` 漂移；
- `sample_references[117].line 288→287` 漂移。

> 处置：后续改动完成后按 C4 流程重建 registry/evidence；不能把 6/7 当完成门禁。
> 其它 6 项（layers/format/config_defaults/spec_counts/units/px_thresholds）在冻结 exe
> 环境通过。

### target-only GP5 / 11 单元回归

`gp5_check.py`（`gp5_runs_summary.json`）：11 个基线单元 **11/11 exit 0**；
其中 10 个 `--until write` 单元 GP5 与 `docs/archive/reports/20261222_perf_baseline_02e4661.md`
**10/10 逐字节相同**，也与 ownership A/B base 相同；`V/stay_with_me` 按原基线用
`--until measure`（已知 write E_WRITE，不计入 GP5 10 个）。冻结 GP5 SHA 示例：
kletka `25381889…`、night_dancer `c803a487…`、old_man_and_sea `fd169175…`、
parade `b96a4420…`、staff_gallery `fc9419c7…`（完整见 JSON）。

本基线作为 CP2 以后 target-only GP5 字节不回归的比较对象。

完整 SHA-256（`gp5_runs_summary.json`）：

| 单元 | bytes | sha256 |
|---|---:|---|
| P/kletka | 6608 | `25381889cd90901a535b1a913909214685709b7869fd4bfa7e6dd60c2a4fbca7` |
| P/night_dancer | 6744 | `c803a4873385de870cdd465c630789f4a328c948a91cf7fd80904988d3f24680` |
| P/old_man_and_sea | 6895 | `fd16917584860500fa78c36354e90008a8bf2ad204444dcfb5d866b6ae4ec516` |
| P/parade | 1919 | `b96a44209c0132ab29610c2e07f5bf9e378abe1c817c26f6f903db78aed82e10` |
| P/slur_tie_slide_stress | 5747 | `c838ee4c8016e64a13e61db452383f882279c011e698f75c044b150e0cd99d29` |
| P/staff_gallery | 8713 | `fc9419c7ac3e0fa18268f68fc76429b01c6dce39c4ed4e9a9a5cdb3aeddabb74` |
| V/da_shi_sui_xiong_kou | 12752 | `4d93f7e883dcbfa002633c9d837edbfbfd141f23ad182402699f4582fb1de824` |
| V/hanabi | 5860 | `28abc150c10deba28f72d3e3502951a818753697d30bc62c0067d969d5cf873d` |
| V/tenshi_ni_fureta_yo | 11218 | `915a548967814d0bf053ea7ea329420a834ea9dc290da7317186a40c22c1baa8` |
| V/yuai | 7070 | `697c26b952e8fd2f01025fa517aae560a1d077f2977288de68f09c9a8154b211` |

> 复跑要点：GP5 字节可比性依赖与 perf baseline 相同的显式元数据参数
> `--title <name> --artist Artist --tempo 120 --tuning 28 33 38 43`（见 `gp5_check.py`）。
> assessment truth harness 不带这些参数，其 `truth/out/.../<song>.gp5` 与 golden SHA
> 不同（差异在 artist/title 等字符串字段，不是音符/GP5 语义或 golden 回归）。
> `gp5_check.py` 的 10 个 write 单元 total 合计 15,597 ms、11 单元（含 stay `--until measure`）
> 17,912 ms，仅是 HEAD 单次 smoke 读数；与 perf baseline 3 次中位 42,972 ms 不同口径/负载，
> 不作性能回归结论。

### staff truth（5 truth + tenshi stress；HEAD 冻结 exe）

命令：`run_assessment.py --set assessment/<P|V> --case <unit> --until measure
--exe build\tmp\cp1_baseline\bin\aiaomr_e348297d.exe --out ... --review-root ... --report ...`
（完整参数见 `truth/report_*.json` 的 `units[].command`；汇总 `truth_summary.json`）。

| 单元 | 结果 | heads | hollow | extra | counts mismatch | measure |
|---|---|---|---:|---:|---:|---|
| P/kletka | **fail** | 479/480 | 1/1 | 0 | 1 | pass |
| P/night_dancer | **fail** | 349/352 | 4/5 | 0 | 3 | pass |
| P/old_man_and_sea | pass | 111/111 | 0/0 | 0 | 0 | pass |
| P/staff_gallery | **fail** | 647/648 | 24/24 | 0 | 1 | staff-only |
| V/hanabi | pass | 303/303 | 19/19 | 0 | 0 | pass |
| V/tenshi_ni_fureta_yo（stress，非门） | fail | 776/829 | 7/9 | 34 | 22 | pass |

- 5 truth 合计 **2 pass / 3 fail**：kletka bar63 缺 1 head + 1 stem；night_dancer bar24 缺
  1 head/stem/beam/flag/hook、bar61 缺 1 hollow head；staff_gallery bar63 缺 1 head + 1 stem。
  三者的 measure 门均 pass。`old_man_and_sea`、`hanabi` pass。
- tenshi stress 仍 fail（非门），较 B1 历史值 791/829、counts mismatch 5 更差
  （现 776/829、mismatch 22）；不得当新回归，也不得忽略。
- **这是 HEAD 既有基线，不是本轮引入**：`build/tmp/ownership/aiaomr_base.exe`（17:30，
  T8 前）、`aiaomr_t5t6.exe`（17:01）与 4.14 基线 dump 的 `staff.json` 已是相同结果
  （kletka 479/480、staff.json SHA `8355ca9e…`）。12-22 21:31 的 B1 exe（`DB753B88…`）
  5/5 pass 及 AGENTS/旧报告“5 truth 全过”为**过期口径**（B1 报告自述其后
  `7c9ebf1`/`7806734`/`02e4661` 三个 purify/skeleton 提交未重跑 truth）。
  后续 M1/M2 验收应以本 HEAD 实测 2/5 为基线，不能把 5/5 当作当前回归门槛；该缺陷
  归属与处置待 lead 指派（T00 不改源码）。

## 3. 输入/样本盘点

| 样本 | 状态 | 位置/说明 |
|---|---|---|
| p7/p8/p12 songbook 整页原图 | **p12 有整页；p7/p8 无** | `build/tmp/font_study/p12_300-012.png` 是 **2480×3505 整页**（PIL 实测；T14E `ownership_exp/rowlib.py` 的 `load_p12()` 已用它作 p12 源；dev-only，不入库），`ownership_exp/p12_deskew.png` 为同尺寸派生页。**p7 仅左侧裁片**（`p7_intro_left.png` 900×400、`p7_verse_left.png` 900×420）；**p8 无整页且无裁片**；tracked/assessment 内无 songbook p7/p8/p12 整页。故 p12 可试跑，p7/p8 整页与 88/89 notes 验收仍缺原件；不因此改验收口径或伪造结果。 |
| Hello 22 页整页 | **有** | `build/tmp/hello/page-01..22.png`。T12 初步几何检查称实际为 11 或 13 个 staff、全部 1 system/页；与计划原先“11/system、1–2 system/页”不相符，以 T12 实测报告为准。Hello 仍只作行声明/切割压力样本，不要求本期完整转写。 |
| 既有 P/V/S truth | 有 | `assessment/P`、`assessment/V`；含 `parade` 等整页（`parade` 为双谱表钢琴页，可用于无 TAB 双 staff 压力样本）。 |
| staff truth fixtures | 有 | `build/tmp/staff_fixtures`（4 单元：P/kletka、P/night_dancer、P/old_man_and_sea、V/hanabi；共 859 文件，含 `expected.json` 与 `dump/`）；另有 5 truth 单元位图真值在 `assessment/*/*/*/truth/staff_symbols_truth.json`，实测 2/5 pass 见 §2。 |
| font_study 资产 | 有 | `build/tmp/font_study/clef_acc_templates/` 9 原型 + manifest（BLSME 五字体，K=2/2/1/2/2）；不得作为真实裁片模板源。 |

## 4. CP1 后续注意

- 冻结 exe 的测试计数仅作 compare baseline；任何最终门禁必须重建当前 HEAD 后重跑。
- 本次冻结后其他 agent 开始改源码；build 串行，由 lead/一个 agent 统一执行。
- **p7/p8 整页来源未定位**是 M1 验收的**真实未验证项**（p12 整页在 `build/tmp/font_study/` 可用，
  可做 p12 回归）；T15/T16 的合成/单测与 p12/Hello/parade 可先验证机制，p7/p8 整页
  88/89 notes 验收待原件。
- health 计数漂移由最终 `tools/calibration_registry.py --build` / `calibration_evidence.py --freeze`
  流程处理，不在 T00 改源码。

## 5. 基线产物索引（`build/tmp/cp1_baseline/`）

- `freeze.json`：HEAD/commit、CLI 与 8 测试 exe SHA、OpenCV/配置/文档哈希、perf baseline 源文件哈希、门禁汇总。
- `inventory.json`：p12 整页与 p7/p8 缺失、Hello 22 页 SHA、staff fixtures 4 单元、assessment 26 单元、字体/原型/验证集/模板清单。
- `truth_summary.json` + `truth/report_*.json`、`truth/review_*`、`truth/out`：5 truth + tenshi stress。
- `gp5_runs_summary.json`、`gp5_runs/`、`gp5_logs/`：11 单元 GP5 复跑与 SHA/耗时。
- `health.log/.exit`、`pytest.log/.exit`、`cpp_*.out/.err/.exit`、`cpp_tests_summary.txt`。
- 复跑脚本：`run_<suite>.cmd`、`run_health.cmd`、`run_pytest.cmd`、`run_gp5_check.cmd`；
  本会话沙箱下直接 `& exe` 可能失败，用 `cmd /c build\tmp\cp1_baseline\run_*.cmd`（或
  `Start-Process`）复跑。

## 6. 后续 HEAD 变化与当前 truth 复测（2026-12-23 20:50 追加）

- 冻结后外部提交 `22c5bcc5 fix(skeleton): 未读出的拍号字形不再切掉首音` 进入 HEAD（20:09:53；
  非本轮团队改动）。冻结 e348 的 2/5 staff truth 因此过期。
- 用当前构建（含 T10/T11/T12 与 22c5bcc5）重跑 5 truth：**5/5 pass**
  （kletka、night_dancer、old_man_and_sea、staff_gallery、hanabi；报告在
  `build/tmp/cp1_current_truth/report_*.json`）。之前 `e348` 的 2/5 仅作为冻结历史基线，
  不再作为当前回归门；T16/T19B 以当前 5/5 为回归基线。
- 当前 target-only GP5 对 e348 golden 仅 3/10 匹配；kletka 已定位差异为 bar63 拍号修复后
  多保留 1 个符头/符干（`systems.json` 相同，skeleton/measure 在 bar63 变化），与 T10/T11/
  T12 的系统行划分无关。其它页也含 22c5bcc5 或 T12 parade 变化；**CP2 起需以当前构建重新
  冻结 target-only GP5 golden**（或建 22c5bcc5 clean worktree 对比），不能直接用 e348 的
  10 个 SHA 断言“GP5 字节不变”。
- 本报告 §2 的 252/14,131（旧 exe）、2/5 truth、e348 GP5 10/10 为冻结历史；当前构建测试
  计数见 CP1 checkpoint 报告（275 cases/14,659 assertions、pytest 98）。
