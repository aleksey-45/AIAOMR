# skeleton 实现规范（skeleton spec）

> 状态：Draft v0.1（2026-11-17）。上级设计见 [architecture/outline.md](../architecture/outline.md) §1.4/§5；
> 计划见 [plan/20261116skeleton_plan.md](../plan/20261116skeleton_plan.md) 与
> [plan/20261117skeleton_s2_targets.md](../plan/20261117skeleton_s2_targets.md)（实测口径）。
> 本文件记录**已实现**的契约、判据与已知边界，不是新架构。

## 0. 范围

- 输入：`purify::PurifiedSet`（净化页、content、mask、seams、source_id）与 `SkeletonOptions`。
- 输出：`SkeletonResult{ScoreMeta meta; vector<MeasureCrop> measures; vector<SkeletonWarning> warnings}`。
- 只做**结构**：系统带、显示格框/裁片、谱号/调号/拍号、P0 结构记号、印刷号/多小节休止计数；
  不读音符（归 measure 层）、不调 AI、不写 `.gp5`。
- P 类全量；V 类先做 hanabi 全曲结构门；S 类只 smoke。

## 1. 关键口径：显示格 vs 展开小节

- `measures` 是**显示格**顺序（跨页 1..N），不是 GP5 展开后的小节序。
- GP5 的连续空小节段在谱面上画成一条多小节休止条（1 个显示格，上方印计数）。
  故 `display_cells = gp5_measures - empty_measures + rest_runs`。
- `MeasureCrop.multi_rest_count > 1` 表示该显示格代表 N 个实际小节；M4 负责展开。
- 评估 `measure_count` 比较 `sum(multi_rest_count)`；`measures.size()` 只作显示格数。
- 实测口径（2026-11-17）：
  | 单元 | 显示格 | sum | truth |
  |---|---:|---:|---|
  | kletka | 65（26/32/7） | 65 | 65 |
  | night_dancer | 81（21/24/24/12） | 102 | 102 |
  | old_man_and_sea | 58（整页） | 137 | GP5 只转录前 38 小节（truth_scope 1–38 = 17 格/38） |
  | hanabi (V) | 69 | 107 | 107 |

## 2. 坐标与裁片

- `SystemLayout.band`、`MeasureCrop.box` 都是 **purified page 坐标**（左上角原点、像素）。
- `MeasureCrop.staff_lines/tab_lines`、`deg` 相对**裁片左上角**；M3 不回查 meta。
- 裁片：切分框先**横向裁掉左右边界装饰**（小节线；反复记号按 `marks` 边界类型补足圆点宽度），
  再**纵向**外扩 `crop_margin_deg=0.5`、横向不外扩；系统首格 x0 提到 header 右缘
  （`header_clipped=true`）；裁片超 `max_crop_px` 只 warning（M2 不缩放）。
  边界装饰裁切口径：像素法从边缘向内搜 `boundary_trim_search_deg=1.6` deg 内的墨迹，
  只有"装饰墨迹 + ≥0.25deg 空白间隔"才裁（内容紧贴边界时宁可不裁）；反复记号（宽度超窗）
  按 `BarlineMark` 类型把裁切量补到 `marks.repeat_dot_reach_deg + 0.8` deg。
header 已裁过的系统首格（`box_index==0 && header_clipped`）**跳过左缘装饰裁切**：左缘是 header 右缘、
不是小节线，再跑装饰裁切会把紧贴左缘的首个音符切掉（hanabi 视频帧实测）。
- 同一输入重复运行，`skeleton.json` 与 `measure_*.crop.png` 必须逐字节一致（已实测）。

## 3. 检测流水线（src/skeleton/）

| 文件 | 职责 | 关键判据（单位：deg=五线间距 px） |
|---|---|---|
| `system/preprocess.cpp` | 灰度、自适应阈值、行 run、墨迹跨度 | p80-60 阈值（60..200）；行覆盖 >0.60；行组厚 ≤max(6, 2.5×q1 gap) |
| `system/lines.cpp` | 五线组 + TAB 组配对 | 五线 5 条、间距 ±25%；TAB 4–6 条、间距 >1.2deg；gap 2–20deg；短末行按自身墨迹宽 |
| `measure_split/measure_split.cpp` | 系统内小节切分 | 连续暗列 → run；run 间距 ≤1.5deg 合并成一条小节线；TAB 带贯穿 ≥0.75，TAB 无内部竖线时回落五线带（≥0.90）；反复线簇合并；首末装饰线剔除；多小节休止粗条不切 |
| `meta/meta.cpp` | 系统 header：谱号/调号/拍号 + header 右缘 | header 字形窗 10.5deg；低音谱号宽 1.2–3.2deg、高 ≥3.3deg + 右侧圆点；调号竖笔组高 1.8–3.0deg；拍号 0–9 模板；只在 explicit 且值变化时记变化（缺印≠变化） |
| `system/marks.cpp` | P0 结构记号 | 小节线覆盖 ≥0.85 五线带、成对细线间距/粗细分类；反复 `|:`/`:|` 圆点在第 2/3 间；`xN` 文字模板（高 0.45–1.80deg）；ending 括号（宽 ≥5deg、离谱顶 ≥1.2deg、端点钩）；navigation 只记录、低置信只 warning。**边界归属**：`|:` 在分格边界时归**右侧格左缘**（`side=start`），`:|` 归**本格右缘**（`side=end`）；左缘与右缘用独立槽位，避免被同格普通单线覆盖 |
| `system/printed_chain.cpp` | 印刷号链 + 多小节计数 | 位置带 0.35–3.0deg、锚定 ≤0.5deg、字高 0.6–1.0deg、多位合并 0.6deg；计数大字 1.4–3.2deg、模板分 ≥0.45；V 视频尺度另一套（band 0.30、字高 0.95–1.45deg、accept 0.62）；休止粗条扫描**包含谱线行**（粗条常压在线上，单根线只有 1 行会被厚度闸挡掉） |
| `crop/crop.cpp` | 小节裁片框、边界装饰裁切、header 裁除 | 横向裁边界（像素搜索 + BarlineMark 补足反复记号宽度）；纵向先按墨迹团把超高音符/符梁扩进框内（上下各 <=12 deg，允许 <=6 行空白），再外扩 `crop_margin_deg` |
| `api.cpp` | 编排、全局 meta、号链校验、dump | 号链：`printed == prev_printed + prev_multi_rest` 否则 `printed_chain_broken`；multi_rest_count 来自计数大字；`BarlineMark` 按 (measure,side,kind) 稳定排序去重；反复栈配对，不配对 → `repeat_unclosed` warning（不失败） |
| `review.cpp` | 人工审核图 | page systems/measures overlay、systems contact、annotations、legend；颜色固定；分格 contact 由 measure 层按原始裁片写 `measures_contact_N.png` |

**V header 兜底（`meta.cpp`/`crop.cpp`）**：V 帧左侧可能被 UI 水印挡住、系统首格检出 `clef_not_found`；
此时 header 并串法允许"第一个墨迹块"作为起点（仅 V），header 右缘再按五线+TAB 带内跳过横线的
空白列吸附（最多回退 28px；起点已是空白列则不动），保证调号/拍号被裁掉又不切到首个音符。
V 的 header 窗口放宽到 13deg、墨带 pad 至少 1.2deg（拍号 4/4 上下叠、比谱表高，旧 10.5deg 窗口会把它
截在 window 外）；实测 hanabi 系统首格的时间拍号被裁掉、首音完整。

**灰度归一（`system/preprocess.cpp::to_gray`）**：谱线/小节线必须是黑色（低亮度且近中性）。转灰度时按 RGB
色度归一：`max(R,G,B)-min(R,G,B) > 8` 的彩色像素按亮度二值化（亮→纸白、暗→墨黑），使彩色 UI 叠色
（黄色小节高亮、青/蓝播放头、蓝进度条）不会参与"暗列/暗行"判定——播放头不会被当成小节线切分小节，
黄色高亮下的暗色谱线恢复为墨；近中性像素（纸/墨/灰线/抗锯齿）保持原灰度。

## 4. SkeletonOptions / 阈值配置与失败语义

```cpp
struct SkeletonThresholds {          // 8 组、136 个阈值，默认值=层内实测常量
    CommonThresholds common;         // deg 估计/线 run/墨迹
    LinesThresholds lines;           // 五线/TAB 组配对
    SplitThresholds split;           // 小节切分（run 合并/TAB 覆盖/装饰线）
    CropThresholds crop;             // 裁片外扩/上限/header 裁除
    HeaderThresholds header;         // 谱号/调号/拍号
    MarksThresholds marks;           // 小节线/反复/xN/ending/navigation
    PrintedThresholds printed;       // 印刷号五道闸
    CountThresholds count;           // 多小节休止计数大字
};
struct SkeletonOptions {
    bool enable_ai_review = false;   // M2 恒 false
    bool video_scale = false;        // V 类（CLI 按 class 设置）：字形/位置带换视频尺度
    int max_pages = 64;
    int max_measures = 4096;
    SkeletonThresholds thresholds;   // 默认=实测常量；CLI 从 configs/skeleton.toml 覆盖
};
Result<SkeletonOptions> load_options(const common::Json& config);  // [skeleton] 段
```

- 配置：`configs/skeleton.toml` 与 `SkeletonThresholds` 一一对应（139 键 = 3 options + 136 阈值，
  每个键有唯一消费者；单位 deg/px 写进键注释）。`load_options`：缺键/坏类型回退默认，
  类型严格（bool/int/double 不隐式互转），未知键忽略；CLI 的合并配置包含该文件，
  **不带 `--config` 也生效**；`video_scale` 在 load 后按 class 覆盖。
- 默认配置下行为与 M2 冻结结果逐字节一致（P 三曲 skeleton.json 回归验证）。
- 单系统失败：warning 后继续；整页无系统：`no_system` warning；**所有页都无系统/无裁片** →
  `E_SKELETON_FAILED`（`kSkeletonFailed`）。
- 判不准不猜：谱号/调号/拍号读不出 → Unknown + `clef_unknown/key_unknown/time_unknown`；
  印刷号不可读 → `printed=0` + 原因码；计数不可读 → `multi_rest_count=1`。
- 常用 warning code：`no_system`、`no_barlines`、`printed_chain_broken`、
  `printed_jump_unexplained`、`repeat_count_unreadable`、`ending_pass_unreadable`、
  `repeat_unclosed`（反复 start 没配上 end，例如 V 视频截断/页面范围不足，不失败）、
  `time_uncertain`、`crop_scaled`、`max_pages_exceeded`、`max_measures_exceeded`。

## 5. 导出（dump / review）

`dump(result, DumpOptions{dir, json, images})`：

```
skeleton.json                 # schema_version=1；meta(systems/clef/key/time/barlines/
                              #  repeat_counts/endings/navigations/multi_rests) + measures + warnings
measure_XXX.crop.png          # 每个显示格裁片
```

`review_dump(set, result, DumpOptions{dir, images, json})`（平铺，无 stage 子目录）：

```
page_XXX.systems.png          # 绿=系统带，蓝=小节框，橙=header，红=warning，黄=multirest
page_XXX.measures.png         # Mxx/#printed/multi_rest_count
systems_contact.png / measures_contact.png
annotations.skeleton.json     # rect/label/kind/reason，确定排序
```

CLI：`aiaomr run --until skeleton --dump ... --review --review-root ... --review-group ...`。
`annotations.json`（purify）与 `annotations.skeleton.json` 分开命名，不互相覆盖。

## 6. Assessment 门（P 3 单元 / hanabi）

- P：kletka / night_dancer / old_man_and_sea（truth_scope 限印刷 1–38）。
  门：`measure_count`（sum）、`system_count`、`structure_f1`（P0 marks，人工核对图面；
  kletka 的反复 GP5 无标志，按图面 expected）、`clef_key_time_ok`、`multirest_exact`、
  `crop_ok`、`deterministic`、`fatal_free`；printed/system 只记录。
- V/hanabi：`sum(multi_rest_count)==107` 硬门；同时看 P0 marks/printed 链/裁片非空。
- yuai/stay_with_me：dev-only smoke（页/系统/裁片非空、review 可看），不进准确率门。
- expected 文件：`assessment/<class>/<unit>/expected/skeleton.json`（语义 only，不存像素框）。

## 7. 已知边界（M2）

1. `configs/skeleton.toml` 已接线（S9，`src/skeleton/config.cpp`；CLI 合并该文件；
   缺键回退默认、坏类型报错）。新增阈值必须同时加键与消费者。
2. V/hanabi：显示格 69 / `sum=107` 已达标；仍有 1 格印刷号 104 因播放头粘连未读出
   （`printed=0` + 链 warning，不猜），V header（调号/拍号）不硬门。
3. review 的 marks 像素位置是 M2 hook（barline=格右界、其他=格上方），等 S3 输出位置后替换。
4. 裁片超 `max_crop_px` 只 warning 不缩放；S 类未验证。
5. 全页大图依赖 P 净化 8192 长边；4096/denoise 下细线会丢。
6. `meta.multi_rests.first_measure` 是印刷号（无印刷号时退回显示格 index）；与
   `BarlineMark.measure`（显示格 index）语义不同，api.hpp 有注释。
7. hanabi 拼接页 sys4 的裁片只有 2 根 TAB 弦（purify 选帧缺陷，见 M2 review §5）。
