"""命令行的测试（规格 §2.10、§7.1、§10；计划任务 13 的四个用例）。全部走离线回放。"""

from __future__ import annotations

import json
import os
import threading
import time
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli import main
from aiaomr.providers.base import VisionResponse
from tests.fixtures.pages import one_system_page

ROOT = Path(__file__).resolve().parents[1]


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
    finished = [event for event in events if event["event"] == "run.finished"]
    assert len(finished) == 1 and finished[0]["data"]["status"] == "ok"
    delivery = finished[0]["data"]["delivery"]
    assert set(delivery) == {"delivered", "confidence", "warnings", "suspicious",
                             "reviewThreshold", "needsReview"}
    assert delivery["delivered"] is True
    assert delivery["warnings"] == []
    assert delivery["suspicious"] >= 0
    assert delivery["reviewThreshold"] == 0.50
    assert 0.0 < delivery["confidence"] <= 1.0
    assert delivery["needsReview"] == (delivery["confidence"] < 0.50)
    assert finished[0]["data"]["cny"] == "0.0000"  # stub 无 cost_cny：零计费
    assert finished[0]["data"]["cnyActual"] == "0.0000"
    assert finished[0]["data"]["cnyPer8"] == "0.0000"
    assert (out_dir / "测试曲.gp5").exists()
    assert (out_dir / "ir.json").exists()
    payload = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert payload["score"]["measureCount"] == 2


def test_resume_does_not_repeat_paid_calls(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    assert run_cli(tmp_path, page)[0] == 0
    code, out_dir = run_cli(tmp_path, page, "--resume")

    assert code == 0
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
    assert finished["data"]["status"] == "failed" and finished["data"]["exitCode"] == 2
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
    assert finished["data"]["status"] == "interrupted"
    assert finished["data"]["delivery"]["delivered"] is False
    assert finished["data"]["cny"] == "0.0000"
    assert finished["data"]["cnyActual"] == "0.0000"
    assert finished["data"]["cnyPer8"] is None  # 还没装配 IR，没有小节分母


def test_until_stage_stops_early(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "locate")

    assert code == 0
    events = read_events(out_dir)
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "stopped"
    assert not (out_dir / "测试曲.gp5").exists()


def test_budget_measure_count_expands_multirest() -> None:
    """预算分母按 V-09 用 IR 小节数：显示小节 + 多小节休止展开后的条数。"""
    from types import SimpleNamespace

    from aiaomr.cli import _budget_measure_count

    tasks = [SimpleNamespace(measures=[1, 2]), SimpleNamespace(measures=[3])]
    skeleton = SimpleNamespace(
        multiRest=[SimpleNamespace(count=5), SimpleNamespace(count=2)]
    )

    # 3 个显示小节 + (5-1)+(2-1) 个展开出来的小节 = 3 + 5 + 2 = 10？不对：
    # 多小节休止的显示小节本身被 skip 出 tasks，所以要补回整段条数 5+2。
    assert _budget_measure_count(tasks, skeleton) == 3 + 5 + 2

def test_verify_runs_a8_when_glyph_facts_disagree(tmp_path: Path, monkeypatch) -> None:
    """CLI 接线 smoke：字形事实与模型 digit 不一致时，judgements.json 里出现 A8。

    字形链本身由 	ests/score/tab/test_read_facts.py 用合成裁片覆盖；这里只验
    "CLI 把 facts 交给 verify"这一段接线。
    """
    import aiaomr.score.tab.read as tab_read
    from aiaomr.score.tab.read import TabFacts
    from aiaomr.score.verify.digit_check import GlyphFact

    def fake_read_tab_facts(tasks, systems, images, reads):
        return TabFacts(
            blocks_by_measure={},
            labels_by_measure={},
            facts=[GlyphFact(measure=1, note_index=0, model_digit="3", geom_label="6",
                             score=0.99, margin=0.3, block_glyphs=1)],
            counts=[],
            samples=[],
            classes={"6": 3},
            removed=0,
            abstained_blocks=0,
        )

    monkeypatch.setattr(tab_read, "read_tab_facts", fake_read_tab_facts)
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    alarms = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))["alarms"]
    a8 = [alarm for alarm in alarms if alarm["rule"] == "A8"]
    assert len(a8) == 1
    assert a8[0]["claimed"] == "3" and a8[0]["expected"] == "6"


def test_rhythm_second_opinion_skips_and_caches(tmp_path: Path, monkeypatch) -> None:
    """A1 失败时 CLI 会跑几何第二意见；合成页上没有符头 → 记为跳过、读数不动、报警照报。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    bad = read_content(1)
    for beat in bad["measures"][0]["beats"]:
        beat["dots"] = 1  # 4 个附点四分 = 48，超过 4/4 的 32，触发 A1
    (out_dir / "calls" / "01s01p01.resp.json").write_text(
        json.dumps({"content": json.dumps(bad), "usage": {}, "raw": {}}, ensure_ascii=False),
        encoding="utf-8",
    )

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    judgements = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))
    info = judgements["rhythmSecondOpinion"]
    assert info["suspects"] == [1]
    assert info["adopted"] == []
    assert info["skipped"][0]["reason"] == "geometry_not_confident"
    a1 = [alarm["measure"] for alarm in judgements["alarms"] if alarm["rule"] == "A1"]
    assert a1 == [1]

    # 几何读数缓存：第一次跑完落盘；第二次 --resume 命中缓存，不再跑几何 CV
    cache_path = out_dir / "rhythm-geometry.json"
    cache = json.loads(cache_path.read_text(encoding="utf-8"))
    assert cache["inputSha256"] and "1" in cache["measures"]

    import aiaomr.score.rhythm_second_opinion as second_opinion

    def boom(arr, system, time_signatures):
        raise AssertionError("缓存命中时不该再跑几何读数")

    monkeypatch.setattr(second_opinion, "read_system_rhythm", boom)
    code, out_dir = run_cli(tmp_path, page, "--resume")
    assert code == 0
    cached_info = json.loads(
        (out_dir / "judgements.json").read_text(encoding="utf-8"))["rhythmSecondOpinion"]
    assert cached_info["cached"] == 1
    assert cached_info["adopted"] == []


def test_choose_read_mode_routing() -> None:
    """读数模式：class≠3 或几何可疑比例 >50% → 整首模型；0 可疑 → 几何；其余混合。"""
    from aiaomr.cli.stage_read import (
        READ_MODE_GEOMETRY, READ_MODE_HYBRID, READ_MODE_MODEL, choose_read_mode)

    assert choose_read_mode(1, 0, 80) == READ_MODE_MODEL
    assert choose_read_mode(3, 73, 78) == READ_MODE_MODEL
    assert choose_read_mode(3, 0, 78) == READ_MODE_GEOMETRY
    assert choose_read_mode(3, 34, 162) == READ_MODE_HYBRID


def test_run_emits_one_route_decided_event(tmp_path: Path) -> None:
    """读模式决定由 score.route 路由层给出并落一条 `route.decided` 事件。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    events = read_events(out_dir)
    assert [event["seq"] for event in events] == list(range(1, len(events) + 1))
    decisions = [event for event in events if event["event"] == "route.decided"]
    assert len(decisions) == 1
    data = decisions[0]["data"]
    assert decisions[0]["stage"] == "read"
    assert set(data) == {"mode", "ops", "params", "confidence", "reasons",
                         "warnings", "profile"}
    read_done = [event for event in events if event["event"] == "read.done"][-1]
    assert data["mode"] == read_done["data"]["mode"]
    assert data["ops"] and data["confidence"] == 1.0
    assert data["profile"]["pages"] == 1
    assert data["profile"]["width"] == 1600 and data["profile"]["height"] == 420
    assert data["profile"]["total"] > 0
    assert len([event for event in events if event["event"] == "run.finished"]) == 1


def test_route_decided_class_not_3_selects_model_pipeline(tmp_path: Path) -> None:
    """class≠3（坏输入保底）→ 路由结果是整首模型读，op 组合里没有可疑复核。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--class", "1", "--until", "read")

    assert code == 0
    data = [event for event in read_events(out_dir)
            if event["event"] == "route.decided"][-1]["data"]
    assert data["mode"] == "model"
    assert "read.model_all" in data["ops"]
    assert "read.model_review" not in data["ops"]
    assert "input_class_not_3" in data["reasons"]


def test_tab_facts_for_verify_reuses_read_pass(monkeypatch) -> None:
    """verify 复用 read pass2 的 TabFacts：任务覆盖小节的读数没变就不重跑字形链。"""
    from types import SimpleNamespace

    from aiaomr.cli import stage_verify
    from aiaomr.kernel.contracts import MeasureRead

    read = MeasureRead(index=1, beats=[])
    cached = object()
    task = SimpleNamespace(measures=[SimpleNamespace(index=1)])
    ctx = SimpleNamespace(
        tasks=[task],
        reads=[read, MeasureRead(index=99, beats=[])],
        tab_facts=cached,
        tab_facts_reads=[read],
        pageset=None,
        crop_images={},
    )
    # 多小节休止补出来的读数（index=99）不在任务里，不影响复用。
    assert stage_verify.tab_facts_for_verify(ctx) is cached

    def fresh(*args, **kwargs):
        return "fresh"

    monkeypatch.setattr(stage_verify, "collect_tab_facts", fresh)
    ctx.reads = [MeasureRead(index=1, beats=[], unreadable=True)]
    assert stage_verify.tab_facts_for_verify(ctx) == "fresh"


def test_second_run_skips_tab_chain(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    """TAB 两遍字形事实 + 滑弦落盘缓存：第二次 `--resume` 不再跑字形链与滑弦检测。

    第一次跑把 `tab-geometry.json` 落盘；第二次命中缓存，即使把字形链与滑弦检测都换成
    抛异常也必须成功（说明两遍 pass 与 slides 都被缓存跳过）。
    """
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    assert run_cli(tmp_path, page)[0] == 0
    cache_path = out_dir / "tab-geometry.json"
    assert cache_path.exists()

    def boom(*args, **kwargs):
        raise AssertionError("TAB 缓存命中时不该再跑字形链/滑弦检测")

    monkeypatch.setattr("aiaomr.cli.stage_read.collect_tab_facts", boom)
    monkeypatch.setattr("aiaomr.cli.stage_read._geometry_slides", boom)
    code, out_dir = run_cli(tmp_path, page, "--resume")

    assert code == 0
    assert cache_path.exists()


def _force_geometry_mode(monkeypatch: pytest.MonkeyPatch) -> None:
    """强制走几何模式：不伪造模型复核结果，只把"选模式 + 复核"两步跳过。"""
    from aiaomr.cli import stage_read

    def no_model_check(ctx, tasks, geometry, provider):
        ctx.reads = list(geometry.reads)
        return 0, 0, 0

    monkeypatch.setattr(
        stage_read, "choose_read_mode",
        lambda *args, **kwargs: stage_read.READ_MODE_GEOMETRY)
    monkeypatch.setattr(stage_read, "_check_suspicious", no_model_check)


def test_geometry_mode_writes_no_crop_png(tmp_path: Path, monkeypatch) -> None:
    """几何模式（A3.1）：read 后 `pageNN/crops` 下 0 张 png；TAB 缓存命中后连渲染都不做。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    _force_geometry_mode(monkeypatch)

    code, out_dir = run_cli(tmp_path, page, "--until", "read")
    assert code == 0
    assert list(out_dir.glob("page*/crops/*.png")) == []
    assert (out_dir / "tab-geometry.json").exists()

    from aiaomr.measure import crop_plan

    def boom(*args, **kwargs):
        raise AssertionError("TAB 缓存命中时 geometry 模式不该再渲染裁片")

    monkeypatch.setattr("aiaomr.cli.stage_read.collect_tab_facts", boom)
    monkeypatch.setattr(crop_plan, "_render_spec_image", boom)
    code, out_dir = run_cli(tmp_path, page, "--until", "read", "--resume")

    assert code == 0
    assert list(out_dir.glob("page*/crops/*.png")) == []


def test_warm_read_with_tab_cache_does_not_render(tmp_path: Path, monkeypatch) -> None:
    """warm 读（TAB 缓存命中）只产任务元数据：不渲染、不写裁片 PNG。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    _force_geometry_mode(monkeypatch)
    assert run_cli(tmp_path, page, "--until", "read")[0] == 0

    from aiaomr.measure import crop_plan

    calls: list[str] = []

    def tracked(*args, **kwargs):
        calls.append("render")
        raise AssertionError("warm 读不该渲染裁片")

    monkeypatch.setattr(crop_plan, "_render_spec_image", tracked)
    monkeypatch.setattr("aiaomr.cli.stage_read.collect_tab_facts", tracked)
    code, out_dir = run_cli(tmp_path, page, "--until", "read", "--resume")

    assert code == 0
    assert calls == []
    assert list(out_dir.glob("page*/crops/*.png")) == []


def test_non_geometry_mode_materializes_crop_png(tmp_path: Path) -> None:
    """非几何模式（model/hybrid）：确定 mode 后把内存裁片物化成 PNG，模型回放照旧能读。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "read")

    assert code == 0
    pngs = sorted(out_dir.glob("page*/crops/*.png"))
    assert len(pngs) == 2, [path.name for path in pngs]
    assert all(path.stat().st_size > 0 for path in pngs)
    read_done = [event for event in read_events(out_dir) if event["event"] == "read.done"][-1]
    assert read_done["data"]["calls"] == 2


def test_class_not_3_keeps_disk_crop_plan(tmp_path: Path, monkeypatch) -> None:
    """class≠3（彩色输入/视频截图保底）继续走旧的 `plan()` 写盘路径，不进内存裁片。"""
    from aiaomr.measure import crop_plan

    def boom(*args, **kwargs):
        raise AssertionError("class≠3 不该走内存裁片规划")

    monkeypatch.setattr(crop_plan, "plan_in_memory", boom)
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--class", "1", "--until", "read")

    assert code == 0
    assert list(out_dir.glob("page*/crops/*.png")) != []


def make_page_dir(tmp_path: Path, count: int = 4) -> Path:
    """写 count 张合成页到一个输入目录（多页才会出现每页一次 structure 调用）。"""
    input_dir = tmp_path / "pages"
    input_dir.mkdir(exist_ok=True)
    for index in range(count):
        arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
        Image.fromarray(arr).convert("RGB").save(input_dir / f"p{index + 1}.png")
    return input_dir


class _TimedFakeProvider:
    """假 provider：每次 read 睡 delay 秒并记录调用起止时间（用于验证骨架阶段并行）。"""

    def __init__(self, delay: float = 0.15, title: str = "并行曲") -> None:
        self.delay = delay
        self.title = title
        self._lock = threading.Lock()
        self.spans: list[tuple[float, float, str]] = []

    def read(self, request):
        started = time.perf_counter()
        time.sleep(self.delay)
        finished = time.perf_counter()
        with self._lock:
            self.spans.append((started, finished, request.call_id))
        if request.call_id == "skeleton":
            payload = {
                "timeSignature": {"beats": 4, "beatType": 4},
                "keySignature": "CMajor",
                "tempo": 96,
                "tuning": [28, 33, 38, 43],
                "stringCount": 4,
                "title": self.title,
                "artist": "并行作者",
            }
        elif request.call_id == "keysig":
            payload = {"keySignature": "CMajor"}
        else:
            payload = {"bars": []}
        return VisionResponse(
            content=json.dumps(payload, ensure_ascii=False), usage={},
            duration_ms=int(self.delay * 1000),
        )


class _InlineExecutor:
    """同步版线程池：每次 submit 立即执行，用来得到"串行参考"结果。"""

    def __init__(self, *args, **kwargs) -> None:
        pass

    def __enter__(self):
        return self

    def __exit__(self, *exc_info) -> bool:
        return False

    def submit(self, fn, *args, **kwargs):
        class _Done:
            def __init__(self, value) -> None:
                self._value = value

            def result(self):
                return self._value

        try:
            return _Done(fn(*args, **kwargs))
        except BaseException as exc:  # noqa: BLE001 - 把异常留到 result() 再抛
            class _Failed:
                def result(self):
                    raise exc

            return _Failed()


def test_skeleton_calls_run_in_parallel(tmp_path: Path, monkeypatch) -> None:
    """骨架阶段：1 次头部调用 +（印刷号缺失时）4 页 structure 兜底并行；墙钟 < 串行 0.5×。

    T3 之后干净谱面的调号/拍号/多小节休止由 CV 读（0 次模型调用），只剩一次头部调用取
    文本字段；这份合成页没有印刷小节号，多小节休止回退到结构模型读，因此仍是 5 次调用。
    """
    input_dir = make_page_dir(tmp_path, count=4)
    out_dir = tmp_path / "out"
    fake = _TimedFakeProvider(delay=0.15)
    monkeypatch.setattr("aiaomr.cli.stage_skeleton.make_provider", lambda args, out: fake)

    code = main(["run", "--input", str(input_dir), "--provider", "stub",
                 "--out", str(out_dir), "--format", "ndjson", "--song", "并行曲",
                 "--until", "skeleton"])

    assert code == 0
    call_ids = sorted(span[2] for span in fake.spans)
    assert call_ids == [
        "skeleton", "structure01", "structure02", "structure03", "structure04",
    ]
    wall = max(end for _start, end, _call_id in fake.spans) - min(
        start for start, _end, _call_id in fake.spans)
    serial_total = len(fake.spans) * fake.delay  # 串行下界：每次调用至少 delay 秒
    assert wall < 0.5 * serial_total, f"并行墙钟 {wall:.2f}s 未达串行 {serial_total:.2f}s 的 0.5×"
    assert (out_dir / "skeleton.json").exists()


def test_parallel_skeleton_json_matches_serial(tmp_path: Path, monkeypatch) -> None:
    """同一份 stub 回放下，并行与串行的 skeleton.json 必须逐字段相等。"""
    page = make_page(tmp_path)
    parallel_out = tmp_path / "out_parallel"
    write_fixtures(parallel_out)
    args = ["run", "--input", str(page), "--provider", "stub", "--format", "ndjson",
            "--song", "测试曲", "--until", "skeleton"]
    assert main([*args, "--out", str(parallel_out)]) == 0

    monkeypatch.setattr("aiaomr.cli.stage_skeleton.ThreadPoolExecutor", _InlineExecutor)
    serial_out = tmp_path / "out_serial"
    write_fixtures(serial_out)
    assert main([*args, "--out", str(serial_out)]) == 0

    parallel = json.loads((parallel_out / "skeleton.json").read_text(encoding="utf-8"))
    serial = json.loads((serial_out / "skeleton.json").read_text(encoding="utf-8"))
    assert parallel == serial


def test_until_skeleton_stops_and_finishes_once(tmp_path: Path) -> None:
    """`--until skeleton` 在骨架后停下；事件 seq 连续、run.finished 恰好一次。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "skeleton")

    assert code == 0
    events = read_events(out_dir)
    assert [event["seq"] for event in events] == list(range(1, len(events) + 1))
    finished = [event for event in events if event["event"] == "run.finished"]
    assert len(finished) == 1 and finished[0]["data"]["status"] == "stopped"
    assert (out_dir / "skeleton.json").exists()
    assert not (out_dir / "judgements.json").exists()  # read/verify 没有跑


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

    assert code == 0
    assert (out_dir / "测试曲.gp5").exists()
    assert (out_dir / "ir.json").exists()
    ir = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert ir["build"]["audit"]["barErrors"] == 1
    assert ir["build"]["audit"]["failed"] is True
    events = read_events(out_dir)
    failed = [event for event in events if event["event"] == "audit.failed"]
    assert failed and failed[-1]["level"] == "warn"
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "ok"
    assert finished["data"]["exitCode"] == 0
    assert finished["data"]["warnings"] == ["E_AUDIT"]
    delivery = finished["data"]["delivery"]
    assert delivery["delivered"] is True  # 审计告警不扣成品
    assert delivery["warnings"] == ["E_AUDIT"]
    assert 0.0 <= delivery["confidence"] < 1.0
    assert delivery["reviewThreshold"] == 0.50
    assert delivery["needsReview"] == (delivery["confidence"] < 0.50)


def test_audit_failure_strict_blocks_after_writing(tmp_path: Path, monkeypatch) -> None:
    """`--strict` 保留旧阻断行为：文件已写出，但以 E_AUDIT 阻断、退出码 2、不交付。"""
    _patch_audit_failure(monkeypatch)
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--strict")

    assert code == 2
    assert (out_dir / "测试曲.gp5").exists()
    assert (out_dir / "ir.json").exists()
    events = read_events(out_dir)
    block = [event for event in events if event["event"] == "block"][-1]
    assert block["data"]["code"] == "E_AUDIT"
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "failed"
    assert finished["data"]["exitCode"] == 2
    delivery = finished["data"]["delivery"]
    assert delivery["delivered"] is False
    assert delivery["warnings"] == ["E_AUDIT"]
    assert delivery["confidence"] == 0.0
    assert delivery["reviewThreshold"] == 0.50
    assert delivery["needsReview"] is True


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
    assert clean["needsReview"] is False
    assert noisy["needsReview"] is False
    # 严格小于：conf 恰好等于阈值不算需要复检
    assert failed_audit["needsReview"] is False
    # 未交付一律 needsReview=true
    assert not_delivered["needsReview"] is True


def test_delivery_needs_review_follows_review_threshold() -> None:
    """needsReview = confidence < reviewThreshold；阈值可调、只建议不阻断。"""
    from aiaomr.cli.delivery import build_delivery

    strict = build_delivery(delivered=True, audit=None,
                            suspicious=0, measures=10, alarms=0, review_threshold=0.90)
    loose = build_delivery(delivered=True, audit=None,
                           suspicious=0, measures=10, alarms=0, review_threshold=0.70)

    assert strict["confidence"] == 0.75 and strict["reviewThreshold"] == 0.9
    assert strict["needsReview"] is True
    assert loose["confidence"] == 0.75 and loose["reviewThreshold"] == 0.7
    assert loose["needsReview"] is False


def test_block_delivery_uses_reporter_review_threshold(tmp_path: Path) -> None:
    """阻断路径：Reporter 上有阈值就用它（run.py 从 cfg 挂上去）。"""
    from aiaomr.cli.control import block
    from aiaomr.cli.reporter import Reporter
    from aiaomr.kernel.errors import ErrorCode

    reporter = Reporter(tmp_path / "out", "ndjson")
    reporter.review_threshold = 0.8
    try:
        code = block(reporter, tmp_path / "out", "audit", ErrorCode.E_AUDIT, "审计未通过")
    finally:
        reporter.close()

    assert code == 2
    delivery = [event for event in read_events(tmp_path / "out")
                if event["event"] == "run.finished"][-1]["data"]["delivery"]
    assert delivery == {
        "delivered": False, "confidence": 0.0, "warnings": [],
        "suspicious": 0, "reviewThreshold": 0.8, "needsReview": True,
    }


def test_block_delivery_falls_back_to_default_review_threshold(tmp_path: Path) -> None:
    """阻断路径：Reporter 上没有阈值时用 delivery.py 的默认常量（与 configs 默认一致）。"""
    from aiaomr.cli.control import block
    from aiaomr.cli.reporter import Reporter
    from aiaomr.kernel.errors import ErrorCode

    reporter = Reporter(tmp_path / "out", "ndjson")
    try:
        block(reporter, tmp_path / "out", "read", ErrorCode.E_VLM_SCHEMA, "模型读数全部失败")
    finally:
        reporter.close()

    delivery = [event for event in read_events(tmp_path / "out")
                if event["event"] == "run.finished"][-1]["data"]["delivery"]
    assert delivery["reviewThreshold"] == 0.50
    assert delivery["delivered"] is False and delivery["needsReview"] is True


def test_delivery_not_delivered_when_stopped_before_write(tmp_path: Path) -> None:
    """`--until assemble` 停下：没有 .gp5，run.finished.delivery.delivered=false。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "assemble")

    assert code == 0
    finished = [event for event in read_events(out_dir)
                if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "stopped"
    delivery = finished["data"]["delivery"]
    assert delivery["delivered"] is False
    assert delivery["confidence"] == 0.0
    assert delivery["reviewThreshold"] == 0.50
    assert delivery["needsReview"] is True


def test_delivery_not_delivered_when_stopped_after_write(tmp_path: Path) -> None:
    """`--until write` 虽已写出 .gp5，但 status=stopped（未完成）→ delivered=false。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "write")

    assert code == 0
    assert (out_dir / "测试曲.gp5").exists()
    finished = [event for event in read_events(out_dir)
                if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "stopped"
    assert finished["data"]["delivery"]["delivered"] is False


def test_verify_records_staff_pitch_evidence(tmp_path: Path, monkeypatch) -> None:
    """A2 报警时 verify 接五线谱音高对账证据（judgements.staffPitch）；只读证据，不改报警。"""
    import aiaomr.score.verify.pitch_evidence as evidence
    from aiaomr.score.staff.read import MeasurePitchSet

    def fake_read_system(arr, system, key_signatures, clef_transpose, deg=None, onsets=None):
        return [MeasurePitchSet(measure=1, notes=(), pitches=(46, 46, 46, 46))]

    monkeypatch.setattr(evidence, "read_system", fake_read_system)
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    bad = read_content(1)
    for beat in bad["measures"][0]["beats"]:
        beat["notes"][0]["pitch"] = 40  # 模型报 40；按调弦+品数应为 46 → A2
    (out_dir / "calls" / "01s01p01.resp.json").write_text(
        json.dumps({"content": json.dumps(bad), "usage": {}, "raw": {}}, ensure_ascii=False),
        encoding="utf-8",
    )

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    judgements = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))
    staff_pitch = judgements["staffPitch"]
    assert staff_pitch["checked"] >= 1
    assert staff_pitch["agree"] >= 1
    a2 = [alarm for alarm in judgements["alarms"] if alarm["rule"] == "A2"]
    assert a2  # 证据不消报警：A2 照旧保留


@pytest.mark.parametrize(("mute_evidence", "adopted", "reason"), [
    (True, 1, None),
    (False, 0, "mute_no_evidence"),
])
def test_reread_integrate_carries_machine_mute_evidence(
    tmp_path: Path, mute_evidence: bool, adopted: int, reason: str | None,
) -> None:
    """生产路径：cli/reread 把 machine_labels 的 mute/X 证据合进 blocks，mute 修正才可采纳。"""
    from types import SimpleNamespace

    from aiaomr.cli.reread import integrate_corrections
    from aiaomr.kernel.contracts import MeasureRead, PageSet
    from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
    from aiaomr.providers.registry import get_provider
    from aiaomr.score.locate.tab.glyphs import BlockValue
    from aiaomr.score.skeleton.read import default_skeleton
    from aiaomr.score.tab.facts import TabFacts
    from aiaomr.score.verify.invariants import Alarm

    replay = tmp_path / "replay"
    replay.mkdir()
    correction = {"corrections": [{"measure": 1, "beat": 1, "field": "mute",
                                   "value": True, "reason": "机器 X 标签"}]}
    (replay / "correction.resp.json").write_text(json.dumps({
        "content": json.dumps(correction, ensure_ascii=False), "usage": {},
        "durationMs": 0, "raw": {}}, ensure_ascii=False), encoding="utf-8")
    evidence = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")
    read = MeasureRead(index=1, beats=[Beat(
        duration="quarter", dots=0, rest=False,
        notes=[Note(string=2, fret=3, pitch=33, digit=Digit(value="3", glyphs=1, bound=True))],
        evidence=evidence)])
    label = (BlockValue(labels=("X",), value=None, mute=True, score=0.9, margin=0.1)
             if mute_evidence else
             BlockValue(labels=("9",), value=9, mute=False, score=0.9, margin=0.1))
    tab = TabFacts(
        blocks_by_measure={1: [{"string": 2, "tied": False, "glyphs": 1}]},
        labels_by_measure={1: [label]}, facts=[], counts=[], samples=[], classes={},
        removed=0, abstained_blocks=0, machine_labels_by_measure={1: [label]}, suspects=[])

    class _Reporter:
        def __init__(self) -> None:
            self.events: list = []

        def emit(self, stage: str, event: str, **data) -> None:
            self.events.append((stage, event, data))

    ctx = SimpleNamespace(
        reads=[read], skeleton=default_skeleton("t"), out_dir=tmp_path / "out",
        sha=("a" * 64) if mute_evidence else ("b" * 64),
        args=SimpleNamespace(force=[]),
        provider=get_provider("stub", offline_dir=str(replay)),
        reporter=_Reporter(), guard=None,
        pageset=PageSet(pages=[], class_=3, degGlobal=0.0),
        tasks=[], crop_images={},
    )

    reads, _tab, _alarms, info = integrate_corrections(
        ctx, tab, [Alarm("A4b", 1, "notehead", "digit or tieFromPrevious")])

    assert info["adopted"] == adopted
    note = reads[0].beats[0].notes[0]
    if adopted:
        assert note.fret == 0 and note.pitch is None
        assert "dead_note" in note.techniques
    else:
        assert info["skipped"][0]["reason"] == reason
        assert note.fret == 3 and note.pitch == 33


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
    from decimal import Decimal, ROUND_HALF_UP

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
            assert guard.charge(reporter, tmp_path / "out", PeakAware(), {}, label="调用") is None
        assert guard.cumulative == Decimal("0.0020")
        assert guard.cumulative_actual == Decimal("0.0028")

        fallback = CostGuard(Decimal("1.0000"))
        assert fallback.charge(
            reporter, tmp_path / "out", ValleyOnly(), {}, label="调用") is None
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

    assert code == 0
    fake = holder["provider"]
    assert fake.charged >= 1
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
    assert summary["cnyActual"] == _money_text(actual)
    assert summary["cnyPer8"] == _per8_text(cny, measures)
    assert summary["measures"] == measures
    assert summary["systems"] == 1
    assert summary["calls"] == 2
    assert summary["emptyReturns"] == 0
    alarms = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))["alarms"]
    assert summary["alarms"] == len(alarms)
    assert isinstance(summary["seconds"], float)


def test_strict_audit_block_reports_spent_cost(tmp_path: Path, monkeypatch) -> None:
    """阻断路径：run.finished 带 spentCny/spentCnyPer8/spentCnyActual，口径与成功路径相同。"""
    from decimal import Decimal

    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    holder = _install_cost_provider(monkeypatch)
    _patch_audit_failure(monkeypatch)

    code, out_dir = run_cli(tmp_path, page, "--strict")

    assert code == 2
    fake = holder["provider"]
    cny = Decimal("0.0010") * fake.charged
    actual = Decimal("0.0014") * fake.charged
    measures = len(json.loads(
        (out_dir / "ir.json").read_text(encoding="utf-8"))["measures"])
    finished = [event for event in read_events(out_dir)
                if event["event"] == "run.finished"][-1]["data"]

    assert finished["status"] == "failed"
    assert finished["spentCny"] == _money_text(cny)
    assert finished["spentCnyActual"] == _money_text(actual)
    assert finished["spentCnyPer8"] == _per8_text(cny, measures)


def test_stopped_run_has_no_cost_ledger(tmp_path: Path) -> None:
    """`--until write` 是调试性截停（status=stopped）：run.finished 不带成本字段、不发 summary。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "write")

    assert code == 0
    events = read_events(out_dir)
    finished = [event for event in events if event["event"] == "run.finished"][-1]["data"]
    assert finished["status"] == "stopped"
    assert "cny" not in finished
    assert "cnyPer8" not in finished
    assert "cnyActual" not in finished
    assert [event for event in events if event["event"] == "metrics.summary"] == []


def test_pool_submitted_before_parent_work(tmp_path: Path, monkeypatch) -> None:
    """几何 CV 池先提交，父进程 plan/TAB 第一遍与池重叠，最后才收 future（T9）。

    顺序证据：submit → plan → TAB 第一遍 → collect → TAB 第二遍（第二遍依赖几何节奏做 seeds）；
    池慢于父进程准备，所以 plan/TAB 结束时池还没算完（真重叠，不是串行相加）。
    """
    from aiaomr.cli import stage_read
    from aiaomr.score import rhythm_second_opinion as second_opinion
    from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    _force_geometry_mode(monkeypatch)

    stamps: list[str] = []

    def fake_read(arr, system, time_signatures):
        return [
            MeasureRhythm(
                measure=box.index,
                beats=(RhythmBeat(x=0.0, duration="quarter", dots=0, rest=False,
                                  evidence=("fake",)),),
                status="ok", abstain=None, sumMatches=True, sumReason="complete",
            )
            for box in system.measures
        ]

    monkeypatch.setattr(second_opinion, "read_system_rhythm", fake_read)
    monkeypatch.setattr(second_opinion, "_SECOND_OPINION_SERIAL_TASKS", 0)

    class ThreadedPool:
        """假进程池：map 立刻返回迭代器，0.5 s 后才产结果（模拟慢 CV）。"""

        def __init__(self, max_workers=None, mp_context=None, initializer=None):
            stamps.append("pool_submit")

        def map(self, func, iterable, chunksize=1):
            items = list(iterable)
            self._results: list = []
            self._thread = threading.Thread(target=self._run, args=(func, items))
            self._thread.start()
            return self._iter()

        def _run(self, func, items):
            time.sleep(0.5)
            self._results = [func(item) for item in items]
            stamps.append("pool_done")

        def _iter(self):
            self._thread.join()
            yield from self._results

        def shutdown(self, wait=True, cancel_futures=False):
            stamps.append("pool_shutdown")

    monkeypatch.setattr(second_opinion, "ProcessPoolExecutor", ThreadedPool)

    original_plan = stage_read._plan_tasks

    def plan(*args, **kwargs):
        stamps.append("plan_start")
        result = original_plan(*args, **kwargs)
        stamps.append("plan_end")
        return result

    monkeypatch.setattr(stage_read, "_plan_tasks", plan)

    original_tab = stage_read.collect_tab_facts

    def tab(*args, **kwargs):
        stamps.append("tab_start")
        result = original_tab(*args, **kwargs)
        stamps.append("tab_end")
        return result

    monkeypatch.setattr(stage_read, "collect_tab_facts", tab)
    original_collect = stage_read.collect_geometry

    def collect(*args, **kwargs):
        stamps.append("collect_start")
        result = original_collect(*args, **kwargs)
        stamps.append("collect_end")
        return result

    monkeypatch.setattr(stage_read, "collect_geometry", collect)

    code, out_dir = run_cli(tmp_path, page, "--until", "read")

    assert code == 0
    assert stamps.index("pool_submit") < stamps.index("plan_start")
    assert stamps.index("plan_end") < stamps.index("pool_done")  # plan 与池重叠
    tab_starts = [index for index, name in enumerate(stamps) if name == "tab_start"]
    assert len(tab_starts) == 2
    assert tab_starts[0] < stamps.index("collect_start") < tab_starts[1]
    events = read_events(out_dir)
    assert [event["seq"] for event in events] == list(range(1, len(events) + 1))
    assert len([event for event in events if event["event"] == "run.finished"]) == 1
    assert [event["event"] for event in events][-3:] == [
        "read.done", "stage.finished", "run.finished"]


def test_pool_error_propagates_before_build(tmp_path: Path, monkeypatch) -> None:
    """池 worker 业务异常仍在 build 之前抛出：不静默吞、不写 read.done。"""
    from aiaomr.cli import stage_read
    from aiaomr.score import rhythm_second_opinion as second_opinion

    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    _force_geometry_mode(monkeypatch)
    monkeypatch.setattr(second_opinion, "_SECOND_OPINION_SERIAL_TASKS", 0)

    class ErroringPool:
        def __init__(self, **_kwargs) -> None:
            pass

        def map(self, func, iterable, chunksize=1):
            def results():
                raise ValueError("worker boom")
                yield  # pragma: no cover

            return results()

        def shutdown(self, wait=True, cancel_futures=False) -> None:
            pass

    monkeypatch.setattr(second_opinion, "ProcessPoolExecutor", ErroringPool)
    built: list[int] = []
    monkeypatch.setattr(
        stage_read, "build_reads", lambda *args, **kwargs: built.append(1))

    with pytest.raises(ValueError, match="worker boom"):
        run_cli(tmp_path, page, "--until", "read")

    assert built == []
    events = read_events(out_dir)
    assert [event for event in events if event["event"] == "read.done"] == []


# --- G2：GPU 探测事件与回落（spec §1.8） -------------------------------------

_GPU_EVENTS = {"gpu.detected", "gpu.fallback"}
_GPU_REASONS = {"disabled", "no_device", "no_backend", "init_failed", "oom", "bad_payload"}


def _gpu_events(out_dir: Path) -> list[dict]:
    return [event for event in read_events(out_dir) if event["event"] in _GPU_EVENTS]


def _run_into(out_dir: Path, page: Path, *extra: str) -> int:
    return main(["run", "--input", str(page), "--provider", "stub",
                 "--out", str(out_dir), "--format", "ndjson", "--song", "测试曲", *extra])


def test_full_run_emits_at_most_one_gpu_event(tmp_path: Path) -> None:
    """每次 run 至多一条 GPU 事件；`gpu.detected` 只许在真实初始化后（read 阶段）出现。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    gpu_events = _gpu_events(out_dir)
    assert len(gpu_events) <= 1
    events = read_events(out_dir)
    if gpu_events and gpu_events[0]["event"] == "gpu.detected":
        event = gpu_events[0]
        assert event["level"] == "info"
        assert {"backend", "device", "version"} <= set(event["data"])
        assert event["data"]["device"] == "cuda"
        started = [item for item in events if item["event"] == "stage.started"
                   and item["data"].get("stage") == "read"]
        if started:  # 真实 init 发生在 read 阶段，detected 不得早于 stage.started(read)
            assert event["seq"] > started[0]["seq"]
    else:
        for event in gpu_events:
            assert event["event"] == "gpu.fallback"
            assert event["level"] == "warn"
            assert event["data"]["reason"] in _GPU_REASONS
            assert event["data"]["device"] == "cpu"
    assert [item["seq"] for item in events] == list(range(1, len(events) + 1))
    assert sum(1 for item in events if item["event"] == "run.finished") == 1


def test_import_cli_and_until_input_keep_cupy_out_of_startup(tmp_path: Path) -> None:
    """G3b ①：run 启动只做廉价探测；`import cli.run` 与 `--until input` 都不 import cupy。"""
    import subprocess
    import sys

    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    code = (
        "import sys\n"
        "import aiaomr.cli.run as run_module\n"
        "from aiaomr.cli.run import main\n"
        "before = 'cupy' in sys.modules\n"
        "rc = main(['run', '--input', sys.argv[1], '--provider', 'stub', '--out', sys.argv[2],"
        " '--format', 'ndjson', '--song', '测试曲', '--until', 'input'])\n"
        "print('startup', before, 'cupy' in sys.modules, rc)\n"
    )
    env = dict(os.environ)
    env.pop("AIAOMR_GPU", None)
    env["PYTHONPATH"] = str(ROOT / "src") + os.pathsep + env.get("PYTHONPATH", "")
    result = subprocess.run([sys.executable, "-c", code, str(page), str(out_dir)],
                            cwd=str(ROOT), capture_output=True, text=True, timeout=180, env=env)

    assert result.returncode == 0, result.stderr[-800:]
    assert result.stdout.split()[-4:] == ["startup", "False", "False", "0"]


def test_no_gpu_flag_forces_cpu_fallback(tmp_path: Path) -> None:
    """`--no-gpu` 优先级最高：即使有 GPU/后端也用 CPU，回落原因是 disabled。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--no-gpu")

    assert code == 0
    gpu_events = _gpu_events(out_dir)
    assert len(gpu_events) == 1
    assert gpu_events[0]["event"] == "gpu.fallback"
    assert gpu_events[0]["data"]["reason"] == "disabled"


def test_env_gpu_zero_forces_cpu_fallback(tmp_path: Path, monkeypatch) -> None:
    """环境变量逃生口 `AIAOMR_GPU=0` 在没有 CLI flag 时同样强制 CPU。"""
    monkeypatch.setenv("AIAOMR_GPU", "0")
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "input")

    assert code == 0
    gpu_events = _gpu_events(out_dir)
    assert len(gpu_events) == 1
    assert gpu_events[0]["data"]["reason"] == "disabled"


def test_no_gpu_run_artifacts_identical_to_auto(tmp_path: Path) -> None:
    """CPU 路径必须 no-op：显式 --no-gpu 与 auto 的 judgements/.gp5 逐字节相同。"""
    page = make_page(tmp_path)
    auto_dir = tmp_path / "auto"
    cpu_dir = tmp_path / "cpu"
    write_fixtures(auto_dir)
    write_fixtures(cpu_dir)

    assert _run_into(auto_dir, page) == 0
    assert _run_into(cpu_dir, page, "--no-gpu") == 0

    assert (auto_dir / "judgements.json").read_bytes() == (cpu_dir / "judgements.json").read_bytes()
    assert (auto_dir / "测试曲.gp5").read_bytes() == (cpu_dir / "测试曲.gp5").read_bytes()
