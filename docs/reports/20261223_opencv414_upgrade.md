# OpenCV 4.10.0 → 4.14.0 升级（2026-12-23）

用户确认选 **4.14.0**（不追 5.x）。已切换 canonical vendor 并合入最小代码改动；4.10 树保存在
`third_party/opencv-4.10.0` 供回滚。升级本身是 **decode 收益 + 小幅净胜**，不是数量级翻盘。

## 1. 版本与包

| 项 | 4.10.0（原） | 4.14.0（现） |
|---|---|---|
| 发布日期 | 2024-06-03 | 2026-07-19 |
| 官方安装包 | `opencv-4.10.0-windows.exe` | `opencv-4.14.0-windows.exe`（203,030,799 B，SHA-256
`5f266a8b…469be63` 已核） |
| World DLL | `opencv_world4100.dll` 61.7 MB | `opencv_world4140.dll` 76.1 MB |
| 运行库 | IPP 2021.11.0 / libjpeg-turbo 3.0.3 / libpng 1.6.43 | IPP 2026.0.0 / libjpeg-turbo 3.1.2 / libpng 1.6.57 |
| 路径 | `third_party/opencv` | `third_party/opencv`（4.10 备份 `third_party/opencv-4.10.0`） |

4.14 在 `third_party/opencv` 解压扁平化后约 964 MB（`build/` + `sources/`），布局与 4.10 相同，
CMake `find_package(OpenCV core imgproc imgcodecs)` 与 DLL glob 无需改动。

## 2. 代码改动（2 个文件）

- **`src/common/image.cpp`**：`decode_image` 在 OpenCV ≥ 4.11 时改用
  `IMREAD_COLOR_RGB`（4.11 起支持；4.14 可用），直接得到 RGB 并 `assign` 到 `Image::pixels`；
  < 4.11 保留原 `IMREAD_COLOR` + `cvtColor(BGR2RGB)` fallback（4.10 单独编译验证通过）。
  最小路径仍保留 Mat + `Image::pixels` 两个全尺寸缓冲，峰值内存基本不变（约 630 MB microbench）；
  省掉的是整帧 BGR→RGB 转换。
- **`tools/fetch_deps.py`**：固定 `OPENCV_VERSION=4.14.0`、官方 URL、SHA-256 校验；解包到临时
  目录后把顶层 `opencv/` 扁平化到 `third_party/opencv`；已有同版本直接复用，已有不同版本
  要求显式移走（不静默换库）。本次 4.10 备份由手工重命名保留。
- 校准 registry：`image.cpp` 行号使 `sr-017` 148→159，已按流程 `calibration_registry.py --build`
  重建（`tools/calibration_registry.json`、`docs/spec/calibration_registry.md`）；无阈值/px 改动。

## 3. 验证

- **C++ 测试 8/8 套件：252 cases / 14,131 assertions 全过**；pytest 82 passed；health **7/7**
  （layers/format/config_defaults/spec_counts/units/registry/px）；`git diff --check`、format 通过。
- **72 页 decode 微基准**（610.5 MP）：4.10 BGR+cvtColor 3,213.3 ms → 4.14 RGB **2,939.3 ms
  （−274.0 ms，−8.53%）**；**610,480,082 像素逐字节一致（0 diff）**；峰值 ~630 MB 无变化。
- **138 dump（11 单元 `--until staff --dump --dump-level json`）**：123 个逐字节一致 +
  11 个 `purify/report.json` 仅 duration 不同 + **4 个 `staff/head_decision_trace.json`**
  观察性差异（night_dancer 34、staff_gallery 1,756 处、da_shi 234、yuai 22；稳定可复现）。
  这 4 个 trace 是 observation-only（`trace_json.hpp`），最终 `staff.json` / `measure` JSON /
  **GP5 10/10 全部不变**；measure 层 223 文件同样只剩这 4 个 trace + timing 差异。
- **GP5**：10 write 单元 10/10；最终 A/B 60/60 命中冻结基线。
- 未重跑：C3 core/full、B1 truth（时间原因）；C4 仅 registry health 重建后通过；review PNG
  未逐像素比较（非下游语义门）。

## 4. 最终干净 A/B（11 单元，3 reps，base/opt 交替，`--until write`）

base = 4.10 frozen `aiaomr_pre414.exe`（SHA-256 `1C3E0CE0…FF99`）；
opt = 4.14.0 当前 vendor 重建 `aiaomr`（SHA-256 `B383FA1E…D06`）。

| 阶段 | 4.10 base | 4.14 opt | 变化 |
|---|---:|---:|---:|
| decode | 3,313.5 ms | 2,967.4 ms | **−346.1 ms（−10.45%）** |
| purify | 5,571.0 ms | 5,724.3 ms | +153.4 ms（+2.75%） |
| skeleton | 2,694.0 ms | 2,700.4 ms | +6.4 ms（噪声） |
| staff | 2,638.2 ms | 2,634.4 ms | −3.8 ms（噪声） |
| measure | 1,558.0 ms | 1,558.0 ms | 0 |
| **total** | **16,127.8 ms** | **15,941.5 ms** | **−186.3 ms（−1.15%）** |

独立复测与 spike 三轮结果一致方向：decode −0.31～−0.35 s，total 约 −0.6%～−1.2%（窗口/rep
差异），purify 回退约 +0.12～0.26 s。

## 5. purify 回退根因（4.14 已知代价）

3 V 单元同 instrumentation 对比（3 reps）：`ui.downscale`（`cv::resize(INTER_AREA)` 到 1536）
**+19.9 ms（+16.2%）**；`color.resize_rgb` +31.2 ms（+15.5%）；`color.downscale_rgb` +19.6 ms；
其余 tint / Otsu / to_gray / content box / stitch / ink_bounds 基本持平（tint 反而 −10 ms）。
`OPENCV_IPP=disabled` 后仍 +14–16%（resize_rgb），确认主要是 4.14 `resize`/imgproc 变化而非
IPP。**4.10 更快的是 `INTER_AREA` 的 3-channel downscale**；这是 4.14 的净代价，暂不做自写
resize（会引入语义/优化风险）。可选 follow-up：为 UI-mask 1536 缩略图做 box-filter/复用
其他缩略图（须 138 dump/GP5 验证）；不采用标量 tint loop（已测更慢 +386 ms）和禁用 IPP。

## 6. 回滚与后续

- **回滚**：把 `third_party/opencv-4.10.0` 重命名回 `third_party/opencv`，还原
  `src/common/image.cpp`/`tools/fetch_deps.py` 两个文件即可（旧二进制
  `build/tmp/rest_opt/bin/aiaomr_pre414.exe` 保留做 A/B）。
- 4.10 树仍在本地 `third_party/opencv-4.10.0`（未入 git）；`third_party/cache` 中的安装包
  由 fetch_deps 管理。
- 后续如继续追总时长：优先 `T5 decode` 预取/并行（4.14 已有 decode −0.35s 基础）；若想收回
  purify +0.15s，可研究 UI-mask 缩略图下采样替代路径。`C3/B1` 在正式对外发布前建议补跑。
