# purify — 输入净化层设计

> 状态：Draft v0.1（2026-11-12）。上级架构见 [outline.md](outline.md) §1.3；本文件只定义本层内部结构。
> 实现细节/算法/参数见 [spec/purify_spec.md](../spec/purify_spec.md)。
> 目标：把识别出的 P/V/S 输入整理成干净、可定位的页面；**不做乐谱语义**。

## 0. 范围

- 输入：一帧或一叠帧（`Image`）+ `ImageProfile`（class/instrument/rows）。
- 输出：`PurifiedSet`——净化后的页面、每页内容区域、净化报告与警告。
- 只做机械图像处理：方向、裁剪、去噪、去 UI、对齐、去重、拼接。
- 非目标：谱线/谱号/音符识别、AI 调用、裁切小节、生成 IR。

## 1. 数据契约

```cpp
enum class PurifyClass { P, V, S };   // 来自 ImageProfile.cls；Unknown 不允许进入本层

struct Mask {
    int width, height;
    std::vector<uint8_t> bits;   // 0=可用，255=UI/无证据
};

struct PurifiedPage {
    Image image;              // 净化后的整页（RGB）；已裁白边，页面坐标=image 坐标
    Mask mask;                // 可选证据，默认空；255=UI/无证据，0=可用
    int index;                // 从 0 开始
    std::string source_id;    // 原始文件名/帧号，用于追溯
};

struct PurifyWarning {
    std::string code;         // 例：deskew_skipped / mask_partial / low_overlap
    std::string message;
    std::optional<Rect> where;
};

struct PurifyReport {
    PurifyClass cls;
    std::vector<PurifiedPage> pages;  // 与 PurifiedSet.pages 同步的摘要
    std::vector<PurifyWarning> warnings;
    int input_frames{0};
    int dropped_frames{0};
    double duration_ms{0};
};

struct PurifiedSet {
    std::vector<PurifiedPage> pages;
    PurifyReport report;
};
```

约定：

- 页面 `image` 已按内容框裁掉黑边/UI/纯白边：页面坐标即乐谱区域，供 skeleton 直接定位。
- 输出 `image` 的宽高与像素格式固定（RGB、8-bit）；不保留裁剪前的坐标，除非在 `source_id` 记录。
- 一帧输入输出一页；V/S 多帧输入可输出一页或多页；`report` 必须说明帧数/丢弃数。
- 失败时保留原图作为 page（`warnings` 记原因），不返回空集。

## 2. 目录与文件

```
include/aiaomr/purify/
  api.hpp                  # 唯一 public 头
src/purify/
  normalize/
    color.cpp/.hpp         # 彩色->灰度/RGB 统一（保留 RGB 输出）；median_denoise（原 denoise）
  crop/
    content_box.cpp/.hpp   # 黑边/白边/内容区域
  deskew/
    estimate.cpp/.hpp      # 倾斜角估计
    rotate.cpp/.hpp        # 旋转 + 白底扩展
  mask/
    ui.cpp/.hpp            # 视频 UI/播放器/滚动条掩码
    overlay.cpp/.hpp       # 掩码绘制/证据
  stitch/
    order.cpp/.hpp         # 帧序/去重
    overlap.cpp/.hpp       # 重叠估计与拼接
  evidence/
    dump.cpp/.hpp          # 中间图/报告导出
```

测试（合成图在用例代码内构造，不读磁盘图片 fixture）：

```
src/purify/tests/test_main.cpp
src/purify/tests/unit/         # 内容框/去斜/页掩码/裁切/拼接：cut_plan、page_mask、
                               # page_finalize_scale、restack、side_split、system_*、
                               # video_trim 等 *_test.cpp
src/purify/tests/api/config_test.cpp              # 配置解析
src/purify/tests/api/purify_systems_api_test.cpp  # P/V/S 拼接 API 契约（合成页）
```

- `src/purify/tests/fixtures/` 当前不存在：CMake 仍定义 `AIAOMR_TEST_FIXTURES_DIR` 指向该目录，
  但本层测试不读磁盘 fixture；API 测试只用该宏上溯定位仓库根（临时产物写 `build/tmp/`）。

## 3. 框架与依赖

- C++20 + OpenCV（core/imgproc/imgcodecs）；不依赖 AI/网络。
- 图像解码由 `common::Image` 完成；本层只处理内存图像，必要时 `imencode` 输出 dump。
- 所有参数进 `configs/purify.toml`（阈值/最大边长/重叠范围）；代码内不写魔法数字。
- 容器按 AGENTS §3.3：帧/页面用 `vector`；像素 buffer 用 `vector<uint8_t>`，不用 `vector<bool>`；
  `span` 只作调用期视图，不跨调用保存；输出顺序显式排序，不依赖哈希迭代序。
- 确定性：固定插值/边界/缩放算法；不使用 SIFT/ORB 等可能随版本变化的特征；OpenCV 单线程。

## 4. 三类流程

### 4.1 P（纯净图片）

```
load -> orient -> median_denoise -> 页收口(max_side 上限 + 内容框裁白边) -> optional deskew(<=3°) -> page
```

- 单页/多页扫描图；不拼接、不去 UI。
- 只修正明显倾斜（默认 >0.5° 且 ≤5°）；超过 5° 记 warning，不强转。
- 内容框外扩 1% 后直接裁掉页面白边。

### 4.2 V（视频截图/长图）

```
frames -> ui_mask(每帧) -> frame_order -> dedupe -> stitch -> page(s)
```

- UI 掩码：播放器控件/进度条/弹幕/水印；只作为“无证据”区域的掩码，不修改乐谱像素；
  掩码覆盖超过阈值（默认 40%）→ 该帧降权并 warning。
- 帧序：优先用识别层的行框/图像内容匹配（重叠带 NCC），不依赖时间戳。
- 去重：连续帧重叠率 >0.98 时丢后一帧。
- 行模式（`stitch_domain=video_row`）：逐帧按 declared staff 行数（`declared_staff_rows` = `declared_staff_lines/5`）把 staff 线块成组为 system band（纯 staff 页如钢琴 2 行/系统也支持；块数不整除时余块单独成带留给 partial 覆盖），完整行判据 = staff 块 ≥2 且无 TAB 证据（有 TAB 依旧 staff 5 线 + TAB ≥3 弦）；跨帧同内容行按 NCC 去重；行序 = 首次出现（帧序）。
- 拼接：按重叠带做垂直拼接；接缝放在空白行（投影谷底），避免切字。重叠带内没有空白行时（`seam_no_gap`）取重叠带中点——最低墨行常是谱表间缝里仍穿过谱号/符干尾的行（V 钢琴实测：切在 treble 谱号下缘 → 谱号读不出）；中点落在谱线带内、两侧帧谱线连续，接缝不可见。
- 重叠不足（默认 <0.05）→ 不拼，输出多页并 warning。

### 4.3 S（滚动条截图/长图）

```
long_image -> detect_scroll_region -> split_overlap -> dedupe -> stitch -> page
```

- 检测滚动条/固定 UI 区域；只保留滚动内容区。
- 对长图按重叠窗口切段；用相邻段 NCC 估计重叠，逐段拼接。
- 滚动条本身不参与拼接；若滚动条被截断/遮挡内容，记 warning。

## 5. 函数与 API

public（`include/aiaomr/purify/api.hpp`）：

```cpp
struct PurifyOptions {
    bool enable_deskew{true};
    double max_deskew_deg{5.0};
    double min_overlap{0.05};
    double max_ui_cover{0.40};
    int max_side_px{4096};
    std::filesystem::path cache_dir;
};

Result<PurifiedSet> purify(std::span<const Image> frames,
                           const ImageProfile&, const PurifyOptions&);
Result<PurifiedSet> purify(const Image&, const ImageProfile&, const PurifyOptions&);

void dump(const PurifiedSet&, const DumpOptions&);   // 测试/开发 API
```

内部（示意）：

```cpp
Result<Image> orient(Image);                       // EXIF/旋转/镜像（p_flow）
void median_denoise(Image&);                       // 轻去噪（normalize/color）
Result<Rect> find_content_box(const Image&);
Result<double> estimate_skew(const Image&);
Result<Image> rotate_to_level(const Image&, double deg);
Result<MaskResult> mask_ui(const Image&);
Result<std::vector<int>> order_frames(std::span<const Image>);
Result<Image> stitch_frames(std::span<const Image>, const std::vector<int>&);
PurifiedSet finalize(std::vector<PurifiedPage>, PurifyReport);
```

- 所有内部函数不跨目录暴露；public 头只出现 `common` 与 `ImageProfile`。
- `purify(Image)` 是单帧便捷重载；多帧必须走 span 重载。

## 6. 失败、缓存与产物

- 错误码：`E_IMAGE_INVALID`（空图/通道异常）、`E_PURIFY_FAILED`（无法生成任何页）。
- 可恢复问题只记 warning：`deskew_skipped`、`mask_partial`、`low_overlap`、`frame_order_ambiguous`。
- 缓存键 = `sha256(输入帧字节) + class + 参数版本 + 层版本`；只缓存成功结果，损坏当 miss。
- dump 目录：`dump/purify/{page_XXX.purified.png,page_XXX.stitch.png,annotations.json,report.json}`；不写 mask.png。
- 不写 IR、不写 `.gp`/MusicXML、不调用 AI。

## 7. 测试与验收

- 单测：方向 0/90/180/270；内容框；倾斜 ±2° 恢复；UI 掩码覆盖率；帧序/去重；拼接接缝。
- API 契约：P 单页；V 两帧；S 长图；空/坏图错误；失败保留原图。
- 合成样本可构造；真实样本来自 `assessment/{P,V,S}/<instrument>/<unit>/`。
- 验收：
  - P：内容框 IoU ≥0.95（对人工框）；输出不含黑边/白边。
  - V/S：拼接后的小节不重不漏（人工抽查）；接缝不切音符；帧序正确。
  - 确定性：同输入两跑输出像素 sha 相同（除 dump 时间字段）。

## 8. 边界与不变量

- 不改乐谱像素内容（去 UI 除外）；不做二值化/符号检测。
- 不把多页强行拼成一页；拼页只在 V/S 且重叠足够时发生。
- 不根据识别结果裁剪单行；行定位属于 skeleton。
- 任何 warning 不阻断；只有完全无法产出页才报错。

## 9. 开放问题

1. V/S 的帧数上限与内存策略（先流式，还是全部载入）。
2. 拼接是否做色彩/亮度均衡；当前只做几何拼接。
3. S 的“滚动条长图”与 V 的“视频长图”边界需用样本校准。
4. 是否引入特征匹配做大幅位移；当前先用投影/NCC，保持确定性。
