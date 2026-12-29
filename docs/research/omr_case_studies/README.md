# OMR dev case studies（dev-only，不是主 benchmark）

这里是从 `build/tmp/` 转正的 **两个 dev-only 案例**：单簧管 `viii_get_together` 与钢琴 `dancing_line`。
两者都 **没有冻结 truth**（`truth: null`），因此**没有 F1/准确率**，只做结构对照、耗时、OOD 观察和人工看谱。
主 benchmark（有 truth 的五方表）仍在 [`../omr_benchmark/report.md`](../omr_benchmark/report.md)。
通用大模型 OMR 文献（Cecilia, 2026；含 GPT-6 Astra baseline 与速度字段核查）已迁至研究仓 `AIAOMR-research/docs/research/llm_omr/README.md`（本仓 `docs/research/README.md` 有迁移说明）。

## 目录

| 路径 | 内容 |
|---|---|
| [`clarinet_omr/`](clarinet_omr/report.md) | `P/clarinet/viii_get_together`：2 页、单谱表、5 升号、多小节休止/cue/tuplet；旧迁移参考 80 bars/457 notes（非 truth）。详见 [report.md](clarinet_omr/report.md)、[fig7](clarinet_omr/figures/fig7_clarinet_viii_structure_runtime.png)。 |
| [`dancing_line_omr/`](dancing_line_omr/report.md) | `P/piano/dancing_line`：2 页钢琴双谱表；原图 54 bars（page1 1–27、page2 28–54）；旧迁移参考 64/1535 与五方均不一致。详见 [report.md](dancing_line_omr/report.md)、[fig8](dancing_line_omr/figures/fig8_dancing_line_structure_runtime.png)、人工看谱包 [review/README.md](dancing_line_omr/review/README.md)。 |

## 结果一句话

- **clarinet（OOD）**：AIAOMR 80 measures / 456 notes / 3 ties / 31 slurs（与旧迁移记录 80/457/3/31 最接近）；homr 66/472、Audiveris 75/449、SMT 39/516、oemer 57/467；SMT/oemer 等对单簧管是 OOD（钢琴 grandstaff 模型）。耗时：AIAOMR 3.95s、homr 58.99s、oemer 221.39s、Audiveris 201.2s、SMT 659.77s（2 页；as-shipped，CPU/GPU 不同）。
- **dancing_line（钢琴 in-domain）**：五方结构收敛到 54–56 measures / 865–872 notes；AIAOMR/homr/Audiveris 都是 54 bars（原图就是 54），AIAOMR 868 notes。耗时：AIAOMR 6.07s、homr 68.59s、oemer 180.97s、Audiveris 186.2s、SMT 381.96s。**无 truth，不能判断谁更准**；AIAOMR 仍有八度线/反复/tempo/谱号重复/52-of-54 duration mismatch 等 lossy/可见缺陷。

## 可看的人工材料

- 钢琴：`dancing_line_omr/review/` 下 AIAOMR PDF/3 页总览/原图对照，以及 `review/others/{homr,audiveris,oemer,smt_fp}_dancing_line.pdf`（均带 cover；SMT page2 第 3 spine 幻觉在 PDF 中已去掉，仅 2-spine 投影）。
- 单簧管：`clarinet_omr/figures/fig7_clarinet_viii_structure_runtime.png`；各系统原始输出在对应子目录。
- 每个案例的 `report.md` 有完整表、复现命令与限制；`all_metrics.json`/`structure_metrics.json` 是可复算的汇总。

## 重要提醒（避免误读）

- 两个单元都是 **dev-only / smoke**，不是 held-out test，也没有冻结 truth；不能拿来宣称准确率/SOTA。
- 结构计数只说明“写出了多少小节/音符”，不等于音高、时值、八度、反复都正确。
- `clarinet_omr/report.md` 的旧迁移参考是 `docs/spec/gp7_format_notes.md` 的历史记录；`dancing_line_omr` 的旧 64/1535 与当前五方不一致，原图印号显示就是 54 小节——旧记录不是 truth。
- 相比把环境/模型拷进 docs，这里只转正了**结果、图、报告、人工看谱 PDF 与原始输出**；SMT/oemer env/model 等复现用大文件仍在 `build/tmp/clarinet_omr/`（临时目录）。
- 来源 PDF 的版权/许可：`assessment/P/.../source` 与 manifest 有记录；这些是内部 dev 素材，不自动等于可再分发。
