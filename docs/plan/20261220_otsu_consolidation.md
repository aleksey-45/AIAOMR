# measure Otsu 收口与缓存取舍（2026-12-20）

## 结论

**measure 的 3 处 Otsu 实现收成 1 处，代码净减 6 行；没有引入跨 reader 的 `CellInk` 缓存。**
10 个 dev 单元核心 JSON 50/50 逐字节不变；每格 Otsu 计算次数：有休止+audit 时 6→4，
有休止无 audit 时 5→3，无休止无 audit 时 4→3。

本轮**不改阈值、不改输出、不改判定**。`purify` 的两处 Otsu（通用 helper + spacing 估算）
和 skeleton 的 p80−60 cut 不在本轮范围，保持原样。

## 之前：measure 里的 Otsu

- `internal/image.cpp::binary_ink`：`cv::THRESH_BINARY_INV|OTSU`，供 staff `ink_full`、休止附点。
- `internal/image.cpp::binary_ink_hysteresis`：内部再算一次 Otsu 作强墨，供 staff `ink_rich`、
  休止模板、audit；弱墨比例 0.4 在 3 个调用点重复写。
- `staff/rest/rest_candidates.cpp::otsu_threshold_band`：自写直方图循环，只在五线带内统计；
  返回 `best+1` 后 `THRESH_BINARY_INV`，实际包含边界是 `gray <= best+1`。

单行 staff 格（有休止、开 audit）：staff 2 + 休止带 1 + 休止模板 1 + 休止附点 1 + audit 1 = **6 次**。
同一个 crop.image 的灰度图被模板/附点/audit 各转一次、Otsu/hysteresis 各算一次。

## 改了什么（生产 +85 / −91，净 −6 行；含测试 +8 / −6）

- `internal/image.{hpp,cpp}`：
  - 新增唯一 Otsu 阈值入口 `otsu_threshold`（默认 `gray <= otsu` 为墨）、`ink_mask`；
  - `make_ink_masks(gray, weak_ratio=0.4)` 一次 Otsu 同时生成 `ink_full`（Otsu 反相）与
    `ink_rich`（Otsu 强墨 + 8 连通弱墨）；`gray` 只转一次，0.4 只保留在默认参数这一处；
  - 删除原 `binary_ink`（生产调用清零，仅测试用过）与 `binary_ink_hysteresis` 独立入口。
- `staff/symbols/ink.cpp`：`prepare_staff_ink` 改用 `make_ink_masks`，`ink_full`/`ink_rich`
  共用同一次 Otsu（2→1）。
- `staff/rest/rests.cpp`：单行休止在带高校验通过后构造一次 `InkMasks`；结构只用 `gray`，
  模板用 `ink_rich`，附点用 `ink_full`。模板与附点共用一次全图 Otsu（原 2→1）。
- `staff/rest/rest_template.cpp`：不再自己灰度化+Otsu+hysteresis，改为克隆调用方传入的
  `ink_rich` 后擦符号框，不修改共享基础图。
- `staff/rest/rest_candidates.cpp`：删除 40 余行自写 Otsu，改用 `otsu_threshold`/`ink_mask`
  对五线带 ROI 二值化；**显式保留旧 `+1` 包含边界**（`gray <= otsu+1`），避免行为漂移；
  连通域直接在带内运行，不再先算全图二值再裁 ROI。
- `audit/audit.cpp`：改用 `make_ink_masks(...).ink_rich`（仍独立计算，未做跨函数共享）。
- 测试：`test_rest_fragment_merge` 改传灰度图；`test_dot_scan` 改用 `make_ink_masks`。

## 验证

- 基线 `f747039`，exe SHA-256 `434dcc5e…f8587`，输出 `build/tmp/stem_rescue/final`。
- 候选 exe SHA-256 `efbf6684…a5b1`，输出 `build/tmp/otsu_cleanup/final`。
- 10 单元（P 5 + V 5）`--until measure --dump`：exit 全 0；**核心 JSON 50/50 IDENTICAL**
  （含 audit/annotations.rests），`changed_file_count=0`。
- C++ **223 cases / 13,947 assertions** 全过；`pytest` 64 passed；health 7/7；
  `check_calibration_registry --strict-evidence` PASS。
- C4 规则仍 435 条；无阈值字段/数值变化；样本引用 137→136 行（删掉的自写 Otsu 样本注释），
  registry 重建同步 `calibration_registry.json` / `docs/spec/calibration_registry.md`。

## 取舍：为什么不做跨 reader 缓存

做过一版更彻底的试点（未提交；A/B 同样 10/10 核心 JSON 一致，exe 在 `build/tmp/otsu_cleanup/`）：

- `read_measure_cells` 每格建一份 crop `InkMasks`，经内部 overload 传给 `read_rests` 与
  `audit_measure`；`staff` 帧单独一份；单行格 Otsu 6→3。
- 结果：生产 **+142/−96，净 +46 行**；3 个单元的整命令墙钟约 8.66→8.46s（P/staff_gallery）、
  3.07→3.01s（V/hanabi）、11.10→10.99s（V/da_shi_sui_xiong_kou）。Otsu 本身很便宜，
  收益主要是结构一致性，抵不过新增的内部 overload/缓存传递代码。
- 因此回退到“reader 内一次构造、共享使用”的轻量方案：**没有实现 P2-2 的 cells 级
  `CellInk` 跨 reader 复用**。P2-2 仍未完成，若以后 profiling 证明 Otsu/灰度转换是热点，
  可从保存的试点补丁继续。

没有做的还有：purify 两处 Otsu 的统一、skeleton/purify p80−60 cut 的共用（非 Otsu）、
全量 5 unit truth / C3 重跑。以上都不影响本轮“行为不变”的结论。
