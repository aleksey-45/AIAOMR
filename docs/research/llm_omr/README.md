# LLM-OMR 文献笔记

本目录归档 **通用大模型 OMR** 相关的公开论文与笔记。当前只有一篇：

## Cecilia: Towards Layout-Inclusive Optical Music Recognition

- 作者：Congren Dai, Zhancheng Guo, Xiaobing Li, Maosong Sun（Central Conservatory of Music / Tsinghua University）
- arXiv：`2611.27465v1`，2026-11-20 提交
- DOI：<https://doi.org/10.48550/arXiv.2611.27465>
- 许可：CC BY 4.0（arXiv 页面标注）
- 本地 PDF：[`cecilia_2026_layout_inclusive_omr_2611.27465.pdf`](cecilia_2026_layout_inclusive_omr_2611.27465.pdf)（20 页，2,813,391 bytes）
- SHA-256：`D163992A4E7AF29A27E892771691EADE00C87711BB4F68866351ADF2ADC4AADA`
- 下载：<https://arxiv.org/pdf/2611.27465v1>（2026-12-26 归档）

### 它做了什么

- 提出 **Cecilia**：一种 canonical MusicXML 的紧凑表示，保留音乐事件、歌词附着和 layout 指令，减少重复结构 markup。
- **Cecilia-OMR**：用 metadata + measure-bounded music segments，从 shared visual memory 预测该表示，由模型预测输出 segment 数。
- 报告 **平均 MusicXML / Cecilia token 长度比 27.73**（这是序列长度/表示紧凑度，不是推理速度）。
- 评测：20 首作品按作品 held-out，2 首 = **100 test pages**；含 OpenScore String Quartets / Lieder / Lieder with lyrics、camera、handwritten CVC-MUSCIMA。
- 与 Legato 2 比较：OpenScore 四条件 macro OMR-NED **0.2232 vs 0.2998**。
- 通用模型 baseline：**GPT-6 Astra**、Claude Fable 5.1、Gemini 4 Argon；其中 GPT-6 Astra 有 ABC 转换 MusicXML 与 **直接预测 MusicXML（GPT-6 Astra XML）** 两种条件。
- 模型的优劣并非单向：Cecilia-OMR 在 rendered 带歌词扩展上 OMR-NED 更好（**0.2048 vs GPT-6 Astra XML 0.2430**），而 GPT-6 Astra XML 在 camera（**0.2745 vs 0.2862**）和 handwritten CVC-MUSCIMA（**0.3297 vs 0.5257**）上更好；论文还报告了 TEDn 上 Astra 的优势。详见论文第 5 节与附录表。

### 关键：这篇**没有 GPT-6 的速度数字**

论文附录 D.2（PDF 第 12 页）明确写：

> "A complete accounting of billed cost and end-to-end latency is unavailable across the API runs. We report recognition accuracy, without making a cost or speed comparison between these services."

所以：

- **没有** GPT-6 Astra（或其它 API baseline）的 per-page 秒数、wall time、吞吐、$/page 或 token/秒；
- **也没有** 速度对比表；不能引用这篇文章证明“GPT-6 要 10 秒/页”或“AIAOMR 比 GPT-6 快多少”；
- 唯一相关的是 **token-length ratio 27.73**，那是输出序列长度的表示效率，不是 latency；
- 论文用的是 **GPT-6 Astra**（2026-11 时的上一代），不是 2026-12-11 发布的 **GPT-6.3 Astra**；不能把它当 6.3 的 OMR 成绩。

### 引用

```bibtex
@misc{dai2026cecilia,
  title={Cecilia: Towards Layout-Inclusive Optical Music Recognition},
  author={Dai, Congren and Guo, Zhancheng and Li, Xiaobing and Sun, Maosong},
  year={2026},
  eprint={2611.27465},
  archivePrefix={arXiv},
  primaryClass={cs.CV},
  url={https://arxiv.org/abs/2611.27465}
}
```

## kletka 速度对照（2026-12-26 补充）

- 单元：`assessment/P/bass/kletka`（Клетка，bass，3 页，65 小节 / 480 音符）。
- 外部口径（朋友实测，非我们控制）：**GPT-6.3 Astra 在这 3 页上约 2 分钟，含启动时间**；模型参数、分辨率、输出格式、启动占比未知。
- 我们的 AIAOMR 实测：3 次独立运行，**1.62 / 1.50 / 1.59 s 总 wall（含进程启动）**，均值 1.57s ≈ 0.52s/页；输出 65 measures / 480 pitched notes / 4 rests / 1 tie；lossy：repeat_count_defaulted×2、barline×3、repeat_unrepresented×14。
- 若按 120s 对 1.57s 粗算，AIAOMR 快约 **76×**；这只是两次实测的粗对照，不是受控 benchmark；LLM 的启动时间未拆分。
- 命令（`--class P --until write --write-tracks all --musicxml --no-review --json --dump --dump-level eval`）与输出保存在 [`kletka_aiaomr_timing/`](kletka_aiaomr_timing/)：`timing.json`、3 次 `run*.log`、`kletka.gp`、`kletka.musicxml`。
