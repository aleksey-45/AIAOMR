"""命令行的测试（规格 §2.10、§7.1、§10；计划任务 13 的四个用例）。全部走离线回放。"""

from __future__ import annotations

import json
from pathlib import Path

import pytest
from PIL import Image

from aiaomr.cli import main
from aiaomr.events.model import STAGES as EVENT_STAGES
from tests.fixtures.pages import one_system_page


def test_attach_digit_geometry_sorts_equal_left_blocks(monkeypatch, tmp_path: Path) -> None:
    """同一裁片里 TAB 块 left 相同时，挂 hint 不许拿 dict 当排序键（雨爱暴露）。"""
    import numpy as np

    from aiaomr.cli import bridges
    from aiaomr.score.locate.tab import digits as digit_geometry
    from aiaomr.score.tab import facts as tab_facts

    monkeypatch.setattr(digit_geometry, "crop_layout", lambda *args, **kwargs: object())
    monkeypatch.setattr(digit_geometry, "scan_blocks_in_crop", lambda *args, **kwargs: [
        type("Block", (), {"left": 1, "right": 5, "string": 1, "tied": False})(),
        type("Block", (), {"left": 1, "right": 5, "string": 2, "tied": False})(),
    ])
    monkeypatch.setattr(tab_facts, "page_x_to_crop_in_task",
                        lambda x, task, width: x)
    pageset = type("PageSet", (), {"pages": [
        type("Page", (), {"systems": [type("System", (), {"id": 1, "tabLines": [0, 10, 20, 30]})()]})()]})()
    task = type("Task", (), {
        "hints": {"page": 1, "system": 1}, "system": 1, "callId": "c",
        "crop": type("Crop", (), {"path": "c.png", "box": [0, 0, 100, 100]})(),
        "measures": [type("Box", (), {"index": 1, "x0": 0, "x1": 100})()],
    })()
    bridges.attach_digit_geometry([task], pageset, {"c": np.zeros((10, 10), np.uint8)})
    assert task.hints["digits"][1] == [
        {"string": 1, "tied": False}, {"string": 2, "tied": False}]


def make_page(tmp_path: Path) -> Path:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    path = tmp_path / "page.png"
    Image.fromarray(arr).convert("RGB").save(path)
    return path


def read_content(measures: int = 1, start: int = 1) -> dict:
    payload = []
    for index in range(start, start + measures):
        beats = [
            {"duration": "quarter", "dots": 0, "rest": False,
             "notes": [{"string": 1, "fret": 3, "pitch": 46, "digit": "3"}]}
            for _ in range(4)
        ]
        payload.append({"index": index, "beats": beats})
    return {"measures": payload}


def write_fixtures(out_dir: Path, title: str = "测试曲") -> None:
    calls = out_dir / "calls"
    calls.mkdir(parents=True, exist_ok=True)
    skeleton = {
        "timeSignature": {"beats": 4, "beatType": 4},
        "keySignature": "CMajor",
        "tempo": 96,
        "tuning": [28, 33, 38, 43],
        "stringCount": 4,
        "title": title,
        "artist": "测试作者",
    }
    (calls / "skeleton.resp.json").write_text(
        json.dumps({"content": json.dumps(skeleton, ensure_ascii=False), "usage": {}, "raw": {}},
                   ensure_ascii=False),
        encoding="utf-8",
    )
    # 2026-10-23 起默认 1 小节/裁片（crop.max_measures_per_call=1），所以 2 个小节
    # 会拆成 01s01p01 / 01s01p02 两次调用，每个回放各自一小节的读数。
    for part, index in ((1, 1), (2, 2)):
        (calls / f"01s01p{part:02d}.resp.json").write_text(
            json.dumps({"content": json.dumps(read_content(1, start=index)), "usage": {}, "raw": {}},
                       ensure_ascii=False),
            encoding="utf-8",
        )


def run_cli(tmp_path: Path, page: Path, *extra: str, song: str = "测试曲"):
    out_dir = tmp_path / "out"
    code = main(["run", "--input", str(page), "--provider", "stub", "--out", str(out_dir),
                 "--format", "ndjson", "--song", song, *extra])
    return code, out_dir


def read_events(out_dir: Path) -> list[dict]:
    return [json.loads(line) for line in (out_dir / "events.ndjson").read_text(
        encoding="utf-8").splitlines() if line.strip()]


def test_full_run_writes_gp5_and_valid_events(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    events = read_events(out_dir)
    assert [event["seq"] for event in events] == list(range(1, len(events) + 1))
    assert {event["stage"] for event in events} <= EVENT_STAGES
    finished = [event for event in events if event["event"] == "run.finished"]
    assert len(finished) == 1 and finished[0]["data"]["status"] == "ok"
    delivery = finished[0]["data"]["delivery"]
    assert set(delivery) == {"delivered", "confidence", "warnings", "suspicious",
                             "reviewThreshold", "needsReview"}
    assert delivery["delivered"] is True
    assert finished[0]["data"]["cny"] == "0.0000"  # stub 无 cost_cny：零计费
    # 规范 §10.4：成功路径必须带 gp5 / artifacts（human 渲染靠 gp5）。
    assert finished[0]["data"]["gp5"] == str(out_dir / "测试曲.gp5")
    artifacts = finished[0]["data"]["artifacts"]
    assert str(out_dir / "测试曲.gp5") in artifacts
    assert (out_dir / "测试曲.gp5").exists()
    payload = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert payload["score"]["measureCount"] == 2


def test_resume_does_not_repeat_paid_calls(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    assert run_cli(tmp_path, page)[0] == 0
    code, out_dir = run_cli(tmp_path, page, "--resume")

    events = read_events(out_dir)
    read_done = [event for event in events if event["event"] == "read.done"][-1]
    assert read_done["data"]["calls"] == 0
    assert read_done["data"]["cached"] >= 1


def test_write_validation_failure_blocks_with_exit_2(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir, title="吉他🎸")  # cp936 编不进去，写出前校验必须拒绝

    code, out_dir = run_cli(tmp_path, page)

    assert code == 2
    events = read_events(out_dir)
    block = [event for event in events if event["event"] == "block"][-1]
    assert block["data"]["code"] == "E_BUILD_VALIDATE"
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "failed"
    # 规范 §10.4 / §7.1.1：失败路径的 run.finished 必须带 block{stage,error,reason,...}。
    assert finished["data"]["block"]["stage"] == "write"
    assert finished["data"]["block"]["error"] == "E_BUILD_VALIDATE"
    assert finished["data"]["block"]["reason"]
    assert finished["data"]["gp5"] is None
    assert not (out_dir / "测试曲.gp5").exists()
    # 之前的中间产物必须保留
    assert (out_dir / "pageset.json").exists()
    assert (out_dir / "skeleton.json").exists()


def test_interrupt_returns_130(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    monkeypatch.setenv("AIAOMR_TEST_STUB_INTERRUPT_AFTER", "1")

    code, out_dir = run_cli(tmp_path, page)

    assert code == 130
    events = read_events(out_dir)
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "aborted"  # 规范 §10.4：中断记 aborted
    assert finished["data"]["gp5"] is None
    assert finished["data"]["delivery"]["delivered"] is False
    assert finished["data"]["cny"] == "0.0000"
    assert finished["data"]["cnyActual"] == "0.0000"
    assert finished["data"]["cnyPer8"] is None  # 还没装配 IR，没有小节分母


def test_run_emits_one_route_decided_event(tmp_path: Path) -> None:
    """读模式决定由 score.route 路由层给出并落一条 `route.decided` 事件。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    events = read_events(out_dir)
    decisions = [event for event in events if event["event"] == "route.decided"]
    assert len(decisions) == 1
    data = decisions[0]["data"]
    assert decisions[0]["stage"] == "read"
    assert set(data) == {"mode", "ops", "params", "confidence", "reasons",
                         "warnings", "profile"}
    read_done = [event for event in events if event["event"] == "read.done"][-1]
    assert data["mode"] == read_done["data"]["mode"]
    assert data["ops"] and data["confidence"] == 1.0


def test_until_skeleton_stops_with_unfinished_delivery(tmp_path: Path) -> None:
    """`--until skeleton` 在骨架后停下：stopped、run.finished 恰好一次、未写出即未交付。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "skeleton")

    events = read_events(out_dir)
    assert [event["seq"] for event in events] == list(range(1, len(events) + 1))
    finished = [event for event in events if event["event"] == "run.finished"]
    assert len(finished) == 1 and finished[0]["data"]["status"] == "stopped"
    assert (out_dir / "skeleton.json").exists()
    assert not (out_dir / "judgements.json").exists()  # read/verify 没有跑
    assert not (out_dir / "测试曲.gp5").exists()
    delivery = finished[0]["data"]["delivery"]
    assert delivery["delivered"] is False


def _patch_audit_failure(monkeypatch) -> None:
    """把 alphaTab 审计固定成"可用但不通过"：barErrors=1。"""
    import aiaomr.cli.stage_output as stage_output

    def fake_audit(path):
        return {"available": True, "pitchMismatch": 0, "barErrors": 1, "details": []}

    monkeypatch.setattr(stage_output, "audit", fake_audit)


def test_audit_failure_writes_file_with_warning_by_default(tmp_path: Path, monkeypatch) -> None:
    """审计未通过默认不再阻断：文件保留、build.audit.failed=true、退出码 0、报警进事件。"""
    _patch_audit_failure(monkeypatch)
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert (out_dir / "测试曲.gp5").exists()
    ir = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert ir["build"]["audit"]["barErrors"] == 1
    assert ir["build"]["audit"]["failed"] is True
    events = read_events(out_dir)
    failed = [event for event in events if event["event"] == "audit.failed"]
    assert failed and failed[-1]["level"] == "warn"
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "ok"
    assert finished["data"]["warnings"] == ["E_AUDIT"]
    delivery = finished["data"]["delivery"]
    assert delivery["delivered"] is True  # 审计告警不扣成品


def test_delivery_confidence_is_exact_weighted_sum() -> None:
    """confidence = 0.50*审计 + 0.30*(1-可疑比例) + 0.20*(1-报警/20)，四位小数。"""
    from aiaomr.cli.delivery import build_delivery

    clean = build_delivery(delivered=True, audit={"available": True, "failed": False},
                           suspicious=0, measures=100, alarms=0, review_threshold=0.5)
    noisy = build_delivery(delivered=True, audit={"available": True, "failed": False},
                           suspicious=7, measures=162, alarms=109, review_threshold=0.5)
    missing_audit = build_delivery(delivered=True, audit=None,
                                   suspicious=0, measures=10, alarms=0, review_threshold=0.5)
    failed_audit = build_delivery(delivered=True, audit={"available": True, "failed": True},
                                  suspicious=0, measures=10, alarms=0, review_threshold=0.5)
    not_delivered = build_delivery(delivered=False, audit={"available": True, "failed": False},
                                   suspicious=0, measures=10, alarms=0, warnings=["E_AUDIT"],
                                   review_threshold=0.5)

    assert clean["confidence"] == 1.0
    assert noisy["confidence"] == round(0.5 + 0.3 * (1 - 7 / 162), 4)
    assert missing_audit["confidence"] == 0.75  # 审计不可用取中性 0.5
    assert failed_audit["confidence"] == 0.5
    assert not_delivered["confidence"] == 0.0
    assert not_delivered["warnings"] == ["E_AUDIT"]


# ---- E：成本账本上报（cny / cnyPer8 / cnyActual、metrics.summary、block spent*） ----


def _install_cost_provider(monkeypatch, valley: str = "0.0010", peak: str = "0.0014"):
    """把 route/skeleton/read 的 make_provider 换成"包一层成本"的 stub。

    包装器给每个响应补非空 usage（否则 stub 的回放 usage={} 不会触发记账），并返回固定
    谷价/峰价单价；`charged` 记 charge 次数（每次 charge 调一次 peak=True）。
    """
    from dataclasses import replace
    from decimal import Decimal

    from aiaomr.cli import control, route, stage_read, stage_skeleton

    valley_cost, peak_cost = Decimal(valley), Decimal(peak)

    class CostProvider:
        def __init__(self, inner) -> None:
            self.caps = inner.caps
            self.inner = inner
            self.charged = 0

        def read(self, request):
            response = self.inner.read(request)
            usage = dict(response.usage or {})
            usage.setdefault("prompt_tokens", 10)
            return replace(response, usage=usage)

        def cost_cny(self, usage, peak: bool = False):
            if peak:
                self.charged += 1
                return peak_cost
            return valley_cost

    holder: dict = {}

    def factory(args, out_dir):
        if "provider" not in holder:
            holder["provider"] = CostProvider(control.make_provider(args, out_dir))
        return holder["provider"]

    for module in (route, stage_read, stage_skeleton):
        monkeypatch.setattr(module, "make_provider", factory)
    return holder


def _money_text(value) -> str:
    return f"{value:.4f}"


def _per8_text(value, measures: int) -> str:
    from decimal import ROUND_HALF_UP, Decimal

    per8 = Decimal(value) * 8 / Decimal(measures)
    return f"{per8.quantize(Decimal('0.0001'), rounding=ROUND_HALF_UP):.4f}"


def test_cost_guard_tracks_valley_and_actual(tmp_path: Path) -> None:
    """CostGuard：valley、actual 双账本；provider 不支持 peak 参数时 actual 回退 valley。"""
    from decimal import Decimal

    from aiaomr.cli.budget import CostGuard
    from aiaomr.cli.reporter import Reporter

    class PeakAware:
        def cost_cny(self, usage, peak: bool = False):
            return Decimal("0.0014") if peak else Decimal("0.0010")

    class ValleyOnly:
        def cost_cny(self, usage):
            return Decimal("0.0010")

    reporter = Reporter(tmp_path / "out", "ndjson")
    try:
        guard = CostGuard(Decimal("1.0000"))
        for _ in range(2):
            guard.charge(reporter, tmp_path / "out", PeakAware(), {}, label="调用")
        assert guard.cumulative == Decimal("0.0020")
        assert guard.cumulative_actual == Decimal("0.0028")

        fallback = CostGuard(Decimal("1.0000"))
        fallback.charge(reporter, tmp_path / "out", ValleyOnly(), {}, label="调用")
        assert fallback.cumulative == Decimal("0.0010")
        assert fallback.cumulative_actual == Decimal("0.0010")
    finally:
        reporter.close()


def test_run_finished_and_metrics_report_cost_ledger(tmp_path: Path, monkeypatch) -> None:
    """成功收尾：run.finished / metrics.json / metrics.summary 带同一份成本账本。"""
    from decimal import Decimal

    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    holder = _install_cost_provider(monkeypatch)

    code, out_dir = run_cli(tmp_path, page)

    fake = holder["provider"]
    cny = Decimal("0.0010") * fake.charged
    actual = Decimal("0.0014") * fake.charged
    ir_payload = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    measures = len(ir_payload["measures"])

    events = read_events(out_dir)
    finished = [event for event in events if event["event"] == "run.finished"][-1]["data"]
    assert finished["cny"] == _money_text(cny)
    assert finished["cnyActual"] == _money_text(actual)
    assert finished["cnyPer8"] == _per8_text(cny, measures)

    metrics = json.loads((out_dir / "metrics.json").read_text(encoding="utf-8"))
    assert metrics["cny"] == _money_text(cny)
    assert metrics["cnyActual"] == _money_text(actual)
    assert metrics["cnyPer8"] == _per8_text(cny, measures)

    summaries = [event for event in events if event["event"] == "metrics.summary"]
    assert len(summaries) == 1
    summary = summaries[0]["data"]
    assert summary["cny"] == _money_text(cny)
    assert summary["measures"] == measures




def test_stage_read_packs_geometry_side_evidence() -> None:
    """stage_read 的旁路打包：TAB 攻击 onset x（非 tied 块聚类）→ ReadContext。"""
    from types import SimpleNamespace

    from aiaomr.cli.stage_read import _parse_contexts, _tab_attack_onset_xs

    tab = SimpleNamespace(blocks_by_measure={
        5: [{"string": 3, "tied": False, "x": 1567.4},
            {"string": 2, "tied": False, "x": 1661.1},
            {"string": 2, "tied": True, "x": 1715.4},
            {"string": 1, "tied": False, "x": 1769.1}],
        6: [{"string": 1, "tied": True, "x": 100.0}],
    })
    tasks = [SimpleNamespace(
        crop=SimpleNamespace(deg=12.0),
        measures=[SimpleNamespace(index=index, x0=0, x1=2000)
                  for index in (5, 6)],
    )]
    xs = _tab_attack_onset_xs(tab, tasks)
    assert xs is not None
    assert len(xs[5]) == 3 and xs[6] == ()

    geometry = SimpleNamespace(
        beat_xs={5: (1567.0, 1661.0, 1769.0), 6: (100.0,)},
        tokens={5: (("beam_layers:1",), ("beam_layers:1",), ("beam_layers:1",)),
                6: (("rest_kind:hook",),)},
    )
    contexts = _parse_contexts(geometry, tasks, xs)
    assert contexts is not None
    assert contexts[5].beat_xs == (1567.0, 1661.0, 1769.0)
    assert contexts[5].tab_onsets_x is not None and len(contexts[5].tab_onsets_x) == 3
    assert contexts[5].deg == 12.0
    assert contexts[5].tokens is not None
    assert _parse_contexts(SimpleNamespace(beat_xs={}, tokens={}), tasks, xs) is None
