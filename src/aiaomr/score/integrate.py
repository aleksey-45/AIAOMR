"""纠错采纳层的公开入口：实现拆在 `integrate_facts.py` / `integrate_apply.py`。

code-health: facade-reexports —— 本文件是 `docs/detectors.md` 与既有 import 的路径锚点，
只做 re-export；改逻辑请到实现模块（机器事实表 / 机器不变量采纳）。
"""

from __future__ import annotations

from . import integrate_apply as _apply
from . import integrate_facts as _facts

IntegrationReport = _apply.IntegrationReport
build_correction_facts = _facts.build_correction_facts
apply_corrections = _apply.apply_corrections

_alarm_dict = _facts._alarm_dict
_beat_facts = _facts._beat_facts
_label_facts = _facts._label_facts
_block_facts = _facts._block_facts
_reject = _apply._reject
_adjacent_tie_source = _apply._adjacent_tie_source
_note_block_pairs = _apply._note_block_pairs
_mute_block_evidence = _apply._mute_block_evidence
_apply_rhythm = _apply._apply_rhythm
_apply_tabs = _apply._apply_tabs
_apply_mute = _apply._apply_mute
_apply_tie = _apply._apply_tie
_post_invariants = _apply._post_invariants
_apply_group = _apply._apply_group
