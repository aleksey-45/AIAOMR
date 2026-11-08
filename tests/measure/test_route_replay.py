"""route 离线回放接口（I1）：fixture 查找、raw 回退、缓存命中与零计费。"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from aiaomr.measure import prompt_registry
from aiaomr.measure.route import route
from aiaomr.providers.registry import get_provider
from aiaomr.score.route import OperationRegistry

REPLAY = Path(__file__).resolve().parents[1] / "fixtures" / "replay-correction" / "route"
CASES = sorted(path.name for path in REPLAY.iterdir() if path.is_dir())
ALLOWED = tuple(spec.op_id for spec in OperationRegistry.all())
PROFILE = {
    "inputClass": 3,
    "pages": [{"page": 1, "megapixels": 34.79, "skewDeg": 0.0, "colorRatio": 0.0005,
               "noise": 0.0001, "staffLineConfidence": 1.0, "tabLineConfidence": 0.98}],
}


class _Recording:
    def __init__(self, inner) -> None:
        self.inner = inner
        self.requests: list = []

    def read(self, request):
        self.requests.append(request)
        return self.inner.read(request)


def _run_case(case: str, tmp_path: Path, sha: str = "a" * 64):
    provider = get_provider("stub", offline_dir=str(REPLAY / case))
    recording = _Recording(provider)
    outcome = route(PROFILE, recording, tmp_path / "out", sha,
                    allowed_ops=ALLOWED, input_class=3)
    return outcome, recording, provider


@pytest.mark.parametrize("case", CASES)
def test_route_fixture_layout_and_zero_usage(case: str) -> None:
    files = list((REPLAY / case).iterdir())
    assert [path.name for path in files] == ["route.resp.json"]
    data = json.loads(files[0].read_text(encoding="utf-8"))
    assert data.get("usage") == {}


def test_top_level_route_replay_parses_and_never_sends_images(tmp_path: Path) -> None:
    outcome, recording, provider = _run_case("top_level", tmp_path)

    assert outcome.cached is False and outcome.attempts == 1
    assert outcome.decision.inputClass == 3
    assert "read.rhythm_geometry" in outcome.decision.pages[0].ops
    request = recording.requests[0]
    assert request.call_id == "route"
    assert request.images == ()
    assert request.prompt_version == prompt_registry.version_for("route")
    assert outcome.usage == ({},)
    assert not hasattr(provider, "cost_cny")  # 零计费


def test_raw_fallback_route_replay(tmp_path: Path) -> None:
    outcome, _recording, _provider = _run_case("raw_fallback", tmp_path, sha="b" * 64)

    assert outcome.decision.pages[0].ops == ["read.rhythm_geometry", "read.tab_geometry"]


def test_route_cache_reuses_without_provider_call(tmp_path: Path) -> None:
    _run_case("top_level", tmp_path)
    missing = tmp_path / "missing-replay"
    missing.mkdir()

    outcome = route(PROFILE, get_provider("stub", offline_dir=str(missing)),
                    tmp_path / "out", "a" * 64, allowed_ops=ALLOWED, input_class=3)

    assert outcome.cached is True
    assert outcome.attempts == 0
