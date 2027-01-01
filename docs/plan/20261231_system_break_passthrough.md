# system 断行透传计划（2026-12-31）

状态：已实施（2026-12-31）。目标：把 skeleton 已识别出的 system 边界，经 assemble 原样带到 GP7 / MusicXML 写出；不新增 system 检测或对齐算法。

验证：实现时 assemble 74 cases / 1265 assertions、writers 34 cases / 494 assertions 通过；后续旧格式清理删除旧单轨测试后为 71 / 1237。`kletka` smoke 的 17 个 system 写为 GPIF `2 4 ... 3`、MusicXML 16 个 `new-system`，alphaTab 1.9.0 读回一致；`write --score-doc` 往返一致；`check_format` 通过。

## 1. 目标与成功标准

- 每个 system 的最后一小节（显示小节编号）之后，输出保持换行；system 边界来自 skeleton，不由 writers 按小节数猜。
- 覆盖单轨/多轨、多小节休止展开、`run --until write`（GP/MusicXML）与 `aiaomr write --score-doc`（GP）往返。
- 无显式边界时保持现状（GPIF 仍用默认布局，MusicXML 不写 `<print>`），不改变既有输出。
- 不改音符、节奏、小节切分、现有 warning/lossy；不改配置、阈值与评估语料。

## 2. 非目标

- 不做 capture 的 system 对齐、不新增人工换行编辑、不做 page break、不做多轨各自独立布局。
- 不重排自动布局；不新增 GUI；不改 skeleton 识别、skeleton S 路径、assessment / C4 / px。

## 3. 当前断点

- skeleton：`ScoreMeta.systems` 为 `SystemLayout`，`MeasureCrop.system` 指向所属 system（`include/aiaomr/skeleton/api.hpp`）。
- assemble：`ScoreDocument` 只有 measures / tracks / navigations，没有布局字段（`include/aiaomr/assemble/api.hpp`）。
- writers：GPIF 的 `ScoreSystemsLayout` / `SystemsLayout` 当前写死为 `4`；MusicXML 未写 `new-system`（`src/writers/gp7/gpif_xml.cpp`）。

## 4. 契约

在 `ScoreDocument` 增加 `std::vector<int> system_break_after;`：升序的显示小节号，表示“在该小节之后换行”，不含末 system 的结尾；空 = 无显式边界，沿用现状。

- 多小节休止：只在该显示格的最后一个物理小节之后断行；若为多小节展开的中间物理小节则非法。
- 多轨：共用同一份边界；同一 system 内各轨展示同一段显示小节。
- JSON dump/load、`write --score-doc` 保留并校验该字段；非法（非升序、越界、重复、末位、拆开多小节休止）显式报错。
- 仅当 skeleton 提供可用 systems 且 crop.system 连续时派生；否则保持空，不猜。

## 5. 实现任务

1. **模型与校验**：在 assemble API 加字段；在 assemble 的 dump/load 与 `validate_score` 接线。
2. **assemble 派生**：按 `MeasureCrop.system` / `source_index` 计算 system 的显示小节范围，填入边界；覆盖多小节休止与多轨。
3. **MusicXML**：在每 part 的新 system 首小节写 `<print new-system="yes"/>`。
4. **GP7**：将 `ScoreSystemsLayout` / `SystemsLayout` 从固定 `4` 改为每 system 的小节数列表（score 级与 track 级一致）；无边界时保留 `4`。
5. **往返**：`run --until write`、`aiaomr write --score-doc` 均带上边界；更新 dump 字段说明。

预计改动：`include/aiaomr/assemble/api.hpp`、`src/assemble/**`（layout/validate/dump/load）、`src/writers/musicxml.cpp`、`src/writers/gp7/gpif_xml.cpp`、相关单测。优先改现有文件；新增 `.cpp/.hpp` 时登记 `tools/file_size_tiers.py`。

## 6. 测试（轻量）

- 只用合成的最小 `ScoreDocument` / `MeasureCrop`，不新增真实图片、golden、评估单元。
- assemble：2 个 system（3+2 小节）得边界 `[3]`；多小节休止展开后断在显示格末尾；非法边界被拒；无 systems 得空。
- MusicXML：断言新 system 首小节有 `<print new-system="yes"/>`，其余位置没有；末小节不多写。
- GP7：对小型文档检查 GPIF 序列化的小节数列表；另做 1 次 alphaTab（或 GP 本体）读回作为人工验证，不进默认套件。
- 回归：只跑受影响的 assemble / writers 套件与 1 条既有 `kletka --until write` smoke；不跑全量 assessment，不改 C4/px。

## 7. 工作量

按约 1.5 小时估：含模型字段、assemble 派生、MusicXML/GP7 写出、轻量测试与构建。
