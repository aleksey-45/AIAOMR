"""pytest 共享配置：把 python/ 放进 sys.path；缺真值/产物时跳过而不是假通过。"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "python"))
