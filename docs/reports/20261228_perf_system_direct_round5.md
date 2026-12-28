# 系统直供路径的性能/空间复审（Round 5，2026-12-28）

前置：`docs/reports/20261228_system_direct_handoff.md`（T4 交接；默认路径相对 T0 壁钟 +2.9%~+15.6%、
峰值 +0.3%~+6.2%，没有性能收益）。本轮用户要求：找出最近提交里“性能或空间上的愚蠢实现”，分析并优化。
范围仍是不改阈值/判定/truth/输出格式、不新增 config/spec 键；输出除 `purify/report.json` 的 `duration_ms`
外逐字节不变。代码起点 `9794b1cf`（HEAD，T4 完成后）。

环境：Windows、20 逻辑 CPU、31.7 GiB；**均衡模式**（`85d583c5…`），无游戏；不改变 `AIAOMR_THREADS`。
测量期间另一个会话的 `omp.exe`（oh-my-pi 的 dev server/agent）在 20:47 后持续存在，系统负载在 0–68 间波动；
因此所有 A/B 采用 ABBA 交替顺序、相邻对、20 ms psutil 进程树 RSS 采样，并优先看多次短运行（kletka）与
峰值符号一致的数据。**全量 `--until write`/full 的绝对时间不可与 round 3/4 对比。**

提交：见 `git log`（`perf: ...`，本报告与计划同提交）。最终 exe
`build/ninja/src/cli/aiaomr.exe` SHA-256 `7A8C025B0864585B5E83C0679614F71E98F579FA0CCD59B2B3229B3BD2C05D0E`
（4,277,760 bytes，21:31:57）；A/B 基线 exe 为 `8C33470341F4…`（`9794b1cf` 构建的 HEAD，20:58:01）。

## 0. 结论摘要

- **落地 4 项低风险优化**（生产 `src` 4 个文件，净 +14 行；无新文件/API/阈值/config/env）：
  1. **P 流程缩放后释放死整页缓冲**：`p_flow.cpp` 缩放后立即释放 `normalized`（plan_b 输入
     4958×7016 RGB ≈ **104 MB**），并在缩放前释放不再对应的 `page_gray`。默认 P 路径 purify 阶段峰值下降。
  2. **`common::crop_region` 不再先清零再覆盖**：全宽裁切一次 `assign`（单次 memcpy）；通用裁切
     `reserve`+`insert` 跳过零填充。直接服务 T4 的系统条裁切（plan_b 100 条、累计 RGB 约 677 MB）。
  3. **skeleton 页级灰度写入/窗口拷贝**：系统条灰度直接 `gray_pixels` 写进整页缓冲对应行（不再每条
     建临时 `Gray` 再拷）；runtime 窗口由逐行拷贝改为**一次整块拷贝**。**未采用**“runtime.gray 视图
     共享 page_gray”：kletka 8 对实测 skeleton 反而 **+11.3%**（见 §4），已回退。
  4. **`compose_pages` 少拷贝**：按字段复制展示投影元数据（不再复制整套 `PurifiedPage` 再清空
     mask/systems；`with_mask=false` 时不再拷贝 1 B/px 整页 mask）；`with_mask=true` 且 metadata
     已有同尺寸整页 mask 时直接沿用（系统条 mask 是其裁剪，覆盖已校验，逐字节等价）；mask 记录
     在首遍收集，不再二次全量扫 `set.systems`。
- **实测收益（同窗 ABBA）**：
  - kletka plain measure（8 对，短运行低噪声）：skeleton **386.0→377.9 ms（−2.1%，中位 383.5→372.0）**、
    purify **218.1→212.2 ms（−2.7%）**、wall 0.98→0.96 s（−2.1%）；CPU/峰值在噪声内。
  - plan_b `--until skeleton`（3 对）：**峰值 380.5→340.3 MB（−10.6%；三对分别 −43.5/−60.0/−16.9 MB）**、
    wall −1.9%、skeleton 5134→5006 ms（−2.5%）。
  - plan_b 完整 measure/write 与 `--until write --dump --dump-level eval --review --review-level full`
    （4 对）：**壁钟/CPU 在噪声内（measure −0.2%/+0.4%；write +1.5%/+1.3%；full +2.6%/+2.8%），
    不声明收益**。完整路径峰值由 staff 阶段 + 下一帧预解码重叠决定（实测 421–490 MB 波动），本轮
    改动所在阶段不主导该峰值，未观测到稳定下降。
- **等价性**：plan_b / kletka / hanabi 的 out+review 树对 T4 与 T0 基线均**除
  `dump/purify/report.json` 的 `duration_ms` 外 0 diff**（plan_b 737 out 文件 + 41 review 文件；
  kletka 216+15；hanabi 232+16）。8 套 C++ 测试 **481 cases / 115,276 assertions**、pytest
  131 passed / 1 skipped、health 7/7、`git diff --check` 干净。calibration registry 仅因
  `src/common/image.cpp` 注释行号 188→193 重建（2 行 diff；无规则/阈值变化，px legacy 55/58 不变）。

## 1. 分析：recent 路径的钱花在哪

仪器为临时 env-gated probe（已删除）：在 `build_page_runtimes`、`purify::build_system_records`、
`compose_pages_from_systems`、`recognize_page` 打点，`plan_b --until measure --no-review --json`。

- **skeleton 页级灰度重建（T2/T4，plan_b 16 页）**：每页 `fill`（逐条 RGB→gray + 逐行拷进页缓冲）
  9.5–24.9 ms、`flatten_and_adaptive_cut` 7.0–21.2 ms、`runtime.gray` 逐条复制 3.7–9.6 ms；合计约
  0.5 s（skeleton 阶段全程 5.4–6.0 s）。flatten 是页级 cut 与 T0 逐字节一致所必需，不能省；
  重复的是每条一次 `to_gray` 临时缓冲 + 两次拷贝（进页缓冲、再出到 runtime 窗口）。
- **purify 系统条（T1/T4）**：`build_system_records` 每页 13–19 ms（16 页约 0.23 s），复制 RGB+mask；
  **重叠**使条带总行数 75,953 而页总行数 67,609（**+12.3%**，plan_b）。重叠是 skeleton 需要的
  相邻 band 上下文与整页覆盖，本轮未收紧。
- **compose_pages（T3/T4，review/dump 按需投影）**：full 模式 16 页合计 273 ms（每页 9–26 ms）。
  原实现每页 `PurifiedPage page = metadata`（dump 运行会拷 1 B/px 整页 mask 后立刻清空）、
  mask 二次全量扫描、metadata.systems 先拷贝再清空。
- **P 流程缩放（T4 改动的邻接代码）**：plan_b 输入 4958×7016，实测 deg 使 scale≈0.67，得到
  working 约 3308×4678（46 MB）；但 `normalized`（104 MB）在 `resize_rgb` 后一直存活到
  `process_clean_page` 返回（去噪/去斜/finalize 期间无任何引用），page_gray（约 35 MB）在缩放分支
  也已无意义却等到 resize 之后才释放。
- **full 路径峰值（620–643 MB）**：内存时间线显示峰值出现在每次 review 页投影/渲染附近，
  而非 purify 条带：`build_source_pages` 把投影页 RGB 再拷入 `ReviewPage`、`render_review_page`
  又做一次 RGB→BGR 画布；同时 staff 阶段的 CPU/内存瞬时峰值与下一帧预解码重叠。plan_b 的
  purify `report.json` 所有页 mask coverage=0（本组页面无 UI mask），`keep_page_mask` 的保留
  在这些单元上不占内存；**整页 mask 摘要化不是这批单元的收益点**，本轮不做。

## 2. 改动明细

1. `src/purify/p_flow.cpp`（+3/−1）：缩放分支先释放 `page_gray`，`resize_rgb` 后立即
   `normalized = common::Image{}`。无行为变化。
2. `src/common/image.cpp`（+7/−2）：`crop_region` 全宽路径 `assign(image.row(y0), …)` 一次拷贝；
   通用路径 `reserve` + 逐行 `insert`，不再 `resize` 零填充整块再覆盖。输出逐字节一致。
3. `src/skeleton/api/build.cpp`（+10/−19）：`build_page_runtimes` 用
   `common::gray_pixels(item.frame.image, page_gray.pixels.data() + rect.y*page_width)` 直接写入页缓冲
   （条宽=页宽、行步长一致；重叠行后写覆盖）；删除每条 `to_gray` 临时对象与逐行拷贝。runtime 窗口
   仍独立持有（拷贝），由逐行复制改为一次连续整块 `std::copy`。语义与覆盖校验不变。
4. `src/purify/system/strip.cpp`（+29/−13）：`compose_pages_from_systems` 按字段复制展示投影元数据；
   `with_mask=false` 不复制 metadata.mask；`with_mask=true` 时若 metadata.mask 已是同尺寸整页位图，
   直接沿用并跳过条带重建/二次扫描，否则按原逻辑 `make_mask`+复制条带 mask。等价性见 §3。
5. `tools/calibration_registry.json` / `docs/spec/calibration_registry.md`：仅 `sr-031` 行号 188→193
   （`src/common/image.cpp` 注释位移）；由 `python tools/calibration_registry.py --build` 生成。

**未采用（已回退）**：给 `Gray` 增加非拥有 `view`，让 `runtime.gray` 指向 `page_gray`，省去每条
runtime 拷贝（约 15 MB/页）。等价性无问题（kletka 测试全过），但 kletka 8 对 A/B：skeleton
393.6→438.1 ms（**+11.3%**，中位 389→439）、wall +4.4%、purify −4.1%；`at()/row()` 热路径每次多一次
`view` 分支/加载的代价超过省下的拷贝。**回退**，最终只保留“直接写入页缓冲 + 整块拷贝”。

## 3. 验证

- **out/review 树对拍**（同 T4 对拍命令：`--until write --musicxml --dump --json --review`，输出树对
  `build/tmp/t4_compare` 与 `build/tmp/system_direct_baseline`）：plan_b 737+41 文件、kletka 216+15、
  hanabi 232+16；**除 `dump/purify/report.json` 的 `duration_ms`（去掉后 JSON 相等）外 0 diff**。
- **C++**：common 7/73、purify 66/1451、recognition 29/360、skeleton 82/91,996、measure 130/15,255、
  assemble 73/1,251、writers 32/458、cli 62/4,432 → **481 cases / 115,276 assertions，全 exit 0**。
- **pytest**：131 passed / 1 skipped；**health 7/7**：format、layers `--strict-submodules`、config、
  spec、px `--strict`、units `--strict`、calibration `--strict-evidence` 全 PASS；`git diff --check` 干净。
- 未改 archive/outline/阈值/判定；无新 API/config/env/新文件；`compose_pages` 对外语义不变（含
  `with_mask` 的零系统页 fallback 与 mask 宽高规则）。

## 4. A/B 明细（均衡模式，ABBA，无游戏；脚本临时在 `build/tmp/r5/`，已删）

`--until` 默认 `measure`。括号内为脚本采集的进程树 RSS 峰值；wall 为 Popen 到结束，CPU 为
user+sys。**负载 0–68 波动**，因此仅把多次短运行和符号一致的项当结论。

| 场景（对数） | wall s | CPU s | peak MB | skeleton ms | purify ms |
|---|---:|---:|---:|---:|---:|
| kletka plain measure（8）base→new | 0.98→0.96（−2.1%） | 2.36→2.39（+1.1%） | 240.3→242.1 | 386.0→377.9（−2.1%） | 218.1→212.2（−2.7%） |
| plan_b `--until skeleton`（3） | 9.64→9.46（−1.9%） | 21.86→21.59（−1.2%） | **380.5→340.3（−10.6%）** | 5134→5006（−2.5%） | 3089→3094（+0.2%） |
| plan_b plain measure（4） | 13.44→13.42（−0.2%） | 40.98→41.12（+0.4%） | 457.6→486.0（噪声；单次 430–490） | 5625→5716（+1.6%） | 3219→3128（−2.8%） |
| plan_b plain write（3） | 13.48→13.69（+1.5%） | 41.51→42.04（+1.3%） | 430.8→463.9（单次 421–486） | 5752→5783（+0.5%） | 3149→3181（+1.0%） |
| plan_b full eval+review（4） | 24.28→24.91（+2.6%） | 72.87→74.89（+2.8%） | 631.0→642.9（+1.9%） | 5993→6249 | 3449→3477（+0.8%） |
| **被否**：kletka +Gray 视图（8） | 0.99→1.03（+4.4%） | 2.38→2.46 | 240.3→242.4 | **393.6→438.1（+11.3%）** | 223.1→214.1 |

- plan_b `--until skeleton` 三对峰值逐个下降（基线 384.1/385.0/372.3 → 新 340.6/325.0/355.4 MB），
  是本轮最稳定的空间收益；它来自 p_flow 释放 104 MB 死缓冲（+ skeleton 少一份临时条带）。
- 完整 measure/write 的峰值出现在 **staff 阶段 + 下一帧预解码重叠**（时间线：峰值点不在 purify/
  skeleton，而在每次窗口的 staff 开始后约 0.05 s），本轮改动不覆盖该阶段；new 的峰值样本有时更高，
  判断为重叠时序噪声，**不声明完整路径峰值下降**。
- full eval+review 路径的主要成本在 review/dump 渲染与既有页图拷贝，compose 改动省下的复制量相对
  24 s 的壁钟很小，4 对结果在噪声内偏慢，**不声明收益**；如需继续，应针对 review 页图所有权与
  staff 瞬时缓冲（见 §5）。
- 机器状态参考：`build/tmp/r5/ab4..ab11` 的逐次值保留到本轮收尾后删除；最终 exe 重建时间为 21:31:57，
  之后未再改源码。

## 5. 残余 / 未做（按收益排序）

1. **完整路径峰值**：staff 阶段与下一帧解码重叠（实测 421–490 MB 波动），以及 full 模式的
   `build_source_pages` 页图复制 + RGB→BGR 画布（620–643 MB）。后者是既有实现，要改需把
   `ReviewPage.image` 改成借用/移动语义，影响 review 多处调用，本轮未做。
2. **staff 阶段每格深拷贝 staff 图**（`measure/internal/row_frame.hpp:staff_crop_input`）与
   `parallel_for_cells` 内 OpenCV 缓冲：plain 路径约 480 MB 峰值出现的直接位置（本轮时间线证据）。
   属既有实现（非 recent 提交引入），未改。
3. **系统条重叠 12.3%（RGB 累计约 +74 MB/plan_b）**：需要让 skeleton runtime 跨条读取邻居上下文
   或调整 `system_strip_rect`，会改动像素访问边界/行为，风险高；本轮保留。
4. **`--dump-level full` / `--until purify` 页 PNG 仍逐页 `dump_window`**：T3 从 2 页批改成逐页，
   `write_review` 的页级并行（render+PNG）退化为单页；需把 `process_purify_pages` 改成小批+尾刷新，
   并保持失败/annotations 顺序语义，本轮未做（eval 路径不写页 PNG，未受影响）。
5. **多 staff 页**：`pages[].systems` 镜像持有 RowCrop 像素、restack 旧条未边用边释放、整页灰度/Otsu
   算两次（T4 设计文档提过）——当前 P/V 基准单元多 staff 为 0，未改。
6. compose 仍对重叠行各写一次（last-write-wins）；可改为逆序只写未被覆盖行，但 §1 显示 compose 合计
   仅约 0.27 s，优先级低。

## 6. 复现

```powershell
# 构建（在 build/tmp/build_lock 互斥下）
cmd /c 'call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul && cmake --build build/ninja --target aiaomr -j 20'
# 对拍：与 build/tmp/t4_compare（T4）或 build/tmp/system_direct_baseline（T0）的 out/review 比 sha256；
# 仅 purify/report.json 的 duration_ms 可不同。命令与 build/tmp/t4_compare/run_unit.py 一致。
# 测试/门禁：8 个 *_tests.exe（env: AIAOMR_STAFF_FIXTURE_DIR=build\tmp\staff_fixtures、TMP/TEMP=build\tmp\temp）
python -m pytest python\aiaomr_assess\tests -q
python tools\check_format.py; python tools\check_layers.py --strict-submodules
python tools\check_config_defaults.py; python tools\check_spec_counts.py
python tools\check_px_thresholds.py --strict; python tools\assessment\check_units.py --strict
python tools\check_calibration_registry.py --strict-evidence
```

A/B 证据（`build/tmp/r5/**`、`build/tmp/t4_compare/**`、`build/tmp/system_direct_baseline/**`、
`build/tmp/t3_*`、T4 设计目录）为本轮工作副本；按用户“不要保留 tmp 证据”的要求，结果已转写进本报告后删除。
