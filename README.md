# AIAOMR — C++ 重写

旧 Python 版（v0）已整体归档在 [archive/aiaomr-python-v0/](archive/aiaomr-python-v0/)
（含 README-ARCHIVE.md、src/tests/tools/docs/corpus）；旧运行产物在 `archive/out/`。

当前处于 **M3-TAB**：`recognition` / `purify` / `skeleton` 三层已完成并通过 assessment 硬门；
`measure` 层本阶段**只做 TAB 读谱**（弦号/品位/连音/列顺序，不做节奏），P 三曲 TAB 指标满分、
6 个 assessment 单元全部可跑；节奏层待重新设计。`writers` 仍是契约桩。架构以
[docs/architecture/outline.md](docs/architecture/outline.md) 为准；验收与风险见
[docs/review/m2_skeleton_review.md](docs/review/m2_skeleton_review.md)、
[docs/review/m3tab_review.md](docs/review/m3tab_review.md)；实现规范见
[docs/spec/skeleton_spec.md](docs/spec/skeleton_spec.md)、[docs/spec/measure_spec.md](docs/spec/measure_spec.md)。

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
python tools/assessment/run_assessment.py --until measure   # 6 单元：P truth 门 + V smoke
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
  V/hanabi 全曲结构门（69 显示格 / sum 107）。
- measure（M3-TAB）：TAB 列/弦号/品位/连音/闷音 + 证据与 review；P 三曲与 V/hanabi（truth 门，
  6 处 page/truth 冲突格显式登记）均 `tab_note_f1=1.000`、fabrication=0、coverage=1.0；
  V/yuai、V/stay_with_me 无 truth 为 dev smoke。
- 详细 review 见 [docs/review/m1_review.md](docs/review/m1_review.md)、
  [docs/review/m2_skeleton_review.md](docs/review/m2_skeleton_review.md)、
  [docs/review/m3tab_review.md](docs/review/m3tab_review.md)。

## 下一步

1. 节奏层重新设计（用户主导；消费 measure 的 `columns/x_ratio/tied`，产出时值/Beat/bar 自洽）。
2. M4 writers 端到端（GP5 sidecar）、M5 V/S 校准。
3. M3h 遗留：M2 大文件拆分、config 收尾、性能/回归。

不把旧版精度数字当新仓库验收。
