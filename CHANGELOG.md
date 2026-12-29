# Changelog

本文件记录 AIAOMR 的版本变化，格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)。
`v0.1.0`–`v0.4.3` 为 2026-12-25 根据历史里程碑回填的版本标记；日期为对应提交的日期。
`v0.1.0` 指向 v0.2.0 之前最后一次推送（HUST 托管库 2026-11-30 23:20:30）时的最新提交。

## [0.5.2] - 2026-12-29

对应 `v0.5.1`（2026-12-25）之后到 v0.5.2 发布提交：系统直供 skeleton、页窗口流式与并行/线程预算、review/assessment 可信度修复、模块审计修复与写出/装配补强。

- 关键提交：`59a30996`（页窗口流式）、`073e2aa5`/`38e04fee`（系统条直供）、`f11e679e`/`2ea71759`（skeleton 系统直供/删旧入口）、`bc50cf71`（线程预算/并行）、`a586b9c2`（页灰度共享）、`db1e5407`/`17b0a61a`（assessment/review 修复）。

### 新增

- **review 图片规范 v1.2**：新增 `docs/spec/review_image_spec.md`，定义分阶段内容、坐标、视觉语法、颜色、标签（`r1/r2/r4`、`M4 p25`、`slide up/down`）、字体/标签底、JSON v1（含可选完整几何）与已知差距；`manual_review_spec` 同步拆出图片语法。
- **评估语料补录**：`P/piano/tempruyuan`（5 页）、`P/piano/dancing_line`（2 页）、`P/clarinet/viii_get_together`（2 页）及 3 个 clarinet dev-only 单元；`manifest.instruments` 支持无 TAB 钢琴/单簧管的 `--instruments` 行计划；`schema.instrument.enum` 补 `clarinet`。
- **研究与训练迁移**：离线训练规范、研究计划/论文 outline、`llm_omr/` 文献与 staff/printed digits 研究迁至同级仓库 `AIAOMR-research`；本仓 `docs/spec/training_spec.md` 仅保留迁移指针，`docs/research/README.md` 说明保留的产品侧研究证据，产品侧训练/推理契约仍在研究仓。

### 变更

- **系统直供 skeleton**：purify 以 `PurifiedSet.systems` 系统条为一等交付物；skeleton 只消费系统条，不再读取 page 像素；`compose_pages` 按需重建展示页，restack 改为系统条/虚拟页投影；删除 legacy page-pixel 入口与 `recover_uncovered_rows`；`page_max_side_px` 不再缩放/切识别页。
- **页窗口流式**：P/V/S/auto 全路径 skeleton→measure 按页窗口消费；CLI 使用 `--window-systems`（默认 8、1–16，整页系统组原子收窗）；V 行重排 review 使用增量 writer；dump/review 按需投影页。
- **review 可读性/数据**：标签白字 + 65% 黑底 + 2px 对象色下划线，字号下限提高；标签全部几何之后绘制，增加占用矩形避让（12 候选）与超长 `...` 截断；小节框红/蓝交替；休止/小节/TAB 滑音标签简化；JSON bbox 裁剪、abstain/failure 写 `reason`、可选 `quad/polyline/points/ellipse_axes/angle_deg` 完整几何；低置信（<0.60）黄色虚线框；V seam 按 y 归行；purify/skeleton review 补 system/crop/rows overlay。
- **assessment 语义**：0/0 无样本指标改 `N/A`；`pending` 拆 gate `pending` 与 `informational_pending`；`--formal` 要求最终 `.gp` 且 CLI exit 0；报告顶部列 gate pending 原因并分列 pending 节；`_check` 增加 trace 兜底；`purify` notes 不再贴 measure 文案；`summary` 拆 `truth_pass`/`dev_smoke_pass` 与单元数，C6 groups 增 `dev_only`；strict 推断列写 `pass*/fail*`；`expected/measure.json` 记录真实 `frozen_at`/`expected_version`/`truth_sha256`/`change_reason`，`make_expected --freeze-measure --reason` 与 `--backfill-trace`。

### 性能

- **页窗口/并行/线程预算**：skeleton→measure 页窗口流式、OpenCV 线程预算与并行 dump/review、staff 快照/跨小节灰度拼接、行/数字/谱线扫描复用；V/S/auto 全路径覆盖。
- **skeleton 页级灰度共享**：`build_page_runtimes` 在页级 flatten/cut 后把页缓冲移入共享存储，各 `SystemRuntime.gray` 只保存窗口视图，删除逐系统整页灰度复制；隔离 A/B（5 次交替）skeleton 耗时 kletka -9.6%、hanabi -8.9%、plan_b -9.7%，端到端 wall 约 -2.5%～-3.5%；输出对拍 212/228/733 文件一致（仅 `purify/report.json` 的 `duration_ms` 不同）。
- **峰值内存**：head-scan 去掉整帧 CV_64F 积分图与 coarse 路径未用缓冲（改局部积分/按需分配）；purify 页图提前释放；窗口内逐页释放已消费系统条帧。`--until measure` 峰值 kletka 251→203 MB（-19%）、plan_b 495→373 MB（-25%）、hanabi 133 MB 持平；skeleton 阶段 kletka 223→203 MB、plan_b 358 MB 持平。

### 修复

- **模块审计修复**：ghost strokes/2px 细宽门、UI 反锯齿边缘擦除、纯线擦除与 header 切线、TAB 全弦校验、MusicXML ghost/slide/dead/tie_unmatched/原子写、assemble 第二声部 tie/voices/octave 校验、purify 无效帧/`max_pages`、measure target row/accidental/tie/灰阶、CLI review index/行级 abstain/单小节偏移、JSON 整数/路径/退出码等。
- **评估/review 修复**：缺失 dev-only 图不再 pass；truth/expected/manifest 损坏按数据错误；Windows 扩展路径清理；`review_inspect` truth path；V 零系统页预检回退单窗口批处理；`flag` 空 ink 走 centerline；几何脚本 half-up 与 C++ `std::lround` 对齐。
- **清理**：删除 system-direct 遗留死代码；简化重复校验/解析/绘制；review relayout 行矩形/页高抽共享 helper；C4 registry/px 同步（493 条规则；px manifest 69 entries / legacy 55/55）。

### 验证

- C++ 8 套件 **491 cases / 115,381 assertions**；pytest **155 passed / 1 skipped**；health **7/7**；`check_units.py --strict` ready=19/dev-only=15；`make_expected.py --check` skeleton=16/measure=16/failed=0；`check_calibration_registry --strict-evidence`、`check_px_thresholds --strict`、`check_spec_counts`、`check_format`、`git diff --check` 通过。
- 版本号改为 `0.5.2`，2026-12-29 发布。

## [0.5.1] - 2026-12-25

对应 `v0.5.0` 之后的提交：类先行评估迁移与并行 WIP 落地、纯谱线逐像素擦除和评审/符号改进。

### 新增

- **纯谱线逐像素擦除**：实际墨迹上下沿（`line_ink_spans`/`gray_line_span`）只清零纯线像素；
  线带内越过线带邻接行或厚度大于实测中位线厚的列保留字形笔画，clef/key/time 不再被整行
  切断。新增 `src/skeleton/system/line_ink.cpp` 与 `LineInkMask`/`InkBand.erased`；
  `at_without_line_rows` 为拍号/连通域/key 簇/切线提供 line-free 几何口径。
- **header 切线行几何兜底**：`line_geometry_rows` 取实际上下沿 ∪ 线中心 0.1 线距容差行；
  修复全页局部纸底起伏导致 `safe_header_cut` 找不到空白列、首格把 clef 当 hollow 符头
  的 4 个回归（`staff_gallery`/`night_dancer`/`kletka`/`gallery_without_tab`）。
- **glyph 模板等比缩放**：clef/accidental/rest 模板按 `deg` 锁定尺寸并缓存，不再自由拉伸到
  候选框；rest 假阳性与窄竖条误识别下降（见 `docs/archive/reports/20261225_uniform_template_scaling.md`）。
- **和弦/符头/rest/评审 WIP**：chord 分组与附点规则（`docs/spec/chord_rules.md`）、紧贴和弦
  恢复、hollow/head trace、rest 候选/模板、row ownership/ledger、全行 review、首音 header
  切线、treble key cluster、多 staff 目标校验等测试与实现落地。
- **评估类先行迁移**：语料迁至 `assessment/<class>/<instrument>/<unit>/`（P 21 = `P/bass` 19 +
  `P/piano/parade` + `P/guitar/plan_b`；V 6 全在 `V/bass`，本地不入库）；harness 支持
  `--set assessment/P[/<instrument>]` 与 `--instrument`，report 每 unit 带 `instrument`、
  `summary/gate_summary.by_instrument`，review index key 含 instrument；out/review 仍为 `<class>/<unit>`。
- **审计与文档**：`docs/archive/reports/20261225_module_audit.md`（52 条发现）、
  `docs/archive/plan/20261225_module_audit_fix_plan.md`、`docs/archive/reports/20261225_uniform_template_scaling.md`、
  `docs/spec/chord_rules.md`；新增 CLI/measure/skeleton/purify 回归测试。

### 变更

- 版本号改为 `0.5.1`，2026-12-25 发布。
- 删除旧固定 pad/擦线半径/深擦线回退常量与小体积旧逻辑；C4 registry 重建为 490 条
  （measured 2 / derived 109 / legacy 379 / new_or_changed 0；px 规则 0；证据预算只减不增）。
- 评估夹具路径更新为类先行布局；`check_units --strict` ready=19 / dev-only=8。

### 修复

- 修复纯线擦除合并后 `staff_gallery`、`night_dancer`、`kletka`、`gallery_without_tab`
  首格 header 未切导致的多余 hollow 符头回归；四单元恢复 pass。
- 修复 P 临时号误入调号：`accidental_has_tight_head` 形状门用 line-free 视图，merge gap 取
  ROI 实际线带连续行数。
- 修复 `parade`/`tenshi_ni_fureta_yo` 仅为既有 fail，不在本次回归范围；15 单元 skeleton
  truth 仍 14/15（`go_go_maniac` 既有显示格 key_changes residual）。
- 全量门禁：C++ 397 cases / 17,332 assertions、pytest 114 passed、health 7/7、C4/px strict PASS。
- 27 单元 review 复跑：14 pass / 13 fail / 0 error（P 9 pass/12 fail 与迁移后基线一致，V 5 pass/1 fail；
  `hanabi` fail→pass；`staff_gallery`/`night_dancer`/`kletka`/`gallery_without_tab` 回归恢复）；
  `parade` 仍既有 harness `target_ambiguous` fail，`tenshi_ni_fureta_yo` 仍既有 fail。

## [0.5.0] - 2026-12-25

对应 `v0.4.3` 之后的提交与本日发布准备（GP7/MusicXML 迁移，品牌/科研归档，treble-8 修复与重构）。

### 新增

- **Guitar Pro 7/8 `.gp` 输出**：纯 C++ writer（`write_gp7`；ZIP + `Content/score.gpif`），
  TAB 轨用 String/Fret、非 TAB 轨用 pitched-only（Octave/Tone/Midi，实测 MIDI 0..127），
  支持多轨/多谱表/voice、Note 级 tie 链、Beat 级 `<Legato>` slur 链；无需 Python 或 GPU。
- **MusicXML 4.0 成为并列主输出**：`run --until write --musicxml` 同次另写 `<out>/<song>.musicxml`；
  支持双谱表、repeat/ending/barline、navigations、tempo、逐 staff key/clef；`--write-tracks`
  对两种格式同语义。
- **truth 迁移为 `.gp`**：新增纯 Python GP7 reader（zipfile + GPIF XML）；alphaTab 1.9.0
  仅作 dev oracle/旧 truth 转换；评估 expected 支持 `.gp`/`.json` 两种 truth。
- **品牌资产**：`assets/brand/` 正式版 SVG / 透明 PNG / 预览 / 用户定稿源文件与重建脚本；
  README 顶部展示横版 logo。
- **科研归档**：OMR 五方基准（AIAOMR / homr / Audiveris / oemer / SMT-fp）最终报告与
  6 张对比图从 `build/tmp` 转正至 `docs/research/omr_benchmark/`，含 canonical 指标、
  manifest 与扣分审计。
- **发布物料**：README 润色与致谢、品牌 logo、release 附 logo PNG 与 3 张主对比图。
- GP7 格式说明 `docs/spec/gp7_format_notes.md`；新增多条 GP7 writer 单测与 truth reader 回归测试。

### 变更

- `write_score`、`run --until write`、开发 `aiaomr write` 全部默认写出 `<out>/<song>.gp`；
  review 副本同步为 `.gp`。
- 评估报告字段去掉旧格式前缀：`truth_measures`、`truth_marks`、`final_gp`、
  `review_final_gp`。
- README/AGENTS/架构与规格文档、WebUI、校准 registry 同步 GP7 与 MusicXML 现状。
- 对外定位改为“贝斯谱和其他乐谱图片”，并明确能力边界：只处理有音高 TAB/五线谱，
  **不含打击乐/鼓谱**（README/AGENTS/outline/WebUI/GitHub 简介）。
- 版本号改为 `0.5.0`，2026-12-25 发布。

### 修复

- MusicXML 静默降级修复：缺 `written_pitch` 不再写 unpitched 占位；空拍不伪装休止；
  非法 slur 记 lossy 跳过；补 warnings/lossy/strict 诊断；整小节休止按拍号配平。
- 写谱 key 冲突按 `key_conflict` lossy 降级（MasterBar 取首个已知 key，不再拒绝写出）。
- `Dancing Line`：purify 把贴谱线的多横梁行裁出 5 线 staff 块，修复第 2 系统漏检/band 合并。
- treble-8 谱号门放宽、去掉候选高度上限；读 slur 跨越的 2/4 拍号与宽空心符头。
- 清理既有 `guard`/死分支、`write_stage` 重复装配路径、MusicXML 重复遍历与 Python 重复解析；
  MusicXML 拆出 `musicxml_plan.cpp`。
- 发布前健康门：`check_px_thresholds --strict` 将 tempo BPM 数值域（40–400，非图像阈值）
  登记为 `format_invariant`；`check_calibration_registry --strict-evidence` 为 4 条
  rest/skeleton 阈值补齐 owner/unit/derivation 并重建 registry；health 7/7 通过。

### 移除

- 删除旧二进制 Guitar Pro writer/API/测试与相关旧类型。
- 退役旧二进制 truth Python reader 与 `tools/assessment/truth_to_score_doc.py`；
  转换工具仅保留 `legacy_binary_to_gp7.mjs`（dev-only）。
- 活跃代码/文档/assessment 中旧二进制引用清零；旧格式说明归档至 `docs/archive/spec/`。
  OMR 五方基准历史报告保留当时的 GP5 实验记录（不表示当前输出）。

### 安全

- 无已知安全修复。

## [0.4.3] - 2026-12-24

对应提交 `d864ebd1`（纯 staff 与乐器→谱表层级）。

### 新增

- **纯 staff 谱面通路**：无 TAB 时跳过 TAB 读数并传递弦数；单 staff 孤立小节线拒符干；
  页线组测距保留系统间大间距；全页页底短系统与印刷小节号旁小节线；无 TAB 和弦弦分配、
  空心/高音符头补漏；新增 `gallery_without_tab` 整页纯 staff P 单元。
- **双谱表记谱轨**（当时仍写 Guitar Pro 5 格式）；非 TAB target 按 staff-only 路由并允许
  pitched target。
- **乐器→谱表层级**：扩展 rock/orchestra 乐器注册表；`--instruments` / JSON `instruments`
  显式有序谱表计划、默认值（guitar/bass=staff+tab、piano/keys=staff+staff 等）；未知 target
  优先唯一 bass，再 guitar，最后单 pitched staff。
- 真实调号/符头阈值研究与 CP1–CP4 验收记录。

### 修复

- 首次可读调号不覆盖开头 C 调，并记录回 C 的变化；调号以实测符头/间距门守护；时间与调号解耦。
- treble false-bass；纯 staff 页底短系统、调号/拍号 header、页线组间距等回归。

### 移除

- 无。

## [0.4.2] - 2026-12-23

对应提交 `2ce17faa`（多谱表/目标低音基线）。

### 新增

- **多谱表/多轨**：target-bass 链；逐轨双谱表记谱轨；BLSME 字形接入 assemble/writers。

### 修复

- 未读出的拍号字形不再切掉首音。

## [0.4.1] - 2026-12-23

对应提交 `e348297d`（性能/内存优化波次收尾）。

### 变更

- 构建升级 OpenCV 4.14.0；decode 直接读 RGB、单缓冲与 P 页预取。
- purify：P 消费式净化、V 占用式入口、页图原地追加、页收口/裁剪切为移动语义、V 拼接页
  生命周期释放；skeleton：tile 直方图 32 位、纸底归一化融合、行主序小节线与轻量反复计数；
  staff：共享墨迹预处理、CC 裁剪与 rest 合并复用；measure：休止模板按 coverage 上界裁剪。
- T5/T6 性能与内存 A/B、内存峰值评估记录。

### 修复

- 重复系统带优先低白边墨干净帧/非帧末来源；调号后的 6/8 拍号 header 读取；
  assessment 协议 runner 缩进。

## [0.4.0] - 2026-12-22

对应提交 `36e45e1c`（BLSME 收尾）。

### 新增

- **BLSME 统计模板 B1**：head 3 proposal + 6 verifier；rest 4 proposal + 11 原型（16/32 不再由
  eighth+hooks 派生）；字体模板导出与内存资产；取代合成椭圆/rest hook。
- 长休止共享 verify 门 `.85/.775/.873`，删除 eighth 专属门及 2 个常量；16/32 short verify
  `.90/.66/.80`；head 4 条阈值改值/proposal floor；C3 回归与 truth 冲突审计。
- staff 弧/滑线检测改为整格候选优先；多小节休止长横条改按格宽/去谱号调号后宽度比例判定。
- `bass谱.zip` 归档为 11 个 ready P + 3 个 dev-only 单元；CLI 新增 `--dump-level eval`。

### 修复

- 低 DPI/低尺度 eighth 召回恢复；16/32 rest 复核覆盖率误判修复。
- 评估 rest kind 使用 nominal duration（修正 tuplet/grace 映射）；`moujiki_natsu` 转 PASS。
- 低尺度旋转 quarter 误判、真休止 glyph 冲突与 P0 评估遗漏。

## [0.3.3] - 2026-12-21

对应提交 `9f200e1f`（assemble 层抽出）。

### 新增

- **六层架构**：`recognition → purify → skeleton → measure → assemble → writers`；
  `assemble` 从 writers 抽出，拥有 canonical `ScoreDocument`/`LayoutResult`、装配入口、
  模型校验与证据/alignment dump。
- 模型校验与格式范围校验分离；`SlideKind` 改语义枚举（格式位映射回 writer）；每小节
  clef、导航记号、强类型 slur span 入模型；文件行数 tiers 与 line-driven split 合并。

### 移除

- writers 内旧的模型/锁实现与 `relation_only` 开发路径。

## [0.3.2] - 2026-12-21

对应提交 `fcf7b4f7`（滑线/slur/tie 与检测/阈值治理波次）。

### 新增

- **staff 滑线/slur/tie**：整格候选优先的弧/滑线检测；`slide_pairs` 与长弧 tie/slur；
  staff truth 硬门；writer 写出 `SlideTo`（legato/shift）与 slur connectors；
  新增 slur/tie/slide stress 评估夹具。
- 横梁判定重写为 stem-anchored bands；glyph 模板 16×24 记录/解码统一；Otsu 原语统一。
- C4 阈值治理：constexpr 去重、px/photometric 阈值分类、integral/derived 阈值迁移与证据预算；
  health gate 清理与测试压缩/去重。

### 修复

- 横梁扫描遵循 `max_layers`；悬空符干救援改滞回重试；休止判定 type slots 改 rect/template 门；
  16/32 阈值与低 DPI 8th 修复；非线性验证/评分残留。

## [0.3.1] - 2026-12-17

对应提交 `02efcf6b`（校准/C4 加固与多尺度残差清零）。

### 新增

- 校准证据准入：`status/unit/owner/selection_method` 与证据预算（只减不增）；
  px/photometric 阈值 manifest；rescue 链消融（RESCUE-1/DE-RESCUE）；C3 多尺度 grid 与
  C1 审计；多尺度测试压缩/去重。
- raw V deskew 先于清理；V 旋转边界暗楔清理；截断符头候选补救；TAB-only root 警告；
  P/V 类画像下沉 purify；barline evidence 共享；head/rest 单证据表与边界契约。

### 修复

- 多尺度残差（含 `kletka` ±2°@0.70 与 sigma15@1.40）；6/8 glyph 消歧；slide Hough 墨迹
  连续性；哑/重复 helper 与死字段清理。

## [0.3.0] - 2026-12-16

对应提交 `a88d9b81`（默认启用系统检测）。

### 变更

- `PurifyOptions.detect_systems` 与运行默认值改为 **true**；skeleton 只消费 purify systems；
  `--detect-systems` 保留为默认/兼容 no-op，`--restack` 仍隐含启用。
- 删除 legacy 整页 `find_systems`/`lines` 回退路径（-1 百行级）；回滚方式为 revert 本系列。

### 修复

- 无独立修复。

## [0.2.2] - 2026-12-15

对应提交 `ae90285d`（P1 契约加固波次）。

### 新增

- CLI 事件信封/事件契约 v1（`--json` 事件字段、版本化 envelope）；C6 指标合同与分组报告；
  fail-closed health checks 接入 ctest；review 发布合同加固。

### 变更

- writers `assemble_layout`/`build_cell_rhythm` 与 validate 分阶段拆分；写出 tick 单源；
  去 treble 枚举、去上层 staff connector 限制、去 writer 重复点阵计算；清理零值 audit 指标、
  失效评估工具/兼容壳与重复 helper。

### 修复

- 纯 staff 模式下页底短系统恢复；高空心符尾误判为符头；V 浅色印刷号计数门；
  评估 A1 blocker 修复。

## [0.2.1] - 2026-12-14

对应提交 `80865722`（P0 正确性/安全/识别缺口关闭）。

### 修复

- **writers**：相邻格 tie 状态延续、逐弦 tie 链；休止/空拍/dead 断链；和弦内局部 tie 起点；
  validate 更严格；重复 ×2 记 `repeat_count_defaulted` lossy。
- **skeleton**：基于证据的尾格过滤（`staff_gallery` 回到 88/88 且拍号正确）；TAB-only root
  警告；`clip_header` 重映射。
- **measure**：接受/拒绝证据审计、滑音 mask/count、显式坐标框架、多行 `local_box`、
  单 TAB 线报错、score-gated mute、滑音 margin、真实墨迹点填充。
- **purify**：S 类 source 映射输入 frame 并去重。
- **CLI/recognition**：review 清理的 group/root 安全；坏参数 exit 3；lossy 数组；
  `--review` 才渲染；stub-path 校验；默认 provider deepseek；cache 后缀 hash/Unknown/原子写；
  assessment auto+stub 类别检查。

## [0.2.0] - 2026-12-05

对应提交 `bc93777f`（v0.2.0 发布提交）；当时产品输出仍为 Guitar Pro 5 格式，后续版本已迁移至
Guitar Pro 7/8 `.gp`（见 `[0.5.0]`）。

### 新增

- 五线谱符号收尾：休止（四/八/十六/三十二分）、厚空心半音符头、符干、横梁（同列重复符干、
  双梁合并、V 厚梁）、符尾钩、临时记号 ♯/♭/♮、附点、tie/slur 弧、staff 斜线滑音。
- writers 兜底：TAB 或 staff 任一侧有证据即写音，缺时值按四分音符、缺音高由 staff 谱面换算
  弦/品；缺数字按拍号网格补拍、整小节休止配平；`--strict` 有损即失败。
- V 视频稳健性：系统带按完整行+线距留白裁切；行拼接首次出现分组定页；页顶跨帧重复谱线修复；
  top partial 的 covered 槽位补 bottom 偏移。
- 参数/目录/性能收敛：阈值去 px 化（deg/线距/带高比例）、P/V 统一尺度策略、purify 参数合为
  13 键、删除 `configs/default.toml`；C++ 按子域重组；`internal.hpp` 拆 6 子头；
  review 图只写末端环节、按原生像素渲染、V 审核页按行重分页。

### 修复

- 视频八分休止漏检、V 厚梁漏检、梁端实心墨误认符头、同列重复符干致横梁配对错/双梁不合并、
  deg30 符尾 2/3 钩退化、P 归一化后整系统丢失、品数字 `1`/视频两位数丢失、连音弧串折线、
  首格印刷号错位、页顶跨帧重复谱线、显示格↔小节错位、recognition prompt CRLF 致 sha 失败。

### 移除

- 失效的 V 模板标定脚本、未接入的 manifest schema 校验脚本、旧 `configs/default.toml` 等。

## [0.1.0] - 2026-11-30

对应提交 `4928adc2`（2026-11-30 23:19:42）；HUST 托管库在 23:20:30 推送该提交，是 v0.2.0
之前最后一次推送时的最新状态（其后至 v0.2.0 共 95 个提交）。当时输出为 Guitar Pro 5 单轨格式。

### 新增

- 首个正式发布版：C++20 五层流水线（recognition → purify → skeleton → measure → writers）；
  产品运行不依赖 Python/GPU，默认离线 stub，AI 仅用于 recognition。
- 输入 P（扫描页）/ V（视频截图）；S（滚动长图）已有实现路径但尚无评估单元；机械读谱、
  判不准返回 `Abstain{reason}`。
- TAB 读谱（弦号、品位、连音、闷音、滑音、括号音）与五线谱符号（休止、符头、符干、横梁、
  符尾钩、附点、临时记号、tie）。
- 单轨 Guitar Pro 5 写出（4–7 弦、whole 至 64 分含附点、休止、闷音/括号音/滑音、拍号/
  调号/反复）；lossy/strict 契约。
- CLI `run` / `write`、极简 WebUI 演示页、人工审核图与评估/协议工具；Apache-2.0 许可。

### 移除

- 旧版 Python v0 与本地参赛材料移出版本库（历史 oracle 仅本地保留）。

[0.5.2]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.5.2
[0.5.1]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.5.1
[0.5.0]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.5.0
[0.4.3]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.4.3
[0.4.2]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.4.2
[0.4.1]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.4.1
[0.4.0]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.4.0
[0.3.3]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.3.3
[0.3.2]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.3.2
[0.3.1]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.3.1
[0.3.0]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.3.0
[0.2.2]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.2.2
[0.2.1]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.2.1
[0.2.0]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.2.0
[0.1.0]: https://github.com/aleksey-45/AIAOMR/releases/tag/v0.1.0
