# AIAOMR — C++ 重写

旧 Python 版（v0）已整体归档在 [archive/aiaomr-python-v0/](archive/aiaomr-python-v0/)
（含 README-ARCHIVE.md、src/tests/tools/docs/corpus）；旧运行产物在 `archive/out/`。

当前处于 **M3（measure）**：`recognition` / `purify` / `skeleton` 三层已完成并通过 assessment 硬门；
`measure` 层做 TAB 读谱（弦号/品位/连音/列顺序）+ staff 子阶段读五线谱休止/符头/符干
（横梁检测实现中，符尾未做），不做节奏；P 三曲 TAB 指标满分、7 个 assessment 单元全部可跑，
节奏层待重新设计。`writers` 已接 native GP5 子集（单轨/时值/括号/滑音/反复），
ScoreDocument 装配与 CLI 接线待节奏层。架构以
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
python tools/assessment/run_assessment.py --until measure   # 7 单元：P truth 门 + V smoke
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

- `assessment/`：7 个单元（4 ready / 3 dev-only），见 [assessment/README.md](assessment/README.md)。
- recognition：prompt 资产/版本锁、严格 JSON 解析、stub、DeepSeek 客户端、sha256 缓存、review dump。
- purify：P 流程完整（方向/归一/内容框/去斜/缩放），V/S 为多帧拼接尽力实现。
- skeleton：P 全量结构（系统/小节切分、谱号/调号/拍号、P0 记号、印刷号/多小节计数、裁片/review）；
  V/hanabi 全曲结构门（69 显示格 / sum 107）。
- measure（M3：TAB + staff 子阶段）：TAB 列/弦号/品位/连音/闷音 + staff 子阶段（休止/符头/符干/横梁；符尾未做）
  + 证据与 review；P 三曲与 V/hanabi（truth 门，
  2026-11-20 换用户真实 GP）均 `tab_note_f1=1.000`、fabrication=0、coverage=1.0；
  hanabi 旧 6 处 page/truth 冲突已消失，rest 11/11；V/yuai、V/stay_with_me 无 truth 为 dev smoke。
- writers（M4 起步）：native C++ GP5 子集编码器（单轨 4..7 弦、时值+附点、休止、
  tie/ghost/dead、滑音、拍号/调号/反复）；PyGuitarPro 只作 dev oracle，同一文档字节比对一致；
  真实 truth 回归 night_dancer/old_man/hanabi 语义全过（`aiaomr write` 开发入口）；
  判不准的 beat 可写空占位（`incomplete_beats` 计数）供人工修。装配的非 beat 半部
  （默认调弦/多小节展开/拍号/调号/反复/结尾）已接，Beat 等节奏层。
- 详细 review 见 [docs/review/m1_review.md](docs/review/m1_review.md)、
  [docs/review/m2_skeleton_review.md](docs/review/m2_skeleton_review.md)、
  [docs/review/m3tab_review.md](docs/review/m3tab_review.md)。

## 下一步

1. 节奏层重新设计（用户主导；消费 measure 的 `columns/x_ratio/tied`，产出时值/Beat/bar 自洽）。
2. M4 writers 端到端：native 编码器已就绪（`aiaomr write` 可直接跑 truth 回归）；
   剩下 ScoreDocument 装配（节奏层产出 Beat）与 `run --until write` 接线。M5 V/S 校准。
3. M3h 遗留：M2 大文件拆分、config 收尾、性能/回归。

不把旧版精度数字当新仓库验收。
