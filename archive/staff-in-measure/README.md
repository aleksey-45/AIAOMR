# 归档：五线谱"小节内读谱"代码

2026-11-12，用户决定暂停/重做五线谱小节内读谱，只保留 TAB 方向。
本目录是**从 `src/` 移出的五线谱小节内读谱代码**，不是被删除——可随时恢复。

## 范围

移出 `src/` 的：
- `src/aiaomr/score/locate/staff/` —— 五线谱符号检测（谱号/调号区、符头、符干、符尾、梁、休止、附点、tie、临时记号、外观自校准等，约 7.1k 行）
- `src/aiaomr/score/staff/` —— 五线谱节奏符号语义/时值（约 1k 行）
- `src/aiaomr/score/structure/` —— 基于五线谱符号的候选/关系图/梁组投票/结构分/互相举证（约 2.8k 行）
- 对应测试：`tests/score/locate/staff/`、`tests/score/staff/`、`tests/score/test_structure_*.py`、`test_rhythm_parse.py`、`test_class5_merge.py`、`test_geometry_measures.py`、`test_rhythm_second_opinion.py`、`test_symbol_evidence.py`、`test_appearance_calibration.py`、`test_relation_metrics.py`

**未动**（用户明确"tab 不要动"）：
- `src/aiaomr/score/locate/tab/`（TAB 线组/小节线/数字块扫描/字形）
- `src/aiaomr/score/tab/`（TAB 事实/映射）
- `src/aiaomr/score/class5/`、`src/aiaomr/score/skeleton*`、`src/aiaomr/score/locate/`（除 staff/）、`assemble`、`writers`、`kernel`、`events`、`providers`、`eval`
- `src/aiaomr/measure/`（模型读 prompt 层，暂留待重建决策）

## 现在处于"从零重建"状态（预期内）

以下仍在 `src/` 但会 import 失败，属于待重建的读链粘合层（保留文件是为了后续按新架构重写，而不是继续用）：
- `score/geometry_measures.py`、`score/geometry_jobs.py`、`score/rhythm_second_opinion*.py`、`score/read_merge.py`
- `cli/stage_read.py`、`cli/stage_verify.py`、`cli/geometry_cache.py`、`cli/geometry_evidence.py`
- 依赖它们的测试（`tests/score/*` 部分）在重建前不会全绿，这是预期；不要为此恢复归档文件，除非明确回滚。

## 恢复方式

当前基线 tag：`pre-archive-staff-inmeasure`（归档前最后一版）。

```powershell
# 只恢复某个包
git checkout pre-archive-staff-inmeasure -- src/aiaomr/score/locate/staff
# 或整树回退
git checkout pre-archive-staff-inmeasure -- .
```

## 重建方向（待定稿）

TAB-first：TAB 数字块给出弦/品（音高）与攻击位置；需要新设计从"小节/系统布局 + TAB 攻击列 + 拍号"获得时值（旧五线谱时值链已归档），并保留正确性优先口径（不猜、abstain、审计/残留清单）。
