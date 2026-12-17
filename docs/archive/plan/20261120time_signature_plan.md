# 20261120 拍号中途变换识别计划 v0.1

> 范围：skeleton 层新增“系统内拍号变更”检测与逐小节拍号传播，measure 层过滤拍号字形；
> 不改时值/节奏装配。依据 [skeleton_spec §2](../../spec/skeleton_spec.md)、
> [measure_spec](../../spec/measure_spec.md)、[outline.md §1.5](../../architecture/outline.md)。
> 真实验证语料：现有 assessment truth 单元拍号全为恒 4/4，唯一覆盖中途变换的是
> `archive/.../tests/fixtures/staff/gallery`（只读），本计划把它作为拍号验证页。

## 0. 目标、边界与原则

- 目标：
  1. 检测**系统内小节线后的拍号变更**（以及系统行末的 courtesy 拍号），产出事件；
  2. 传播成每小节生效拍号 `measures[].time = {beats, beat_type, source}`；
  3. measure 层拿到拍号字形 bbox（exclusion），避免数字被休止/符头误检。
- 非目标：
  - 时值/节奏装配（writes 后续消费 `measures[].time`，本期不做）；
  - clef/key 中途变更（复用事件机制，但本期只做拍号）；
  - common time `𝄴` / cut time `𝄵` 的硬分类先放 P2（先 evidence）；
  - 多声部 polymetric 的完整语义（先记录逐行事件 + warning）。
- 原则：先量后做；只信真实页（禁合成页 pipeline 测试）；判不准只记 evidence/abstain；
  不改系统 header 的既有行为；不改变 P/V 现有 TAB/rest 计数。

## 1. 语料事实（先量）

- assessment 现有 truth 单元拍号序列全部只有一次 4/4：
  `night_dancer` 102 小节、`kletka` 65、`old_man_and_sea` 38、`hanabi` 107；中途变更 **0 处**。
  → 现有 assessment 无法验证“中途变更”，必须找真实覆盖页。
- `gallery`（88 小节 / 5 页 / 30 系统，600dpi 导出，`deg≈35.5`）拍号变更真实存在：
  `m26 6/8 → m30 3/4 → m32 2/2 → m35 2/4 → m37 4/4 → m48 3/4 → m49 6/8 → m50 4/4
  → m83 12/8 → m84 5/4 → m85 4/4`（含连续小节变更，适合压测）。
  来源：[gallery README](../../../archive/aiaomr-python-v0/tests/fixtures/staff/gallery/README.md)、
  `gallery.gp5`、`pages.json`（每页系统与 bars 区间）、`export/page0X.png`。
- 典型变更位置：小节线正后方（新小节起点）；行末 courtesy 拍号（换行提示）也常见；
  grand staff 可能两行都印，也可能只印一行。
- V 视频帧 `deg≈13–17`，数字模板可能不稳 → 必须“双数字都过阈值才硬判”。

## 2. 设计

### 2.1 数据模型（skeleton meta）

```text
struct TimeSigEvent {
  page, system, row_index,
  x,                          // 事件左缘（页面坐标）
  measure,                    // 归属小节（1 起；courtesy 事件标下一系统首小节）
  beats, beat_type,
  explicit, confidence,
  kind: digit | common | cut | uncertain,
  source: header | change | courtesy
};
meta.time_signatures: [TimeSigEvent...]      // 变更点，按 system/measure/x 排序
measures[].time: {beats, beat_type, source}  // 传播后的每小节生效拍号
```

兼容：系统起点事件仍记 `source=header`（沿用现有 header 拍号结果）；中途事件追加为
`source=change`；行末 courtesy 记 `source=courtesy` 且 `measure=下一系统首小节`。

### 2.2 检测 pass

新增 `detect_time_signature_events(gray, system, boxes, cut, thresholds, video_scale)`，
在 `find_measure_boxes` 之后、构建 MeasureCrop 之前执行；输出按行事件。

- 扫描窗口（只看边界附近，避免全页误检）：
  1. 小节起点：`[box.x, box.x + min(4deg, 0.35×cell宽)]`，每个 staff 行独立扫描；
  2. 系统末 courtesy：`[末 box.x1 − 4deg, 末 box.x1]`；只标 hint，不直接改本系统；
  3. 系统起点：继续由现有 header 检测负责，不重复扫。
- 判据（复用 header 的同一套函数，抽成 `match_timesig_glyph()`）：
  - 列段 `split`（谱表中线上下都有墨）+ 宽 `0.55–2.0deg` + 高 `3.2–4.2deg`；
  - 上/下两半分别套数字模板（`match_beat_type_canvas`），**两个都过阈值**才确认
    `beats/beat_type`；否则只记 `kind=uncertain` evidence，不硬判；
  - V 视频尺度：追加 `detect_timesig_region_right` 宽墨列证据（只用于右缘/候选补充）。
- 逐行独立：`row_index` 必填；grand staff 两行都印时按 `|Δx|≤0.4deg` 且数值一致去重；
  数值冲突记 warning `time_signature_row_conflict`，两行事件都保留（消费端取多数/首行）。
- 归属映射：按 x 找最近的左侧小节边界（容差 `0.8deg`）→ `measure`；若在系统末窗口且更靠近
  右边界 → `courtesy`；正常窗口内但离边界 > 容差 → 降级为 evidence（`kind=uncertain`）。
- 阈值全部进 `configs/skeleton.toml`（例如 `timesig_window_deg`、`timesig_digit_accept`
  复用现有拍号相关阈值；需要新增的按 deg 归一并写注释）。

### 2.3 传播

- 系统 header 的拍号作为该系统首小节初值（按行取第一个 staff 行）；
- 按 `measure` 升序应用 `change` 事件；`courtesy` 事件在下一系统首小节起效（若下一系统 header
  也有拍号，以 header 为准并记 evidence 去重）；
- 无 header 拍号时继承上一系统最后生效值；仍无 → `beats=beat_type=0` + warning；
- dump 增加 `measures[].time` 与 `source`，便于逐小节核对。

### 2.4 measure 层消费

- `MeasureContext` 增加 `time_beats/time_beat_type`（后续 rhythm/时值用）和
  `glyph_exclusions`（本小节内拍号字形 bbox，页面坐标→crop 坐标）；
- rest/符头候选与 exclusion 相交则跳过（拍号数字不再被当休止/符头）；
- 本期不改 measure 输出 schema，只加字段/过滤；writers 后续接 `measures[].time`。

### 2.5 review 与 dump

- skeleton review：把 `TimeSigEvent` 画成蓝色小方框，框旁标 `beats/beat_type`（1px）；
- measure review：可选画 exclusion 框，便于核对拍号数字被跳过；
- `skeleton.json`：`meta.time_signatures` 事件 + `systems[].rows[]` 已有 header 字段 +
  `measures[].time`。

## 3. 任务分解（每项可独立验证）

**T1 抽取判据函数（无行为变化）**
- `meta.cpp` 中“split 字形 + 上下数字模板”逻辑抽成 `match_timesig_glyph()`，header 检测改用它。
- 验收：ctest 6/6；P/V 全量计数不变（479/346/111、602/395、hanabi 现状）。

**T2 事件检测 pass + dump + review 蓝框（只读，不接下游）**
- 新增 `detect_time_signature_events()`；header 起点事件兼容输出；系统内/系统末窗口扫描；
- dump `meta.time_signatures`（含 source/x/measure/confidence），review 画蓝框。
- 验收：gallery 5 页人工核对 12 个变更事件（x 对齐小节线、`beats/beat_type` 全对）；
  P/V dump 无新增 change 事件（恒 4/4 只有 header 事件）。

**T3 逐小节传播 `measures[].time`**
- 实现 2.3 传播与 dump 字段。
- 验收：用脚本从 `gallery.gp5` 导出 (measure, beats, beat_type) 序列，与 skeleton dump 全等；
  P/V 各单元全小节 4/4；hanabi 同现状。

**T4 measure 层 exclusion + time context**
- `MeasureContext` 新字段；rest/符头过滤；CLI 传递。
- 验收：P/V 计数不变；gallery 页拍号数字不再被当休止/符头（人工 review）；
  hanabi rest 指标不退化（可观察是否顺带下降）。

**T5 courtesy 行末事件 + 下一系统 hint（P1）**
- 行末窗口事件映射到下一系统首小节；与标题/速度记号共存的例外记 evidence。
- 验收：gallery 换行处拍号不重复、不漏；P/V 无影响。

**T6 common/cut 模板（P2，可选）**
- `C`/`C|` 两个归一化模板或结构判据；不达标不硬判。
- 验收：gallery/人工页有 common/cut 时能给出 `beats=4,beat_type=4`（cut 为 2/2 或按 spec 明确）。

**T7 文档与验证入口**
- `docs/spec/skeleton_spec.md`（事件/字段/阈值）、`docs/spec/measure_spec.md`（exclusion/time）
  同步；验证脚本放 `tools/assessment/`（读 archive gallery，只读，不迁移数据集）。

## 4. 验收与回归标准

```text
ctest 6/6
P/kletka 479、P/night_dancer 346、P/old_man_and_sea 111（不变）
V/stay_with_me 602、V/yuai 395（不变；hanabi 仍为已知 rest fail）
assessment：6 pass / 1 fail（现状）
gallery：12 个变更事件全检出、measure 归属正确、每小节 time 序列与 gp5 全等
review：蓝框只出现在真实变更处；无新 fabrication
```

## 5. 风险与回退

- **V 低分辨率数字模板误检**：双数字都过阈值才硬判，否则 evidence；阈值入 config，
  按单元可调，不提升为全局常量。
- **行间冲突**（两行印不同拍号，或一行漏印）：逐行事件 + 多数/首行策略 + warning；
  不静默取一个。
- **courtesy 误归属**：只作 hint；下一系统 header 与 courtesy 冲突时以 header 为准。
- **性能**：每小节窗口很小，复杂度 O(systems × rows × boxes × window)，可忽略；
  仍按 skeleton 现有耗时 gate 抽查。
- **回退**：事件检测 pass 与 propagation 分开关；若 T2 误检多，只保留 header 行为并
  把 T2 标记 evidence-only，不影响 T3 之前的绿基线。

## 6. 未决问题

1. common/cut 是否升到 P1（取决于 gallery/真实页出现频率）；
2. 拍号是否可能印在小节内部非边界处（先 evidence，不硬判）；
3. polymetric 多行不同拍号的消费语义（writes 阶段再定）；
4. gallery 是否迁成 assessment dev-only 单元（需 Lead 决定；当前只读验证）。

## 7. 参考

- [gallery README / pages.json / truth.json](../../../archive/aiaomr-python-v0/tests/fixtures/staff/gallery/README.md)
- 旧 Python 拍号/调号：`archive/aiaomr-python-v0/src/aiaomr/score/locate/staff/headers.py`、
  `skeleton_printed.py`（只作 oracle）
- [skeleton_spec](../../spec/skeleton_spec.md)、[measure_spec](../../spec/measure_spec.md)、
  [manual_review_spec](../../spec/manual_review_spec.md)

## 8. 实施记录（T1 / T2 / T2b，2026-11-21）

- T1 已做：`is_timesig_geometry()`、`read_timesig_glyph()`（含多位数切分）抽到 meta.cpp，
  header 与变更检测共用；ctest 6/6、P/V 计数不变。
- T2 已做：`detect_time_signature_events()` 逐 staff 行扫小节起点 + 系统末 courtesy；header 没读出的
  系统首格补扫（可向左进入 header 裁除区）；输出 `meta.time_sig_events`、review 浅蓝框 `#00B0FF`。
- T2b（选项 2：轻量多字体模板）已做：拍号数字匹配三套模板取最高分（主 2/4 + text 0–9 +
  MuseScore/GP8 实测备选 1/2/3/4/5/6/8）；`header.change_digit_accept=0.80` 过滤低分事件；
  多位数（12/8）支持“先整字匹配、失败再按最少墨列切分”；几何放宽到宽 ≤3.5deg、高 ≤5.5deg。
- gallery 实测（真实 5 页，11 处变更）：
  - 系统内变更 8/8 全对：m26 6/8、m30 3/4、m32 2/2、m35 2/4、m48 3/4、m50 4/4、m83 12/8、m84 5/4；
  - 误检 0；
  - 系统起点变更 m37 4/4、m49 6/8、m85 4/4 由 header 正确读出（T3 合并进 `measures[].time`）。
- 回归：ctest 6/6；assessment 7/7 pass（P 479/346/111，V/hanabi 247 音/11 休止），计数不变。

## 9. 实施记录（T3，2026-11-21）

- `propagate_time_signatures()`：优先级 header（系统首格）> 变更事件（同格取最高置信）> 继承上一格；
  写 `measures[].time={beats,beat_type,source}`（source=header|change|courtesy|inherit）；
  `meta.time_signatures` 由传播结果重建（首值 + 值变化点），header/事件同格冲突记 warning（header 胜）。
- 合理性闸：分母只接受 2/4/8/16/32、分子 1–32（清掉 kletka 上 3 个 4/1 噪声事件）。
- gallery 全 5 页一次输入（88 小节）实测：`measures[].time` 与 gallery.gp5 **88/88 全等**；
  `meta.time_signatures` = 12 个变更点（1 4/4、26 6/8、30 3/4、32 2/2、35 2/4、37 4/4、
  48 3/4、49 6/8、50 4/4、83 12/8、84 5/4、85 4/4），与 gp5 完全一致。
- 回归：ctest 6/6；assessment 7/7 pass；P 计数 479/346/111、V/hanabi 247 音/11 休止不变。
- 已知限制：V 视频帧（hanabi）header 拍号仍读不出 → `time_unknown`（pre-existing，assessment 无拍号真值门）。

## 10. 实施记录（T4，2026-11-21）

- `MeasureCrop.glyph_exclusions`：系统内拍号变更字形（header 不会裁它）转为裁片局部 bbox；
  `MeasureRow.local_box`：多 staff 行合并用相对 `measure.image` 的行框（不读 `crop.box`，满足层契约）。
- measure 层：`read_staff_symbols` 抹掉排除区像素（二值+浮点墨图）；`read_rests` 候选框与排除区相交则
  记 `rest_timesig_glyph` evidence 并跳过；`MeasureContext.time_beats/time_beat_type` 透传到
  `MeasureData.time` 并进 measure dump。
- gallery 实测（88 小节、8 个系统内拍号变更）：staff 符头 633→**630**（少 3 个拍号数字假符头），
  符干 549 不变，TAB 591 音/57 休止不变；skeleton `measures[].time` 仍 88/88 与 gp5 全等。
- 回归：ctest 6/6；assessment 7/7 pass（P 479/346/111，V/hanabi 247 音/11 休止）。
- 已知限制/backlog：`tools/check_layers.py` 仍报 line-limit 超限（`src/cli/pipeline.cpp` 568 行、
  `src/measure/staff/staff_symbols.cpp` 746 行），为 T4 之前既有问题，需后续拆分（不在本期范围）。


## 11. 实施记录（T5/T6，2026-11-21）

- T5 传播语义（已验证）：
  - `propagate_time_signatures` 提升为 skeleton 内部 API（`internal.hpp`: `HeaderRef` + 声明），行为不变；
  - 新增 `src/skeleton/tests/api/time_signature_propagation_test.cpp`（6 用例 / 41 断言）：
    courtesy 下一系统首格生效、header 同值不重复、header 异值胜出 + `time_signature_courtesy_conflict`、
    courtesy 越界忽略、同格多事件取最高置信 + `time_signature_event_conflict`、未知保持 0；
  - 新增 `tools/assessment/gallery_time_sig_check.py`（真实 gallery，只读）：
    `measures[].time == gp5` 88/88、`meta.time_signatures` 12 变更点 == gp5、系统首小节正确、
    gallery 行末 courtesy 假阳守卫；实测 PASS。
- **T5 字形检测（未闭环，代码保持原状）**：仓库真实语料无行末 courtesy 印张
  （gallery GP8 导出行末只印小节线，已目视确认；assessment 全恒 4/4）。
  尝试从 Wikimedia Commons PD 扫描页做 dev-only 样张，但：
  - 扫描页原生较糊 + 只能用 1280px 缩略图（更高尺寸被拒），老版粗线字体需要额外的“老版数字模板”；
  - 该样张验证路径引入了未经验证的模板/窗口改动，按纪律**已全部回退**（不保留无法用仓库内真实数据验收的代码）。
  结论：courtesy 字形检测继续挂起，等一张**清晰**且带行末 courtesy 的真实页（PNG/PDF，≥2400px 宽）再补。
- **T6（common/cut）挂起**：同样缺少干净真实样张；不在仓库内留未验证的分类器/模板。
- 回归：ctest 6/6；skeleton 单测通过；assessment 7/7 pass（P 479/346/111、V 247/11）；
  gallery 检查 PASS。外部下载样张/临时脚本已作为垃圾清理。

## 8. 逐小节签名字形裁切（2026-11-24）

需求：骨架层对**每个小节**检测是否有调号/谱号/拍号，并把它从裁片里裁掉；review 也要按真实字形画。

实现：

- `meta.cpp` 的 header 检测记录 `RowHeader.clef_box/key_box/time_box`（真实页面框）；
- 新增 `meta/measure_signatures.cpp`：逐小节左缘 6deg 窗口扫字形——跳过格首小节线列；
  F 谱号必须点对 ≥2；调号按竖笔组计 ♯/♭；拍号要几何 + 数字模板分 ≥ `change_digit_accept`；
  只出可读字形，判不准不裁；
- `meta.signature_glyphs[]`（公共 API）同时供裁切、review、dump；显式换调/换谱号补
  `meta.clef_changes/key_changes`；
- 裁切：优先整格左移到签名右侧（staff+TAB 带空白列）；整格切不动退回只切 staff 行；
  header 整格切线被 TAB 带挡住时同样退回只切 staff 行（`api_header_cut.cpp`）；
  切不动记 `signature_crop_unsafe` 并保留；
- review：删掉系统 header 的“三等分假签名字块”，改为按 `signature_glyphs` 真实框画
  （谱号/调号 `#00E5FF`、拍号 `#00B0FF`）；`time_sig_events` 只画行末 courtesy，避免双框。

验证（2026-11-24）：

- gallery 三页：系统内拍号变更 7 处（g2 M3/M7/M12/M14/M25/M26/M27）+ g3 M26/M27 全部检出，
  签名框都在小节框外（裁片已左移）；g3 M7 系统内换调号也检出；
- gallery 逐小节休止真值仍 88/88 全等；yuai/stay 的 rests/measure 汇总不变；
- yuai M73（header 整格切线被 TAB 字样挡住）退回只切 staff 行，`header_cut_unsafe` 消失；
- `ctest`、staff fixture、dump schema（新增 `meta.signature_glyphs`）全过。

### 8.1 冒号点对回归（同日修）

第一版把 header 切线提案上限收到“谱号字形右缘 + pad”，但 F 谱号的两个点对是独立连通块、
不在 `clef` 字形的列段里，于是切线落在谱号和冒号之间：谱号被裁出首格、冒号留在格内
（gallery 每系统首格 box.x=162，而点对右缘到 170）。

修法：`meta.cpp` 把点对右缘并进 `clef_box`、并用它算 `clef_key_right`（header 切线提案）；
`measure_signatures.cpp` 的谱号字形框同样包到点对右缘。验证：gallery 三页 + yuai 共 38 个
谱号字形，0 个右缘超过所属 measure box 左缘；gallery 逐小节休止真值仍 88/88。

### 8.2 V 视频帧的谱号/调号粘连（同日修）

yuai 的 4 个升号在列投影上粘成一段 2.9–3.15deg 宽、4.5–4.7deg 高的字形：
既不满足 header 的调号宽/高带，又会先被当成“拍号几何”（split+宽高）或“谱号”；
同时 F 谱号高度被帧压缩到 ≈3.29deg（阈值 3.3 卡边），谱号读不到，进而把调号簇误当谱号。
表现为“有的系统有调号、有的没有”，且调号留在首格裁片里。

修法：

1. 视频尺度谱号高度下限 ×0.88；冒号两点糊成一个高块时按一对点计；
2. header 对超宽列段找“谱号实体块”（面积最大、宽高在谱号带）当谱号，调号留在后续链；
3. 逐小节扫描对粘连调号簇做兜底：连通域按调号尺寸筛 + 横向并排判据；整体竖笔分布
   x 跨度 ≥1.2deg 也算调号簇（拍号竖笔同列→否决）；只裁切，`fifths=0` 不硬猜调；
4. review：header 的 `clef_box` 现在是真实谱号块，`key_box` 对 V 的“有调号但读不准”
   也记录 → 所有系统都会画 `B`/`K?` 框，不再有的有、有的没有。

验证：yuai 16 系统全部有 clef_box（349–386，含冒号）与 key 框（399–440），
measure box.x=443/444（调号在裁片外）；stay 29 clef/30 key 不变；gallery 真值 88/88。

### 8.3 调号“有的系统有、有的没有”的收口（同日）

现象：review 里某些系统首格有 `K?` 调号框、某些没有，且个别小节把音符临时号画成了调号。
原因有三：

1. 印谱只在**系统 header** 打调号；系统内小节本来就不该有。之前部分系统 header 检测把
   “谱号+冒号+调号”粘成一段宽列段，谱号读不到后把调号簇误当谱号 → 该系统的调号没有独立框；
2. 音符前的临时 #/♭ 与调号同形，逐小节扫描在首拍把它当调号；
3. 视频帧的调号（4 个升号）在列投影上是一段宽字形，既过不了 header 调号带宽，又像拍号。

收口规则：

- header 对超宽列段找“谱号实体块”（面积最大且宽高在谱号带）→ 谱号框正确，调号留给后续；
- 视频尺度：谱号高度下限 ×0.88；冒号两点糊成一块时按一对点计；
- 逐小节调号检测只在**系统首格**（box_index==0）做；其它小节不把临时号当调号；
- 临时号判据：右侧 4deg 内、同一线/间（中心 y 差 ≤0.35deg）、aspect 0.75–1.45 的符头 → 临时号；
- 调号簇读不准时 `fifths=0`、review `K?`，不硬猜；与谱号框重叠的调号碎片丢弃；
- 同一格“宽簇 + 紧邻单字碎片”只留宽簇。

验证：

- yuai 16 个系统：16 个 clef 框（349–386，含冒号）+ 16 个 key 框（399–440），
  measure box.x=443/444，调号全部在裁片外；0 个签名右缘越过 measure 左缘；
- stay：29 clef / 29 key / 5 time，0 拆分；
- gallery：page1/2 为 C 大调无调号字形（不裁）；page3 系统2 的真调号（1 个 ♭）检出并裁掉，
  同页音符临时号不再产出调号框；逐小节休止真值 88/88 不变；
- `ctest` 6/6、assessment 8/8 exit 0。

### 8.4 系统首格拍号（V 视频）也要裁掉（同日）

问题：yuai 首格 4/4 拍号在 measure 框内。原因两处：

1. 拍号数字模板在 V 帧读不出 → 只按“可读拍号”裁切的逻辑跳过；header 切线又只到谱号/调号；
2. 即使检出拍号，斜体“4”的墨迹右缘比列段 item 右缘多出 ~7px：签名裁切只向左找空白列，
   候选点落在字里 → 裁切放弃。

修法：

- 系统首格（box0）拍号结构兜底：列投影检查“上半/下半都有墨、宽度相当、中间有缝”，
  确认后按拍号裁切；读不出拍数记 0（review `T?`），不猜；
- 裁切先向右找第一条空白列（`next_blank_column`，最多 2deg）再向左吸附；
- 签名裁切补上旧单行路径（`system.rows` 为空时用 `staff_lines`）。

验证：yuai M1 box.x 391→476（4/4 在裁片外），16 系统 clef/key/time 字形全部在 measure 框外；
stay/gallery 统计与 88/88 休止真值不变；`ctest` 6/6；assessment 8/8 exit 0。
