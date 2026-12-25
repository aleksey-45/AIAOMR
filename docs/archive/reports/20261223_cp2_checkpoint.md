# CP2 检查点：M1 目标轨主链（2026-12-23）

状态：**CP2 目标轨主链完成**：T13→T14→T15→T16→T18A→T18B→T19(target) 贯通；
T19D 多轨 GP5 重写也已完成（归 CP3），**target-only 10/10 可写单元 GP5 SHA 在 T19D 前后
逐字节相同**。实现提交 `2ce17faa`；基线 HEAD `22c5bcc5`（外部拍号修复），目标 truth 当前 **5/5**。

## 1. 范围与出口

CP2：T13 purify RowPlan/匹配 → T14 行 ownership/切割 → T15 skeleton 多行/target →
T16 measure 目标行读取 → T18A canonical track 模型 → T18B assemble per-track 接线 →
T19 target 写出。出口：旧单轨/truth 不回归、目标 bass 链可跑、target-only GP5 可复现、
p7/p8 整页来源未定位显式记录。

## 2. 完成项与验证

### T13 purify RowPlan（task-9 完成）

- 消费有效 RowPlan（profile.row_plan；空回退 flat rows）；绑定 page/system、full match、
  ambiguous 失败、缺 kept/~/绑定缺失/多余块 warning；RowLine 透传 instrument/track/
  disposition/target/transpose；kDrop 留供 T14 切割后删；page.layout=legacy rows。
- 证据：`aiaomr_purify_tests` 46 cases / 983 assertions（T13 后 43/890；T14 后 46/983 含
  row_ownership tests）；`[row_plan]` 6/66、`[band]` 5/124；新 warning codes 待 T31 spec 同步。

### T14 行归属/切割（task-10 完成，报告 `20261223_t14_ownership_impl.md`）

- `row_ownership.{hpp,cpp}`（X）+ `system/cut.{hpp,cpp}`（S）：非结构 ink 连通域 per-row
  ownership；单列 shared barline（full-row-band run 判定）；多 staff 系统的 kept 行
  `RowLine.crop = {box,image,lines 相对}`；foreign/decoration 白化；kDrop 参与后移除、
  mark_rows 重映射；legacy 1staff(+TAB) 不进入 ownership、行为不变。
- 证据：purify 46/983；T14E Python 6 页/63 rows：O foreign=own_loss=0、grid 63/63，
  B own_loss 0.8–2.3%、B0 1.9–10.8%；O 原型 4–59ms/页（非 C++ 预算）。C++ 真实页精度/
  耗时未单独量（T14 报告 §5）。
- 发现并修复：barline 覆盖条件过松（1px staff-line run 被当全行覆盖）；kDrop early-return
  导致 lines 被清空；T15 kNumber 无 crop 的几何 guard。

### T15 skeleton 多行/目标（task-11 完成，修 shared barline 后 30 cases/431 assertions）

- SystemRow/MeasureRow：track/staff/instrument/optional transpose/target；MeasureRow
  另 row_index/clef/clef_explicit/key_fifths/key_explicit；ScoreMeta target_track/target_staff；
  legacy pair 路径 rows[] 空、byte-identical。
- 目标：TAB 上方最近 bass（instrument bass/省略 + kBass）；无 TAB 唯一 bass 或显式 `*`；
  冲突/不唯一/非 bass/非最近/多 TAB/track 冲突/track layout mismatch 硬失败；legacy 单 kept
  staff+unknown clef 选 target + `target_clef_unknown_legacy`；TAB 复用 target track/staff。
- T14 crop 消费：页码范围；RRowCrop 行图；measure 子图从行图切；staff_frame_offset=target row
  local_box 原点；T14 shared_barlines 接入 find_measure_boxes（Hello page-01 由 no_barlines
  → 10 dividers/9 measures）。
- 证据：skeleton 30/431 exit0（T20 前）；Hello page-01（11 staff，显式 11-row plan，
  target row10）`--until write` 成功：**8 measures**（header-zone filter 后；T14 shared 513
  实为 4/4 时间签名笔画，非小节线；详见 T14E 勘误），无 no_barlines，target staff 0 noteheads；
  m1 含 header+rest；m1 rest 被读为 1920（whole rest 时值警告，T16/T17 rest 分类 residual，
  不影响 head/stem truth）。p7/p8 原件缺；p12/parade 多 staff e2e 后续。

### T16 measure 目标行读取（task-12 完成）

- `StaffRowSymbols`（per-row symbols/rests 槽/元数据）+ `StaffReadResult.rows/row_failures`；
  `read_staff_rows`；旧 `StaffSymbols`/staff.json schema 6/CLI/writers 保持；多行选 target
  （>1 staff 0/>1 target 或 track!=meta.target_track → 硬错误）；非 target 行失败隔离；
  rest 只读 target 行；TAB 仍 T16；audit symbols frame=target staff frame；无 merge。
- 证据：measure 94 cases / 12,061 assertions exit0（含 T16 新测试）；T22 后同；truth 5/5。
- 限制：p7/p8 88/89 未验；T23 effective clef/key 未接；非 target 行额外墨迹为诚实 residual
  待 T17（T16 的 T17 rests 槽已留）；legacy target 30/50 等不回归已跑。

### T18A canonical 模型（task-13 完成）

- `common/pitch.hpp`：Pitch/TabPosition、MIDI 一致性、key-aware spelling。
- `assemble/api.hpp`：Track/TrackHeader/Staff/StaffMeasure/TrackMeasure/Note 追加 staff/
  written_pitch/optional tab；TargetRef；ScoreDocument.tracks/target；validate_score 重载。
- v2 canonical-only JSON + v1/missing 迁移；schema；validate tracks（结构/目标全在/缺席/
  pitch-tab-transpose/键号变化/投影一致）；selected-tracks 诊断。
- 证据：assemble 53/711（T18A）→ 57/868（T18B）；accessors/JSON/迁移单测；header budget
  200→320；assemble layout≤15 sources（validate 移到 tracks/）。

### T18B per-track 装配（task-14 完成）

- 从 T15 meta.systems.rows 建全部 Tracks（顺序首次出现；target 可非第 0）；target header
  Bass/33/−12/legacy tuning；非 target staff-only header；present+empty staves 占位、
  absent present=false 不重编号；target 内容来自旧投影，多行 target 初值用 target row 证据
  （不读 global meta）；target Staff key/clef changes 从投影派生；TAB-vs-staff 发声音高
  不一致仅非 lossy warning。
- 证据：assemble 57/868 exit0；`track_assembly_test` 4 cases；legacy target 投影不变；
  CLI 36/735；staff truth 5/5。
- 待办：T18B-Consumer（task-20）在 T17 后为非 target StaffMeasure 填 beats/slurs/pitch；
  T19B 传 staff_stage.rows；当前非 target 为 present+empty 占位，不是可听内容。

### T19 / T19D（完成，归 CP3 边界）

- target-only GP5 基线（T19D 重写前，`build/tmp/cp2_gp5_base/gp5_runs_summary.json`）与
  重写后（`build/tmp/cp2_gp5_post_t19d/gp5_runs_summary.json`）：**10 个可写单元 SHA 全部相同**
  （parade 仍 target_unknown；stay_with_me until measure 无 GP5）；对 e348 旧 golden 3/10
  （差异来自 22c5bcc5 拍号修复等，已记录，不是本次回归）。
- T19D：多轨 track blocks/共享 headers/时间优先 measures、channels/program、notation-only
  虚拟 7 弦网格、GP5 实音/实调投影、target-only 保持；writers **30 cases / 407 assertions**
  exit0；PyGuitarPro 24/24 读回；T19 target 消费已并入（T19D 报告
  `docs/archive/reports/20261223_t19d_gp5_multitrack.md`）。T19B CLI 写轨选择仍未接线（CP3）。
  **T21 key 修复后（CP3）target-only 最终基线更新**：night_dancer 6771→6767、
  slur_tie_slide_stress 5747→5783、da_shi 12003→12021、tenshi 11263→11243、yuai 同尺寸
  hash 变化；见 `build/tmp/cp3_gp5/gp5_runs_summary.json`（最终基线）；T19D 当时
  10/10 相同仍成立，差异来自 T21 去除假 key_changes（night/tenshi 等）。

## 3. 当前验证汇总（CP2 阶段）

- C++：common 4/25、recognition 27/310、purify 46/983、skeleton 30/431（T15/T16 后；
  T20 另加 6 cases，其中 4 个 treble 测试待 T20 修复）、measure 97/12,121（含 T17）、
  assemble 61/1,002（含 T18B-Consumer/T20 treble tests）、writers 30/407（T19D）、
  cli 36/735；合计约 **331 cases / 16,014 assertions**，除 T20 的 skeleton 4 个用例外均
  exit0。T13/T14/T15/T16/T17/T18A/T18B/T18B-Consumer/T19D 已构建验证。
- pytest 98（T03 后未再变）；static：T13/T14/T15/T16/T18A/T18B/T22 各自 check_layers/
  check_format 部分通过；全量静态门禁待 T20/T17/T19D 合并后重跑（当前 check_layers 还报
  writers/api 预算与 T20/T17 in-flight 文件）。
- staff truth（当前构建）：5/5 pass（kletka/night_dancer/old_man_and_sea/staff_gallery/
  hanabi；`build/tmp/cp2_truth/report_*.json`）；冻结 e348 的 2/5 不再作当前门。
- 真实多 staff e2e：Hello page-01 11 staff（显式 rows/target）→ 8 measures；parade 2 staff
  （`--rows staff:keys,staff:bass*`）→ exit0 3 measures（无 TAB，measure notes 0；是当前
  no-TAB staff rhythm 的空占位，不是 T14 回归）；T14/T15 的 T13 多 pattern/绑定由 purify
  API/单测覆盖，CLI 真实 2-system 页缺样本。

## 4. 未验证 / 风险（必须保留）

- **p7/p8 整页缺失**，M1 的 88/89 notes 与真实多 staff 2px 紧邻仍无法验；p3 仅局部；不伪造。
- T14 C++ ownership 在 Hello/p12/parade 的像素级 own_loss/foreign/耗时未单独测；T14E 为
  Python 参考标签实验；T14 产物在 Hello 能切 9 格但该页目标是基本空 Bass 行，不能当阅读
  准确率证据。
- T12/T13/T14 多 staff 真实页仅 Hello（1 system/11 rows）与 parade；无真实 2-system
  11-row 页；T14 shared_barlines 对 p12 brace/terminal 的 e2e 待 T20/T31。
- T17/T18B-Consumer 已提供非目标行读取/内容（合成 2/3 cases + frame offset 回归）；
  **真实多轨非目标轨内容/truth 未验证**；T19B 尚未把 `staff_stage.rows` 接进 CLI；
  per-row effective clef/key 为 T23；当前 target-only GP5 10 单元已在 T19D 后逐字节回归。
- T19D 多轨/非吉他已完成（T05 设计）；T05 已知：GP5 无 per-track chromatic transpose、
  钢琴双谱表无 per-note staff（T19D 对多 staff track E_WRITE，未承诺；**后续 T25 已支持
  非 TAB 2-staff 上 treble+下 bass 双谱表，见 `20261223_t25_writer_twostaff.md`**）。
- `parade` 无 TAB/无 bass 的目标规则：当前 default target_unknown（exit1）；是否允许显式
  `*` 指向非 bass/piano 目标属产品决策（计划只允许 bass target；本轮未放宽）。
- 全部改动未提交；HEAD 22c5bcc5 为外部提交；CP2 target-only GP5 基线需随 T19D 再冻结。

## 5. 下一步（CP3）

T20 treble（clef-key 进行中，4 个 skeleton treble 测试待修）；
T21 key；T23 per-track effective meta/dump；T17 非目标行读取（baseline 进行中）；
T18B-Consumer + T19B CLI `--write-tracks` 接线性；随后 T24 calibration registry/C4、T30
truth/expected per-track、T31 文档/全量门禁。
