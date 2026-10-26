"""TAB 字形事实的入口（R-14）：实现拆在 `facts.py`（读裁片出事实）与 `apply.py`（装配前改值）。

这里保留既有 import 与规格 §5.2 引用的名字（`read_tab_facts`、`apply_machine_values`、
`TabFacts`、`GlyphSample`、`page_x_to_crop`/`crop_x_to_page`），含义与实现模块一致。
"""

from __future__ import annotations

from . import facts as _facts
from .apply import apply_machine_values
from .facts import (
    GlyphSample,
    TabFacts,
    crop_x_to_page,
    crop_x_to_page_in_task,
    page_x_to_crop,
    page_x_to_crop_in_task,
    read_tab_facts,
)

_seed_digit = _facts._seed_digit
