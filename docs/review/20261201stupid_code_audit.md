# “过于愚蠢的代码”审计（2026-12-01）

> 范围：`src/`、`include/`、`tools/`、`python/aiaomr_assess/` 的生产代码（排除 `tests/`、`third_party/`、`build/`、`archive/`）。
> 方法：按层并行静态审计 + 关键条目回原文逐行复核；实际运行了 4 个只读检查脚本。
> 结论一句话：**没有会崩的 P0，但有一批“看起来接上了、其实没接上 / 两份实现里错了一份”的代码；最蠢的几处会静默写错乐谱或让安全网永久关闭。**
> 后续：P1 与 §5 的 C1–C2 已修，目录结构清理见 [20261201p1_fix_plan.md](../plan/20261201p1_fix_plan.md)；C3–C5 也已在本轮完成。

## 0. 结论

| 级别 | 数量 | 说明 |
|---|---:|---|
| P1（会静默产错数据/让保护失效） | 6 | 整小节休止时值、休止 x 坐标、evidence 漏平移、`--class` 不校验、mask 安全网分母错、covered 计数下标错 |
| P2（配置骗人/白算/死代码） | ≈20 | 见 §2–§4 |
| P3（一行级残留） | 若干 | `if (true)`、无效表达式、重复注释等 |

三个最该先删/改的点：

1. `src/writers/score_doc/rhythm_events.cpp:266-273`：3/4、6/8 的整小节休止写成 3840 tick（正确实现就在同文件 299 行）。
2. `src/writers/score_doc/rhythm_events.cpp:265`：休止 x 用 `crop.image` 归一化的比例去乘 `staff_image` 宽，系统首格整体右移。
3. `src/measure/staff/symbols/merge.cpp:104`：多 staff 行合并时其它符号都平移了，只有 `evidence` 没平移。

## 1. 真正会出错的地方（P1）

### 1.1 整小节休止在 3/4、6/8 被写成全休止（3840 tick）

`src/writers/score_doc/rhythm_events.cpp:266-273`：

```cpp
if (rest.full_bar) {
    const int bar_ticks = measure_ticks(crop.time_beats, crop.time_beat_type);
    if (const auto whole = duration_for_ticks(bar_ticks); whole.has_value()) {
        event.duration = *whole;
    } else {
        event.duration = *duration;   // duration = rest_kind_duration(kWhole) = whole
    }
}
```

`duration_for_ticks`（同文件 25-44 行）只认 3840/1920/960/… 这些**不带附点**的时值。3/4 的 `bar_ticks=2880`、6/8 也是 2880，全部落到 else，返回整小节 3840 tick；而 299 行的 `whole_bar_rest()` 本来就会用附点二分休止精确配平 2880（多小节休止路径已经在用它，`rhythm.cpp:160-168`）。

后果：所有 3/4、6/8 曲子的整小节休止拍 `duration_sum_mismatch` + `duration_overflow`，`--strict` 直接拒写。

修法：full_bar 分支直接 `whole_bar_rest(bar_ticks)`，取不到再退回 `*duration`。

### 1.2 休止 x 的坐标系混用

`rhythm_events.cpp:265`：

```cpp
event.x = staff_page_x(crop, rest.x_ratio * staff_width(crop));
```

`RestData.x_ratio` 的定义是“框中心 / `crop.image` 宽”（`src/measure/staff/rests.cpp:317-320`，`include/aiaomr/measure/api.hpp:135`），但这里乘的是 `staff_image.width`（`rhythm_events.cpp:72-80`），再被 `staff_page_x` 加上 `staff_local_box.x`（63-70 行）。skeleton 的 header/签名切线会让 `staff_local_box.x = shift`、`staff_image.width = W - shift`，于是系统首格的休止整体偏移 `shift * (1 - ratio)`（几十 px，远超 0.75deg 容差）。x 是 beat 排序键，误差足以把休止排到本应在它之后的音符后面。

修法：`crop.box.x + rest.box.x + rest.box.width / 2.0`，删掉只为休止存在的 `staff_width()`。

### 1.3 多 staff 行合并漏平移 `evidence`

`src/measure/staff/symbols/merge.cpp:44-104`：notehead/stem/beam/flag/connector 全部做了 `+= dx/dy` 和下标重映射，accidentals/dots 走 `append_shifted_extras`，唯独 104 行：

```cpp
merged.evidence.insert(merged.evidence.end(), part.evidence.begin(), part.evidence.end());
```

`evidence.box` 还是行内坐标。`audit_masks.cpp` 用 `symbols.evidence` 填 symbol mask、CLI review 用同一个框画图，双谱表格子全部偏移；而 `rests.cpp:174-178` 的同类合并是平移了的。

修法：逐条 `evidence.box.x += dx; evidence.box.y += dy;` 后插入。

### 1.4 `--class` 路径不校验 profile，Unknown 谎报 confidence=1.0

`src/recognition/api.cpp:162-180`：

```cpp
profile.confidence = 1.0;
profile.provider = kProviderClassHint;
...
return profile;               // 从不调用 validate_profile
```

`include/aiaomr/recognition/api.hpp:38` 写的是“已知类=1.0，Unknown/回落=0”，`:36` 写 `string_count 4..12`。实际：

- `--class Unknown` 写出 `confidence=1.0`，与本层另一条路径 `profile_from_parsed` 的语义相反；
- `--strings 13` 返回一个 `validate_profile()` 自己会拒绝的 profile（AI 两条路径都调了校验，唯独用户直输这条不调）。

修法：函数末尾补 `validate_profile`，`confidence` 改 `cls == kUnknown ? 0.0 : 1.0`，`string_count` 非法直接报错。

### 1.5 mask 覆盖率分母用错，`mask_blindspot` 安全网永不触发

`src/measure/audit/audit_metrics.cpp:57-77`：

```cpp
const int valid = cv::countNonZero(valid_region);     // 行区带“面积”，含全部纸白
...
const auto ratio = [valid, &valid_ink](const cv::Mat& mask) {
    ...
    return static_cast<double>(cv::countNonZero(both)) / valid;
};
```

注释和 `api.hpp:320` 都写“分母只用内容墨迹/已检符号数”，实际分母是条带面积。符号掩码永远只占条带一小部分，于是 `audit/internal.hpp:28-29` 的 `kMaskSuspiciousSymbolRatio=0.60`、`kMaskSuspiciousTotalRatio=0.90` 不可达，`audit.cpp:79-92` 的 `mask_blindspot` 等于关闭，`mask_coverage_hard` 也失去“覆盖率”含义。

修法：分母用 `countNonZero(valid_ink)`；或把字段改名 `*_of_zone_area` 并重新标定阈值。

### 1.6 `record_covered` 漏了 top 段偏移

`src/purify/stitch/row_residual.cpp:305-313`：

```cpp
record_covered(residual_tops[top_slot],
               top_fragments[residual_tops[top_slot]],
               ...);                                    // ← 少了 bottom_fragments.size()
used[residual_bottoms[bottom_slot]] = true;
used[bottom_fragments.size() + residual_tops[top_slot]] = true;   // 5 行后写法是对的
```

`record_covered` 做的是 `covered_flags[partial_index] = true; ++covered_count;`（`row_coverage.cpp:235-239`），而 `covered_flags` 的布局是 `[bottom... , bottom_size + top...]`（`row_coverage.cpp:110/193`）。这里把某个 bottom fragment 标成 covered、top 标志保持 false、`covered_count` 重复自增。目前 `covered_flags` 在合并前已无人再读，所以只污染 `row_assembly_report` / `assembly.metrics.covered` 等诊断数字——但它是确凿的复制粘贴漏项。

修法：`bottom_fragments.size() + residual_tops[top_slot]`。

## 2. 配置与注释在骗人（P1/P2）

### 2.1 `measure::load_options` 根本不读 config

`src/measure/config.cpp:9-23`：

```cpp
const common::Json* section(const common::Json& config) { ... }   // 死函数
Result<ReadOptions> load_options(const common::Json& config) {
    (void)config;
    return ReadOptions{};
}
```

而 `include/aiaomr/measure/api.hpp:621-623` 写“从合并后的 config JSON 读取 `[measure]` 段……与 `configs/measure.toml` 的键一一对应”，`:570` 写“算法阈值：`configs/measure.toml` 的键与字段一一映射”。实际 `configs/measure.toml` 只剩 `[measure.rests]`（由 `load_rest_options` 读），其余阈值全部内聚成常量。`section()` 是死代码，`Result<>` 永远不会失败。

这不是“将来会漂”，是**公共头在描述一个不存在的契约**。修法：删 `section()` 与 `config` 形参，同步改 api.hpp 两处注释。

### 2.2 CLI 静默覆盖用户 TOML，且 `stitch_domain` 是死键

`src/cli/pipeline_stages.cpp:68-74`：

```cpp
if (run.stitch_domain_arg == "scan") { ... }
else if (run.stitch_domain_arg == "video_row") { ... }
else { options.stitch_domain = purify::StitchDomain::kOrderedSequence; }
```

`RunOptions.stitch_domain_arg` 的默认值就是 `"ordered_sequence"`（`src/cli/options.hpp:48`），所以 else 分支恒成立——`purify::load_options` 读出的 `[purify.stitch] stitch_domain`（`src/purify/config.cpp:52-60`）永远被覆盖。用户改配置不生效，正是仓库自己文档点名的“看着对的配置”。

同函数 112-118 行还无条件把 P 类的 `enable_denoise` 改成 false、`min_deskew_deg` 抬到 ≥2.0，覆盖 `[purify.clean]` / `[purify.deskew]`；而 57-58 行的注释写着“纯编排参数装配，不含业务判断”。80-82 行注释说“配置里逐类打开也算数”，但 `purify::load_options` 并不读 `detect_systems` / `restack`。

修法：`stitch_domain_arg` 默认空串，非空才覆盖；P 类画像移进 purify 的 class profile；要么让 purify 解析配置键，要么删掉注释与 `|| options.*`。

### 2.3 流式净化无条件整页深拷贝

`src/purify/api.cpp:240`：

```cpp
common::Image effective_frame = frame;      // 即使不需要缩放也先拷一份
```

`include/aiaomr/purify/api.hpp:207-211` 承诺流式入口“峰值内存从全部原图+全部净化页降到单页原图+已净化页”，CLI 确实走这条路径（`pipeline_stages.cpp:206`）。P 类页长边可达 8192，`8192×8192×3 ≈ 201 MB`，每页白拷一份；批量入口 `api.cpp:104-105` 反而专门注释了“避免整页拷贝”。

修法：用 `const common::Image*` 指向 `frame`，仅在需要放大时指向局部 `base`。

### 2.4 header 切线把 `end_pad_deg` 硬编码成 0.4

`src/skeleton/api/header_cut.cpp:175-176`：

```cpp
// end_pad_deg 默认 0.4；本函数签名不带 thresholds，按默认值折算。
const int end_pad = static_cast<int>(std::lround(0.4 * system.deg));
```

`meta.cpp:335` 用的是 `thresholds.header.end_pad_deg * deg`。配置一改，proposal（读配置）和下刀位置（读 0.4）就分叉；注释本身就是“我知道这里错了但没修”的自证。

修法：`cut_system_header` 传入 `const SkeletonThresholds&`（调用点 `system_plan.cpp:126` 现成有）。

### 2.5 `write.done` 与 `run.finished` 已实质漂移

`src/cli/pipeline_measure_stages.cpp:394-427`：同一 run 里

- `write.done.data.lossy_reasons` 是 `[{code,message}]` 数组（399-405 行）；
- `run.finished.data.lossy_reasons` 是 `written.lossy_reasons.size()` 整数（427 行）。

按事件流回放时最后一次写入会把它覆盖成 `3` 这种数字，而 `python/aiaomr_assess/cli_run.py` 读的是 list 语义。另外默认 `--until write` 的 `run.finished` 只有 6 个字段，丢掉了 `measure.done` 的 `cells/columns/notes/rests/abstained/failures/audit_*`，与 `--until measure` 路径（328-332 行）schema 不同。

修法：抽 `write_summary()`，两个事件共用；`lossy_reasons` 统一成数组。

## 3. 白算/空转（P2）

| 位置 | 问题 | 代价 |
|---|---|---|
| `src/skeleton/api/row_detect.cpp:219` | `ink_extents(gray, cut)`（全页扫描）放在 `staff_start × tab_begin × count` 三重循环最内层；宽度闸不过时 `continue` 继续枚举，下个候选再扫一遍 | V 兜底页最常见的失败路径上反复全页扫描 |
| `src/purify/stitch/row_coverage.cpp:126` → `row_residual.cpp:215` | `plan_partial_merge` 先当 bool 用（内部会拼整条合成长条 + 竖线全列扫描），几十行后又原样重算一次 | 候选配对的全部重活 ×2 |
| `src/purify/stitch/row_assembly.cpp:33-44` | 排序比较器里现算 `hex8(content_hash_bytes(sample.pixels))` + 拼 string；`FragmentInfo::content_hash` 早就存了 | O(n log n) 次全图 FNV，约几百 MB 纯 hash |
| `src/measure/staff/rests.cpp:373-375` | `find_components` 已 `to_gray`+Otsu（`rest_candidates.cpp:265-268`），函数末尾再做 `to_gray`+`binary_ink`；`rest_template.cpp:144-147` 还有一次灰度+滞后二值 | 同一张裁片每格 3 次灰度化、2 套二值化 |
| `src/purify/stitch/system/sequence.cpp:129` | 每个重叠带里 `to_gray` 整帧；`align_band_shift` 内部再转两次（205-206 行） | 每带最多 3 次整帧灰度 |
| `src/measure/staff/connector_scan.cpp:222-245` | 每个符头对 clone 一块 ROI 再跑 `connectedComponentsWithStats` | n²/2 次标注，相邻 ROI 大面积重叠；一次全局 CC + label 查表即可 |

### 3.1 顺带确认的小 bug

- `src/writers/score_doc/rhythm.cpp:225-229`：休止分支 `continue` 前不清 `previous_notes`，休止之后的 tie 可能连到休止之前同弦音，把休止写成“不发声的延续”，且校验只查品相同、不报 lossy。
- `src/writers/score_doc/rhythm_events.cpp:234-255`：无符干符头分支不查 connector（永不置 `tie_in`），双附点判定用 `head.dot_count`，有符干分支用 `confirmed_dot_count`，两份规则已漂移。

## 4. 死代码 / 脚手架（P2/P3）

| 位置 | 内容 |
|---|---|
| `src/purify/stitch/row_fragments.cpp:146` | `if (true) { ... }`，块体应无条件执行；残留条件让读者以为有分支 |
| `src/measure/staff/beam/adaptive.cpp:101` | `std::min(options.stem_width_max_deg, ...)` 单独成句，结果被丢弃；与 98-99 行逐字相同 |
| `src/measure/staff/rests.cpp:328-331` | 第二次 `tab_clear` 的输入与 267 行完全相同 → 恒真，`rest_tab_overlap_post` 永不会产出；注释还在宣称“保证后置不变量” |
| `src/skeleton/meta/measure_signatures.cpp:270-272` | `continue` 本意只跳调号，实际把同行的拍号字形块也跳过了（`time_box` 在 283 行之后） |
| `src/skeleton/meta/meta.cpp:144` | `int dot_weight = 1;` 然后 `dots += dot_weight;`，变量从不变化 |
| `src/skeleton/meta/meta.cpp:370-389` | 同一组 staff 行先用循环数一遍 `staff_row_count`，再原条件重建 `staff_rows`；两处条件可漂移 |
| `src/skeleton/meta/meta.cpp:178-180` | 调号/header 链的注释写了两遍，第二遍覆盖第一遍 |
| `src/skeleton/system/printed_chain.cpp:108-118` | 生产路径 `detect_printed_chain` 白算 evidence 后丢弃；`printed_glyph_evidence` 全仓 2 处引用（声明+定义），零调用 |
| `src/purify/stitch/system/merge.cpp:356` | `has_frame_merge_candidate` 声明+定义 2 处、零调用；注释还声称行模式复用它 |
| `src/cli/pipeline.cpp:109-113` | `until` 已被限死 6 个值，走到这里只可能是 `"purify"` → 条件恒假，且错误文案“M4 未实现”已过期 |
| `src/cli/pipeline_measure_stages.cpp:118` | `if (until == staff || measure || write)` 恒真（skeleton 已在上游早退） |
| `src/skeleton/api/header_cut.cpp:131/190` | `max_back = max(40, 3*deg)` 同一函数两处魔数 |
| `src/measure/config.cpp:9-15` | `section()` 死函数 |

## 5. 检查器/工具：门自己坏了（本次实跑）

| 命令 | 实测结果 | 问题 |
|---|---|---|
| `.\.venv\Scripts\python.exe tools\check_layers.py` | exit 0 | 正常 |
| `.\.venv\Scripts\python.exe tools\check_spec_counts.py` | **exit 1**，stderr“spec 缺少…（N 个阈值）” | 正则盯的是已删掉的旧措辞（spec 现在是 `// 8 组阈值`、`配置面只保留 24 键`），脚本连计数都没跑就退出 |
| `.\.venv\Scripts\python.exe tools\check_config_defaults.py --quiet` | **exit 1**，12 条 `purify.toml:*` MISMATCH | 映射提取器只认 `json_value<T>` / `.get<T>`，不认 purify 的 `value<T>(*table, "deskew", "enable_deskew", field)`；12 条全是误报 |
| `.\.venv\Scripts\python.exe tools\check_format.py` | exit 1 | 仅 `system/internal.hpp`、`system/sequence.cpp` 两份 WIP 未格式化，属预期 |

另外三处“检查器无法失败”：

- `tools/check_gallery_heads_truth.py:91-95`：truth 小节一个都没匹配到 cell 时 `continue`，最后 `total_* = 0` → 打印 `recall=0.0000` 并 **exit 0**；换页/编号偏移/dump 过期都会被当成通过。
- `tools/check_gallery_accidentals_truth.py:141`：默认窗口写死 bar 60–66，窗口内没有小节时 `checked 0 bars, failed 0` → exit 0。
- `tools/assessment/run_cli_matrix.py:20/34/63/68`：`--exe` 只做存在性检查，`cases()` 仍用全局 `EXE = build/src/cli/Release/aiaomr.exe`，实际跑的是另一个二进制。
- `python/aiaomr_assess/harness_audit.py:207`：`fp_unknown` 初始化后从不自增，JSON 里恒 0，`fp_legacy_raw` 求和里这一项是常数。

## 6. 与 2026-11-29 审计对比

已修：

- 4 个 rest 死配置键、`thumbnail_format`、`enable_ai_review` 已从 TOML/struct/parser/分支删除；
- `value_of` ×5、`rect_json` ×5 已收口（全仓已无同名重复）；
- `stitch_systems_rows`（637 行）、`skeleton/api.cpp`（1275 行）已拆成多 TU，当前最大生产文件 491 行。

仍存/新增：

- `detect_band_header` 仍 316 行（`meta.cpp:37-353`），五种职责共用一个游标；
- `assemble.cpp` 309 行、`validate` 209 行、`build_cell_rhythm` 209 行；
- 本文 §1 的 6 个 P1 都是这轮新发现（大多在 M3/M4 新代码里）。

## 7. 建议顺序

1. **先修 6 个 P1**（都是几行改动）：`whole_bar_rest`、休止 x、evidence 平移、`validate_profile`、mask 分母、`record_covered` 下标。
2. **配置单源**：measure loader 与 api.hpp 二选一；`stitch_domain_arg` 改空默认；P 类画像移进 purify。
3. **检查器加自检**：0 样本/0 断言必须 exit 2；`check_spec_counts` 与 `check_config_defaults` 修正则并进 CI。
4. **最后拆函数**：`detect_band_header`、`assemble.cpp`、`build_cell_rhythm`（拆之前先把 §1 的行为用测试钉住）。

## 8. 方法与局限

- 7 个按层并行审计（recognition/common、purify、skeleton、measure、writers、cli、tools/python），每条结论回原文确认过行号；本文只收录复核过的条目，子代理报告中无法复现的推断已剔除。
- 没有跑 clang-tidy/IWYU（本机未安装，且 `build/ninja/compile_commands.json` 不存在）；未使用参数、未使用 include 未系统检查。
- 没有完成当轮构建与 ctest：`cmake --build --preset dev-cli` 在本次沙箱里超过 4 分钟无输出后被终止，**本文所有结论均为静态审计 + 3 个只读脚本的实跑结果，不含运行时验证**。
- “愚蠢”的判定标准：会静默产错数据、让保护/检查失效、或让读者对行为产生错误预期；纯风格问题不收录。