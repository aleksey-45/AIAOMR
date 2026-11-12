# AIAOMR 现状（人工审核用）

> 基线：决定废弃几何读谱层之后的 commit（2026-10-19）。这份文档的目的是**让人审**，
> 不是汇报成绩；能力、缺口、已知问题和没验证的东西都列出来。数字都可以用文末命令复现。
>
> **2026-10-19 更新（重要）**：几何读谱层（`score/staff/`，13 个文件约 1776 行）已整体废弃，
> 代码与规范移入 `legacy/geometry/`，CLI 的 `staff` 阶段、`MeasureRhythm` 等契约与 40 个
> `staff.*` 参数一并移除。原因与复活方法见 [`legacy/README.md`](../legacy/README.md)。
> 下面凡是提到“读五线谱/几何时值”的段落都已按此更新；仍保留的几何只有定位层。
>
> **2026-10-22 更新**：测试集改为 **NIGHT DANCER / 老人与海 / Клетка / 六兆年**（`打上花火` 的
> 真值不可用，移出测试集）；六兆年（`E:\Bass Guitar\AIAOMR\六兆年と一夜物語`，7 页）已跑
> locate（**54 系统 / 162 小节**）、裁片（121 张）与扫描法数字/斜线检测，read 阶段等 API key 再跑。
> 多小节休止的计数**不再靠放宽系统裁片**：measure 层单独出一张 contact sheet（每行带谱号引用条 + 上沿 9 格）问一次，写回 `MeasureRead.multiRest`（RD-12，已实现并接了读谱阶段）。
>
> **2026-10-23 更新**：几何读谱层**重新引入了一小块**——只做"按线定音高"（`score/locate/staff/heads.py`
> 符头模板扫描 + `score/staff/{pitch,read}.py` 线→音高；R-12 / R-13 / SP-01..SP-08），当时**不做时值/节奏**（节奏证据在 2026-10-23 晚补上，见下一段更新）。
> 真图实测 NIGHT DANCER 第 1 页系统 1-5：**51/51 音召回、15/15 盒、0 误检、0 abstain**；临时记号
> （升/降/还原号）已能识别并应用（R-13）。本版**未接线**：不写 IR、不发报警、不改 CLI 阶段，
> 只是独立对账证据。详见 [`staff-pitch.md`](staff-pitch.md) 与 [`template-matching.md`](template-matching.md)。
> 六兆年的真值已用 alphaTab 从 `.gp` 导出（**162 小节 / 816 音符 / 调弦 D-A-D-G = [26,33,38,43]**）；纯 TAB 扫描对真值：135 个有音符小节里块数一致 **96.3%（130/135）**、定弦 **100%（772/772）**，括号 tied 4 块、斜线 57 条。read 阶段仍缺 API key。
> 2026-10-23 用新 prompt + 几何定弦重跑模型（API key 从 DSH 凭据读取）：135 个有音符小节、765 个可比音里弦号 **765/765 = 100%**、品数 764/765；8 个小节因括号/连音块配对失败标 `unreadable`。
> 配对改为几何块/模型音单调对齐后（括号块对连音后半、允许一侧缺块）：`unreadable` 归零，弦号 **770/770 = 100%**、品数 769/770。写 `.gp5` 仍被回读挡下：GP5 要求每小节 beats 的 tick 合计**恰好等于该小节拍号**，而 A1 报警的 34 个小节时值合计不符；按"不补休止/不猜时值"的红线，writer 无法既忠实又不改写节奏地产出可解析文件，需要先做 A1 复读修时值。
>
> **2026-10-23 晚更新（NIGHT DANCER 弦+品验收）**：`crop.max_measures_per_call` 默认**由 8 改为 1**
> （1 小节/裁片；A/B 实测音归小节正确率 31.2%→70.8%，调用数 +25%、约 +¥0.02–0.03）；同时把预算分母按
> 规范 V-09 改成"IR 小节数"（显示小节 + 多小节休止展开；ND = 102 → 上限 ¥0.195），否则增量成本会撞
> 旧分母的 ¥0.15 上限。NIGHT DANCER 用新默认真实重跑（76 次读 + 6 次骨架/结构，实际 ¥0.0938、32.6 s、
> 0 错误）：逐小节弦+品 **62/74 = 83.8%**（旧 53/73 = 72.6%）、逐音弦 295/352、弦+品 286/352。
> 再用"几何数字块数 vs 模型音数"零成本自检（精确率 10/10、召回 10/13）对 10 个可疑小节做**盲读重读**
> （10 次、¥0.012、救回 8 个）：最终逐小节 **70/75 = 93.3%**、逐音弦 **339/352 = 96.3%**、弦+品
> **330/352 = 93.8%**；音数不符只剩 2 个小节。详见 §9.3 与 `out/nd-rerun-v2/report.md`（out/ 不入库）。
>
> **2026-10-23 节奏层更新（几何五线谱，第二块证据）**：`score/locate/staff/` 新增符干/横梁/符尾/附点/休止
> 字形候选（R-15..R-19），`score/staff/{duration,rhythm}.py` 做时值映射与逐小节逐拍组装（SP-09..SP-13）。
> NIGHT DANCER 第 1 页系统 1-5 真图实测：**逐拍 73/73 = 100% 全对、13/13 单小节盒 `status=ok` 且
> `sumMatches`（4/4）、2/2 多小节休止盒干净、abstain 0**；分部件门 符干 51/51、横梁 51/51、符尾 51/51、
> 附点 51/51、休止字形 22/22+2 条。本版同样**未接线**：不写 IR、不发报警、不改 CLI（SP-07/SP-12），只作
> 独立对账证据；`underfilled`（弱起/漏读）只报告、不判错、不补。详见 [`staff-rhythm.md`](staff-rhythm.md)。
>
> **2026-10-26 删代码第一批（用户要求"先从删代码开始"）**：删掉 7 个函数 / 8 个模块级常量、净 **−280 行**。
> ① R-16 的"坐标剪切按行投影分层"与"紧贴块按厚度均分"两条路径（`_shear_layers`/`_sheared_rows`/
> `_split_touching_layers`/`_BEAM_LAYER_SPLIT_RATIO`）——bar40 的"单梁被拆成两层假 16 分"就是后者造成的
> （实测单梁 18.2 px、紧贴双梁 19.4 px，厚度差 <1.5 px，按厚度倍数猜层不成立）；本批先把分层退到**只数列方向黑带**。
> ② 默认关闭的局部投票擦线实验（`_LOCAL_LINE_ERASE` + 4 个 `_LINE_KEEP_*` +
> `_erase_line_rows` 等 4 个 helper，96 行；task-17/19 实测无净收益）。③ 死常量 `_BASS_CLEF_BOTTOM_MIDI`、
> 禁用的第二附点常量 `_DOT_SECOND_GAP_DEG`。实测影响：ND 全曲 all-match **48→50/76**（bar40/41/42 修复、
> m58 回退）、gallery 节奏 barExact **76→72/88**（紧贴双梁少算一层，已知限制），ND p1 门 73/73 不回归、
> 全量 pytest 绿。详见 `out/review/staff-direction-review.md` §4 与 `out/tmp/staff_rhythm_coverage_after_delete.json`。
>
> **2026-10-26 白缝分层（用户规则：黑白黑才是合法双梁）**：R-16 分层从"取列方向最大黑带数"改为**白缝证据判据**
> （`beam_layers.py`）：黑带 = 梁层，白带 = 层间证据；相邻黑带的缝必须宽于 `_BEAM_ROW_GAP_DEG`、且扣除已知谱线行后
> 仍为白，并且要在 ≥`_BEAM_WHITE_SUPPORT`（0.30）比例的列里出现，才承认这条层边界；证据不足就降为单层（不按厚度
> 猜、不制造"白梁"）。谱线擦除造成的缝按已知谱线行桥接回同一层。实测：ND 全曲逐小节与 gallery 节奏 barExact 与改动
> 前**逐项一致**（ND 50/76、gallery 72/88），说明它是"把原来隐含的证据显式化 + 堵住噪声列多算层"，不是重新调参；
> 新增合成用例"厚单梁只在少量列被打穿白洞"在旧的最大黑带数口径下会误判成 2 层，现在判 1 层。全量 pytest 见 §8。
>
> **2026-10-26 斜率上限与碎片修复（gallery/ND 联合收益）**：R-16 候选过滤两处修正：① `_BEAM_SLOPE_MAX`
> 0.25 → **0.34**（GP8 收敛 16 分双梁的上梁实测斜率 0.251–0.286，旧上限把整条上梁滤掉——gallery bar67-69
> 的 8 根 2→1 就是它）；② 单层兜底要求厚度 ≥ 梁厚下限（5–9 px 的文字/杂线碎片不再被当成第三层——gallery
> 4 根 2→3 的根因）。实测：ND 全曲 all-match **50→70/76 = 92.1%**（p1 18/18、p2 22/24、p3 21/23、p4 9/11；
> 20 节改善、0 节回退；仍错 6 节 = 3 symbols_unknown + 1 no_symbols + 2 overfilled）；gallery 节奏 barExact
> **72→79/88**（7 节改善、0 回退），梁 fixture `gp8_bar67_69_system` **32→44/44 全对**。ND p1 门 73/73 不回归。
> **2026-10-26 三叠梁梁带**：`_BEAM_BAND_DEG` 1.2→**2.0**——32 分复梁的第三层中心离自由端实测 1.7 格，旧带宽
> 1.2 格把它整条拒收（gallery bar22-25 全被读成 16 分）。改后 gallery barExact **79→83/88**（+4：bar6/9/22/25/43；
> bar7 回退 1 节），ND 全曲 all-match 不变（70/76）、无回退。
> **2026-10-26 休止阈值按实测放宽**：① `_REST_RECT_ASPECT_MIN` 2.0→**1.8**、`_REST_RECT_FILL_MIN` 0.85→**0.82**
> ——ND p3 的整小节休止 40×21 px 宽高比 1.90、填充 0.845，旧阈值差一点就漏检（m51 从 no_symbols 变 complete）；
> ② `_REST_UNKNOWN_MIN_W_DEG`=**0.60**：宽 0.48 格的符尾弯钩不再报 unknown 假拍（ND m25/27 的 symbols_unknown、
> m48 的假休止）。ND 全曲 all-match **70→73/76**（m25/27/51，0 回退；剩 m48 一处 overfilled、m79/80 漏符尾），
> gallery barExact 不变（83/88）。
> **2026-10-26 梁候选改结构判据（删全局斜率过滤）**：全局 `_BEAM_SLOPE_MAX` 过滤删掉——大跳音程的真梁实测斜率
> 1.17，斜率不是梁的判据。换成三条结构判据：① 候选必须是平行带（上/下沿斜率差 ≤ `_BEAM_EDGE_SLOPE_TOL`=0.30；
> 真梁 ≤0.05、线切碎段 ≤0.17，符尾弯钩 0.44–0.94）；② 单层兜底宽/厚比 ≥ `_BEAM_MIN_ASPECT_RATIO`=2.0（紧凑装饰
> 不是梁）；③ 只接 1 根符干的候选斜率 >`_BEAM_SINGLE_SLOPE_MAX`=0.50 视为符尾。另把 `_FLAG_MIN_HEIGHT_DEG`
> 0.30→**0.50**（0.42 格小点不是符尾钩）。实测：ND 全曲 all-match **73→75/76=98.7%**（仅剩 m48 overfilled，
> 0 回退），gallery barExact **83→85/88**（bar24/38 修复；剩 bar7/23/59），ND p1 语料门全绿（曾一度 2 处符尾
> 被读成梁，靠平行带+单干斜率判据修回），梁 fixture 44/44。
> **2026-10-26 和弦同 x 去重**：R-12 的符头去重从"0.8 格 x 单向 NMS"改成 **(x,y) 双条件**（同 x 且纵向
> 错开 >0.4 格不算重复），全局 `find_noteheads` 与窄窗扫描统一。gallery bar59 的 3 个和弦音（同 x 的六度/八度）
> 原来被 x-NMS 吃掉，修复后 heads 3→6。实测：gallery barExact **85→86/88**（+1，0 回退），ND 全曲 75/76
> 不变（0 回退），ND p1 头/干门与节奏语料门全绿。
> **2026-10-26 符尾端头不当附点（ND 76/76）**：R-17 的 `FlagMark` 增记符尾**墨迹**外接框（`bbox` 仍是搜索窗），
> R-18 新增排除：候选同时（a）与符尾墨迹 bbox 外扩 0.12 格相交、（b）紧贴被擦谱线行 ±1 px → 判为跨线处被切断的
> 符尾端头丢弃。ND p3 m48 的假附点（八分音符符尾端头）修复，ND 全曲 all-match **76/76 = 100%**；gallery barExact
> 保持 **86/88**（首版只按离符尾墨迹近排除会误杀 gallery bar8 的附点八分，加紧贴被擦行条件后回退为 0）。
> **2026-10-26 实战：节奏第二意见接线**：verify 在复读后加 A1 兜底（AD-09、`score/rhythm_second_opinion.py`）——
> 只对 A1 失败小节采纳几何节奏（status=ok + sumMatches + 无 abstain + 音符拍数一致），音符集合不动。
> ND 全曲真实链路（离线回放）实测：采纳 30 个小节、跳过 5 个（音符拍数不符）；`.gp5` bars_add_up
> **67/102 → 97/102（65.7% → 95.1%）**，A1 报警 **35 → 5**（总报警 251 → 221），运行时间 19.8s → 77s
>（几何 CV 只在有 A1 suspect 的系统上跑；单线程版 138s，按系统 8 线程并行后 verify 131s → 71s）。
> **2026-10-26 第二意见减少重复计算**：① 页图灰度每页只转一次、符头模板按 deg 缓存（`templates` lru_cache）；
> ② 几何读数只裁系统谱线带（上下 8 格、TAB 前截断）、按系统分进程并行（进程数 = min(系统数, CPU 数)）；
> ③ 读数按输入 SHA + 拍号缓存到 `out/<song>/rhythm-geometry.json`，重跑/`--resume` 不重复跑 CV。
> 实测（同一首 ND）：首次（cache miss）verify 68→**39s**、总时长 138→**48.6s**（空载机；机器有负载时波动到 60-70s），
> 缓存命中重跑 **19.7s**、与接线前 19.8s 持平；`.gp5` bars_add_up 保持 **97/102**、adopted 30/skipped 5 不变。
> **2026-10-26 几何主判据（M2 落地）**：`stage_read` 改成几何读谱为主链（RD-14/AD-10）——逐拍节奏 + TAB 机器读数 →
> `MeasureRead`；模型逐小节读取只用于可疑复核（ND 上可疑 0，读小节模型调用 **0 次**，只剩骨架 6 次）。
> ND 全曲实测（固定真值 102 小节）：bars_add_up 97→**102/102**；逐拍时值序列 72→**100/102**（余 2 个是
> "两个二分休止 vs 一个全休止"的记法等价，按 tick 归一口径 **102/102**）；小节内音符 92→**102/102**；
> 逐音弦+品 300→**352/352 = 100%**；报警 221→**32**（全是 A8 机器字形二次分类不稳定，不覆盖读数、非阻断告警）。
> 首次整跑约 **75s**（locate 9s + read 57s 几何 CV 全曲 + verify 7s）、缓存命中重跑 **26s**（read 18s）。TAB 字形分类跑两遍自举（第一遍读数当弱种子），两遍不一致只记 `glyph_unstable` warning。另修了 TAB 裁片 strip 的页面 x 映射 bug（第 2..k 张裁片
> 带谱号引用条时块坐标被压缩 0.88 倍，是之前一批 `onset_unmatched` 可疑误报的根因）。
> **2026-10-26 滑弦几何 + 多谱验证**：① RD-15：`detect_slides` 的 side/direction → §3.4 滑弦枚举写进
> `Note.techniques`，写谱器落成 GP5 note effect（intoFromBelow/Above、outDownwards/Upwards）；括号连音块 `(3)`
> 的括号斜弧被过滤（ND 首版误报 5 处，修正后 0，与真值一致）。② 鲁棒性：可疑小节模型复核失败且几何缺音符
> 时记 `unreadable`（装配成休止小节），不阻断写出。③ 多谱验证：六兆年（干净 class-3、162 小节与真值 1:1）
> 几何主判据实测：逐拍时值 **141/162 = 87.0%**、音符小节 **154/162 = 95.1%**、逐音弦品 **800/816 = 98.0%**、
> 检测滑弦 28 处；可疑 34 小节（21%）走模型复核（离线用旧 run 模型读数回放）。ND 保持 102/102、352/352。
> 打上花火/老人与海 输入是视频截图/contact sheet（非 class-3，不在 P1 范围），Клетка 图是重复段展开而真值
> gp5 用反复记号压缩（79 vs 65 小节，不能直接对照），三首先不计分。
> **2026-10-26 读数模式路由（坏输入保底）**：`choose_read_mode` 按输入类别与几何可疑比例选
> geometry/hybrid/model：class≠3 或可疑比例 >50% → **整首退回模型逐小节读**（与旧模型路径同质量）；0 可疑 → 纯几何；
> 其余混合。打上花火（视频截图）实测：mode=**model**、78 小节全走模型读数、写出 roundtrip OK；和 corpus 真值仍是
> 不同编配（小节数 78 vs 107、序列不同），所以不计分。另修一个真 bug：同一拍同弦重复音（模型输出错误）会让 GP5
> 写出后无法解析（count>255），现在在读数合并后丢弃并记 `read.duplicates`，写出前校验也显式拒绝。ND 模式 geometry
>（0 调用）、六兆年 hybrid（34/162 可疑）不变。
> **2026-10-27 连音线几何（R-21）**：`score/locate/staff/ties.py::find_ties` 用同音高相邻符头（\|Δy\|≤0.30 格、间距 0.8–12 格、符干反侧 0.30–2.00 格）二次弧采样（命中≥0.72）判 tie；TAB 没印数字的连音后半复制上一音（同弦同品）并标 `tieFromPrevious`，不再记可疑；找不到上一音记 `tie_without_source`。几何缓存升 v2（拍带 tie 位）。
> **2026-10-27 像素常量审计**：tie 检测最初的 5×5 像素窗口（±2px）是违反 R-03 的硬编码，已改成 `_TIE_WINDOW_DEG`=0.10 格按 deg 换算（deg17→2px、deg35→4px）；对照实验：0.08 格时打上花火可疑 46/78（低分辨率召回下降），0.10 格回到 43/78，ND（0 可疑）/六兆年（31）不变。其余像素项：`_DOT_LINE_ROW_PAD_PX=1` 是擦谱线行的 1 行栅格邻接保护；`BEAM_SMOOTH_KERNEL_PX=3` 是 3×3 结构平滑核；二者保留并注明理由。结论：可疑多的主因不是像素常量，而是低分辨率符号测量 + 弃权策略。
> **2026-10-27 彩色覆盖物/版面指纹**：打上花火小节 26（印刷 53+54 被并成一个小节）的根因是**视频播放器进度条（RGB 146,184,196，彩度 50）穿过 TAB 带被当成小节线**（旧判据只要求灰度 < adaptive_cut）。定位灰度改为只认无彩墨迹（RGB 通道差 >40 当白底），小节框 m26 恢复 [562,893]、m27 从 893 起，m26 拍和 complete。同时几何缓存键加版面指纹（`PageSet` 序列化哈希），裁片方案变了旧读数自动作废（此前只校验输入 SHA+拍号，会错配）。打上花火可疑 43→41/78；仍 >50% → mode=model。剩余：拍值/休止分类（如 m28 多检一个假休止、八分/四分休止混淆）、数字块 abstain 10。
> 打上花火实测：无音符小节 **57→5**、可疑 **43/78（55.1%）**；m3/m10/m11 等连音小节已读对（静默 tie 补音；16 分连音弧在符头下方 0.2–0.7 格处，弧高 0.15–1.0 格）。仍 >50% 阈值 → mode=model（剩余是视频截图低层检测：拍值 sum_mismatch 29、符头数 mismatch 17、数字块 abstain 11，属 class-1/5 范围）。每页可疑率页1 12/17、页2 12/21、页3 11/20、页4 8/20 → 高亮/播放器 UI 不是主因；2× 上采样反而更差（59/78），不做。
> ND 不变（mode=geometry、0 可疑、gp5 6760 B）；六兆年可疑 34→31、报警 264→245，逐拍 141→142/162、逐音 800→803/816、slides 30（连音后半不继承起音技巧）。
> **2026-10-27 tie 判据过拟合审计**：① 留出页消融（同一批符头/拍值，仅开关 tie 标志）：可疑 57→43/78；调参用的页1 15→12、页2 19→12，未参与调参的页3 13→11、页4 10→8——留出页也有收益但幅度较小，说明参数部分贴合调参页。② 独立语料：ND 完全不变（0 可疑、gp5 6760 B）、六兆年可疑 −3/报警 −13/逐拍 +1/逐音 +3，干净 class-3 未回归。③ 判据全部用 deg 归一（偏移/弧高/间距），新增 36 个跨分辨率（deg 17/28/35.5/42）×弧高（0.3/0.5/0.8）×间距（2/5/10）合成用例。已知限制：同侧水平直线在浅弧下可能误判（横梁在符干同侧，靠 A1/A2 报警兜底），后续调参必须同时跑 ND/六兆年回归，不能只看打上花火。
> **2026-10-28 提示词工程修复**：① `calls/*.req.json` 的 `promptVersion` 不再写死 `"p0"`——`VisionRequest` 新增 `prompt_version`/`schema_version` 字段，L2 各调用点显式传真实版本，`resp` 补 `durationMs`/`retryCount`（V-08 口径同步：`validation` 归 L2 事件与 judgements，不在 provider 文件重复）；② 新增 `measure/prompt_registry.py`（模板→版本号唯一真相，`prompts/` 下 5 个模板全部登记），`system` prompt 升 **p1**；③ 修 `system.md`/`build_suffix` 的音高口径：低音谱号"书写音高比发声音高高一个八度、pitch 报发声音高（书写 −12）"，与 SP-03 一致（旧"没有八度移调"已删）；④ 新增 `tests/measure/test_prompts.py`（前缀逐字节稳定、json+示例、禁真值、注册表覆盖）并给 provider 调用记录加测试；⑤ 骨架头部/调号/结构的 max_tokens 由裸字面量改成具名常量登记 §5.2；⑥ spec §4.2 同步到实现（骨架 prompt 归 L2、登记 keysig、复读复用 system.md、删掉 RD-13 后失效的注入项）。
> **2026-10-28 结构审计收尾**：① CLI 契约与实现对齐——spec §2.10/§11 改成单命令 `aiaomr run`（`[project.scripts]` 已加并实测 `aiaomr --help`），不再列 10 个子命令；② EV-01 接线：新增 `kernel/config.py::load_thresholds()` 读 `configs/thresholds.toml`，删掉 `eval/score.py` 里无人使用的内联 `DEFAULT_THRESHOLDS`；③ 清死别名/死常量（`measure/read.py` 兼容块、`tab/read.py::_seed_digit`、`rhythm.py::_Symbols`、`geometry_measures.py::_TICKS`、`flags.py::_window_bounds`、`cli/context.py::ZERO_COST`），`pair_blocks_to_notes` 的 L3 引用改指 `measure/align.py`；④ 机械检查补两条：跨模块私有属性访问（`tools/code_health.py`；仅 §5.2 facade 用 `code-health: facade-reexports` 标记豁免）与 LAY-07（`tests/test_layers.py` 扫 `deepseek`/`8192`/`api.deepseek`），`--provider` 默认值收进 `providers/registry.py::DEFAULT_PROVIDER`；⑤ `measure/crop_plan.py` 400→369 行（crops.json 清单读写拆到 `measure/crop_manifest.py`）；⑥ 文档：新增 `docs/README.md` 索引与 `docs/superpowers/plans/README.md` 计划状态表，`.gitignore` 补 `*.prof/.coverage/htmlcov/node_modules/*.log`。
> **2026-10-28 四曲端到端基准**（`tools/bench_songs.py`，离线 replay、无 API key）：ND 102 小节 **26.2s**（geometry，0 调用，四指标 100%、审计 0/0）；Клетка 65 小节 **17.1s**（弦+品 478/480、小节自洽 63/65、审计 bar=2；**回放 calls 是旧「一次 6 小节」格式，2 条全被 `E_VLM_SCHEMA` 拒收**，结果来自几何+TAB 机器读）；六兆年 162 小节 **60.9s**（hybrid 31 收/0 拒，808/816、自洽 150/162、审计 bar=12）；老人与海 58 小节 **26.4s**（3 收/6 拒/3 缺，真值只验证 m25–38：111/111 全对、审计 0/0；IR 多出 20 小节未验证）。复跑 ND 42.3s，墙钟随机器负载波动；测量时审计门降级（不设 `ALPHATAB_PATH`）保证 `ir.json` 落盘，生产模式下 Клетка/六兆年 会因 `E_AUDIT`（退出码 2）阻断。时值错小节已定位：Клетка m7/m19 是几何漏掉反复记号后的首个八分音符；六兆年 12 小节是模型对连音/括号音的节奏误读、几何同样不自洽（详见 `out/analysis/2026-10-28-时值错小节诊断/REPORT.md`；本地审计产物不入库）。
> **2026-11-06 写出/报警权衡调整**：审计未通过默认**不再阻断**——`.gp5` 保留、`build.audit.failed=true`、发 `audit.failed`（warn）事件、`run.finished` 带 `warnings=["E_AUDIT"]`、退出码 0；只有 `--strict` 才按 `E_AUDIT` 阻断（退出码 2），且 `ir.json`/`metrics.json` 在阻断前先落盘。`control.block()` 的 `run.finished.status` 从 `blocked` 改为规格 §7.1.1 的 `failed`。spec §2.10/§3.1/§4.4/§7.1/§7.1.2/§8/§10.7 与 README 同步；测试 `tests/test_cli.py::test_audit_failure_*` 覆盖默认与 `--strict` 两档。
> **2026-11-06 P2 补口 ①：A1/A4b 盲读复读**（AD-01/02/05）：`score/verify/reread_candidates.py`（候选=按小节归并的 A1/A4b，带 claim/expected 与 TAB 块数；采纳=复读非 unreadable、音数与原读一致、且每条报警的不变量成立）+ `cli/reread.py::reread_alarms`（复用原小节裁片、`alarmReread` hints 只注入报警本身、`--resume` 缓存 `out/reread/`、单次/累计预算闸）；在几何第二意见之后执行，采纳后重算 alarms，结果写 `judgements.alarmReread`，事件复用 `reread.started/finished`（`alarmId=A1:<m>`）。**未做**：AD-01 的 2–4 小节放大重裁、终裁（AD-03/04）。测试 `tests/score/verify/test_reread_alarms.py` 13 条 + `tests/measure/test_read.py` 后缀注入用例。
> **2026-11-06 P2 补口 ②：Клетка m7/m19 首符头漏检修复**：根因不在符头/横梁，而是 `headerX1` 把被 header x 窗口（10.5 格）右缘截断的首符头块当成了字形串右缘（右缘 +0.4 格 pad 越过首符头中心 407.5）；`find_header_x1` 改为**只让完整落在窗口内的墨块参与字形串**（无新增常量、三个 header 阈值原值不动）。Клетка 真跑：bars_add_up **63/65 → 65/65**、审计 `pitch=0 bar=2 → 0`、弦+品 478/480 → 480/480、mode hybrid → geometry；ND 102/102、六兆年 150/162/bar=12、老人与海 58/58 均与基线一致（无回归）。新增合成回归 `tests/score/locate/staff/test_headers.py` 与真图回归 `tests/corpus/test_kletka_repeat_heads.py`（缺真实输入自动 skip）。
> **2026-11-06 P2 补口 ③：五线谱音高接 A2 对账（SP-07）**：`score/verify/pitch_evidence.py` 只对 A2 报警小节的系统跑几何音高（`read_system`），比较"五线谱发声音高集合"与"调弦+品数反推集合"，结果写 `judgements.staffPitch` 并在 `verify.done` 带 `staffPitchDisagree`；只读证据，不写 IR、不发报警、不阻断（CV 异常记 `error` 降级）。无 A2 报警时零 CV 开销；六兆年实测 1 个 A2 系统 verify 4.83→9.90s（单系统几何音高约 5s），ND/Клетка/老人与海 无 A2 不跑。多页验收样本仍未扩（只有单页 51/51）；六兆年 m133 首条真实证据为 staff `[38,43,45]` vs tab `[40,47]`，待人工核。测试 `tests/score/verify/test_pitch_evidence.py` 6 条 + `tests/test_cli.py::test_verify_records_staff_pitch_evidence` 接线 smoke。
> **2026-11-06 六兆年专项修复（不过拟合路线：全部是通用字形/几何判据，ND/Клетка/老人与海 回归不变）**：① **斜标不当休止**（R-19）：滑弦/连音斜标 bbox 42×43 px、主轴 53°，曾被数成 2 钩 16 分休止；新增"细直斜线"判据（主轴 30–75°、贴主轴 ≤0.12 格、长 ≥0.9 格，`_REST_SLASH_*`），六兆年 13 处假 16 分休止消失；② **附点漏检/假点**（R-18）：休止锚点纵向改按字形外接框（八分休止附点画在上端，旧中心 ±0.55 格漏检，m38）；新增填充率 ≥0.50（连音弧被擦线切断的细弧片填充 0.21，m57 假附点；真点实测 0.80，`_DOT_FILL_MIN`）；③ **AD-09 机器重建**：几何完整但模型音数不符时，若 TAB 机器块数 == 几何非休止拍数且每块都判出值，用"几何节奏 + TAB 机器值"重建该小节（`mode="machine"`，音符来自机器读、不猜）。四曲基准（带 alphaTab 真审计）：**六兆年 bars_add_up 150/162 → 159/162（92.6%→98.2%）、审计 bar=12 → 3、读小节模型调用 31 → 7**、弦+品 808/816 → 810/816；ND 102/102、Клетка 65/65、老人与海 100% 全部不变。剩余 3 小节：m34（TAB 括号连音块 `(9)` 机器分类 abstain）、m45（页面 X 闷音符头而真值 GP 记 fret2，`out/analysis/…REPORT.md` 已判定页面≠真值）、m69（TAB 不印数字的勾弦音，超出 R-21 tie 语义）。测试：`tests/score/locate/staff/test_rests.py` 斜标负样本（含真图 fixture `rokunen_p2_s3_slash_x1000_y1800.png`）、`tests/score/locate/staff/test_dots.py` 休止高点/细弧碎片、`tests/score/test_rhythm_second_opinion.py` 机器重建两例。
> **2026-11-07 简化批次（计划 `2026-11-07-aiaomr-v3-simplify`）**：① **T1 共享几何特征**：新增 `score/locate/staff/shapes.py`（Frame/GlyphBox/principal_axis/斜线判据/竖直笔画），rests 非空行 317→280（−11.7%），dots 去重后行数持平；四曲 16/16 artifact sha 与冷基线 `out/tmp/bench-base` 逐项相等。② **T3 质量编码收敛**：`MeasureQuality`/`quality_of`/谓词统一 status/abstain/sum/suspicious，迁移 13 处手写组合；四曲 16/16 sha 相等（含 `rhythm-geometry.json`，缓存格式未变）。③ **T4 spec 瘦身**：`docs/detectors.md` 成为 §5.2 唯一明细表（locate 层 100% 常量入册、带来源/回归样本）；spec §5.2 缩为 13 行索引（spec 1426→1366 行）；新增 `tools/check_detector_docs.py` + `tests/test_detector_docs.py` 双向守卫；AGENTS 登记措辞同步。④ **T2 符尾模板化回退**：按指定切分训练集只有 1 钩样本（11 个），2/3 钩为 0；单类模板留出 ND 0.985–1.000、跨刻印 ≤0.445，合成 2/3 钩模板不可分 → 零代码改动、不接线。重开条件：非留出 2 钩 ≥3 + 3 钩 ≥3 真图窗，或改多刻印训练/另一刻印留出切分。门：全量 pytest **1093 passed / 4 skipped / 1 xfailed**、code_health 0、结构门 26 passed。
> **2026-11-08 机器主判 + AI 决策层批次（计划 `2026-11-08-aiaomr-v3-machine-first`，T0–T8）**：按"AI 空间感差、只做信息整合与符号改正"重划职责。① **T1 程序路由**（`score/route.py`：OperationRegistry/PageProfile/choose_route）行为等价，四曲 16/16 sha 全等，发 `route.decided`；画像在 locate 后量，locate ND 2.3→5.3s/六兆年 2.75→7.1s。② **T2 音符最终化**（`score/finalize_notes.py`：dedupe→unreadable 隔离→全曲 tie 链→双向校验，只跑一次），修掉 `apply_machine_values` 断跨小节 tie 的缺陷：ND 6 处、六兆年 2 处真值 tie 恢复，tie 匹配音数 1732→1744（+12），四曲指标不降。③ **T3 机器读骨架**（`score/locate/skeleton.py`+`score/skeleton_cv.py`）：调号/拍号/多小节休止/印刷号/休止计数数字改 CV；骨架调用 **6→1**（仅文本/数字字段：曲名/艺术家/速度/调弦）；老人与海 multiRest 空→12 段、T0 的 12/12 可疑消除、IR 58→137 小节（真值 38 节仍 100%，音符落点由错的 4–22 修正到正确的 25–38）；其余三曲 skeleton 语义不变。④ **T4 符号族**：括号块 `(9)` 剥离+内层数字、跨拍长连音（`_TIE_MAX_GAP_DEG` 12→26）机器读；六兆年 **810→812/816、bars 159→161/162、audit bar 3→1、逐小节模型读数调用 7→4**；A4b 最终 IR 口径 3→0；X 头（非留出样本 2<3）与 tuplet/多声部（0 样本）按样本门槛**不接线**，证据在 `docs/detectors.md`「未接线的符号族」。⑤ **T5 AI 路由层**（`measure/route.py`/`score/ai_router.py`/`cli/route.py`）：只吃零成本画像特征、闭集 opId、失败回落默认；四曲干净页短路 **0 路由调用**、16/16 sha 不变；退化集 A/B 12/12 页产物与默认管线完全一致（tilt/低分辨率在 locate 前失败，默认与路由同样失败，记已知边界）。⑥ **T6 AI 整合/纠错层**（`measure/correction.py`/`score/integrate.py`/`cli/reread.py::integrate_corrections`）：只给机器事实、受限 `corrections[]`（六字段）、过机器不变量才采纳、整组拒绝保留原读；旧六兆年 5 次送图复读 → 1 次文本整合请求；T8 复审后另修 **R1 rest 与音符共存 / R2 tie 无证据可任意设清 / R3 fret-string 越界** 三条漏洞。⑦ **T7 规格/AGENTS**：新增 spec §2.12「AI 权限边界」与 §7 交付策略、§4.2 route/correction prompt、§10.4 新事件（route.skipped/proposed/decided、skeleton.cv.done/source、read.duplicates、finalize.tieBroken、reread.failed）、§5.2 索引；AGENTS 加 AI 边界/坏输入兜底/交付策略。⑧ **T8 交付摘要**：`run.finished.data.delivery = {delivered, confidence, warnings[], suspicious}`（`cli/delivery.py`：0.50 审计 + 0.30 可疑 + 0.20 报警，未交付=0，不设阻断阈值）；四曲全部 `delivered=true`（ND 0.55 / Клетка 0.72 / 六兆年 0.5426、真审计 bar=1 时 0.2926 / 老人与海 0.67），六兆年审计 bar=1 仍交付、只降置信度。门：全量 pytest **1262 passed / 4 skipped / 1 xfailed**、code_health 0、`check_detector_docs` 一致、spec_refs/layers/code_budget 26 passed。**已知缺口/后续**：六兆年剩余 4 个读数调用（m1 整小节休止缺符号、m12/m45 X 头样本不足、m147 两位数被弧线合并）；gallery 留出 67/67 可比小节精确，但 4 个密集跑句小节数字贴连的块组装缺口（四曲不受影响）；correction 真实 key 四曲端到端（离线 replay 缺 `correction.resp.json`，四曲 adopted=0 只证明回落不阻断；fixture 方案见 `out/tmp/t8c_fixture.md`，不入库）；pre-locate 路由/deskew 与 X 头 schema 扩展另立计划。
> **2026-11-08 接口补齐批次（计划 `2026-11-08-aiaomr-v3-interfaces`，I1–I5）**：① **I1 离线回放接口**：固化 `<replay_dir>/<callId>.resp.json` 契约（correction/route），新增 11 个 correction + 2 个 route fixture 场景与 29 条回放测试；真实语料回放六兆年 m12/m45/m147（空回答 + m147 fret），`CostGuard.charge` 不被调用（零计费）。② **I2 correction-2**：`mute` 受限字段（bool，需该音配对 TAB 块 mute/X 证据；`mute=True`→dead note `fret=0/pitch=None`），prompt/schema 升 correction-2；**机器值优先**语义用两条 overlay 测试锁住：非弃权块 correction 只进 `judgements.correction` 与重算报警、IR 保持机器值；弃权块 correction 进入 IR。③ **I3 pre-locate**：`score/preprofile.py`（长边 ≤1600 缩略图画像，~0.36s/页；碎片 fitLine + line_runs 精化测倾斜）+ `cli/preprocess.py`（`normalize.deskew`/`normalize.lowres`，locate 前、`--until preprocess`、`preprocess.json`/`preprocess.applied/done/failed`、失败降级不阻断）；**tilt_2.5° 由 0 系统修到 7 系统/21 小节**；lowres 20%（1.392MP）触发上采样到 1.601MP 但 locate 仍 0（已知信息损失，实测 ≥3.1MP 可定位、≤2.2MP 不可）；干净四曲 16 artifact sha 全等（no-op）。④ **I4 delivery 阈值**：`configs/default.toml::delivery.review_threshold=0.50`（0–1 校验）、`delivery.needsReview = 未交付或 confidence<阈值`、`reviewThreshold/needsReview` 进事件；只建议、不阻断/不改退出码；六兆年真审计 0.2926 → needsReview=true，`--strict` 仍 delivered=false/退出码 2。⑤ 文档：spec 新增 §2.13 pre-locate、§5.1 参数、§7/§10.4/§10.7 交付字段与 preprocess 事件、§2.12 correction-2；AGENTS 同步；`docs/detectors.md` 新增 pre-locate 判据表、correction-2/mute 与复检阈值。门：全量 pytest **1333 passed / 4 skipped / 1 xfailed**、code_health 0、check_detector_docs 一致。
> **2026-11-08 接口补齐后续（A–D）**：① **A 自动守卫扩展**（`2bfb427`）：`tools/check_detector_docs.py` 扫到 `score/preprofile.py`，17 个常量逐条做 `::名字`=值一致校验，+3 条漏登记/值不符/前缀通配测试；门 1337 passed。② **B mute 证据接通生产路径**（`731098a`）：`cli/reread.py::_blocks_with_mute_evidence` 把 `machine_labels_by_measure` 的 mute/X 标签按块序合入 blocks，mute 修正不再因缺证据一律被拒；四曲离线 16 artifact sha 全等。③ **C mute 离线端到端**（`4ff6d2f`）：`i2_mute_evidence`/`i2_mute_no_evidence` fixture 入库；六兆年 m12 真实回放 `adopted=1`、A4b 23→22、零计费（`CostGuard.charge` 未调用）；全量 1339 passed。④ **D 真实 key 四曲验证**（DSH 凭据的 `DEEPSEEK_API_KEY`，不入库脚本 `out/tmp/realkey_run.ps1`）：四曲全部 exit 0、`delivered=true`；route 四曲 `clean_short_circuit` **0 调用**；骨架 **1 调用/曲**；六兆年 read 4 次、correction `candidates=3/calls=1/adopted=0`（真实模型返回空 corrections，无错）；指标 ND 352/352、Клетка 480/480、六兆年 **813/816、bars 161/162、audit bar=1**（比离线 812/816 多 1）、老人与海 111/111；delivery：ND 0.80/Клетка 0.97/六兆年 0.2926（needsReview=true）/老人与海 0.92；按 `usage` 与 client `cost_cny` 复算真实成本合计 **¥0.0184**（ND 0.0015 / Клетка 0.0015 / 六兆年 0.0140 / 老人与海 0.0014）；`calls/` 与日志扫描无 key 泄漏；真实模型读数额外触发 A2×7、A5×1（非阻断，A8 73）。⑤ **E 成本账本**（`e8b5739`，补 D 发现的接口缺口）：`CostGuard` 双账本（谷价 `cumulative` / 峰价 `cumulative_actual`）；`run.finished`（成功/中断）上报 `cny`/`cnyPer8`/`cnyActual`，`block()` 路径上报 `spentCny`/`spentCnyPer8`/`spentCnyActual`，`metrics.json` 同三字段，并新增 spec §10.4 的 `metrics.summary` 事件；真实 key ND 复跑验证 `cny=0.0004`、`cnyActual=0.0008`（峰价）、`cnyPer8=0.0000`（四位小数舍入），stub 零计费为 `0.0000`；全量 1343 passed、code_health 0。
> **打上花火真值（2026-11-08 用户确认）**：`打上花火#1.png` 是干净导出的第 1 页（3 页中的 1/3，印刷 1–51，含 16/2/12 三个多小节休止），**第一页真值确认可用**；其余小节真值未写/未验证，仍排除出四曲测试集，单页评测只允许该页范围。单页真实 key 诊断：locate 8 系统/24 格，但骨架漏掉开头 16 小节休止、`printedMeasureNumbers=None`、调号读成 `F#Minor`（图上 4 个升号），IR 36 小节 vs 该页真值 51 小节、audit bar=2 → **先修多小节休止/印刷号/调号再评测**，当前单页分数不可用；`1..4.png` 是 class-5 滚动视频截图（4 帧相互重叠），需独立计划（spec R-09 帧对齐未实现）。
> **2026-11-08 印刷小节号链批次（计划 `2026-11-08-aiaomr-v3-measure-numbers`，M1–M5）**：把五线谱上方印刷小节号升级为定位/多小节休止/装配编号的局部证据。① **M1 检测器**（`score/locate/staff/numbers.py`，334 行）：五道闸（位置带 0.35–3.0 格/小节线锚定 ≤0.5 格/0–9 模板+字号带 0.6–1.0 格/多位数分组/链校验），5 个原因码；打上花火页1 读出 `1,17..23,25..33,45..51`，**16/2/12 休止计数被字号带排除**；ND/Клетка/六兆年/老人与海首页链与版面一致。② **M2 定位对账+反推**（`ctx.printed_chain` + `printed-chain.json`/`printed.chain`）：花火补 (1,16)(8,2)(17,12)、IR 36→51、`printed` 1..51。③ **M3 装配编号**（`score/assemble.py`）：AS-03 printed 优先/累加兜底、index/printed 双轨、号差校验；A7/A9 只记 `IR.judgements` 不阻断。④ **M4 验收**：四曲 16/16 sha 全等、全量 1391 passed；花火页1 alignment 36/51→51/51、string_fret 4/88→86/88（离线）/83/88（真实 key）、bars 34/36→49/51；真实 key cny 0.0057。⑤ **M5**：spec S-06/AS-03/AS-05/A7/A9、`printed.chain`/`skeleton.printed_multirest` 事件、§5.2 索引、AGENTS 红线措辞。**偏差**：`Skeleton.printedMeasureNumbers` 不存在（用 ctx 动态属性 + `printed-chain.json` + `MeasureRead.printed`）、`gridUncertain` 只进事件不进 judgements（保三曲 sha）、位置带下界 0.35 格。
> **2026-11-09 class-5 打上花火第 1 页专项（计划 `2026-11-08-aiaomr-v3-class5-page1`，C1–C4）**：把**视频截图（class 5）**第 1 页（系统 1–4，印刷 1–51）走通并做对。① **C1** `score/locate/class5.py`：UI 画像/掩码（只作无证据）、小节线闭合证据、视频尺度号链（`printed` 24/24 = 1,17..23,25..33,45..51）、deg≤24 视频短梁像素下限；② **C2** `score/class5/align.py`：印刷号链 + 谱线互相关 + 墨迹 IoU 的帧对齐/去重/拼页（4 帧→13 系统，第 1 页 24 display units），`class5-align.json` + `class5.align.done`；③ **C1b/C1c/C1d**：class-5 几何完整优先/模型只补块值、视频尺度符头补回/tie 符尾守卫、**裁片 deg 校正（59.79→17）**、视频薄梁（3px）回收；④ **C4 验收**（真实 key 一次，干净 C1d 树）：第 1 页 **alignment 51/51、string_fret/pitch 87/88、bars 51/51、audit barErrors=0、逐小节音符数差 0**；delivery confidence 0.8165 / warnings=[] / needsReview=false；calls 22、cny 0.0213 / cnyActual 0.0421。四曲 class3 **16/16 sha 全等**；全量 pytest 1402 passed（干净树）/1436 passed（工作区）。**m19 已修（C1e）**：滑弦斜线 `/` 与两位数 `11` 连成 3 字形组被 `_MAX_GLYPHS` 整组丢弃；`digit_scan.drop_slide_marks` 按同弦中位高剔除斜线后，第 1 页 note **88/88**、audit=0。**剩余缺口**：`printed` 在 C2 alignment 里仍空（号链无可信号）、**整曲/其它 class-5 页面未做**；判据与样本限制已登记 detectors class-5 节。交付示例：`out/preview/hanabi/class5-page1/打上花火-page1.gp5`（第 1 页 51 小节）。

> **2026-11-10 class-5 打上花火整曲 4 帧专项（计划 `2026-11-10-aiaomr-v3-class5-hanabi-full`，F1–F5，`138ea30`/`fad32b8`/`aef0082`/`a9a6abd`）**：把 4 帧滚动视频截图从"只第 1 页"推到**整曲草稿**（truth 由用户手写，本批不产出 truth）。① **F1 拼页** `score/class5/stitch.py` + `stage_class5_stitch`：按 `PageAssembly.bands` 全宽裁切堆叠、白缝 40 px、首带保留帧顶（tempo `♩=96` 进 header 裁片）、`class5-stitch.json`/`class5-pages/page01.png` + 缓存信封；② **F3 定位补齐**：`barline_closures` 扫描右界改用谱线墨迹右端、白控件证据（近白低彩度成块，不再拿黄高亮当遮挡）、竖线须贯穿谱表、闭合在 `_assemble_pageset` 前建格；视频尺度号链先按字号带预滤字形+冷色 UI 掩码 → 拼页 **13 系统 / 69 格**、链 **1..107 含 66/72/104**；③ **F4 多小节休止**：class-5 用计数字形（证据）+ 印刷号差（条数）确定性建 4 段 `(1,16)(8,2)(17,12)(45,12)`，号链覆盖够时跳过 structure 模型调用，模型假段被"计数字形存在"闸丢弃，`skeleton.source.multiRest=count_glyph`；④ **读取层**：`build_reads` 对未知休止（duration=None）整小节 unreadable 不再崩、`find_rests` 的 `bar` 只认谱表/TAB 行带内（修掉谱线残留变假多小节休止）、C1c 节奏补正只覆盖可疑小节（不再把干净读数重读成 unknown）。**验收（真实 key，run3）**：整曲 **107 小节、printed 1..107、multiRest 16/2/12/12、audit pitchMismatch=0/barErrors=4、notes 300（参考 truth 305）**；第 1 页（已验证真值）**alignment 51/51、string_fret/pitch 88/88**；calls 63、cny 0.1274 / cnyActual 0.2552、delivery confidence 0.272 / needsReview=true（E_AUDIT 只标记不阻断）。**交付** `out/preview/hanabi/class5-full/`：`打上花火-class5-full.gp5` + `measures.csv`/`review.xlsx`/`system-map.csv`/`README.md`（逐小节核对材料，truth 待用户按谱面写）。**已知缺口**：6 个模型兜底小节（印刷 31/55/58/87/92/105）读数有随机性（同代码 6 次 run：notes 298–301、barErrors 3–5、页1 86–88、bars 102–104）；页 1 的 bars 51/51 未达（31 走模型兜底）；整曲后半真值未验证；只覆盖这 4 帧、其它 class-5 页面未承诺。

> **2026-11-10 class-5 正确率优化 v2（计划 `2026-11-10-aiaomr-v3-class5-accuracy`，`73f6f30`/`6d92778`）**：用户手写 truth 核对后只做两处**机制修复**（truth 只评分、不调参、无小节白名单）。① **调号**：视频帧抗锯齿把 5 个升号粘成一个列 run（实测整组 5.06 格），旧上限 2.2 格把整组丢弃 → CV abstain → 模型把 B major(5♯) 读成 C# major(7♯)；仅 class-5（`read_skeleton_cv` 传 `video_scale`）把调号区段宽度上限放宽到 `KEYSIG_VIDEO_RUN_MAX_W_DEG`=8.0 格，仍用竖笔配对/混类/还原号闸；class-3 不传该开关。② **m31 整页二次读**：系统带裁切 `adaptive_cut` 与整页差 1 灰度级把八分休止判成 `rest_unknown` → 整小节弃权；class-5 `deg≤24` 节奏补正对 `rest_unknown` 小节用整页灰度重读同一系统，仅"干净且拍和自洽"才采纳。**结果（对用户 truth，受控回放；与 v1 同一批模型读数）**：小节完全一致 **100→101/107**、拍和 **103→104/107**、调号 **C#→B major**、审计 barErrors **4→3**；页 1 alignment 51/51、string_fret/pitch 88/88 不变；事件级弦品 299/300、发声音 246/246 命中。真实 key 两次独立 run：小节完全一致均 101/107、调号均正确；模型兜底读数有漂移（弦品 297/298/300、barErrors 2/3）。**残留**：拍结构 55/57/58/87/92/105（其中 5 个模型兜底 + m57 truth 疑似笔误）、音符 57/87；未复活 A1 复读编排。**过拟合控制**：调号有合成竖笔用例 + gallery 1♯/2♭ + 四曲留出回归；m31 有合成 band/整页用例；样本量（视频调号 1 页、m31 1 小节）与回退条件登记 detectors；class-3 四曲离线基准与基线一致、全量 pytest 606 passed。交付：`out/preview/hanabi/class5-full-v2/`（v2 gp5 + 逐小节核对表/README）。

> **2026-11-11 class-5 灰度观测模型改造（计划 `2026-11-11-aiaomr-v3-class5-ink-model`，P0–P2）**：按 `out/analysis/2026-11-10-hanabi-truth-eval/GRAYSCALE-MODELING.md` 的审查结论，把 class-5 灰度判定从"内容分位数 `P80−60` 每窗口重估"升级为显式/共享观测。① **P0**：`preprocess.cut_of` + staff 检测器/节奏读/几何池/onset 补扫显式透传 `cut`；`rhythm_second_opinion` 每页一次 page cut（geometry payload 带 cut），class-3 一律不传（旧路径字节不变）。② **P0b**：class-5 每系统 page cut + band cut 两次读、逐小节 clean 共识（`band_adopted`/`disagreements` 统计，rhythm cache 7→8），修掉单值 page cut 对 display55/printed93 的回归并保留 m31。③ **P1**：新 `score/locate/ink.py`（分块 P90 纸色+平滑、相对对比度、强/弱双阈值迟滞、质量门、`normalized()` 旧灰度约定、FWHM、灰度域谱线减除；参数文献初值待标定）+ `score/class5/ink_read.py` 二次读（仅 class-5、仅 `bimodal`、只替换 abstain/sum 不齐目标小节，事件 `read.class5.ink`）。④ **P2**：新 `score/class5/consensus.py` 多帧一致性拼页（合成可把移动水印行 MSE 4558→33），但真实 4 帧仅 3/13 带完整覆盖且 2 带为曲内重复段误配（开启后 107→84 小节）→ `_CONSENSUS_ENABLED=False` **默认关闭**，机制/测试保留。**结果**（对用户 truth）：页1 51/51 + string_fret/pitch 88/88 不变；全曲 alignment 107/107、string_fret 299/300、**拍和 104→105**、audit **barErrors 3→2**、调号 B major；小节完全一致仍 101/107（残差 55/57/58/87/92/105，其中 57/58 与 truth 冲突）。门：全量 pytest 635 passed / 31 skipped；ruff/health/detector docs 0；class-3 四曲离线基准与基线一致。交付 `out/preview/hanabi/class5-full-v3/`。**案例/外部文档补充（2026-11-11）**：见 `out/analysis/2026-11-10-hanabi-truth-eval/CASES-AND-DOCS.md`——方法对照 OpenCV/skimage（Sauvola/hysteresis/rolling-ball）/DIBCO 2019/Dalitz 2008/CodeSCAN；真实页退化实验（ND 页1 缩到宽 2560）observe weak 与干净 legacy mask F1≈0.99（Otsu 0.92、Sauvola 0.965），player_ui 下 legacy 0.44/observe weak 0.80（**P1b 应彩色/UI 置白，待修**），20% 低分辨率下定位失败；P2 真实内容模拟（同页 4 帧+固定屏幕水印+JPEG q35）旧拼页 MSE 7.68→consensus 56.16、假匹配 19/37 过默认阈值 → 维持默认关闭，待 align 提供跨帧系统映射。**P1b 彩色/UI 置白已修**（`ink_read` 改用 `detection_gray`，测试锁"深色彩色覆盖不参与墨"；本曲受控回放 IR 与修复前逐小节一致）。**v4 再优化（2026-11-11）**：class-5 视频尺度几何池/节奏补正统一用 `detection_gray`（数组输入退回 `_gray`，class-3 不变）；4 帧回放 string_fret **299→300/300**、bars **105→106/107**、audit barErrors **2→1**、小节完全一致 **101→102/107**（m87 修复）；全量 pytest 636 passed / 31 skipped、class-3 四曲基准不变；交付 `out/preview/hanabi/class5-full-v4/`。**truth 修正后复评（2026-11-11 11:20）**：用户修正 m57（补一个 (2,1)）与 m58（tie 后半不再写成休止），truth 变为 107 小节 / **303 音符**；v4 受控回放对修正 truth：小节完全一致 **104/107**、事件级弦品/音高 **303/303**、拍和 **106/107**、audit barErrors **1**（bar105）、页 1 51/51 + 88/88；残余仅 m55/m92/m105 的时值（音符层全对）；v3 为 103/107、302/303，v2 为 102/107。**v5（2026-11-11）**：class-5 视频尺度休止碎片合并 x 重叠 45%→30%（`_REST_MERGE_OVERLAP_VIDEO`=0.30，class-3 不变），m55 恢复 truth 的 `half+eighth+eighth rest+quarter rest`；对修正 truth：小节完全一致 **105/107**、弦品 **303/303**、bars **106/107**、audit **barErrors 1**、页 1 51/51 + 88/88；残余仅 m92（水印盖符头）、m105（符尾钩数）。**v6（2026-11-11）**：视频尺度增加"多钩行支持占比"判据（`_FLAG_MULTI_SUPPORT_RATIO`=0.18，`_FLAG_VIDEO_DEG_MAX`=24；class-3 不变），修 m105 单钩被抗锯齿切成 2 钩、m22 误判 3 钩；对修正 truth：小节完全一致 **106/107**、弦品 **303/303**、拍和 **107/107**、audit **pitch=0/bar=0（通过）**、页 1 51/51 + 88/88；残余仅 **m92**（水印盖符头）。**雨爱 class-5 整曲测试（2026-11-11，truth 待补）**：7 张 B 站截图走新的**图像级滚动拼页**（≥5 帧、不依赖系统对齐）：中央行投影归一化相关估位移，无重叠段用图像谱线组间距接续，重叠区白缝单源硬切；拼页 17 系统/85 小节，整曲输出 85 小节/405 音符、audit pitch=0/barErrors=47、置信 0.053；产物 `out/preview/yuai/class5-full/`。**这是流程验证，不是准确率结论**；truth 由用户补，暂不按 truth 调参。测试时预算临时 0.0150→0.0500，已恢复。打上花火 4 帧继续走 `PageAssembly.bands` 旧路径，页 1 验收不变。**雨爱机械修复（2026-11-11）**：符干宽度改为**裁剪后各行墨迹宽度的中位数**（符干与符头/斜梁粘连时最大行宽会被污染成 5–39 px；宽度下限允许 1 px，class-3 的 0.30 格上界不变），恢复被抗锯齿削成 1 px / 与斜梁粘连的符干；雨爱全页几何 clean 17→34/84，整曲重跑 barErrors 47→39（仍高，说明梁层/连音等机械读法还需继续修）；打上花火页几何不变。

> **2026-11-11 结构节奏改造第一轮（计划 `2026-11-11-aiaomr-v3-structural-rhythm`，P0 地基 + P1 骨架；4 个并行 agent + Lead）**：按 `out/analysis/structural-scoring/` 的外部调研/现状审计，把"符号候选→关系边→关系指标"的地基补上，**不改变旧读法**（class-5 只加候选图/事件/`judgements.relations`；class-3 不接线）。① **P0 canonical 基线**：新 `tools/baseline_metrics.py`（freeze/check/bench，input/frame/artifact sha + cacheVersions + codeState + metrics + evidence + generation）；`out/analysis/structural-scoring/baseline-{v6,yuai}.json`、`baseline-class3.json`、`BASELINE.md`。**canonical v6 = HEAD `2bc0830` 冷回放**：107 小节/303 音、页1 51/51+88/88、四指标全 1.0、拍级 106/107（m92）、audit pitch=0/bar=0、gp5 与 `preview/hanabi/class5-full-v6` 逐字节相同；**v6 两套产物归并**：preview v6 ≡ v6c/v6b，旧 `out/tmp/e2e/v6`（bar=2/notes=304）是 m105 符尾修复前旧代际（IR 差异实证只在 m22/m105），不再作可比基线；雨爱 canonical 85 小节/417 音/barErrors=38（旧 `yuai/full` 是 resume 热缓存旧代际，差异只在 m38，replay miss=0）。② **关系 GT/协议**：`docs/annotation-protocol.md`（关系语法、key/bbox 双模式、双标+裁决+IAA、locked split、truth 版本隔离）+ `tools/relation_gt.py` 派生 `gt-hanabi.json`（606 节点/359 边：tab-note 303、tie 56）与页 1 GT（176/111）+ bbox 模板/worklist。③ **关系指标 harness**：`score/metrics/`（最大权二分 bbox/key 双模式、T_MATCH=0.3、逐 edge_type TP/FP/FN/P/R、多操作点 PR、coverage/acceptPrecision、ECE 样本不足只报排序分）+ `tools/relation_metrics.py`；无 GT 时只报内部自洽率（不冒充 P/R）。**真实数字**：三语料内部自洽率 TAB onset 缺 3/248（花火）、11/396（雨爱）与 CURRENT 完全一致；雨爱未附着头 32/465、无头符干 59/492；梁组不一致花火 36/74、雨爱 32/181（分子与 CURRENT 36/32 一致，分母口径差异已注明）。**交付 IR vs truth GT**：花火整曲 tab-note 303/303=1.0、tie 56/56=1.0；页 1 88/88、23/23 —— 同时实证**指标盲区**：note 级关系满分但真值小节 106/107（m92 拍型错），拍序/结构错误看不见。④ **P0.5 关系证据落点 + P1 候选图**：新 `score/structure/`（candidates/graph/relations/beam_groups/convert/extract/adapters/pages/dump + tools/structure_dump.py，节点/边上限 800/1600、确定性排序）；class-5 read 发 `read.relations`（13 系统/1257 nodes/970 edges）、verify 写 `judgements.relations`（970 条/0 null score），class-3 首行短路不接线；接线回归 `ir.json` 稳定 sha 不变、gp5 逐字节相同（`f73974b8…`）、alphaTab audit notes=303/pitch=0/bar=0；class-5 read 新增串行候选提取约 14.6 s/页（记入风险，P2/P4 再优化）。⑤ **新机制入指标**：baseline `evidence` 段纳入 closure/whiteCover、consensus（缺字段带 reason）、ink pageQuality、双 cut disagreements、count-glyph reject/conflict。⑥ **文档**：`docs/spec-structural-scoring.md` 评审裁决（`tie` 节点改 `tie_arc`、`status`/`decision` 分层、补 `chord`/`beam_group`、§5.1.1 节点匹配协议、§5.1.3 artifact schema、梁组内部分母口径）；`docs/plan-measure-score.md` 加 superseded 横幅 + 18 条映射表；`docs/detectors.md` 登记关系指标/结构图常量（T_MATCH、ECE、操作点、TIE_RECONSTRUCT、节点/边上限、DUMP_VERSION）。**门**：全量 pytest、`ruff check src tests`、`code_health` 0、`check_detector_docs` 一致、`test_layers`/`test_code_budget` 绿；class-3 四曲 16 artifact（4 曲 × {rhythm-geometry, tab-geometry, judgements, gp5}）与历史 `out/bench` **16/16 原始 sha 全等**、四曲指标逐项相等，最终代码重跑再次 16/16 相等。**未完成**：bbox 人工关系 GT/双标 IAA 未做（原始符号图真实 P/R 仍无分母）；key 模式对原始符号图要等 P3a 出 beat；P2 梁组一致性、P3a 候选约束选择、P4 class-5 切换未做；T_MATCH/ECE 待真实 GT 标定。详见 `out/analysis/structural-scoring/RELATIONS.md`。

> **2026-11-11 结构节奏改造第二轮：P2 梁组一致性（计划 `2026-11-11-aiaomr-v3-structural-rhythm`，Lead + 3 并行 agent）**：把梁组从"按共享符干聚组、入射数不一致一律 neutral"升级为**组级平行梁段投票 + 合法混合/冲突分类**，并修掉 class-5 视频尺度的真实缺陷：斜梁端点被裁剪 ~4–7.5 px，同一 16 分对的两层梁各只接一根符干 → 被拆成两个单梁组（各读成八分），小节 overfilled。① **`score/structure/beam_groups.py`**：纯函数 `group_beam_layers(beams, stem_xs, deg)`——共享符干初始组 + **平行兄弟组合并**（x 重叠≥`BEAM_GROUP_OVERLAP_RATIO`=0.5、梁中心 y 差在 `BEAM_GROUP_LAYER_GAP_DEG`=(0.5,2.0) 格）+ **覆盖补偿** `BEAM_GROUP_END_TOL_DEG`=0.45 格 + **互补覆盖规则**（合并组恰由两个"各一根梁"子组构成时两梁互为补齐层；[1,1] 裁剪对的精确形态）+ 分类 `uniform/legal_mixture/conflict`（rank 前缀/覆盖连续且嵌套）；conflict 组符干层数 None。结构图接入（`group_beams(candidates, deg)`；legal_mixture 由 neutral 升 support；dump `stats.beamGroups`）、`group_durations` 供 P3a。② **class-5 读链接线**：`rhythm._read_symbols(group_beam_layers=False)`；`video_scale` 贯通几何池 payload/串行读/双 cut/ink 二次读；冲突→`duration=None`+`beam_group_conflict`；class-3 一律不接线（默认 False + `video_scale=False`）。③ **指标**：`internal.beamGroup` 保留旧字段 + 新增 `classification{uniform,legal_mixture,conflict,missing}`/`conflictRate`/`layerRate`（旧 artifact 兼容）。④ **独立评估（p2-eval，最终代码整树 sha `899a9b75…`，HEAD `fe1d48b`）**：**雨爱 m13 36/32→32/32、m15 34/32→32/32、m25 40/32→32/32 complete**，m72 组 conflict→3 拍 `beam_group_conflict` 明确 abstain；geometry complete 37→38、overfilled 12→9、underfilled 10→12（新 underfilled m21/m49 = 16 分休止缺失，P3a）；A1 38→37、audit **barErrors 38→37**（修好 [13,15,25]、新坏 [21,50] 是可疑合并回退模型整读的连带，不是梁层误判）、IR 417→421 音、replay miss 0。**花火不回归**：page1 51/51+88/88、full 303/303、bars 107/107、拍级 106/107、audit 0/0、IR 相对 HEAD **0 小节变化**（check 只剩 judgements/events 的 P1+P2 增量）。**class-3**：四曲 16 artifact 原始 sha **16/16 全等**。梁组分类：花火 74 组（38 uniform/36 legal/0 conflict，layerRate 1.0）、雨爱 177 组（144/32/1，conflictRate 0.00565），旧 neutral 边 72→0、67→3。ND 页1 人工标注梁层 51/51、24/24、无 conflict 误伤（class-3 不接线）。⑤ **文档**：spec-structural-scoring §5.1.2 补 P2 口径；spec-v3 §2.11 SP-11 增 `beam_group_conflict`；detectors 登记三常量 + 单样本窗口 + 回退条件。**门**：全量 pytest **727 passed / 31 skipped**、ruff/code_health/check_detector_docs 0。**未完成**：组归属 P/R 与合法混合人工 GT（bbox 标注未做）；m21/m49 的 16 分休止、m21/m50 合并回退归 P3a；END_TOL 窗口窄（[2,2] 型裁剪对未覆盖，按回退条件再标定）。详见 `out/analysis/structural-scoring/P2-EVAL.md`。

> **2026-11-08 打上花火页 1 节奏修复（计划 `2026-11-08-aiaomr-v3-hanabi-page1-rhythm`，N1–N4）**：根因是 R-16 梁层判据把「附点八分+16 分」的**短第二梁**（实测宽/厚 1.91）按全局 `BEAM_MIN_ASPECT_RATIO=2.0` 拒掉，16 分读成八分 → 几何 overfilled → 模型复核更差。修复：`beam_detect.py::hook_beams` 两遍法窄例外（邻同一符干既有主梁、宽 ≤1.25 格、宽/厚 ≥1.50、厚度在梁厚带、白缝 ≤0.30 格、斜率 ≤0.30；孤立短块仍拒），**全局 2.0 不动**；新常量登 `docs/detectors.md` R-16，含**正向非留出样本 0（门户页仅 2 处，按页留出不算）**与回退条件。结果：打上花火页1 离线 **IR=51、printed 1..51、A7/A9=0、read geometry calls=0 suspicious=0、audit barErrors=0、bars 51/51、alignment 51/51、string_fret/pitch 88/88**（修前 86/88、49/51、audit bar=2）；**真实 key** 同样全绿、仅 1 次 skeleton 调用、**cny 0.0004 / cnyActual 0.0009**（修前 0.0057/0.0116）、confidence 0.82、needsReview=false，仅 A8×18 字形 warning（不阻断）。四曲 **16/16 sha 全等**、画廊 5 页零变化、全量 **1404 passed / 5 skipped / 1 xfailed**、code_health 0。**未改 AD-09**（几何修好后无需介入）；"machine rebuild 允许静默 tie 差额"列为后续项；页 2/3 与 class-5 视频不在本计划。


> **2026-11-10 第九批（结构简化：合并 3 个模块）**：按 [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) §11 执行。`score/integrate_facts.py`（118 行）收回 `score/integrate.py`（29→138）；`score/tab/facts_scan.py`（201 行）收回 `score/tab/facts.py`（33→230，`facts_cache.py` 223→221，`test_facts_memo` 仅改 1 行 import）；`cli/crops.py` 的 `header_crop` 并入 `cli/stage_input.py`（231→265）并删 `crops.py`。旧导入名/re-export 全保留，spec §1.5 与结构行同步；全量 `pytest -q` **604 passed / 31 skipped**（2:21），ruff 0、code_health 0、detectors 一致、无新增 import 环。**保留决定**：caps 6 个未消费字段（spec §2.3.2 契约）、2 处 `del system`（统一检测器签名兼容缝）、`-v/--quiet`（spec §7.1）不删，理由见审计 §11。
>
> **2026-11-10 第八批（激进测试瘦身，用户要求）**：按 [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) §10 执行。测试函数 903→**358**（−60.4%）、assert 2528→**1171**（−53.7%）、测试行 20727→**12006**、收集 1318→**635**（−51.8%）、测试文件 121→117；每个 CV 检测器只留“真图 golden / 1 正例 + 1 负例 / 常量锁表”，保留门（错误码/预算/幂等-resume/原子写/run.finished/schema 严格/AI 边界/A1–A5/分层元测试/corpus golden）全部在位；整文件删 3 个 dev-only 审核工具测试与删空的 test_preprofile.py。门禁：全量 `pytest -q` **604 passed / 31 skipped**（2:24）；ruff 0；code_health 0；detectors 一致；scores.py check 0。明确接受覆盖率下降，争议删除可从 git 恢复。
>
> **2026-11-10 第七批（测试瘦身 / 死代码 / 乐谱工具 / AGENTS）**：按 [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) §9 执行。测试：函数 1096→903（−17.6%）、assert 3063→2504（−18.2%）、测试行 23384→20727、收集 1556→1318；删实现细节/不可达输入/被 replay/golden 覆盖的重复单测与隐含断言，合并 `test_head_templates`/`test_audit_precheck`、删 `test_bench_songs.py`；源码删 `apply_ts_inference`/`apply_header`（生产零调用）、`assemble(alarms)`、`geometry_strings(string_count)`；新增 `tools/scores.py`（dump/audit/truth/gallery/degrade/glyphs/check + `--list/--dry-run`）与 `tools/samples.py` 静态样例核对、12 个工具单测；`AGENTS.md` 补工具节、ruff、简单>复杂、测试价值规则，并把多 agent 写作用域改为“以任务板 write_scopes 为准”。门禁：全量 `pytest -q` **1285 passed / 33 skipped**（2:22）；`ruff check src tests` 0；`code_health` 0；detectors 一致。
>
> **2026-11-10 第六批（质量审计收官：S-10/S-11/S-15/T-08/T-13）**：按 [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) §8 执行。S-10：骨架常量抽到 `score/locate/skeleton_const.py`，`skeleton.py` 400→129 行纯 facade，`skeleton_printed.py` 删除 12 个函数的 `const` 形参，detectors 9 处锚点迁到新文件；S-11：kernel 新增 `staff_deg()` 与 `System.deg` 派生属性，替换 16 处"格距=(y1-y0)/4"散落公式（`max(1.0,…)` 等语义保留）；S-15：dev extra 加 `ruff==0.17.4`（MIT，dev-only，不 import/不进 CLI），`[tool.ruff]` 规则 E4/E7/E9/F/I/UP/B/SIM（ignore B905，14 个 facade 模块豁免 F401，`tools/`/`scripts/` 暂不纳入），`tests/test_lint.py` 守卫，spec §1.4/§1.5 与 AGENTS 登记；T-08：replay fixture 布局与 corpus beam/dot 真图门各合并为 parametrize，其余 6 组留理由；T-13：7 个 `_reference_*` 中 6 个有 golden 覆盖连同等价测试删除（约 −242 行、−10 例），heads 的保留并标替换计划。门禁：全量 `pytest -q` **1521 passed / 35 skipped**（2:39）；`code_health` 0；`check_detector_docs` 一致；`ruff check src tests` 0；无新增 import 环。
>
> **2026-11-10 第五批（质量审计收尾：裁片调用骨架 / 测试 sleep 与假件 / 未用参数）**：按 [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) §7 执行。P1-c：`test_cli.py` 剩余 2 处 `time.sleep` 改 `Barrier`/`Event`（确定性并发断言），`test_preprocess.py` 手写 `_Reporter` 换共享 `make_ctx`/`FakeReporter`，8 个 `tests/score` 文件 IR 构造换 `tests/fixtures/ir.py` 工厂，route/correction 的 cache/force/retry/provider-error 四对重复用例抽 `tests/fixtures/text_call.py` 共享断言（T-02）；P2-c：新建 `measure/vision_retry.py`（require_crop/load_crop_image/call_with_schema_retry），`read.py` 211→189、`rhythm_review.py` 218→205，错误码/usage/重试语义与历史差异原样；P2-d：删 5 个未用参数（`build_suffix` 的 cfg、`pair_systems` 的 page_width、`_suspicion_reasons` 的 blocks、`_fill_initial` 的 cfg、`drop_slide_marks` 的 spacing）并同步调用方/测试。门禁：全量 `pytest -q` **1534 passed / 35 skipped**（2:33）；`code_health` 0；`check_detector_docs` 一致；无新增 import 环。留第 6 批：S-10/S-11/S-15、T-13。
>
> **2026-11-10 第四批（质量审计修复：P0 原子写 / P1 测试清理 / P2 源码整洁）**：按 [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) 第 6 节执行。P0：`cli/stage_read.py` 的 measures 缓存改 `write_json` 原子写、读侧损坏/OSError 当 cache miss（`--resume` 不再因半截 JSON 崩），新增 `tests/test_measures_cache.py` 2 例；P1：新增 `tests/fixtures/{fakes,ir,tab}.py` 与 `pages.staff_page/staff_system`、`conftest.fake_reporter/make_ctx/patch_cached`，9 个文件的假 Reporter/假 Ctx 与 locate/staff/tab 15+ 文件的 `_page/_system` 复制件换共享工厂（约 −252 行），删恒真断言/重复 prompt 用例/重复常量锁/调试 print，4 处 `time.sleep` 改 Barrier/Event，域错误 raises 补 `code` 断言，5 组样板合并 parametrize；P2：`TextCallError` 公共基类（Correction/RouteError 各删 13 行重复构造）、死赋值/未用解包约 10 处、删未用 `import json`、`_coerce` 身份比较改 `==`、类别 5 收口 `CLASS5`、缓存读 catch `OSError`、numpy `.size`/`enumerate` 若干。门禁：全量 `pytest -q` **1534 passed / 35 skipped**（2:43，原 3:26）；`code_health` 0；`check_detector_docs` 一致；无新增 import 环。
>
> **2026-11-10 代码审查 P0 清理（报告 `docs/code-review-2026-11-10.md`）**：按审查报告先修契约与死代码。① **事件契约**：`run.finished` 补 `gp5`/`seconds`/`artifacts[]`，失败路径补 `block{stage,error,reason,location,suggestions[]}`，中断状态改用规范值 `aborted`（human 渲染恢复"✓ 产物 / ✗ 阻断于阶段"）；② **红线**：并发上限统一 `min(配置值, provider.caps.max_concurrency)`（`measure/read.py::concurrency_limit`，read / rhythm_review / skeleton 共用）；③ **计费**：schema 重试失败时把已发生 usage 累加回 `MeasureResult.usage`，已付费调用不再漏账；④ **提示词**：correction 输出形状与字段数文案修正（升 `correction-3`，spec §2.12/§4.2、AGENTS、detectors 同步），structure 计数上限收窄到 1–64（升 `p1`）；⑤ **死代码**：删掉盲读旧链（`cli/reread.py` 约 230 行）、`keysig_crop`、`load_cached_route`、`collect_reads` 空壳、`_note_missing/_same_rhythm`、`writer._ticks`、`_GeometryJob`/`_fragment_skew_deg` 兼容壳；`_UI_DARK_ROW_RATIO`/`ONSET_CLUSTER_DX_DEG`/`_FIELDS` 与 `docs/detectors.md` 对齐（深色条判据改为"整行灰度均值 < 70"）；⑥ **测试**：corpus 四曲基线缺产物时 skip，不再 FileNotFoundError。门禁：`code_health` 0 违规、`check_detector_docs` 一致、`pytest -m "not slow"` 全绿。

> **2026-11-10 第二批（重复实现合并 + 阶段名收敛）**：按审查报告第 2 批。① `_uniform_spacing` 抽到 `score/locate/preprocess.py::uniform_spacing`（五线谱/TAB 共用，两边只传线数与容差）；② `_infer_deg`/`_measure_of` 抽到新模块 `score/staff/grid.py`（`read.py`/`rhythm.py` 共用同一网格口径）；③ `_isolated_ratio` 收进 `score/preprofile.py::isolated_ratio`，`score/route.py` 复用（删本地副本）；④ TAB 带几何抽到 `score/locate/tab/digit_scan.py::band_geometry`，`slides.py` 复用并删掉自己的 `_BAND_PAD_DEG`（`docs/detectors.md` 相应行同步）；⑤ 500 字重试截断与重试分隔句收进 `measure/schema.py::MAX_REPAIR_CHARS`/`REPAIR_SUFFIX`（read/correction/route/structure/rhythm_review 共用）；⑥ `rhythm-geometry.json`/`preprocess.json` 文件名收进 `cli/helpers.py`（stage_read/stage_verify/reread/preprocess 共用）；⑦ 阶段名收敛：`events/model.py::STAGES` 改为实际发出值（input/preprocess/locate/route/skeleton/read/verify/reread/assemble/write/audit/run），spec §8.2/§10.3 同步，新增"CLI `--until` 阶段 ⊆ 事件 `stage`"断言；⑧ `score/route.py` 的 `preprofile` 转出面精简到仍被契约需要的名字（`PreProfile`/`measure_preprofile`/`plan_preprocess`/`PREPROCESS_VERSION` 与两个 opId），删 8 个无消费方的 import；`measure/structure.py` 未用 `Config`、`tests/test_cli.py` 未用 numpy 一并清掉。门禁：`code_health` 0、`check_detector_docs` 一致、`pytest -m "not slow"` 全绿。

> **2026-11-10 第三批（并行收口：文本调用骨架 / 事件落点 / 路由约束 / RunContext / 400 行拆分 / 注释对齐）**：6 个并行 agent 按写作用域完成。① **L2 文本调用骨架**：`measure/{route,correction}.py` 的缓存信封 + 重试 ≤1 + usage 累积抽到 `measure/text_call.py`（缓存 JSON 逐字节不变，`correction.py` 230→193、`route.py`→252）；② **事件落点合一**：`Reporter` 复用 `events.open_sink`/`TeeStream`/`resolve_format`，删掉 `cli/reporter.py` 的 `_Tee` 与第二套格式判定；③ **路由约束执行**：`OpSpec.requires/fallback` 真正生效（缺前置按注册表补齐、`read.model_all` 按 fallback 回落、pre-locate op 非法；补全/回退进 reasons/warnings，fallback 时 confidence 0.5）；④ **RunContext 收口**：删只写字段 `budget`/`tab`/`total_measures`、删无用动态写 `preprofile`/`class5_profile`/`numbering_conflicts`/`class5_merge_info`，把跨阶段动态属性登记为带默认值字段；`--format auto` 只在 `events.resolve_format` 一处解析；⑤ **400 行拆分收口**：`score/integrate.py`→facade 24 行（`integrate_facts.py`/`integrate_apply.py`）、`score/tab/facts.py`→facade 28 行（`facts_scan.py`/`facts_cache.py`）、`score/locate/skeleton.py`→161 行（`skeleton_printed.py`/`skeleton_templates.py`）、`score/locate/staff/numbers.py`→135 行（`numbers_chain.py`）、`cli/stage_read.py`→273 行（`geometry_evidence.py`）、`measure/crop_plan.py`→347 行（`crop_render.py`）；所有旧名字经 facade re-export，`_UPPER` 常量以字面量留在原文件（detectors 守卫不变）；⑥ **注释对齐**：rests/flags/head_templates/dots/glyphs 的阈值与返回值注释按实际常量/签名修正，`rhythm_review.py` 抹白起点注释、skeleton 模板生成路径注释（`out/tmp/t0/gen_templates.py`）修正。门禁：`code_health` 0、`check_detector_docs` 一致、全量 pytest 见下一条。

## 1. 一句话与边界

把电脑导出的贝斯谱图片（五线谱 + 4/5 弦 TAB）认成 Guitar Pro 5 文件（`.gp5`）。
当前只做第 3 类输入（清晰导出图/截图），不做手机照片、视频、长条谱；不引入
homr/oemer/Audiveris、不引入 litellm 之类中间层；模型只用 DeepSeek V4.1-Flash。
GPU 只用于纯几何 CV 加速：默认开启、无 GPU 静默回落 CPU（spec §1.3/§1.8，2026-11-09 用户定）；
**当前尚未接线**，现网行为仍全程 CPU，实施计划见 `docs/superpowers/plans/2026-11-09-aiaomr-v3-gpu-accel.md`。

核心分工（多轮讨论后定的）：

- **几何**：定位（系统、小节网格、TAB 带、裁片坐标）+ 逐拍节奏证据（R-15..R-21，RD-14 主判据的时值来源）
  + 五线谱音高证据（R-12/R-13，已实测、**仍未接线**）；旧的符号识别层已废弃，见 `legacy/`；
- **骨架层**：谱号/调号/拍号/调弦/速度/曲名这些全局事实，**先读好**，绝不进读小节的窗口；
- **模型**：读全局事实与**可疑小节复核**；TAB 弦号/品数由几何定（R-14/RD-13），逐拍时值主来源是几何节奏（RD-14）；
- **程序**：音高由调弦+品数算，不变量验算，报警不阻断。

## 2. 现在能跑什么、不能跑什么

| 能力 | 状态 | 证据 |
|---|---|---|
| 图片登记、定位（系统/小节网格） | 能 | `locate` 阶段；打上花火 4 页 15 个系统 79 小节 |
| 骨架读取（拍号/调号/调弦/速度/曲名） | 能（模型） | `skeleton` 阶段；打上花火调号读成 B major |
| 读小节（几何主判据；模型只复核可疑小节） | 能 | NIGHT DANCER 全曲：逐音弦+品 352/352、时值自洽 102/102；ND 上可疑 0、读小节模型调用 0 次；打上花火走 model 模式 78 小节 |
| 验算（A1–A5、A4b、A8/A8b、R-20 对账） | 能 | `verify` 阶段，报警不阻断 |
| 装配 + 写 `.gp5` + 往返核对 | 能 | NIGHT DANCER 写出 `.gp5`（6760 B）且 roundtrip OK；打上花火 model 模式 78 小节也写出且 roundtrip OK（与 corpus 真值编配不同，不计分） |
| 读五线谱**音高**（几何，R-12/R-13） | 能（只验过 1 页） | NIGHT DANCER p1：51/51 音、15/15 盒、0 误检、0 abstain；临时记号已识别。**已接线（2026-11-06）**：verify 只对 A2 报警小节的系统跑几何音高，把"五线谱发声音高集合"与"调弦+品数反推集合"比较，结果写 `judgements.staffPitch`（只读证据：不写 IR、不发报警、不阻断，CV 异常只记 `error`）。多页样本扩验前不得用它采纳或消警 | `docs/staff-pitch.md`、`src/aiaomr/score/verify/pitch_evidence.py` |
| 读五线谱**时值/节奏**（几何，R-15..R-19 / SP-09..SP-13） | p1 门全对；独立对账口径全曲 50/76 | 标定段：逐拍 73/73 全对、13/13 盒 complete、abstain 0；分部件 51/51 × 4 + 22/22。**全曲实测（2026-10-26 重测，当前代码 + 当前 `locate` 产出的 pageset）**：76 个可比显示小节里 **50 个（65.8%）** 同时满足 status=ok、拍和相符、音数=真值音数；分页 p1 16/18、p2 18/24、p3 13/23、p4 3/11。之前记的 30/76（39.5%）是 2026-10-24 拿**过期 pageset**（headerX1=336）测的，已作废；30→48 的差主要来自 `find_header_x1` 修复（+15 节，全在系统首盒），48→50 来自 2026-10-26 删掉 R-16 厚度分层后的 bar40/41/42 修复（+3，m58 回退 −1）。**已接线**（AD-09 第二意见 / RD-14 逐拍时值主来源）；接线后的整链指标（ND 时值自洽 102/102）见 §2 读小节行。 | `docs/staff-rhythm.md`、`out/review/staff-coverage-diagnosis.md`、`out/tmp/staff_rhythm_coverage_after_delete.json` |
| TAB 子集盲读复读、几何读数缓存、预算闸 | 能 | `reread.*`/`read.duplicates` 事件（AD-01 子集）；`rhythm-geometry.json` 缓存（按输入 SHA + 版面指纹）；`E_BUDGET_EXCEEDED` 预算闸 |
| 非 TAB 报警的复读/终裁、A6/A7/A9–A12、eval 语料门 | **未做** | 见 P2 计划 |

## 3. 端到端流程与产物

八个阶段（`--until` 可停在任意一个）：`input → locate → skeleton → read → verify → assemble → write → audit`。

| 阶段 | 输入 | 产物（`out/<song>/`） | 联网 |
|---|---|---|---|
| input | 图片路径/目录 | `input.json` | 否 |
| locate | 图片 | `pageset.json` | 否 |
| skeleton | 首页头部裁片 + 调号窄图 | `skeleton.json` | 是 |
| read | 系统裁片 | `measures/*.json`、`calls/*.json` | 是 |
| verify | 小节读数 + 骨架 | `judgements.json` | 否 |
| assemble | 读数 + 骨架 + 报警 | `ir.json`（内存，完整跑到 audit 才落盘） | 否 |
| write | IR | `<song>.gp5` | 否 |
| audit | `.gp5` | 事件 `audit.result` + `build/report.json` | 否（走 alphaTab） |

控制台契约：stdout 只放 NDJSON 事件，stderr 放日志；`run.finished` 恰好一次；退出码 0/1/2/3/130。
主要事件见 `docs/spec-v3.md` §10.4。

## 4. 代码结构

依赖四层：`kernel`（纯数据）← `providers`(L1) ← `measure`(L2) ← `score`(L3) ← `writers`(L4)，`eval`/`cli` 在最上面；
由 `tests/test_layers.py` 用 AST 扫描强制（LAY-01..08 + HTTP 收口；LAY-07 厂商字面量已落地）。

| 包/模块 | 行数（约） | 职责 |
|---|---|---|
| `kernel/` | 852 | IR、契约、错误码、配置（含 `SCHEMA_VERSION` 与阈值加载） |
| `providers/` | 508 | DeepSeek 接入（唯一发 HTTP 的目录）、stub 回放、`DEFAULT_PROVIDER` |
| `measure/` | 2297 | 裁片规划（1.6 MP；清单读写在 `crop_manifest.py`、像素渲染在 `crop_render.py`）、全局事实与小节的模型访问（文本调用骨架 `text_call.py`）、多小节休止 contact sheet（`structure.py`）、小节 schema；`convert.py`/`align.py` 放纯数据转换，`read.py` 只留编排，`rhythm_review.py` 节奏复审（实验，AD-06..08），`prompt_registry.py` 管 prompt 版本 |
| `score/locate/` | 8204 | 纯 CV，按带拆开：`staff/`（26 文件）五线组 + 符头/临时记号/符干/横梁/符尾/附点/休止/连音线字形/印刷号（R-12..R-21）、`tab/`（9 文件）TAB 线组/小节线/反复记号/数字扫描/斜线检测；`system.py` 唯一配对处，`skeleton.py` 是印刷号/计数/拍号调号模板定位 facade（实现拆 `skeleton_printed.py`/`skeleton_templates.py`）。长文件一律「facade 保留旧名字 + 实现拆同目录模块」，§5.2 的 `模块.py::常量名` 引用仍成立 |
| `score/staff/` | 990 | 五线谱音高 + 逐拍节奏证据（R-12/R-13、R-15..R-21、SP-01..SP-13）：`pitch.py` 线→书写音高→发声音高、`read.py` 小节归属/调号/临时记号应用、`grid.py` 谱线→deg/小节半开区间（read/rhythm 共用）、`duration.py` 符号类别→时值名、`rhythm.py` 音符级/逐拍组装。节奏证据已接线（AD-09/RD-14/R-21），音高证据仍未接线 |
| `score/geometry_measures.py` | 346 | 几何主判据：逐拍节奏 + TAB 机器读 → `MeasureRead`（RD-14/RD-15） |
| `score/rhythm_second_opinion.py` | 367 | A1 节奏第二意见与几何读数缓存编排（AD-09） |
| `score/skeleton/` | 234 | 骨架策略（分级、兜底、变化事件；模型访问在 L2） |
| `score/verify/` | 934 | 不变量 A1–A5、A4b、A8/A8b + TAB onset 对账（R-20）；`digit_check.py` 放字形对账 |
| `score/assemble/` | 185 | 多小节休止展开、小节号链、IR 组装 |
| `score/tab/` | 875 | TAB 字形事实与机器值覆盖（`read.py` 是 facade；`facts.py` 放扫描/坐标/事实实现，`facts_cache.py` 放分类/缓存，`apply.py` 放机器值覆盖） |
| `writers/` | 449 | GP5 validate/build/往返核对、alphaTab 审计 |
| `eval/` | 200 | 打分器与真值校验（尚未接 CLI） |
| `cli/` + `events/` + `__main__.py` | 1945 | 编排（`run.py` + `stage_*.py` 分阶段，`bridges`/`reread`/`geometry_cache`/`budget` 辅助）、事件流（`model`/`emitter`/`render` 分模块）、人读渲染 |

行数是 2026-10-27 工作树的物理行（含空行，与 `tools/code_health.py` 同口径；并行改动中会小幅浮动）。

代码预算（源文件 ≤400 行、单函数 ≤100 行、注释+docstring ≤非空行 25%、源码不许跨模块
import 私有名）由 `tools/code_health.py` 口径、`tests/test_code_budget.py` 机械强制；
规格 §5.2 的 `模块.py::名字` 引用由 `tests/test_spec_refs.py` 强制。

旧的几何读谱层（原 `src/aiaomr/score/staff/`，13 个文件约 1776 行）已移入 `legacy/geometry/`，
其文件清单与职责见 `legacy/geometry/spec-staff.md` §12。那套判据**没有**复活：现在源码树里的
`score/locate/staff/` + `score/staff/` 是 2026-10-23 起重写的**窄版符号证据**（R-12..R-21、SP-01..SP-13）：
节奏证据已接线（AD-09 第二意见、RD-14 逐拍时值主来源、R-21 连音线）；音高证据仍只作独立对账
（不写 IR、不进报警；src 无调用方，测试与 `tools/review/` 消费）。

## 5. 规范与文档地图

| 文档 | 定位 | 状态 |
|---|---|---|
| `AGENTS.md` | 仓库规矩（红线、分层、写作用域、测试要求） | 有效 |
| `docs/spec-v3.md` | **规范，唯一权威**：接口、错误码、参数表、事件、失败语义 | 与代码同步；staff 章节（R-12..R-19、SP-01..SP-13）已恢复并登记 |
| `legacy/geometry/spec-staff.md`（429 行） | **已废弃**的读五线谱配套规范，随代码一起存档 | 只作历史参考 |
| `docs/plan-v3.md`（557 行） | 方案与取舍（为什么这么设计、放弃了什么） | 有效 |
| `docs/superpowers/plans/` | 8 个计划（控制台版 P0+P1、P2、读谱小计划、五线谱节奏、几何节奏小计划，以及 2026-10-27 的三批性能计划）；状态表见 `docs/superpowers/plans/README.md` | 勾选框历史状态，进度看 git log |
| `docs/staff-pitch.md` | 五线谱音高层实测（R-12/R-13、SP-01..SP-08） | 已实测；音高仍未接线 |
| `docs/staff-rhythm.md` | 五线谱小节内节奏层实测（R-15..R-19、SP-09..SP-13） | 已实测；节奏证据已按 AD-09/RD-14 接线 |
| `docs/p0-results.md` | P0 实测：1.6 MP、thinking 关、单系统整图 | 已冻结 |
| `docs/p1-report.md` | P1 验收：0/4 通过、卡在哪、成本 | 已冻结 |
| `docs/plan-measure-score.md` | **设计稿**：小节打分 → 直接通过/AI 复审/判错 三档 | 未实现 |
| `README.md` | 给使用者的入口文档 | 已按 2026-10-27 当前状态更新 |

## 6. 关键设计决策（审核重点）

| 决策 | 理由 | 代价 |
|---|---|---|
| 几何定坐标、模型定符号、TAB 定音、记谱定时、程序验算、模型终裁 | 分工清晰，各自可测 | 几何需要全部符号判据，目前是瓶颈 |
| 谱号/调号/拍号由骨架层先读、**绝不进读小节窗口** | 全局事实与局部内容分离 | 第一个小节的窗口要按 `headerX1` 截断 |
| **模型调用点只在 L2**：骨架的视觉读取也走 `measure/global_facts.py`，L3 只消费 `HeaderFacts`/`KeyFacts` | 换模型/改 prompt 不动 L3；LAY-04 可静态检查 | 骨架的 I/O 与策略分成两层，多一个模块 |
| 三条铁律：不用横向间距推时值/onset；拍格只作否决；判不准就 abstain | 防“猜” | 真页面大量 abstain |
| 报警不阻断；低分小节标 unknown 继续跑完、报告统一列出 | 不让一个小节毁掉整首（已定，2026-10-19） | 报告会变长，需按分数排序 |
| 像素阈值全部以 deg 为单位、进参数表 | 换分辨率不崩 | 2026-10-19 清理后参数只剩 11 个；固定值写死成代码常量（见 §7 与 `docs/threshold-audit.md` §12） |
| 真值以“谱面那份”为准：`打上花火` 用 GPX 重转的 `.gp5` | 同目录那份 `.gp5` 是另一份转写，107 小节有 10 小节不同 | 旧 `out/p1/*/truth.json` 已过期 |
| **真值同一性核对（2026-11-08）**：`打上花火/truth.gp` 是 GPX（zip，`Content/score.gpif`），与 `打上花火/打上花火.gp` 同 SHA（F693…）；`corpus/truth/打上花火.gp5` 与 `truth.gp` **107 小节逐小节音符/拍数/tick 完全一致（0 差异）**，即评测用的 corpus 真值就是这份 truth 的等价转换；同目录 `打上花火.gp5`/`read/t/tab.gp5` 是另一份转写（306 vs 305 音，m19/20/26/30/32 等不同） | alphaTab dump：`node out/tmp/dump_score.mjs ...`；对比脚本输出 `out/tmp/truth_compare.json`（0 差异） | 2026-11-08 复分析；第一页全真成立（clean page1 51/51 小节、88/88 音对；视频帧预览页1 仅 43/51、78/88） |
| 写法：先写失败测试、按规范编号实现、一处判据一个文件 | 可回溯 | 单元测试多，真页面门缺失 |

## 7. 参数与阈值

2026-10-19 清理后只剩 4 组 11 个键：`provider`（`name` 来自 `--provider`，另有
`max_concurrency`、`thinking`、`max_tokens_rule`）、`crop`（`target_mp_min`、`target_mp_max`、
`max_measures_per_call`）、`budget`（`cny_per_8measures`）、`skeleton`（`default_tempo`、
`default_key`、`title_from_filename`）。参数只保留真正驱动行为的键，删掉的 19 个键见
`docs/threshold-audit.md` §12。

固定值写死成代码常量：裁片外拓（RD-11 的 2/1 格，`measure/crop_plan.py`）、谱线/配对阈值
（`score/locate/preprocess.py`、`staff/lines.py`、`tab/lines.py`、`system.py`）、
五线谱符头/临时记号的模板与校验常量（`score/locate/staff/heads.py`、`accidentals.py`，
已在 spec §5.2 登记）、反复记号与 TAB 数字/斜线判据（`score/locate/tab/`）、GP5 编码
（`writers/gp5/writer.py`）、记账精度（`kernel/config.py` 的 `_MONEY_QUANT`）、
模型名与重试策略（`providers/<name>/caps.py`）。
原来 `[staff]` 的 40 个几何阈值已随读谱层一起删除；“参数卫生”的教训留在 `legacy/` 供参考。

## 8. 测试现状

- 全量 **978 个用例**（2026-10-27 P0c 收口，空载机 **155.4s**）：**973 passed / 4 skipped / 1 xfailed，0 failed**。
  快测 `pytest -q -m "not slow"` **25.3s**（真图/语料验收用例标了 `slow`，见 README「跑测试」）。
  `out/` 不可写时依赖运行产物的 18 个用例会 skip；跳过项还包括需要 `ALPHATAB_PATH` 的审计用例与需要真值现导的交叉复核，
  以可写环境为准。
- 覆盖：kernel 契约/配置、providers 客户端、measure schema、locate 系统/小节、GP5 写出与往返、
  eval 校验、CLI 端到端（stub 回放）、**五线谱音高（符头/临时记号/调号/abstain，含真图 fixtures）**、
  **五线谱小节内节奏（符干/横梁/符尾/附点/休止 + 逐拍时值 + 里程碑 A/B 真图门）**。
  旧几何读谱**时值/节奏**层的测试仍在 `legacy/geometry/tests/`，不参与全量测试。
- **缺口**：真页面 golden 门目前只有五线谱的两块证据（音高、节奏；都只覆盖 NIGHT DANCER p1）；端到端（模型读数）仍没有真页面 golden 门。

## 9. 真页面实测（几何层废弃前的最后一次实测，对照 GPX 真值，留存作证据）

| 小节 | 真值 | 几何结果 | 结论 |
|---|---|---|---|
| m16（整小节休止） | 全休止 | 7 个假音符 | 休止条覆盖不到阈值，未识别 |
| m17 | half, eighth, dotted-quarter | half, eighth, dotted-quarter | **正确（ok）** |
| m18 | half, eighth, dotted-quarter | half, **16th**, dotted-quarter | 横梁多算一层；一根 166.5 的假符干 |
| m19 | half, 4×eighth | half, **5×eighth** | 多一个拍 |
| m20 | quarter, eighth, eighth, quarter | 4 个十六分 | 横梁层数与附点误判 |
| m21 | half, eighth, dotted-quarter | half, eighth, dotted-quarter | **正确（ok）** |
| m22 | half, eighth, dotted-quarter | half, **16th**, dotted-quarter | 同 m18 |

即 **2/7 逐拍正确、全部 `ok` 的小节只有这 2 个**；其余 5 个 abstain（AR-03/AR-04/AR-05）。

## 9.1 NIGHT DANCER 的 TAB 实测（2026-10-19，80 次真实调用，花费 0.1682 元）

- 覆盖：4 页共 81 个显示小节，对齐到真值 102 个小节（差额是多小节休止条展开），
  非空小节逐小节比对 72 个；5 个显示小节整小节读不出（`unreadable`）。
- **只比品数（不管弦号）：66/72 = 91.7% 的小节完全一致。**
- **弦号 + 品数一起看：26/72 = 36.1% 完全一致。**
- 典型错法（第 1 页第 1 系统第 2 小节）：谱面品数是 8/6/6/5/5/3，真值弦号是
  (4,8)(2,6)(2,6)(2,5)(2,5)(1,3)，模型读成 (2,8)(1,6)(2,6)(2,5)(2,5)(3,3)——
  **品数全对，弦号错位**。另外 5 个多小节休止条没有报 `multiRest`，对齐时要靠序列对齐兜底。
- 结论：现在不能保证"所有小节几弦几品全对"。下一步应把弦号从"模型猜"改成"程序定"：
  让模型报每个品数数字的纵向位置，程序按 TAB 弦线坐标把位置映射成弦号（这属于定位层的
  最小几何，不是被废弃的符号识别）。2026-10-19 已把这条几何实现成
  `score/locate/tab/digits.py` 的扫描法（不抹弦线、只用线的位置定弦）；2026-10 已接线（RD-13：
  CLI 把逐小节数字块的线位置挂进 hints，弦号由几何定）。
- 回归测试：`tests/corpus/test_night_dancer_tab.py`（品数门 90%，弦+品目标 100% 记为 xfail）
  与 `tests/tools/test_compare_tab.py`（对齐算法单测）。

## 9.2 五线谱音高实测（2026-10-23，零模型调用）

- 样本：NIGHT DANCER 第 1 页系统 1-5（`tests/fixtures/staff/`），真值 `corpus/truth/NIGHT DANCER.gp5`
  经 `tools/dump.mjs` 导出；覆盖真值 1-26 小节、15 个盒、51 个发声音符。
- **结果：召回 51/51、盒全对 15/15、纯休止盒 0/2、误检 0、abstain 0。** 其中 1 个音靠临时记号
  识别（m13 的 G♭2 → 发声音高 30）；其余 50 音与"不识别临时记号"的上一版逐音一致。
- 方法：符头用解析椭圆模板滑动 NCC（`heads.py`），线/间网格 + 形状校验；临时记号用解析几何
  模板 + 掩码 NCC + 竖笔结构校验（`accidentals.py`），认不准给 `unknown` 并 abstain。
- 真图字形分类混淆表（18 个真图样本，来源 NIGHT DANCER / Клетка / 六兆年）：
  flat 8/8、sharp 5/5、natural 2/2、other（滑音斜线/印刷数字/认不出的块）3/3 判 `unknown`，零错分。
- 缺口（与主路径的差距）：只验 1 页；加线穿过临时记号、同小节延续、连音弧/附点等负样本、双重升降号、
  手机照片均未验；单系统 `read_system` 约 2.3–2.5 s（模板扫描），未加速；**仍未接线**（SP-07：src 无调用方，测试与 `tools/review/` 消费）。
- 复现：`pytest tests/corpus/test_staff_pitch.py -v`（带 `AIAOMR_STAFF_TRUTH`）与
  `tools/review/check_staff_pitch.py --json --baseline ...`；报告见 [`staff-pitch.md`](staff-pitch.md)。

## 9.3 NIGHT DANCER 弦+品验收（2026-10-23，1 小节/裁片 + 几何自检重读）

- 配置：`crop.max_measures_per_call = 1`（2026-10-23 默认由 8 改 1）。
- A 段（真实重跑）：76 次读小节 + 6 次骨架/结构，**¥0.0938 谷价**（缓存命中偏高；冷缓存折算约 ¥0.18，未重测）、32.6 s、0 错误 0 重试。
- B 段（几何自检 + 盲读重读）：几何数字块数 vs 模型音数标出 10 个可疑小节（精确率 10/10、召回 10/13，漏的 3 个是"音数对、内容错"），重读 10 次 **¥0.012**、救回 8 个。两段合计 92 次调用、**¥0.1058**。

| 口径 | 旧（2 小节/裁片，10-19 口径） | 新 A 段 | A+B（覆盖可疑小节后） |
|---|---|---|---|
| 逐小节弦+品 | 53/73 = 72.6% | 62/74 = 83.8% | **70/75 = 93.3%** |
| 逐小节只比品数 | 55/73 = 75.3% | 64/74 = 86.5% | 72/75 = 96.0% |
| 逐音（352）弦 / 弦+品 | 258、250 | 295、286 | **339 = 96.3%、330 = 93.8%** |
| 音符数不一致的小节 | 19/75 | 10/75 | **2/75** |

- 剩余 5 个硬骨头：b2（最左数字贴小节线被裁切，6 读成 3）、b36（相邻 5/7 顺序读反）、b72（跨小节括号连音 `(3)` 丢掉又末尾多读）、b74（`(6)` 重读仍漏一个 6）、b76（6 个数字只读出 3–4 个，模型成片漏读）。
- 未验证：预算闸没有在真实超支区间被压到（只验证了分母函数值）；重读覆盖只在离线 `measures` 目录，没回灌 CLI/verify/assemble/write；自检抓不到"音数对、内容错"（3/13）。

## 9.4 字形模板与 A8/A8b（2026-10-23 晚，零模型调用）

- 模块：`score/locate/tab/glyph_svg.py`（仓库内 SVG 字形资产→模板，不用 TTF/系统字体）、`score/locate/tab/glyphs.py`（切分/归一化/自举库/模板先验）、`score/tab/read.py`（中间流程：裁片+读数→字形标签/A8 事实）、`score/verify/digit_check.py`（A8 标签对账、A8b 漏读对账）。
- 字形资产（`assets/glyphs/`，spec §5.2 已登记）：标签来自**真值逐位对齐**的干净字形（ND-v2 + 六兆年，1166 个），不是模型 digit；`0`–`9`、`X`、括号都有 SVG；X 取自六兆年 m12/m45 的真实闷音字形，括号 32 个来自真实 tied 块（左右按重心分）。**只有一套模板**：GP 导出的谱面（NIGHT DANCER、六兆年、Клетка）共用同一刻印字体，不做字体判定。
- 分类参数（spec §5.2）：画布 16×24、σ=0.8、kNN k=5、每类 ≥3、accept score 0.80/margin 0.02、medoid 清理 0.55；标签 `0`–`9` + 闷音 `X`（X 与数字同一条链，只是不是品数；五线谱闷音符头暂不处理）。`add_priors()` 给每类加 3 个笔画粗细变体（阈值 0.30/0.50/0.70），X 这类原本没有样本的类才能达到"每类 ≥3"并参与投票。
- 真实数据实测（`tools/review/check_glyphs.py`）：
  - ND-v2：329 个字形样本；LOO raw **0.918**、strict **0.903**；A8 24 条、A8b 9 条；对真值 **A8/A8b 误报 0**，合并覆盖全部 12 个"读错"小节（m71 是模型假弃读，见下）。
  - 六兆年：860 个字形样本；LOO strict **0.997** / raw **0.995**；A8 抓到 **m12/m45 的 `7` vs `X`**（真实闷音被模型读成 7）、m45 `5` vs `7`、m133 `9` vs `5`。这是"分发 SVG 模板"路线的关键验证：同一刻印字体的模板跨曲直接可用（六兆年用 ND 模板匹配 99.5%）。
  - Клетка：**与 ND/六兆年同一套字体**。之前统计出的 99 个"模板冲突"不是字体差异，而是这个旧 run 的模型 `digit` 错标（约 27%）：例如裁片里印着 3，模型读成 6（`6→3` 39 个），所以字形和模板的相似度在 0.97–0.99。结论：不做字体判定，也不拿 Клетка 旧 run 当弱标签来源。
- **TAB 机器读（`read_tab_facts(reads=None)`，零模型调用）**：只用 SVG 模板 + 几何弦号，直接出每块 `(弦号, 品数/X/tied)`。语料验收：ND 非空小节 **73/73 全对**、六兆年 **127/127 全对**；六兆年另有 4 个"连音/同音重复"小节块数少于真值音数（留给 AI 复核）、2 个模板 abstain 块、2 个闷音 X；ND 2 个 abstain 块。也就是说：**TAB 值已经不再需要 AI 读**，AI 只需要看这些可疑/失败块。机器读模式不做 medoid 清理（会把每类 3 个先验变体删到 <3 导致整类 abstain）。回归：`tests/corpus/test_tab_machine.py`、`tests/score/tab/test_read_facts.py::test_machine_read_needs_no_model_reads`。
- 成本含义：TAB 读本身 **¥0 API**；现在每首仍要 76 次逐小节模型调用是**为了节奏**（TAB 数字已由模板给）。要让这些调用消失，得等节奏也改机器读（不属 TAB 范围）；若只把 prompt/schema 里的 `digit`/`fret`/`pitch` 去掉，输出 token 约 −20%，ND 从 ¥0.0938 → 约 ¥0.081/首。
- 与真值对照（13 个"模型读错/弃读"的显示小节）：**A8 误报 0、A8b 误报 0**；A8 漏 m74，A8b 漏 m2/m36/m72，**两条规则合并覆盖全部 12 个"读错"小节**。剩下 1 个是 m71——模型返回 `unreadable: true`。**复测结论（2026-10-23 晚）**：把**同一张裁片**用同一条生产请求重发 2 次都正常读出 7 个音；把上沿 pad 从 2 格加到 3/4 格重发也都正常（6/6 次成功）——所以不是裁片切字，是**模型偶发的假弃读**（采样波动），裁片 pad 保持 2 格。这类 `unreadable` 应和 A8/A8b 报警一样进"盲读重读"候选。
- 回归测试：`tests/corpus/test_glyph_library.py`（真实图，缺 `out/nd-rerun-v2` 自动跳过；含六兆年 X 检出）、`tests/score/locate/tab/test_glyph_svg.py`（资产解析/渲染/单套模板）、`tests/tools/test_check_glyphs.py`；重建资产用 `tools/build_glyph_assets.py`（需要运行时产物，不入库）。
- 已接线（装配前）：`apply_machine_values` 用机器 TAB 值覆盖模型 fret/digit/pitch，A8/A8b 仍用覆盖前的模型读数当证据。真读数验证：NIGHT DANCER reads 层 63/75 → **66/66**；六兆年 127/127 → **151/152**（连音后半继承前音生效，只剩 m147 一个双位数块 abstain）。
- 闷音 X（dead_note）：装配时 `fret=0` 占位、`pitch=None`、`techniques=["dead_note"]`，GP5 写出为 note type 3；不参与音高计算/A2（spec F-01 例外）。语料里六兆年 m12/m45 两个 X 已按此处理。
- 可疑块已写入 `judgements.json` 的 `tabSuspects`（不阻断）。
- 盲读复读（TAB 子集，spec AD-01）：候选 = A8b 报警小节 + 机器 abstain 所在小节 + unreadable 小节；用同一小节裁片、提示词不带上次读数；复读音数与机器块数一致才采纳。ND 实测：候选 12 个，采纳 10 个、拒 2 个（m74/m76 音数仍对不上）；复读后 reads 层 **74/74**（音数一致小节全对），成本约 **¥0.012/首**（10 次调用的真实账单）。事件 `reread.started/finished` 已接入；复读失败不阻断流水线。
- 仍未接线：A1/A2/A5 等非 TAB 报警的复读/终裁未实现；TAB 复读没有做 2–4 小节放大（直接复用原 1 小节裁片，含谱号区）。
- 端到端（stub 回放，零 API）：`run.finished` **status ok, exit 0**；写出 `NIGHT DANCER.gp5` 6633 B，`roundtrip: OK`（alphaTab 审计因本机没装跳过）。IR vs 真值：可比小节 **92/92** 全对（10 个音数不一致小节不参与比）。两个写出阻断已修：① 调号 `BbMajor` → `BMajorFlat` 映射；② 机器改值后连音接到不同音高 → 断开非法 tie（否则 GP5 回读按上一音值解析）。
- m74/m76（见 `out/review/m74_m76_missed.png`）：m74 漏开头括号连音 `(6)`（`tied` 块被当延音后半省略）；m76 漏 `s1:3`、`s2:3` 两个 16 分音符。机器读没有出错——机器块数 7/6 全对，是 **A8b 报警（模型音数 5/3 ≠ 块数）**触发的复读。复读提示词原来没告诉模型该有几个块，所以复读继续漏。已修：复读后缀注入 `expectedBlockCount`（AD-01 允许的 claim/expected），实测（2 次真实调用，¥0.0044）m74 输出 **7/7**、m76 输出 **6/6**，品数/弦号和真值一致。

## 10. 已知问题清单

**P0（会直接决定成败）**

1. **旧的几何读谱层（时值/节奏）已废弃**（2026-10-19 执行）：一层 40 个参数、一批绝对像素偏移、补丁式过滤，
   真页面只做到 2/7；代码与规范已移入 `legacy/geometry/`，CLI/契约/参数表已摘除。
   **2026-10-23 起重写为窄版符号证据**：音高（R-12/R-13，51/51 单页验证）与全新的小节内节奏层
   （R-15..R-21、SP-09..SP-13）。**2026-10-26/27 接线状态**：节奏证据已是逐拍时值主来源（RD-14）并在 verify
   作 A1 第二意见（AD-09），连音线 R-21 已接；音高证据**仍未接线**（不写 IR、不进报警）。判据与接口都是重写的，
   不是“旧层复活”。
2. **精度上限由几何 CV + 模型复核共同决定**：几何主判据（RD-14）落地后 ND 时值自洽 102/102，
   但低分辨率输入仍大量弃权（打上花火 41/78 可疑 → mode=model）；非 TAB 报警的复读/终裁与
   A6/A7/A9–A12 尚未实现，这是 P2 的主要缺口。
3. **无端到端真页面 golden 门**：几何两块证据有真图语料门，但模型读数/写出的端到端仍无法自动防回归。
4. **定位层遗留**：page1 第 4 系统漏检、跨页重叠（backlog）；“播放光标竖线被当小节线”已由 a466460
   （只认无彩墨迹 + 版面指纹）修复（打上花火 m26 恢复）。

**P1（流程层的遗留）**

5. 定位层剩余：page1 第 4 系统漏检、跨页重叠（backlog 任务已登记）；彩色播放器进度条误当小节线已修（a466460）。
6. m16 这类整小节休止的识别：`rest_bar` 覆盖率阈值在真页面不够。多小节休止的计数已改由**骨架阶段**单独读取（RD-12，`measure/structure.py::read_structure`，每页一张 contact sheet），写回 `Skeleton.multiRest`；读小节时直接跳过这些显示小节。
7. **5/6 弦 TAB 只会认出 4 条线**：`tab/lines.py` 的 `find_tab_group` 按 4→5→6 顺序试，前 4 条总是先满足 4 线条件，`TabGroup.count` 恒为 4（旧行为保留；当前语料包括六兆年都是 4 弦，没暴露）。修它会改定位输出，要单独立项。
8. `tab/digits.py`（不抹弦线、按线位置定弦、括号品数标 `tied`）**已接线**：CLI 的 `_attach_digit_geometry` 把每小节数字块的线位置挂进 hints，弦号由几何定（RD-13）。`tab/slides.py`（滑入/滑出斜线）**已接线**（RD-15：`score/geometry_measures.py` 调 `detect_slides`，写进 `Note.techniques` → GP5 note effect）。
9. 真值现状：`打上花火` 已移出测试集（同目录 `打上花火.gp5` 是另一份转写，**真值为 `打上花火/truth.gp`（GPX）**，其第一页已确认全真；`corpus/truth/打上花火.gp5` 经逐小节核对与该 truth 全 107 小节音符/拍数/tick 完全一致（0 差异，2026-11-08），可作为等价转换使用）；`Клетка` 的 `out/p1` 仍是旧 79 框编号；`六兆年` 的 truth.json 已从 `.gp` 导出（162 小节），可用。**2026-11-08 用户确认**：`打上花火#1.png` 是干净导出第 1 页（印刷 1–51），其真值可用；其余小节未写/未验证，单页评测只允许该页范围。
10. P2 计划剩余：非 TAB 报警的复读/终裁、A6/A7/A9–A12、eval 语料门、prompt 版本化缓存（**注册表已落地**：`measure/prompt_registry.py`；按版本号的缓存未做）（并发、预算闸、几何读数缓存已落地）。

**P2（文档与一致性）**

9. 计划文件里的勾选框与 README 的进度表都落后于代码；本文档为当前口径。
10. `legacy/geometry/spec-staff.md` 是废弃版规范，不要再当权威读。

## 11. 钱与性能

- P0 实测：13 次调用 ¥0.0324（thinking 开多一次 ¥0.0642）；结论是 thinking 关、裁片统一 1.6 MP、单系统整图。
- P1：四首共约 ¥0.42；单次调用 ¥0.0025–0.0035；预算口径 **人民币每 8 小节，谷价，四位小数，默认 0.0150**。
- 性能（2026-11-09 本轮，NIGHT DANCER 4 页 / 27 系统 / 102 小节，20 逻辑核；测量时机器 ~44% 外部负载，
  绝对数待空载复测；明细见 `docs/superpowers/plans/2026-11-09-aiaomr-v3-perf-fix.md`）：

  | 指标 | 2026-10-27 基线 | 2026-11-09 本轮 |
  |---|---|---|
  | 冷跑（含 locate） | 37.2s | **27.5s**（locate 2.19 / skeleton 0.69 / read 20.83） |
  | 普通重跑（不带 `--resume`） | 重算 ~25s | **1.5s**（幂等键命中 locate/skeleton/画像/号链） |
  | `--resume` warm | 6.3s（P0c 后 2.0s） | **1.49s** |
  | class-5 帧对齐（4 帧 input 阶段） | 2.31s | **1.44s**（缓存复用） |
  | geometry 模式裁片 PNG | 0 张 | 0 张 |
  | 全量 pytest | 155s / 978 用例 | **345.8s / 1492 用例**（1492 passed / 5 skipped / 1 xfailed） |

  行为等价门（本轮）：ND golden 的 pageset/judgements/skeleton/printed-chain/rhythm-geometry/tab-geometry/
  `.gp5` 全等、alarms 32；冷跑与重跑产物 sha 全等。已知未做：matchTemplate 模板裁剪/两级扫描重设计、
  降分辨率检测（`perf-cv` §P0-3）、T14 线程池 R&D。`measure/crop_plan.py` 373 行、
  `score/locate/staff/numbers.py` 400 行（预算上限，再动先拆）。

## 12. 怎么跑

```bash
.venv/Scripts/python.exe -m pytest -q
.venv/Scripts/python.exe tools/bench_songs.py            # 四曲基准：墙钟 + 四指标 + 审计
#   结果在 out/bench/results.md；子进程不带 ALPHATAB_PATH（审计门降级）保证 ir.json 落盘，
#   真实审计由工具单独跑；需要本机 out/p1 输入副本与 out/tmp/*/calls 历史回放。
.venv/Scripts/python.exe -m aiaomr run --input "E:/Bass Guitar/AIAOMR/打上花火/1.png" \
    --until locate --format ndjson
.venv/Scripts/python.exe tools/truth_to_gp5.py --truth out/tmp/x.json --out corpus/truth/x.gp5
# 真值导出（需要 alphaTab）：
ALPHATAB_PATH="E:/Bass Guitar/AIAOMR/tools/gpverify/node_modules/@coderline/alphatab/dist/alphaTab.core.mjs" \
  node tools/dump.mjs corpus/truth/打上花火.gp5 > out/tmp/daoko.json
```

## 13. 建议的审核顺序

1. [`legacy/README.md`](legacy/README.md)——废弃几何层的证据与复活步骤，确认这个决定是否认可；
2. `docs/spec-v3.md` 与代码是否还对得上（本次已同步摘除 staff 阶段、契约、参数、事件）；
3. `docs/plan-measure-score.md`——打分与三档分流的口径是否认可（这是“模型读、分数挑争议”的配套）；
4. 本文 §10 的问题清单——决定下一步是补模型侧的复读/终裁，还是先修定位层；

## 14. 需要你决定的三个点

1. ~~几何是否继续全符号主读~~ **已决定：不做全符号识别**；现在走“定位 + TAB 机器读 + 逐拍节奏证据”的几何主判据
   （RD-14/AD-10，2026-10-26 落地），模型只复核可疑小节。剩余决策：音高证据要不要接 A2 对账，以及模型侧复读/终裁。
2. **真页面门的范围**：只要求打上花火第一页，还是四首各取一页？后者需要先修定位层的三处遗留。
3. **下一步优先级**：先补定位层三处遗留（影响裁片质量），还是先做 P2 的复读/终裁（影响读数质量）？

## 15. 我没验证过的、可能有错的地方

- 真页面只看了打上花火 page1 第一系统；“2/7”不是全曲线指标，只是这一块的实测。
- 参数没有在负样本上校准过；“28/28 样本全对”只说明正样本能过，precision 未知。
- fixtures 混了两种分辨率（打上花火截图 deg≈17、NIGHT DANCER 大图 deg≈35.5），跨分辨率行为只做过定性检查。
- 旧项目的对比结论（旧 AIAOMR 几何节奏、AllegScore 用 homr）来自读代码与旧文档，没有端到端复跑。
- 计划文件里的历史勾选与本文档的数字若冲突，以本文档和 `git log` 为准。

## 16. P3a-2：修几何与"几何正确率"（2026-11-12）

**方法**：不再只盯 `barErrors`/拍和这类弱校验。先对雨爱 39 个非 complete display 小节做视觉人工 GT（`out/tmp/p3a2-gt/gt-39.json`，终稿 sha 983523aa；39 节 sumTicks=32、high 26/medium 6/low 7、tabConflict 仅 m52），再用**独立盲读**抽检 GT 本身：四轮 39/39 覆盖，发现并修正 **8 处 GT 内容错误**（m55/64/27/48/54/65/60/70）；验收口径 = `verify_geometry.py` 在 high/medium 上 `acceptedWrong` 必须为 0。

**修了什么**（全部 class-5 deg≤24 门控，class-3 不接线）：`rest_video.py`（视频尺度粘连 16 分休止补检、♮/装饰假休止排除）、`dots.py` 视频附点上限、`stem_detect.py`/`stem_columns.py` 符干列合并长行程门槛、`beam_layers.py` 少带列并按参考直线归层、`beam_detect.py` 高位 slide 假梁过滤（m64）。

**最终数字（本轮提交）**：雨爱 audit barErrors **0**、notes **380**（P2 421 → P3a 224 → 本轮 380）、`read.parse` acceptedGeometry **67**/acceptedModel 3/abstained **13**、coverage **0.8434**；GT verify **28/28/0（rate 1.0）**。花火 v6 page1 51/51+88/88、full 107/107+303/303、audit 0/0；**beatLevel 105/107（m55/m92）**，其中 m55 为并行梁判据下游 parse-merge 变化导致的**已知 canonical 回归**（页面级全对；P3a-3 在 relations/merge 域确认）。class-3 四曲 16 artifact raw+stable sha 全等。门：pytest **774 passed / 31 skipped**、ruff、code_health 0、check_detector_docs 全绿。

**剩余（P3a-3）**：m54/m65 第二层梁丢失（梁判据）、m70 rests 误检、m68 stems `direction=None`、m60/m67 页面冲淡区 head 召回、m52/m9 拼缝/页面质量、m72 梁组冲突保持 abstain、m16/m24 低置信保持 abstain。

**新开发语料（用户提供，2026-11-12 定为开发语料）**：Stay With Me 12 张 class-5 截图 → `out/tmp/stay-with-me/`（locate 1 拼页、30 systems、121 物理框、deg 14.75；117 张 4× 小节裁片、`gt-dev.json` display 1–11 GT 种子）。拼页两处已知缺陷留作回归样本：sys7 重复 4 框、display 112–114 被拼缝裁掉（用户可补拍 105–120 重叠更多帧）；UI 黄高亮/播放头对 locate 无可见影响，后续 ink/字形级检测建议把 overlay 区域当"无证据"。

## 17. class-5 滚动拼页 offset/seam 修复（2026-11-12）

**问题**：Stay With Me 的 display 112–114 在截图里存在，却被拼页吞掉；另 system7 在帧 2/3 拼缝处重复粘贴 4 框。Lead 复算 12 帧相邻行投影相关，确认旧 `estimate_offsets` 有 6 对偏移错（2→3 +245 造成重复系统；10→11 −164 接旧 seam 切穿 112–114 系统）；11→12 的 210 经 NCC/窄带模板复核为真峰。

**修法**（`score/class5/scroll.py`）：行投影 top-6 候选 + 小重叠帧底/帧顶窄带 `cv2.matchTemplate` 候选 + 全重叠区 NCC 整数微调；兼容闸只对"旧 seam 未切穿墨迹"的语料原样返回 legacy（花火/雨爱 page sha 逐字节不变），仅切穿时启用校验 offset；seam 只在切墨时移到附近"两侧全白行"。

**验证**：Stay With Me 12 帧 → **30 systems / 120 物理框**（display 123−3 连休=120；112–114 恢复、无重复系统、号链 113/114 读出）；花火 v6 page sha `c457b1d3…`、雨爱 `e109d579…` 均与 canonical 一致；全量 pytest 780 passed/31 skipped、ruff/code_health/detector-docs 绿。

**Stay With Me 现状**：拼页修好后页面 120 小节完整；**纯几何读**（`read_system_rhythm`，group_beam_layers=True，未接模型/parse）仍只有 **32/120 complete**（underfilled 40、overfilled 19、symbols_unknown 28（rest_unknown 17/beam_group_conflict 9/stem_missing 2）、multi_rest 1，bad 88/120）——说明这份 OOD 语料的瓶颈是视频尺度+UI 叠加下的几何判据，不是拼页；补 truth 后可算真实准确率。
**已知风险**：雨爱旧 5→6 fallback 有 58px 误差，为守 canonical page sha 未修（如需修正会改 page sha，须重冻基线并重跑全部 y/u 指标）；SWM 的 offset 校验约 15s；112 号仅号链锚点未读出（页面已恢复）。

## 18. P4：语义/证据/自适应与 SWM OOD（2026-11-12）

**拼页**：class-5 滚动拼页 offset/seam 修复（6 对偏移错、seam 切穿）→ Stay With Me **30 systems/120 框**（112–114 恢复、system7 重复消除）；花火/雨爱 page sha 逐字节不变。

**检测层（class-5 deg≤24 门控，class-3 字节不变）**：SWM 视频尺度四分/八分休止字形、header hollow 补扫（d10）、贴连 16 分补头（d6）→ complete **32→52**；拍号 2/4 检测（box25、box63）+ skeleton box 域表 + assemble box→IR 映射 → **complete 54/120（45%）**；`appearance_calibration.py` 宽分布自校准（median/MAD、样本<8 回落、class-3 不接线），stem 长度软验证接线（有头 median≈3.6 格 vs 无头≈2.0；SAFE=3.0/MIN=2.5）。

**语义/结构裁决层**：`structural_score.py`（锚定硬约束：拍和/空拍/休止带音/TAB 攻击数/tie 连续/缺 head；结构分：TAB↔弦品、beam 层、onset 间距；`rank_key` 锚定→结构→外观→确定性 id；top-K=4、margin=0.10、同源近平局 abstain、跨源几何 tie-break、单候选锚定 veto）。雨爱 IR 逐字节不变、GT **28/28/0**、read.parse 67/3/13 coverage 0.8434；花火 page1 51/51+88/88、full 303/303、audit 0/0、**beatLevel 106/107（m55 回归消失）**；class-3 16 sha 不变。SWM attack 口径错读 2→1（d19 tie 无源 veto）；d18 证明在 onset 间距上不可分（符号误读）→ 检测线。

**互相举证 pilot（未接产品）**：`symbol_evidence.py`（确定性定点迭代）：`missing_head` 候选雨爱 4/10 命中、非 GT 0/29 误报 → 最有价值的新增召回信号（计划 task-29 接 read 后处理）；无头 stem/低可信只作审核；无支撑梁不接。pilot 统计与报告：`out/tmp/p4-fix/evidence-graph/`。

**已知回归/接受项**：SWM d18 同族 5 处（`beam_layers:0+flag_hooks≥2+dot:1`；单八分旗标被读成 3 钩 + 旗尾被当附点），按用户口径接受为已知回归，雨爱/花火同族 0、无新增；SWM 完整 e2e 缺 stub replay 夹具（离线装配证明 IR 拍号表）。

**门禁**：全量 pytest **839 passed/31 skipped**（含 corpus 42/28）、ruff、code_health 0、check_detector_docs 绿；class-3 四曲 16 artifact raw+stable sha 全等。
**下一步（P5）**：SWM 剩余 overfilled 27/underfilled 29/beam_conflict 9/stem_missing 2；head-anchored stem→flag/beam 顺序检出 pilot（task-28）；missing_head recall wiring（task-29）；SWM 扩 GT/truth；user truth 到位后报真实准确率。

## 19. P4 收尾：head-anchored pilot（负结果）与 read 证据位（2026-11-12）

- **head→stem→flag→beam 顺序检出 pilot（task-28）**：head-anchored stems 对现有全图扫描 precision 100%、pilot 独有 0，但**无新增召回**（headed 召回 85–91.5%），flag 孤立性先验单独重建过报 10×（雨爱）、梁组欠分割 38–51%、flag 扫描 11.6s/页 → **不替换现有全图列扫描**；仅保留 dev-only 报告（`out/tmp/p4-fix/head-anchor/`）。orphan 干证据化不做。
- **d18 复核**：最终树 display18（system3/box15）仍 `32nd+dots=1` → 已知回归仍在（此前"已不存在"是 box 映射误用），维持"已知/接受"。
- **read 证据位（task-29，已接）**：`read.evidence` 事件 + `judgements.readEvidence`（只加字段，class-5 only）——雨爱 IR 逐字节不变、GT 28/28/0、missingHeads=8（pilot 一致）；花火 page1/audit 不变；class-3 无字段/无事件、16 sha 不变。代价：read 阶段重复检测 ~11s/页，优化待定。
- **最终门禁**：全量 pytest **845 passed / 31 skipped**、ruff、code_health 0、detector docs 绿；class-3 16/16 sha 全等。
- 下一步（P5）：SWM 剩余 overfilled/underfilled/beam_conflict、SWM e2e replay 夹具/truth、missing_head 召回接线（需 IR 变更审计）、SWM 扩 GT。

