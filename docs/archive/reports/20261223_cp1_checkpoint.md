# CP1 检查点：基线与契约、spike 结果（2026-12-23）

状态：**CP1 完成，进入 CP2（M1 目标轨主链）**。CP1–CP4 实现已提交为 `2ce17faa`
（checkpoint commit）；未改 archive/assessment 原图。HEAD 冻结时为 `e348297d`；工作期间外部提交 `22c5bcc5` 进入 HEAD
（未读出的拍号不再切掉首音），当前构建含该提交，见 §4。

## 0. 四个检查点

| 检查点 | 范围（T#） | 出口 |
|---|---|---|
| **CP1 基线与契约**（本报告） | T00、T01、T03、T05、T10、T11、T12、T14E | 基线冻结/样本盘点；BLSME 资产+合成验证集；GP5-only 能力矩阵；RowPlan/CLI 单权威；N-staff band；评估子项；ownership 实验 go/no-go |
| **CP2 M1 目标轨** | T13、T14、T15、T16、T18A、T18B、T19 | 目标 bass 轨贯通；旧单轨/truth 不回归；target-only GP5 可复现；p7/p8 整页来源未定位项显式记录 |
| **CP3 其它轨与多轨 GP5** | T17、T19D、T19B、T20、T21、T23 | 其它 kept 轨可读；GP5 多轨/非吉他投影；写轨选择；treble/key/per-track meta |
| **CP4 字形/C4/评估/门禁** | T22、T24、T30、T31 | 临时记号 BLSME 化并删旧真实裁片；C4/合成证据；全 changes/truth 校验；全量门禁与报告 |

## 1. CP1 交付与证据

### T00 基线冻结（报告 `docs/archive/reports/20261223_cp1_baseline.md`）

- 冻结 HEAD `e348297d` 的 CLI 与 8 测试 exe 到 `build/tmp/cp1_baseline/bin/`；
  exe SHA `D41748B7…33877533B…`、10 个 target-only GP5 SHA、11 单元 11/11 exit0。
- 冻结 exe 下 C++ **252 cases / 14,131 assertions**（8/8 exit0）、pytest 82；health **6/7**
  （`health_calibration_registry` 既有行号漂移：preprocess 204→203、sample_ref 288→287）。
- 样本真实情况：**p12 整页存在**（`build/tmp/font_study/p12_300-012.png`，2480×3505，11 rows/20 bars）；
  **p7 仅 2 个左侧裁片、p8 无整页/裁片**；Hello 22 页为 **11/13 staff、1 system/页**（非计划的
  11 rows/1–2 systems）；`parade` 为 2-staff 钢琴整页，可用于无 TAB 双 staff。
- 冻结 e348 时 staff truth 为 **2/5**（kletka/night_dancer/staff_gallery 缺 bar63 音符），
  tenshi stress 776/829；均已记入报告。**该结果随后被 22c5bcc5 修复**，见 §4。

### T01 BLSME 资产（报告 `docs/archive/reports/20261223_t01_blsme_assets.md`）

- 9 个 tight 原型 `.inc`（treble 2、bass 2、sharp 1、flat 2、natural 2；proposal=各 kind 首个）
  与 header-only `clef_acc_templates.hpp` 解码接口；无运行时字体；旧真实裁片矩阵未动（T22 删除）。
- 合成验证集 1,500 主样本 + 90 八分休止硬负样本（5 字体×5 尺度×12 退化条件），
  `build/tmp/font_study/clef_acc_validation/`；闭集最差 .921、LOO 偏低，如实记录。
- 供 T20/T21/T22/T24 消费；T24 需用 C++ 内核重评分后定门，不把 Python 分数当 C4 measured 结论。

### T05 GP5-only spike（报告 `docs/archive/reports/20261223_gp5_only_spike.md`）

- 多轨 GP5 容器可行：N track block + 共享 MeasureHeader + 时间优先 measures；多轨内 Bass
  track block/measure body 与单轨 control 逐字节相同（单轨 golden 可保持），MIDI channel/program
  成对分配，notation-only `flags2=0x02` 可被 PyGuitarPro 读回。
- 7 弦虚拟网格（高→低 `[108,90,72,54,36,18,0]`，fret 0..36）覆盖 **MIDI 0..127** 已读回验证；
  非吉他轨用虚拟 string/fret + notation-only，真实 TAB 轨保留真实调弦。
- 限制：GP5 的 key/time/barline 是共享 MeasureHeader；未发现乐器 chromatic transpose 字段，
  Track 只有 clefTranspose/Secondary。GP5-only 首版按**实音/实调**投影（sax/trumpet 回放正确、
  谱面为实音记谱），MusicXML 后置保留原印刷移调谱。钢琴双谱表 `clefTranspose=0,secondary=12`
  可写可读但无 per-note staff，客户端显示未验证；T19D 不先承诺双谱表。

### T10 + T11 RowPlan / CLI（task-6/7 完成）

- `common/instrument.hpp`：15 个 Instrument 子类型 + 移调表/显式覆盖；sax/other/unknown 不隐式 0。
- `common/row_spec.hpp`：RowSpec/SystemBinding/SystemRowPattern/RowPlan、JSON roundtrip、
  validation、默认分轨（keys/piano 相邻两行合并；同乐器多声部须显式 @track；kept unknown/drums
  拒绝）；`kMaxRowsPerSystem=16`。
- recognition schema v3、`ImageProfile.row_plan`、`RecognizeOptions.row_plan_hint`；CLI 给出 rows
  时跳过行检测、缓存只存原始观察且不入 key；prompt classify-3；AI 支持 `systems:[[...]]`。
- CLI `--rows` 新语法（`~`、`:instrument`、`@track`、`*`、`;`、`@p.s:` 绑定、16 行），
  `--write-tracks target|all|ids` 解析（存 RunOptions；**写出接线是 T19B**）；旧语法兼容；
  错误 exit3；`recognition.done` 带有效 row_plan。
- 证据：recognition **27 cases/310 assertions**、CLI **36/735**，exit0；单测覆盖 CLI 覆盖 AI rows、
  无 rows 用 AI observation、旧 `staff,tab,number`、cache 隔离。

### T12 purify N-staff band（task-8 完成）

- `SystemBand::blocks`（N staff + 可选 1 TAB）覆盖布局与 V/gap 路径；TAB 前连续 staff 合一条
  system；无 TAB 按 declared K（正倍数）或间距分组，K 不整除告警 `no_tab_row_grouping_ambiguous`；
  >6 行粘连 staff 保持旧行为，避免 aitsura/go_go/yuushinron 回归。
- 证据：purify **37 cases/797 assertions**；Hello 22 页 22×1 system（9 页 11 staff、13 页 13 staff）；
  合成 2×11 system 页正确分组；评估 P 110 页 109 行形状相同、仅 parade 按预期从 2 system 变
  1 system 双 staff；9-line sticky block 6 页与基线一致。
- API 未改 public；T13 在其上接入 RowPlan 元数据与匹配。

### T03 评估子项（task-5 完成）

- 新增 `core/signature_meta.py`、`_signature_metrics`：`clef_ok/key_ok/time_ok`、
  `clef_changes/key_changes`、per-track/staff 对齐（`meta.tracks`/扁平 staves）、legacy fallback；
  `clef_key_time_ok` 合并兼容（AND）；P 硬门/V 记录不变。
- key 只比 fifths，`major` 不作准确率（生产恒 true）；unknown 独立于 0；courtesy 不算 change；
  全 key/clef changes 检查；time 全条目检查；旧 expected 的 m1 初始声明归一化。
- 证据：pytest **98 passed**（82 基线 + 16 新）；基线 dump 发现真实问题：P/night_dancer 在旧
  合并 gate 下 pass，但全 `key_changes` 检查暴露 extra m73 -3 / m76 -2，现 P 硬门 fail；
  V/tenshi 10 个 extra（record-only）；需 T21/T30 处理。实际 per-track dump 尚未有（T23）。
- 输出 schema 约定：dump `meta.tracks=[{track,staves:[{staff,clef,key,clef_changes,key_changes}]}]`，
  time 为顶层 shared；T23/T30 按此落地。

### T14E ownership 实验（task-3 完成；报告 `docs/archive/reports/20261223_t14e_ownership_result.md`）

- 6 个审计页（Hello-01/05/08/22、p12、parade；63 rows、493,258 own px）：
  **O（组件 ownership + 共享结构单列）** foreign=0、own_loss=0、nonmusic=0、grid 63/63；
  B（x-dependent DP seam）own_loss 0.8–2.3%（加权 1.25%，6,183 px）、47 foreign comps、
  大量 decoration/非本行墨迹；B0 1.9–10.8%。O 原型 4–59 ms/页，B 44–1,103 ms/页。
- 关键负结果：**O 不带共享 barline 单列时 0/63** → shared barline list 必须；p12 上 B 虽无
  foreign，却把 52,098 px lyrics/chords/extenders 带进行 crop；13 个自动 shared arcs 中仅 1 个
  真跨行候选（其余是单行 tie/slur 被相邻 drum 干扰）。
- 结论 **GO for O**；unit=非结构 ink 连通域（mask staff/TAB lines、barlines、header）+ fragment
  grouping；shared structure 单列并复制给覆盖行；decoration 排除；unknown/shared 不猜。
- 限制：p3/p7/p8 无整页；oracle 是规则标签+48 人工审计，不是全真值；O 的零 loss 在参考标签下
  由定义保证，T14 C++ 实现需实测。T14 产品等 T13 后开工。

## 2. 当前构建验证（CP1 结束时）

- C++（current build，T13 之前）：common 4/25、recognition 27/310、purify 37/797、skeleton 21/259、
  measure 85/11,879、assemble 44/442、writers 21/212、cli 36/735；合计 **275 cases / 14,659 assertions**，
  8/8 exit0。
- pytest **98 passed**；静态：check_layers --strict-submodules、check_format、
  check_config_defaults、check_spec_counts、check_px_thresholds --strict 均 exit0。
- health：除 `health_calibration_registry`（行号漂移）外 6/7；registry 重建留 T24。
- staff truth（current HEAD 22c5bcc5）：**5/5 pass**（report 在 `build/tmp/cp1_current_truth/`）；
  冻结 e348 的 2/5 已注明为过期历史。

## 3. 关键 handoff / 下一步

- T13 purify 消费 `profile.row_plan`、per-system 匹配/歧义、`~`、RowLine 元数据；T13 当前测试
  编译修复中（common/RowPlan 命名空间）。
- T15 skeleton 字段/目标（row-cli 已获准提前开工，等 T13/T14 接口）；T16 由 baseline 在 T15 后
  接手；T18A 由 model-track 已开始（common/pitch + canonical model），T18B 等 T16。
- T11 的 `--write-tracks` 仅解析；T19B 接线；多轨 writer T19D 用 T05 的通道/虚拟网格结论。
- **p7/p8 整页仍缺**，M1 的 88/89 notes 与 p3 2px 紧邻验证无法完成，需原件；不以裁片/合成
  数据伪造。p12/Hello/parade/现有 staff truth 作为可用回归。
- 当前 target-only GP5 对 e348 golden 3/10 匹配（22c5bcc5 修复导致）；CP2 需以当前构建重新冻结
  target-only golden（或 clean 22c5bcc5 对照），否则“GP5 不变”会误报。
- 下一步 CP2 完成 T13/T14/T15/T16/T18A/T18B/T19；期间保持 8 套件/pytest/静态门禁；CP3 另起
  T17/T19D/T19B/T20/T21/T23。风险：piano 双谱表 GP5、per-row effective meta（T23 所有权）、
  其它轨 truth 缺口、T14 C++ ownership 误归属。
