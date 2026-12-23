# 双向 P0 实施结果：purify UI 掩码数据流 + skeleton 页预处理融合（2026-12-23）

两路并行开工，写作用域隔离：skeleton 一路在主 worktree；purify 一路在
`build/tmp/wt_purify_p0`（detached HEAD `0238b5d`，独立 `build/ninja`，通过 junction
使用同一 `third_party`/`assessment/V`）。两路最终都完成了输出等价验证，lead 在串行干净
窗口重跑集成 A/B；purify 的最终 patch 只保留可证明等价的 UI-mask 数据流改动。

- skeleton 代码提交：`19542cc` `perf(skeleton): 融合纸底归一化与页级阈值扫描`
- purify 代码提交：本报告同提交（purify UI 掩码矩形数据流）
- 基线 binary（P0 前，HEAD `0238b5d`）：`aiaomr_pre_p0.exe` SHA-256
  `6b7092d02b75529f2ac8e795c94770402520c5bf72ef63d57183213fa649b9a5`
- 集成后 binary：`5fc599358b3f1b057152056c6304391008fa39169926e206c49fcdd85b2cf1f2`

## 1. 干净集成 A/B（11 单元，3 reps，base/opt 交替，`--until write`，stay=measure）

| 阶段 | P0 前 | 集成后 | 变化 |
|---|---:|---:|---:|
| total 中位合计 | 19,820.5 ms | 18,875.5 ms | **−4.8%** |
| skeleton 中位合计 | 3,584.9 ms | 3,057.6 ms | **−14.7%（−527 ms）** |
| purify 中位合计 | 7,672.0 ms | 7,349.9 ms | **−4.2%（−322 ms）** |
| ├ V purify | 5,886.0 ms | 5,570.7 ms | −5.4% |
| └ P purify | 1,786.1 ms | 1,779.2 ms | −0.4% |
| decode / recognition / staff / measure | — | — | 变化在噪声内 |

skeleton 逐单元（中位 ms，base→opt）：kletka 294.1→225.1、night 610.2→464.8、
old_man 192.5→156.3、parade 20.6→19.0、slur 206.1→169.2、staff_gallery 512.5→417.5、
da_shi 473.8→414.3、hanabi 173.8→156.6、tenshi 347.9→340.4、yuai 301.9→281.6、
stay 451.4→412.7（全部下降；P 大页降幅约 18–24%）。

purify 逐单元（中位 ms，base→opt）：stay 1597.7→1321.9（−17.3%）、hanabi 450.3→420.5、
yuai 1002.0→949.4；tenshi 1365.0→1409.2、da_shi 基本持平（同轮噪声）；
纯 mask 改动不触碰像素判定，逐单元波动属并行调度/噪声，合计方向以 −322 ms 为准。
purify 临时 profile（5 V，58 帧）基线 `prepare_frames` 2,321.9 ms：
tint 755.2、ui_mask 575.4（downscale 212/stats 194/gray 29/mask build 58/coverage 68）、
content_box 415.8、ink_bounds 229.2、frame copy 154、whiten 114；改动直接消掉的是
UI mask 构建/覆盖扫描（58 ms + 68 ms）与白化前的整帧 mask 裁剪/扫描（约 108 ms）。

## 2. purify P0：UI 掩码从“整张 W×H mask”改为“并集矩形”

实现（`src/purify/mask/ui.{cpp,hpp}`、`video/{frame_prepare,frame_cleanup,internal,ui_trim}.*`）：

- `detect_ui_mask(image, build_mask=true)` 产出 `rects`（整宽行带/整高列带）与 `bbox`；
  覆盖率按“行带面积 + 列带面积 − 行×列交集”计算，和原 `mask_coverage` 同值；
- `clean_frame_ui` 用 `crop_mask_rects` 随现有 crop 平移/夹取 rects；`whiten_mask_rects`
  直接对矩形 `memset(255)`，不再建整张 mask 再扫描；
- `build_mask=false` 时默认 V `ordered_sequence` 路径不落整张帧 mask（每帧 4–5 MB）：
  仅在 `keep_page_mask`（dump/review 证据）或 `stitch_domain==video_row`（行模式质量统计）
  时才物化 mask；`prepared.masks` 在默认路径为空；
- 删除不再使用的 `whiten_masked`；阈值、1536 窗口、band 计算、warning 顺序、公开 API 不变。

验证：
- 5 V `--until purify --dump --dump-level full` base/opt：文件集一致，仅
  `purify/report.json.duration_ms` 不同（da_shi 37、hanabi 13、tenshi 37、yuai 16、stay 27）；
- 10 write 单元 `--until write` GP5 SHA-256 **10/10** 对齐冻结基线；
- 集成后 11 单元 `--until staff --dump --dump-level json`：**138/138 文件**与
  `build/tmp/perf_baseline_02e4661/dump_hashes.json` 一致（11 个 `purify/report.json`
  仅在去掉 `duration_ms` 后逐字段相同，其余 127 个逐字节相同）；
- `aiaomr_purify_tests` 32 cases/683 assertions 全过；全 8 C++ 套件、pytest 82、health 7/7、
  format/diff check 全过。

未纳入（已回退，保存在 `build/tmp/purify_p0/purify_p0_optional_tint_otsu_validated.patch`）：
自定义 histogram-only Otsu、tint SWAR/候选扫描改写；虽单独验证过 dump/GP5，但按“最小
patch、可证明等价优先”未放入本次提交。已否决：content_box↔ink_bounds 共用全帧灰度
（OpenCV RGB2GRAY 与 `luma_rgb` 可差 1，且实测更慢）、1536/2048 缩略图互用、tint 候选带近似预筛。

## 3. skeleton P0：`flatten_illumination` + `adaptive_cut` 融合

实现（`src/skeleton/system/preprocess.cpp`、`internal/image.hpp`、`api/build.cpp`）：

- 新增 `flatten_and_adaptive_cut(Gray&) -> double`，`build_skeleton` 改调它；旧
  `flatten_illumination`/`adaptive_cut` 保留给测试/其他调用方（共享内部 helper）；
- 第一遍 tile 扫描同时累计全局直方图；纸底均匀（`spread < 8`）时 flatten 不改像素，
  cut 直接用第一遍全局直方图（2 遍→1 遍）；
- 非均匀页在既有双线性变换 pass 中边写像素边累计变换后的全局直方图，cut 不再另扫
  （3 遍→2 遍）；
- 共享 `histogram_percentile` 保持 `target = size_t(double(total)*fraction)`、升序累计
  `>= target`、未命中返回 255 的原口径；p90/p80、3×3 中值、kFlattenTargetPaper/MinPaper、
  `max(60,min(200,p80−60))` 全部不变；empty/tiles<2 的早退语义与旧路径一致。

验证：
- 11 单元 × 3 reps `--until skeleton --dump --dump-level json` 的
  `dump/skeleton/skeleton.json` SHA 与冻结基线 **33/33** 一致；base 同样 11/11×3；
- 独立合成差分 harness（`build/tmp/skeleton_p0/`，未入仓）185 cases/0 failures，覆盖
  empty、1×1、单 tile、边界尺寸、spread 0–40、渐变/噪声/页面状合成图，逐字节比较像素与
  cut 按位相等；
- `aiaomr_skeleton_tests` 21/259 通过；全 8 C++ 套件 252 cases/14,131 assertions 通过；
  health 7/7（registry 仅重建两处行号，px 无变化）、format/diff 通过。

风险/未验证：两路均未重跑 C3/C4/holdout；purify 默认无 mask 快速路径不被 full dump 直接
覆盖（dump 仍 build_mask），由 GP5 10/10、138 文件整合 dump 与 purify 单测兜底；
`skeleton` 仅验证 dev 11 单元与合成差分，未评估其他数据集。
