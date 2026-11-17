#!/usr/bin/env python3
"""从仓库根目录运行 assessment：python tools/assessment/run_assessment.py [args]。"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from aiaomr_assess.cli import main

if __name__ == "__main__":
    sys.exit(main())
