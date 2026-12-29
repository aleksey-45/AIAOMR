"""评估单元 split 分组（DEV/HOLDOUT）；供 C6 与 C3 协议共享。"""
from __future__ import annotations

DEV_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "staff_gallery",
             "hanabi", "parade")

HOLDOUT_UNITS = ("da_shi_sui_xiong_kou", "stay_with_me", "yuai")

_SPLIT_OVERLAP = sorted(set(DEV_UNITS) & set(HOLDOUT_UNITS))
if _SPLIT_OVERLAP:
    raise RuntimeError(
        f"DEV_UNITS 与 HOLDOUT_UNITS 必须互斥，当前重叠: {_SPLIT_OVERLAP}")


def split_of(unit: str) -> str:
    """单元 split：holdout 清单优先；未登记单元默认 dev。"""
    return "holdout" if unit in HOLDOUT_UNITS else "dev"


__all__ = ["DEV_UNITS", "HOLDOUT_UNITS", "split_of"]
