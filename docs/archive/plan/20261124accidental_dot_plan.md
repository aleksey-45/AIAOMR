# 小节内临时记号与附点（staff 子阶段）

状态：v0.1（2026-11-24）。范围：`measure/staff` 的符号层；TAB 读谱与休止逻辑不动。

## 1. 目标

1. 小节内临时记号 **♯/♭/♮**：用真实字形模板匹配识别，关联右侧被修饰的符头；
2. **附点（augmentation dot）**：识别符头右侧的小圆点，支持双附点，写回
   `NoteHead.dotted/dot_count` 与 `StaffSymbols.dots`；
3. 人工审核（review）用**绿色框**画这两类符号：临时记号标签 `#`/`b`/`n`，附点标签 `d`。

调号（系统 header 的 key signature）已由骨架层裁掉，不在本模块范围；附点休止、反复圆点不产出。

## 2. 模板来源（真实排版字形）

`src/measure/staff/accidental_template_data.inc` 由 `tools/gen_accidental_templates.py`
从 CLI 已产出的 skeleton 裁片/真实字形样本生成（只擦“纯谱线像素”，不整行清零）：

| 类别 | 来源 | box |
|---|---|---|
| ♯ | gallery page_001 measure 13（P 扫描，deg=17） | 61,63,17,47 |
| ♭ | gallery page_003 measure 6（P 扫描，deg=17） | 274,16,16,41 |
| ♮ | `archive/aiaomr-python-v0/tests/fixtures/staff/accidentals/rok_p2_s1_natural.png`（真实旧语料字形画布，deg=35.5） | 31,22,24,96 |

重生成命令见脚本 docstring。模板按候选 bbox 最近邻缩放后做 1px 容差评分
（与休止模板共用 `rest::resample_template`/`rest::score_at`）。

## 3. 算法

### 3.1 临时记号

1. 输入用 **hysteresis 二值**（`binary_ink_hysteresis`），视频帧/实扫的抗锯齿边不丢；
2. **字形预检 → 符头白环豁免 → 关联输出**（本轮按评审意见改）：
   `find_accidental_glyphs` 先在整张 staff 图上找“像 ♯/♭/♮ 的字形”（擦纯谱线像素后连通域；
   尺寸带 宽 0.30–1.60deg、高 1.45–3.20deg、面积 ≥0.03deg²、aspect 0.15–0.90；三模板评分 +
   coverage/precision/score/margin 闸 + 八分休止区分），**不关联符头**；
   把字形框扩 1px 生成 `ring_exemption`，符头检测的 `outer_ring_is_white` 只跳过
   line_mask 与该豁免区像素（不再整片忽略左 1/4 环）；符头检出后再按下面规则关联，
   关联成功才写 `accidentals`；
3. 关联：候选字形整块在符头左侧、右缘到符头中心 ≤2.50deg，类别锚点
   （♯/♮=bbox 中心，♭=bbox 底边−0.35deg）与符头 cy 差 ≤0.45/0.80deg；
   三模板评分（scale 到同一 bbox）门：
   `coverage≥0.82`、`precision≥0.78`、`score≥0.86`、第一名-第二名 `margin≥0.02`（分不出类别不猜）；
4. 锚点 y 按类别取（♯/♮ = bbox 中心；♭ = bbox 底边 -0.70deg，因为 ♭ 的碗底≈音高），
   要求 |锚点-符头 cy|≤0.45deg；每个符头最多取一个符号，`notehead_index` 必有值；
5. `noteheads[].accidental` 记录类别。符头被临时记号挤漏时该记号不会产出——
   先修符头检测（下一步），不靠整格扫描“猜”回来。

### 3.2 附点

1. 只在**已检出符头的右侧**或**已检出休止的右侧**找小圆点（不做整格扫描）；
2. 同一条线擦除二值上取小连通域：宽/高 0.12–0.62deg、面积 0.01–0.30deg²、
   aspect 0.55–1.80、填充率 ≥0.45；
3. 音符附点：线上音符在**该线上方的间中心**（cy-0.50deg），线间音符在同一空间中心；
   水平：附点中心 - 符头中心 ∈ [0.75, 2.20]deg；垂直容差 0.40deg；每候选只归一个符头，
   每符头最多 2 个点（按 dx 升序取最近），写 `NoteHead.dotted/dot_count`；
4. 休止附点（dotted rest）：附点中心在休止框右侧 0.25–1.80deg、垂直与休止框中心
   容差 0.80deg；写 `StaffRest.dotted/dot_count/dot_boxes`，rests.json 同步导出。

### 3.3 旧字段

`StaffSymbols.flats`（旧版从符头候选里重分类的 ♭）已随 2026-11-25 死代码清理删除：
producer 早已不存在、`staff.json` 的 `flats` 恒为空；临时记号只由 `accidentals` 表达。

## 3.3 Review 画法

`page_XXX.staff.review.png` / `measure.review.png` 里临时记号、附点、休止附点只用
**绿色墨迹染色**（`review_draw` 的 `kind="glyph"`）：只给字形暗像素上色，穿过 bbox 的
细谱线暗像素不染；不画外框、不加标签。休止本体仍是青色（原规则）。

## 4. 调试

`AIAOMR_ACC_DEBUG=1`：每个过门候选打印 `[acc] box=... sharp=.. flat=.. natural=.. -> kind
margin=.. assoc=..`，用于标定模板/门槛。

## 5. 验证（2026-11-24，锚定检索 + gallery 真值核对）

gallery page3（打印小节 63–65）用 `archive/aiaomr-python-v0/tests/fixtures/staff/gallery/truth.json`
逐小节核对：按 truth 的 `keySignature` 与 `writtenPitch` 推导渲染出的临时记号（降号调取降号拼写、
同拍同字母只印一个），再与本模块 staff.json 的 `accidentals[].kind` 对比。

```text
bar 63 (keysig -1, 调号 1♭ 在系统 header)：A♭ + G♭ → 2 flat      detected 2 flat   PASS
bar 64 (keysig -2, 调号 2♭ 在小节线旁)：A♭ + E♮ + G♭ → 2 flat + 1 natural
                                                                  detected 2 flat + 1 natural PASS
bar 65 (keysig 0, 调号处 2♮ 抵消前调)：F♯ + G♯ + F♮ + B♮ + F♯ → 3 sharp + 2 natural
                                                                  detected 3 sharp + 2 natural PASS
```

符头也在同一真值上核对了 bar58–66（音高位置 + 实心/空心）：bar60–66 PASS；
m63 四个四分音符头（G/A♭/F/G♭，line4/space3/line1/space0）全部实心、框收紧到 20x14 级别，
不再是带 ♭ 墨迹的 30x18 假空心。bar59 仍漏一个二分音符空心头（细空心头模板验收未过，
已知限制，下一步单独处理）。

复核命令（逐小节 expected/detected kind 与 dotted 数，任一不一致返回 1）：

```text
python tools/check_gallery_accidentals_truth.py --dump build/tmp/revfinal/dump \
    --bar-start 60 --bar-end 66
# bar60-66 全 PASS（exit 0）
```

- bar63 的调号（系统开头 1♭）在 measure crop 之外（page x188–203 < box.x 209），不会进入
  `accidentals`；bar64 的 2♭、bar65 的 2♮ 是转调 key signature，按“贴小节线 5deg 内成列/离符头远”
  规则排除，也不进入 `accidentals`。
- 本轮同时修了：
  1. 符头外侧白环不计左 1/4（♭ 紧贴符头时不再把符头判死）；
  2. 符头形状过滤改用“最大连通块 + 同 x 区间碎块并回”的 bbox（不再把正常符头误判成扁横条）；
  3. ♮ 模板改用 gallery page3 真实字形（11x46，同字体同 deg）；♭ 锚点改为“碗心≈音高”
     （bbox 底边 -0.35deg）且 ♭ 的 dy 容限 0.80deg；
  4. 候选与符头之间有更近且音高匹配的符头时不跨音符关联；
  5. ♭ 与八分休止字形的区分：休止模板同框更高分时当休止处理。
- 其他真实语料计数（staff.json summary）：

```text
gallery p1: 3 (sharp 3), dots 16      gallery p2: 0, dots 9
gallery p3: 13 (sharp 5/natural 4/flat 4), dots 3
night_dancer: 4 flat, dots 21          kletka: 0, dots 2
old_man: 1 flat, dots 0                hanabi(V): 2, dots 78
yuai(V): 11 (natural 7/sharp 4), dots 42   stay(V): 37 (flat 24/natural 13), dots 41
```

- `ctest` 6/6；measure tests 10537 assertions / 20 cases 全过；`check_layers`/`check_spec_counts` PASS；
- `staff.json` 同输入两跑逐字节一致；gallery/各单元 `measure.json` 汇总（cells/columns/notes）与
  加功能前一致。

## 5.1 符头模板：从 width×height 2×2 改为 (a,e) 参数化

**测量**（9 个真实单元 dump 的 3174 个实心符头；逐头取 bbox 内墨点做 PCA，
a/b=半长/半短轴，e=sqrt(1-(b/a)²)）：

```text
a: p10=0.633 p25=0.641 med=0.669 p75=0.690 p90=0.706 (deg)
b: p25=0.411 med=0.436 p75=0.445 (deg)
e: p10=0.743 p25=0.757 med=0.766 p75=0.776 p90=0.786
intrinsic aspect (a/b): p10=1.49 med=1.55 p90=1.62；角度 med=-28.9° (p10=-36.7, p90=-17.8)
```

**旧模板问题**：实心族是 `width{1.20,1.30} × height{0.85,0.95}` 的 2×2 网格
（angle=-30°），intrinsic aspect = 1.263 / 1.368 / 1.412 / 1.529（e≈0.61–0.77）：
把“尺寸”和“形状”混在两个轴上，3 个模板比真实符头偏扁；bbox aspect 1.12–1.23。

**新模板**：显式用 (a,e) 两个轴，4 个模板 = 2 个 a × 2 个 e：

```text
a ∈ {0.64, 0.69} deg
e ∈ {0.755, 0.775}
angle = -30°（真实角度中位 -28.9°）
width = 2a ∈ {1.28, 1.38}；height = 2a·sqrt(1-e²) ≈ 0.81–0.91
```

真值指标（`tools/check_gallery_heads_truth.py`，逐小节匹配音高位置 + hollow）：

```text
              page1 recall/precision     page2          page3
旧 2×2 网格    0.9949 / 0.9949            1.0 / 1.0      0.9685 / 1.0
新 (a,e) 网格  1.0000 / 0.9949            1.0 / 1.0      0.9685 / 1.0
```

page1 找回 1 个漏检头，精度不变；page3 的 8 个漏检仍在 bar59（细空心头）、
bar75（4 个）、bar78、bar82、bar87——都是高把位加线/连梁/细空心头问题，
不是实心模板离心率问题。

## 5.2 空心符头模板（已切换 (a,e)）

真实 hollow head（69 个）按 bbox 宽分两类：

```text
二分型（56）：bbox w med=1.24 h med=1.00 angle med=-32.4° → a≈0.66–0.71deg, e≈0.78–0.81
全音符型（13）：bbox w med=1.73 p90=2.04 h med=1.00 angle≈0° → a≈0.88–1.12deg, e≈0.82–0.90
```

空心族现已一起切到 (a,e)：二分 `a{0.66,0.71}×e{0.78,0.81}`、angle −32°；
全音符 `a{0.88,0.96,1.04,1.12}×e{0.80,0.84,0.88,0.92}`、angle 0°（4×4）。

**根因（为什么之前“空心顶掉实心”）**：不是空心匹配得更好，而是 `head_scan` 的
候选去重排序把两个不同量纲的分数混用了——实心验收分是模板 NCC（0.3–0.93），
空心验收分是 coverage（0.70–0.93），且排序时还给空心加 `+0.15`。
即：空心 rank=coverage+0.15≈0.85–1.08，实心 rank=NCC≈0.72–0.93，
于是一个实际匹配更差的空心候选也能压过真实实心头（hanabi cell40 / m63 的假空心框）。

修复：

1. `Hit` 增加 `ncc`（两族同一量纲的模板原始 NCC），**去重排序只用 ncc**，
   不再混用 coverage、不再加 hollow bonus；coverage 只保留为空心验收闸。
2. 收紧后加宽度闸：实心头 `width>1.55deg` 拒收（梁/黑块被大模板罩住）；
   空心头 `width<0.85` 或 `>2.05deg` 拒收（碎块/过宽块）。

切到 (a,e) 空心模板后的真值指标（fixture 1246 头/25 空心头硬门通过）：

```text
              page1 recall/precision  hollow   page2          page3 recall/precision  hollow
旧空心模板    1.0000 / 0.9949          4/4      1.0 / 1.0      0.9685 / 1.0000         11/19
空心 (a,e)    1.0000 / 0.9949          4/4      1.0 / 1.0      0.9764 / 1.0000         13/19
洞比例分组修复 1.0000 / 0.9949         4/4      1.0 / 1.0      0.9803 / 1.0000         14/19
```

page3 多找回 2 个空心头，精度仍 1.0；page1/2 指标与旧模板一致（page1 仍 1 个 bar21 多检）。

2026-11-25 又修了一个判据分组 bug：`narrow_family` 原用 `template.width_deg <= 1.3` 判断
“二分/全音符”洞比例区间，但二分模板宽度是 1.32/1.42deg——**所有二分模板都被当成全音符族**，
`kHalfHoleRatio*`（0.35–0.62）实际从未生效。改为按 `TemplateGroup::kHollowSmall` 分组后，
page3 bar87 的二分空心头恢复（hollow 13→14），fixture 仍 1246 头/25 空心头，page1/2 不变。

剩余 page3 的 5 个空心头不是分组问题：bar59（coverage 0.790，差 0.01 到门）、bar75×3
（coverage 0.68–0.795，其中两个洞比例 0.30 低于二分下限 0.35）、bar82（期望头在 measure
crop 上方 ~38px，被裁片裁掉，属 skeleton 裁片范围问题）。把 `kHollowCoverageMin` 降到
0.78 可恢复 bar59/bar75 部分，但 fixture 多出 1 个 beam 末端假空心（night_dancer cell56，
cov 0.789、w1.65/h0.88），page1 也多 2 个假空心（梁间隙/♯ 字形），故不能只降 coverage；
backlog：低 coverage 空心救援需要“洞心偏移/洞形状/梁邻域”类额外判据。

真值复核输入固定为 `assessment/P/bass/staff_gallery/images/page_00X.png`（与 truth.json 同一套
GP8 导出，`--until staff --class P --strings 4` 单页 dump）；`archive/.../gallery/export/`
是另一套导出，用它跑出的 bar 映射/裁片不同，数字不可比。2026-11-25 死代码清理后按上述
命令复测：page1 1.0000/0.9949（hollow 4/4）、page2 1.0/1.0、page3 0.9803/1.0（hollow 14/19）、
accidentals bar60–66 全 PASS——清理本身为零行为变化，随后分组修复只动空心判据分组。

### 5.2.1 空心硬化与 gallery page1/2 到 100%（2026-11-26）

四步改动，全部行为保持型可回归（fixture 1246 头/25 空心头不变）：

1. **主洞形状闸**（`HollowHoleStats`：最大白洞 aspect/circularity）：真空心符头主洞是椭圆环
   （实测 aspect<=2.2、circ 0.68–0.88）；梁端/梁间白隙是细长条（aspect 2.8–5.0、circ 0.31–0.42）。
   拒绝 `aspect>3 && circ<0.55` 的候选，修掉 page1 bar21 的梁端假空心。
2. **临时记号框内不再出符头**：`find_accidental_glyphs` 预检出的 ♯/♭/♮ 框（原只用于白环豁免）
   同时用于否决中心落在框内的符头候选——♭ 的碗心与细空心头形状几乎相同（fixture night_dancer
   实测 8x8 洞、circ 0.85），形状分不开，但该位置已被临时记号占用。
3. **0.02 窄带空心救援**：coverage∈[0.78,0.80) 且主洞形状干净（aspect<=2.2、circ>=0.68）时放行，
   恢复 page3 bar59 与 bar75 的第三个空心头。
4. **skeleton 裁片空白容差 0.75→1.0deg**（`expand_box_to_ink`）：高加线符头与五线带之间常隔
   ~15px 空白，原 12.75px 容差在到达前就停；修后 page3 bar82 的高位空心头进入裁片并恢复。

最终 gallery 真值（`tools/check_gallery_heads_truth.py`）：

```text
              recall / precision   hollow
page1         1.0000 / 1.0000      4/4
page2         1.0000 / 1.0000      1/1
page3         0.9921 / 1.0000      17/19
合计          0.9968 / 1.0000      22/24
```

page3 仅剩 bar75 两个跨线开符头（期望 y 1723.4/1740.1，检测到相邻线位 1715/1731）。尝试把
救援带放宽到 coverage 0.66–0.78 可继续找回，但 fixture 多出 4 个 ♭ 碗心假空心（night_dancer
cell 9/27/35/59，`exp_notes 4→5`）、page1 多 1 个旗湾假空心，故**未采用**；剩余需“跨线开符头
的模板/网格细化”，属单独问题。accidentals bar60–66 仍全 PASS。

### 5.2.2 符头模板重测与重写（2026-11-26，用户质疑 a/e 量错）

重测口径（按 matcher 同口径，不再用 2026-11-25 的 PCA）：

- 数据：gallery page1–3 + `P/night_dancer`、`P/kletka`、`V/hanabi` 的 staff dump，共 1749 个
  有 staff.json 的真实头（实心 1702 / 空心二分 43 / 全音符 4）。
- 实心：在灰度墨图上对 (a, b/a, angle) 做椭圆网格搜索，取 NCC 最大的椭圆（与 matchTemplate
  同评分）。
- 空心：先按“竖向暗 run<=3”剔除纯谱线像素，分离墨环；填洞后取外轮廓拟合外椭圆；环内/外
  半轴比由墨环面积/外椭圆面积给出。

实测 vs 旧模板：

```text
               a(deg) p25/med/p75      b/a         e          angle(deg)   环 k
实心实测       0.620/0.660/0.660      0.603       0.807      -41/-35/-29    -
旧实心模板     0.64 / 0.69            0.632–0.655 0.755–0.775  -30           -
二分实测       0.673/0.711/0.730      0.60–0.62    0.79       ≈-35          0.58
旧二分模板     0.66 / 0.71            0.59–0.62    0.78–0.81  -32           无（实心椭圆）
全音符实测     ≈0.93–0.95             0.49–0.50    0.87       ≈0            0.55
旧全音符模板   0.88–1.12              0.39–0.60    0.80–0.92   0            无（实心椭圆）
```

NCC 对比（真实头，取模板集最大分中位）：实心 0.897→**0.916**；二分空心头 0.588→**0.761**；
全音符空心头 0.664→**0.709**。

两个根因：
1. **实心模板参数偏**：a 偏大（0.64/0.69 vs 实测 0.62/0.66/0.70）、b 偏胖（e 0.755/0.775 vs
   0.807）、角度偏浅（-30 vs -35）。
2. **空心模板形状错**：旧代码用**实心椭圆**给二分/全音符做模板（head_templates.hpp 注释写
   “先把洞填掉再匹配”，实现从未填洞），且 head_scan 里“solid NCC>=0.72 就跳过空心族”把
   空心候选整族压掉——这就是之前必须靠 coverage/洞比例“救”空心头、还救不干净的原因。
   改为空心族使用**椭圆环**模板，两族各自独立 NCC 门（实心 0.72 / 空心 0.55），取消互相跳过。

新模板集（共 16 个，旧 24 个）：

```text
实心    a{0.62,0.66,0.70} × e{0.785,0.807}  angle -35        6
二分环  a{0.68,0.72}      × e{0.785,0.807}  angle -35  环k .58  4
全音符环 a{0.89,0.95,1.01} × e{0.848,0.872}  angle 0   环k .55  6
```

另把低 coverage 救援的形状门 circularity 0.68→0.65（bar87 的真实空心头实测 0.66）。

结果：fixture 硬门 1246 头/25 空心头不变（10545 assertions 全过；ctest 6/6）；gallery
**page1/page2/page3 全部 1.0000/1.0000**（hollow 4/4、1/1、19/19）；accidentals bar60–66 PASS；
assessment `--until measure` 8/8，exit 0。

### 5.2.3 review 画法、review 生成与加线清理（2026-11-26）

1. **review 只画模板椭圆**：`NoteHead` 新增 `ellipse_width_deg/ellipse_height_deg/ellipse_angle_deg`
   （命中的模板全轴长/角度；`staff.json` schema_version 2→3），review 直接按它画椭圆。
   旧实现用 `head.box + head.angle_deg` 反解“旋转 bbox 恰好等于 box 的椭圆”；bbox 来自 refine、
   角度是模板参数，两者不几何自洽时反解会给出极扁椭圆（实测 20x15 解成 21.8x4.5、23x18 解成
   24.9x8.8），审核图里看起来像“符头匹配很扁”，其实检测 NCC 是 0.85–0.94。box 仍保留在结果里
   用于去重/重叠/JSON，但 review 不再用它反推椭圆。
2. **页级 review 生成**：单页/单小节运行总是把当前页写成 `page_001.*`（purify 页序号从 0 起），
   所以 `--measure-index` 复用一个 `--review-root` 会覆盖页级 `page_001`（曾出现 page_001 与
   page_003 完全相同）。页级 review 与单小节 review 用不同 root 生成。
3. **加线清理**：高/低加线（不在五线谱线行上的长细横线）会把附近的 ♯/♮ 与符头/符干连成一块，
   整块被 accidental 尺寸闸拒掉（gallery bar76 的 ♯）。accidental 预处理新增
   `remove_thin_ledger_lines`：长度≥1.3deg 的横向 run 里按列擦掉竖向厚度≤3px 的像素（穿过
   ♯ 笔画的厚列保留）。修后 bar76 ♯ 检出（box 432,1,18,48），page1/2/3 的 ♯ 漏检大幅减少；
   accidentals bar60–66 仍全 PASS。

### 5.2.4 骨架 line_runs 厚横带并线导致整行系统丢失（gallery bar23，2026-11-26）

现象：gallery 导出的 staff 只有 **87** 格（page1 bars 1–22、page2 首格 printed 24、page3 58–88），
truth 是 88 小节——**bar23（32 个 32 分连奏音符）整行丢失**；page2 只有 7 个系统。

根因在 skeleton 的 `preprocess.cpp::line_runs`：bar23 的横梁带行覆盖率约 0.59（线行阈值 0.60
附近），穿过它的第 4 条谱线（同一行覆盖率 0.97）被并成一个 rows 297–312 的厚 group，组中心
304.5 取代了真实谱线 300；五线 group 变成 249/266/283/304.5/317，gaps 17/17/21.5/12.5 非均匀，
`find_staff` 在该系统上失败，整行被跳过（其余系统五线干净，所以只有这一个系统丢）。

修法：`line_runs` 对厚度 >2 的 group 不再直接用组中心，而是在组内只保留行覆盖率 ≥0.85 的行
（真实谱线/弦线 coverage≈1.0），横梁带（coverage≈0.6）丢弃，再按相邻行（≤2px）合并成 run。
修后 page2：systems 7→**8**、cells 34→**35**、bar23 检出 32 头；gallery 合计 staff cells **88**
（与 truth 一致）。

回归：fixture 1246 头/25 空心头不变（10545 assertions）；gallery page1 196/196、page2 **198/198**、
page3 254/254 全部 recall/precision **1.0000/1.0000**；accidentals bar60–66 PASS；ctest 6/6；
check_layers/spec 通过；assessment `--until measure` 8/8，exit 0。


## 5.3 符头匹配分数实测与门槛（2026-11-25）

在 gallery page1–3 上把门槛临时降到 0.30，收集所有候选并按 truth 的符头位置/空心标记
分类（页坐标 ±2.5px 内算命中）：

```text
实心候选 NCC（真实符头 n=2441）：min=0.312 p1=0.364 p5=0.526 p10=0.712 med=0.837
实心候选 NCC（误检 n=7855）  ：min=0.300 max=0.615
空心候选 coverage（真实空心头）: min=0.716 p10=0.734 med=0.809 max=0.922
空心候选 coverage（误检）      : min=0.700 max=0.931（与真实分布重叠）
空心候选 NCC（真实空心头）     : 0.303–0.625；误检 0.301–0.584（同样重叠）
```

结论：

- **实心门可以抬高**：误检 solid NCC 全部 <0.615，真实符头 p10≈0.712；
  实测把 solid 门从 0.68 抬到 **0.72**，fixture 1246 头/25 空心头仍全过，
  gallery 指标不变（page1 1.0/0.9949、page2 1.0/1.0、page3 0.9685/1.0）；
  抬到 0.75 会开始丢真实头（fixture 1246→1245）。
- **空心门不能只靠分数区分**：真实/误检 coverage 与 NCC 重叠，抬 hollow 门会直接丢
  二分/全音符头；所以空心候选只在“solid 分 < 0.72”时作为兜底进入，且仍需洞面积验收。
- 实心族继续用 (a,e) 模板；空心 (a,e) 模板受 head_scan 候选仲裁影响仍未切换（见 §5.2）。

## 6. 已知限制

1. 符号只在符头左侧（附点：符头/休止右侧）产出；符头漏检时该处的临时记号/附点也不会产出；
2. 被连梁/连谱线粘成**大连通块**的临时记号目前检不出（component 尺寸闸会拒）：gallery page3
   的 bar67/70/76/78/79/81 仍有漏检（高把位、符头带加线/连梁）；下一步在“大块内滑模板”
   或先擦临时记号再重跑符头扫描，不用整格猜；
3. 附点：bar77 检出 2 个而 truth 为 1 个（多检）；附点休止、反复圆点（小节线两侧）不产出；
   符头：bar59 的二分音符细空心头未检出（hollow 模板验收比例偏严，待单独调）；
4. V 视频帧字形模糊，模板门按 P 样本标定后对 V 仍偏严。
