#!/usr/bin/env python3
"""review 查询/截图工具（只读 assessment/review，图写 build/tmp/inspect）。

  python tools/assessment/review_inspect.py units
  python tools/assessment/review_inspect.py anomalies hanabi
  python tools/assessment/review_inspect.py locate hanabi --bar 29 --json
  python tools/assessment/review_inspect.py crop hanabi --bar 29 --scale 2
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from aiaomr_assess.review_inspect import main

if __name__ == "__main__":
    sys.exit(main())