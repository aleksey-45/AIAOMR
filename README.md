# AIAOMR — C++ 重写

旧 Python 版（v0）已整体归档在 [archive/aiaomr-python-v0/](archive/aiaomr-python-v0/)
（含 README-ARCHIVE.md、src/tests/tools/docs/corpus）；旧运行产物在 `archive/out/`。

当前处于 **M2**：`recognition` / `purify` / `skeleton` 三层已实现并通过测试与 assessment 硬门；
`measure` / `writers` 仍是契约 + `E_NOT_IMPLEMENTED` 桩。架构以
[docs/architecture/outline.md](docs/architecture/outline.md) 为准；M2 验收与风险见
[docs/review/m2_skeleton_review.md](docs/review/m2_skeleton_review.md)，实现规范见
[docs/spec/skeleton_spec.md](docs/spec/skeleton_spec.md)。

- 机械优先、弃权显式；测试默认离线（VLM 用 `--provider stub` 或 `--class` 提示）。
- 当前没有 `DEEPSEEK_API_KEY` 时 recognition 走 `--class` 提示模式，AI 路径不执行。

## 构建与测试

```bash
python tools/fetch_deps.py                 # 一次性准备 third_party（OpenCV/libcurl/headers）
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## 跑评估（有 truth 的单元）

```bash
python tools/assessment/run_assessment.py             # 4 个 ready 单元，跑 recognition+purify
python tools/assessment/run_assessment.py --case hanabi
```

产物分两类：

- **正式运行**（`aiaomr run --out <dir>`）：中间产物/报告进 `out/`，由调用方指定；
- **测试/评估**（`tools/assessment/run_assessment.py`）：dump 默认写
  `build/tmp/aiaomr_assess_*`，运行结束自动删除；`report.{json,md}` 与人工审核图写
  `assessment/review/<timestamp>/`。`--out` / `--keep-out` 可保留临时产物。
  （DSH 沙箱不允许 CLI 直接写 `%TEMP%`，所以临时根默认在 `build/tmp`；沙箱外可设
  `AIAOMR_ASSESS_TMPDIR=%TEMP%`。）

## 现状

- `assessment/`：6 个单元（4 ready / 2 dev-only），见 [assessment/README.md](assessment/README.md)。
- recognition：prompt 资产/版本锁、严格 JSON 解析、stub、DeepSeek 客户端、sha256 缓存、review dump。
- purify：P 流程完整（方向/归一/内容框/去斜/缩放），V/S 为多帧拼接尽力实现。
- skeleton：P 全量结构（系统/小节切分、谱号/调号/拍号、P0 记号、印刷号/多小节计数、裁片/review）；
  V/hanabi 全曲结构门（69 显示格 / sum 107）。已知 purify 拼接选帧缺陷与配置待接线见 review §5。
- 详细 review 见 [docs/review/m1_review.md](docs/review/m1_review.md)、
  [docs/review/m2_skeleton_review.md](docs/review/m2_skeleton_review.md)。

## 下一步

按 outline §5：M3 measure(TAB) → M4 writers 端到端 → M5 V/S 校准。
不把旧版精度数字当新仓库验收。
