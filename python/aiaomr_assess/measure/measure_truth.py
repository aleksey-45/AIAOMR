"""GP5 measure truth loader：逐小节 beats/notes（TAB 语义）。

口径（docs/archive/plan/20261117measure_plan.md §6.2）：

- tick 以「拍」为基准：expected 固定 `ticks_per_beat = 960`（GP5/PyGuitarPro 原生分辨率，
  quarter=960）；C++ 侧若用别的分辨率，assessment loader 会用小节总时值反推并归一化。
- `tick` 为小节内相对 tick（0 起），`duration_ticks` 为实际时长（附点 ×1.5，连音/三连音按
  tuplet 折算；本语料无 tuplet）。
- 弦号按计划统一成 GP5 TAB 语义：**1 = 最低音弦**。PyGuitarPro 的 `note.string` 是 1=最高弦，
  这里换算 `string = string_count - note.string + 1`。
- 空小节段（多小节休止）在 truth 里是 N 个全休止小节；expected 把它压成 skeleton 的显示格
  （`multi_rest_count=N`，M3 对该格返回空 beats，展开由 M4 负责），与 skeleton expected 的
  `display_model`/`truth_scope` 保持一致。
- tie：GP5 `NoteType.tie` 的 note 是「延续音」，值为同弦上一个音的品；这里标 `tie_in`，
  并把上一个音标 `tie_out`（跨小节也连）。
- 奏法：`note.effect.slides`（GP5 6 种 SlideType）写成 `slides` 列表（无则省略）；
  `note.effect.hammer` 写成 `hammer: true`（无则省略）。语料目前只有 old_man m32 的 2 条 slide。

本模块只读 GP5 truth，不读图片、不猜图上没有的东西。
"""
from __future__ import annotations

from ..truth import truth as structure_truth
from .measure_truth_build import build_expected_cells, build_measure_expected
from .measure_truth_load import (
    _CACHE,
    LAYER,
    PYGUITARPRO_TICKS_PER_BEAT,
    ROOT,
    TICKS_PER_BEAT,
    MeasureTruth,
    MeasureTruthError,
    _bar_ticks,
    _display_path,
    _duration_ticks,
    _hammer,
    _internal_string,
    _onset_tick,
    _slide_names,
    _time_signature_to_json,
    load_measure_truth,
    load_measure_truth_json,
    resolve_truth_path,
)

__all__ = [
    "LAYER", "PYGUITARPRO_TICKS_PER_BEAT", "ROOT", "TICKS_PER_BEAT", "_CACHE", "MeasureTruth",
    "MeasureTruthError", "_bar_ticks", "_display_path", "_duration_ticks", "_hammer", "_internal_string",
    "_onset_tick", "_slide_names", "_time_signature_to_json", "build_expected_cells", "build_measure_expected", "load_measure_truth",
    "load_measure_truth_json", "resolve_truth_path", "structure_truth",
]



