"""TAB 字形事实的公开入口：实现拆在 `facts_scan.py` / `facts_cache.py`。

code-health: facade-reexports —— 本文件是规格 §5.2 与既有 import 的路径锚点，只做
re-export；改逻辑请到实现模块（裁片扫描 / 分类与复用缓存）。
"""

from __future__ import annotations

from . import facts_cache as _cache
from . import facts_scan as _scan
from .facts_scan import (
    GlyphSample,
    TabFacts,
    crop_x_to_page,
    crop_x_to_page_in_task,
    page_x_to_crop,
    page_x_to_crop_in_task,
)

read_tab_facts = _cache.read_tab_facts

_seed_digit = _scan.seed_digit
_prepare_task = _scan.prepare_task
_strip_px = _scan.strip_px
_blocks_per_measure = _scan.blocks_per_measure
_stored_blocks = _scan.stored_blocks
_add_seeds = _scan.add_seeds
_normalized_glyphs = _cache._normalized_glyphs
_CLASSIFY_THREADS = _cache._CLASSIFY_THREADS
_classify_measures = _cache._classify_measures
_classify_labels = _cache._classify_labels
_machine_labels = _cache._machine_labels
_collect_suspects = _cache._collect_suspects
