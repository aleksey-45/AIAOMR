"""全局事实读取（L2）的测试：调号窄图与严格解析（规格 §2.2 P1）。

模型访问属于 L2（`measure/global_facts.py`）；L3 的骨架模块只消费这里返回的事实。
"""

from __future__ import annotations

from aiaomr.measure.global_facts import parse_key


def test_parse_key_normalizes_names() -> None:
    assert parse_key('{"keySignature": "B major"}') == "BMajor"
    assert parse_key('{"keySignature": "Bb major"}') == "BbMajor"
    assert parse_key('{"keySignature": "F# minor"}') == "F#Minor"


