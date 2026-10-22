"""全局事实读取（L2）的测试：调号窄图与严格解析（规格 §2.2 P1）。

模型访问属于 L2（`measure/global_facts.py`）；L3 的骨架模块只消费这里返回的事实。
"""

from __future__ import annotations

from pathlib import Path

from PIL import Image

from aiaomr.kernel.contracts import Crop
from aiaomr.measure.global_facts import parse_key, read_key_facts
from aiaomr.providers.base import VisionResponse


class FakeProvider:
    def __init__(self, content: str, usage: dict | None = None) -> None:
        self.content = content
        self.usage = usage or {}
        self.calls = []

    def read(self, request):
        self.calls.append(request)
        return VisionResponse(content=self.content, usage=self.usage, duration_ms=1)


def make_crop(tmp_path: Path) -> Crop:
    path = tmp_path / "keysig.png"
    Image.new("RGB", (240, 80), "white").save(path)
    return Crop(path=str(path), box=[0, 0, 240, 80], kind="sheet", px=19200, deg=17.0, has_clef=True)


def test_parse_key_normalizes_names() -> None:
    assert parse_key('{"keySignature": "B major"}') == "BMajor"
    assert parse_key('{"keySignature": "Bb major"}') == "BbMajor"
    assert parse_key('{"keySignature": "F# minor"}') == "F#Minor"


def test_parse_key_returns_none_when_unreadable() -> None:
    assert parse_key('{"keySignature": null, "reason": "blurry"}') is None
    assert parse_key("not json") is None
    assert parse_key("") is None


def test_read_key_facts_uses_provider(tmp_path: Path) -> None:
    """调号窄图走一次模型调用；prompt 来自 L2 的 keysig.md，usage 要回传给编排层记账。"""
    usage = {"prompt_tokens": 100, "completion_tokens": 20}
    provider = FakeProvider(
        '{"keySignature": "BMajor", "accidentals": {"kind": "sharp", "count": 5}}', usage=usage
    )

    key, error, got_usage = read_key_facts(make_crop(tmp_path), provider)

    assert key == "BMajor"
    assert error is None
    assert got_usage == usage
    assert len(provider.calls) == 1
    assert "调号" in provider.calls[0].prompt_prefix


def test_read_key_facts_returns_error_when_crop_missing(tmp_path: Path) -> None:
    provider = FakeProvider('{"keySignature": "BMajor"}')
    missing = Crop(path=str(tmp_path / "nope.png"), box=[0, 0, 1, 1], kind="sheet",
                   px=1, deg=1.0, has_clef=True)

    key, error, usage = read_key_facts(missing, provider)

    assert key is None
    assert error is not None
    assert usage == {}
    assert provider.calls == []
