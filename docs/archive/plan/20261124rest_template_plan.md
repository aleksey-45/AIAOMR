# 休止符模板匹配计划（v0.6）

> 日期：2026-11-24。状态：四/八/十六/三十二分已由模板产出（64 未做）；形态学钩族已删除；
> 视频帧用 hysteresis 二值化（修复 hanabi 字形被 Otsu 削边）。
> 范围：`src/measure/staff/rest_template.*`、`rests.cpp`、`tools/gen_rest_templates.py`、`configs/measure.toml`。
> 全休止/二休止保留结构法（矩形族）；四/八/十六/三十二分只走模板。
>
> 文件拆分：`rest_template_match.*`（重采样/容差评分/锚点扫描 NMS）、
> `rest_template.cpp`（模板路径编排 + 合并）。
> 2026-11-25 清理：`RestOptions.enable_templates`/`templates_enabled` 假开关与
> `rest_template_debug.*` 临时调试设施已删除（模板路径为唯一路径）。

## 0. 设计

### 0.1 只用模板，不用形态学猜四分/八分

`read_rests` 的结构法现在只保留全/二（矩形族）。四分/八分/十六分及更短的“钩族”
结构分类已整块删除，避免同一字形被结构法和模板重复判定。

### 0.2 模板：真实字形 + 只擦纯谱线像素

模板来自真实排版字形（gallery page_002，deg=17：quarter 取 measure 19、eighth 取 measure 20），
由 `tools/gen_rest_templates.py` 从 CLI 二值 dump（`crop_XX.match.png`，255=墨）生成。

擦谱线的规则是**只擦纯谱线像素**：

```text
谱线行上（|y-line|<=1）、竖向暗 run <= 3 的像素 -> 擦
整行不清零：字形跨线处的厚笔（run > 3）原样保留
```

这样既去掉了谱线，又不会把跨线字形切成两段。模板里谱线行只留字形命中的像素。

### 0.3 匹配：目标不擦谱线

目标侧直接用 Otsu 反相二值，**不抹任何谱线**。谱线只会作为少量额外墨迹降低 precision
（每格约 2–3 行 × 模板宽，约 10–15%），不会改变形状判据；换来的是跨线字形完整。

### 0.4 锚点（相对线，不用“第几线”）

```cpp
lowest_line        = staff_lines.back()
second_lowest_line = staff_lines[staff_lines.size() - 2]
middle_line        = staff_lines[staff_lines.size() / 2]
```

- quarter：中心对齐 `middle_line`；
- eighth：脚对齐 `second_lowest_line`；
- 16/32：最底钩脚对齐 `lowest_line`，再沿斜干向上数额外钩（见 §0.7）。

只在固定 y 锚点、x 全宽扫描，不做任意 y 滑动；x 方向按中心距离 NMS。

### 0.5 判据（1px 容差）

模板来自清晰 GP8 字形，实扫/视频帧的笔画会粗一像素或带模糊晕边；因此覆盖率和精确率
都允许 **1px 邻域**，只判“是不是同一形状”，不判“像素是否完全重合”：

```text
coverage  = (模板墨迹中 1px 邻域内有目标墨迹的像素数) / template_ink
precision = (目标墨迹中 1px 邻域内有模板墨迹的像素数) / target_ink
score     = 2 * coverage * precision / (coverage + precision)

门限：coverage >= 0.85, precision >= 0.80, score >= 0.88
```

标定（原始二值、目标带谱线、1px 容差）：

| 样本 | coverage | precision | score |
|---|---|---|---|
| gallery 真 quarter | 1.00 | 0.948 | 0.974 |
| gallery 真 eighth | 1.00 | 0.903 | 0.949 |
| night_dancer 实扫 eighth（最差真字形） | 1.00 | 0.865 | 0.927 |
| hanabi 视频帧 eighth | 1.00 | 0.837–0.842 | 0.911–0.914 |
| gallery 16 分休止上钩（同形局部） | 1.00 | 0.754–0.766 | 0.858–0.868 |

同形局部最高 `precision 0.766 / score 0.868`，真字形最低 `precision 0.837 / score 0.911`，
两条门限各留约 0.03–0.07 的间隔。

### 0.6 hysteresis 二值化（视频帧/实扫必须）

视频帧背景是 243 而不是 255，笔画边缘是抗锯齿灰（130–220）；**单用 Otsu** 会对视频帧
选出偏高的阈值（hanabi 某格 Otsu=160），把同一字形削掉一圈：
gallery 模板匹配 hanabi cell44 的 quarter 只有 `coverage 0.718`，而把目标阈值放到 200
后 `coverage 1.000 / score 0.981`——**同一字形，不是字体差异**。

所以匹配前用 `staff::binary_ink_hysteresis`：

```text
strong = gray <= Otsu
weak   = gray <= Otsu + 0.4 * (255 - Otsu)
ink    = strong ∪ (与 strong 8 连通的 weak)
```

孤立的水印/压缩晕边不与强墨连通，不会被补进来；字形抗锯齿边缘与强墨连通，会被补回。
在 gallery/ND 上该步几乎不改变分数（0.974→0.974、0.949→0.952），只在视频帧上修复削边。

### 0.7 16/32 派生（lowest_line 起）

1. 八分模板脚对齐 `lowest_line` 扫描（16/32 的最底钩在那里），用“底钩门”：
   `coverage >= 0.95, precision >= 0.72, score >= 0.85`
   （底钩旁常紧贴音符/符尾墨迹，precision 比普通八分略低；底钩之后必须数到额外钩才会输出）；
2. 沿斜干向上，逐钩在上一条谱线（`lines[-2]`、`lines[-3]`）锚点搜同一八分模板，
   x 窗口 = 上一钩 x ± 0.6·deg；额外钩门：`coverage >= 0.90, precision >= 0.70, score >= 0.80`
   （额外钩的 precision 会被下方钩墨迹压低，实测 0.75–0.77）；
3. 钩数：1 个底钩无额外钩 → 不是 16/32（丢弃）；2 钩 → 十六分；3 钩 → 三十二分；
   4 钩 → 六十四分，未支持，丢弃；
4. 16/32 的整组 bbox 用于抑制同一字形在 `second_lowest_line` 的“上钩”再报八分
   （上钩单独看和八分同形，必须按整组抢答）。

### 0.8 合并

```text
同位置同类型      -> 用模板结果替换结构法结果
同位置已有其它类型 -> 不加（一个字形一个休止，全/二不被覆盖）
其余              -> 补齐结构法漏检
```

## 1. 实测（15 页：gallery 3 + kletka 3 + night_dancer 4 + old_man 1 + hanabi 4）

```text
night_dancer  8th=81 quarter=21 half=11 whole=1   （fixture 硬门 exact，16/32 无新增）
kletka        whole=4                            （fixture 硬门 exact）
old_man       8th=2（都在 multi-rest 格里，不进硬门）
gallery       16th=22 32nd=9 8th=23 quarter=13 half=6 whole=5
hanabi        8th=7 quarter=3 whole=2
```

gallery 用 `truth/staff_gallery.gp5`（PyGuitarPro，duration value 1/2/4/8/16/32 计数；
dotted/tuplet 仍算同一时值）**逐小节**核对：

| kind | gp5 truth | 本路径 |
|---|---|---|
| whole | 5 | 5 |
| half | 6 | 6 |
| quarter | 13（含 3 个附点） | 13 |
| eighth | 23（含 4 个三连音、1 个附点） | 23 |
| 16th | 22 | 22 |
| 32nd | 9 | 9 |

六类全等，88 个小节里 0 个不一致。16/32 的验证小节：gallery m6/m7/m8/m9（page1）与
m43/m45/m46（page2）；m46 是 8 个连续十六分休止，m9 的 4 个三十二分是最难的一档
（三个钩分别在 lowest/second-lowest/middle 线上）。

hanabi 逐格对比 fixture expected（非 multi-rest 格）：13/13 全对，0 格不一致。
关键修复是 §0.6 的 hysteresis 二值化：cell44 的 quarter 之前 coverage 只有 0.718，
不是因为字形/字体不同，而是该格的 Otsu=160 把字形抗锯齿边缘削掉了；hysteresis 后
gallery 模板对同一字形的 coverage=1.0、score≈0.98。

## 2. 尚未做

### 2.1 64 分

- 四钩的 64 分休止未支持（按“钩数 4 → 丢弃”，不误报成 16/32）；
- 现有语料里没有 64 分休止，加支持时沿用 §0.6 往上多搜一条线即可。

### 2.2 结构法删除后的覆盖

- 四/八/十六/三十二分全部由模板产出；全/二仍走结构法（矩形族）。
- `in_type` 的类型签名只对全/二生效。

### 2.3 视频帧/V 类

- hanabi 的第八分已全部正确（1px 容差解决了模糊晕边）；
- 视频帧的退化不改变“同形局部”判据，仍保持严格门。

### 2.4 模板跨字体

- 现有 15 页里没有真正的跨字体样本；hanabi cell44 的“字形不同”已确认是二值化问题（§0.6）。
- 跨字体仍需要每字体模板或自举 medoid；当前模板只是 gallery 单字体临时方案。
- 若将来出现模板 coverage 明显偏低但 precision 很高的字形，先查二值化/分辨率，再怀疑字体。

## 3. 测试

- 硬门：`expected_rests == actual_rests`（P 单元 kletka/night_dancer/old_man；hanabi 不在此断言内）。
- 四/八分数量断言依赖模板路径；结构法删除前 ND 为 81/21，删除后仍是 81/21；16/32 在 ND 上无新增。
- gallery 用 gp5 truth 逐小节核对六类（§1），88/88 全等。
- `ctest` 6/6、`tools/check_layers.py`、`tools/check_spec_counts.py` 全绿。
- `tools/gen_rest_templates.py` 重跑输出与 `rest_template_data.inc` 逐字节一致。
- 16/32 有 review 单小节图可人工核对：`--measure-index 7`（gallery page1）。

## 4. 调试与再生成

调试开关（模板路径冻结时删除）：`AIAOMR_REST_TMPL_DEBUG=<dir>`

```text
hits.txt          每个 crop 的候选/峰值（cov/prec/score/kept）、命中框、unmatched
crop_XX.match.png 目标二值（原始，未擦谱线）
crop_XX.hits.png  命中框（绿=替换结构法，红=未匹配候选）
```

重新生成模板（先跑一次 `--until measure --dump` 并打开调试开关拿到二值 dump）：

```powershell
python tools/gen_rest_templates.py `
  --quarter-binary build/tmp/<dbg>/crop_19.match.png --quarter-box 51,46,18,51 `
  --eighth-binary  build/tmp/<dbg>/crop_20.match.png --eighth-box 156,61,17,28 `
  --staff-lines 37,54,71,88,105 `
  --out src/measure/staff/rest_template_data.inc
```
