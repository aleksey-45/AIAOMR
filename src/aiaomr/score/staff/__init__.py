"""`score/staff`：五线谱音高与小节内节奏证据（L3，规格 §2.11 / SP-01..SP-13）。

子模块：`pitch.py` 线→书写音高→发声音高、`read.py` 小节归属/调号/临时记号应用、
`grid.py` 谱线→deg 与 x→小节归属（read/rhythm 共用）、`duration.py` 符号类别→时值名、
`rhythm.py` 音符级/逐拍组装、`rhythm_types.py` 质量与拍数据结构。

本包不改 IR、不发报警、不改 CLI 阶段（SP-07）；节奏证据已接线（AD-09/RD-14/R-21），
音高证据只作 A2 独立对账，不写 IR。
"""
