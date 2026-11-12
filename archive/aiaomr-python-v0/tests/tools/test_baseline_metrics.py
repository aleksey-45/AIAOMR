"""`tools/baseline_metrics.py` 的 freeze/check 契约（合成 run 目录，不跑真实管线）。"""

from __future__ import annotations

import hashlib
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _load():
    spec = importlib.util.spec_from_file_location(
        "tools_baseline_metrics_under_test", ROOT / "tools" / "baseline_metrics.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


baseline_metrics = _load()

TRUTH = {
    "available": True,
    "measures": [{"index": 1, "timeSignature": {"numerator": 4, "denominator": 4},
                  "beats": [{"ticks": 960, "rest": False,
                             "notes": [{"string": 2, "fret": 2, "pitch": 35}]}]}],
}


def _sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _write_json(path: Path, payload) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=1), encoding="utf-8")


def _make_run(root: Path, *, suffix: str = "", generated_at: str = "2026-11-11T00:00:00Z",
              read_ms: int = 111, call_order: tuple[str, str] = ("a", "b"),
              audit_bar_errors: int = 0, notes: int = 3, ink_adopted: int = 1) -> Path:
    """造一个 class-5 run 目录：产物字段齐全，但内容由参数决定（用于差异检测）。"""
    run = root / f"run{suffix}"
    frames = run / "frames"
    frames.mkdir(parents=True)
    (frames / "1.png").write_bytes(b"frame-1")
    (frames / "2.png").write_bytes(b"frame-2")
    frame_shas = [_sha(frames / "1.png"), _sha(frames / "2.png")]
    page = run / "class5-pages" / "page01.png"
    page.parent.mkdir(parents=True)
    page.write_bytes(b"page")
    gp5 = run / "song.gp5"
    gp5.write_bytes(b"GP5-fake")
    (run / "calls").mkdir()
    _write_json(run / "calls" / "01s01p01.resp.json", {"raw": {"content": "{}"}})

    _write_json(run / "input.json", {
        "class": 5, "kind": "image", "files": [str(frames / "1.png"), str(frames / "2.png")],
        "inputSha256": "input-sha"})
    _write_json(run / "pageset.json", {
        "_cache": {"version": 2, "inputSha256": "page-sha"},
        "pages": [{"path": str(page), "width": 100, "height": 80}],
        "class_": 5, "degGlobal": 17.0})
    _write_json(run / "class5.json", {"version": 1, "pages": [{
        "page": 1, "closedBarlines": [{"x": 2475, "staffCover": 1.0, "whiteCover": 0.497,
                                       "rightEdge": True, "reason": "staff_only_barline",
                                       "page": 1, "system": 7}]}]})
    _write_json(run / "class5-align.json", {
        "_cache": {"version": 1, "inputSha256": "input-sha", "frameShas": frame_shas},
        "frames": 2, "frameOrder": [1, 2], "dedupe": [], "warnings": [], "assembly": {}})
    _write_json(run / "class5-stitch.json", {
        "_cache": {"version": 4, "inputSha256": "input-sha", "frameShas": frame_shas,
                   "pageShas": [_sha(page)]},
        "frames": 2, "systems": 1, "frameOrder": [1, 2], "gapPx": 40,
        "pages": [{"path": str(page), "width": 100, "height": 80}], "bands": []})
    _write_json(run / "skeleton.json", {
        "_cache": {"version": 2, "inputSha256": "page-sha", "layoutKey": "deadbeef"},
        "multiRest": [{"page": 1, "system": 1, "measure": 1, "count": 2}],
        "provenance": {}})
    _write_json(run / "printed-chain.json", {
        "version": 2, "inputSha256": "page-sha", "layoutKey": "deadbeef",
        "chain": [], "entries": [], "gridUncertain": []})
    _write_json(run / "tab-geometry.json", {
        "version": 1, "inputSha256": "page-sha", "layoutKey": "deadbeef",
        "tab1": {}, "tab2": {}, "slides": {}})
    _write_json(run / "rhythm-geometry.json", {
        "version": 8, "inputSha256": "page-sha", "layoutKey": "deadbeef",
        "timeSignatures": [], "bandDeg": 17.0, "measures": []})
    _write_json(run / "ir.json", {
        "meta": {"generatedAt": generated_at},
        "source": {"files": [str(page)]},
        "measures": [{"index": 1, "printed": 1, "multiRest": 1, "beats": [
            {"duration": "quarter", "dots": 0, "rest": False,
             "notes": [{"string": 2, "fret": 2} for _ in range(notes)]}]}],
        "build": {"gp5": str(gp5), "roundtrip": "OK",
                  "audit": {"pitchMismatch": 0, "barErrors": audit_bar_errors,
                            "failed": bool(audit_bar_errors)}},
        "judgements": []})
    _write_json(run / "judgements.json", {"alarms": [], "readMode": "model"})
    _write_json(run / "metrics.json", {
        "stagesMs": {"read": read_ms}, "measures": 1, "calls": 1, "alarms": 0,
        "cny": "0.0000", "cnyPer8": "0.0000", "cnyActual": "0.0000",
        "audit": {"available": True, "pitchMismatch": 0, "barErrors": audit_bar_errors}})
    events = [
        {"v": 1, "seq": 1, "ts": generated_at, "stage": "run", "event": "run.started",
         "data": {"outDir": str(run)}},
        {"v": 1, "seq": 2, "ts": generated_at, "stage": "locate", "event": "locate.done",
         "data": {"systems": 1, "measures": 1, "deg": 17.0}},
        {"v": 1, "seq": 3, "ts": generated_at, "stage": "skeleton",
         "event": "skeleton.source", "data": {"multiRest": "count_glyph"}},
        {"v": 1, "seq": 4, "ts": generated_at, "stage": "read",
         "event": "read.class5.cut_consensus",
         "data": {"page_clean": [1], "band_clean": [1], "band_adopted": [], "disagreements": []}},
        {"v": 1, "seq": 5, "ts": generated_at, "stage": "read", "event": "read.class5.ink",
         "data": {"targets": 2, "adopted": list(range(ink_adopted)),
                  "rejected": [{"measure": 2, "reason": "no_symbols"}], "skipped": [],
                  "pageQuality": [{"page": 1, "bimodal": True, "inkFraction": 0.09,
                                   "contrastP99": 1.0, "reason": None}]}},
        {"v": 1, "seq": 6, "ts": generated_at, "stage": "read", "event": "read.call.started",
         "data": {"callId": call_order[0], "system": 1}},
        {"v": 1, "seq": 6, "ts": generated_at, "stage": "read", "event": "read.call.started",
         "data": {"callId": call_order[1], "system": 1}},
        {"v": 1, "seq": 7, "ts": generated_at, "stage": "read", "event": "read.done",
         "data": {"calls": 1, "cached": 0, "mode": "model", "suspicious": 1,
                  "timings": {"readWall": read_ms}}},
        {"v": 1, "seq": 8, "ts": generated_at, "stage": "audit", "event": "audit.result",
         "data": {"available": True, "notes": notes, "pitchMismatch": 0,
                  "barErrors": audit_bar_errors}},
        {"v": 1, "seq": 9, "ts": generated_at, "stage": "run", "event": "metrics.summary",
         "data": {"systems": 1, "measures": 1, "calls": 1, "emptyReturns": 0,
                  "alarms": 0, "seconds": 3.0}},
        {"v": 1, "seq": 10, "ts": generated_at, "stage": "write", "event": "build.written",
         "data": {"path": str(gp5), "bytes": 8, "roundtrip": "OK"}},
    ]
    (run / "events.ndjson").write_text(
        "\n".join(json.dumps(event, ensure_ascii=False) for event in events) + "\n",
        encoding="utf-8")
    return run


def _freeze(tmp_path: Path, run: Path, name: str = "baseline.json") -> dict:
    out = tmp_path / name
    code = baseline_metrics.main([
        "freeze", "--corpus", "v6", "--out-dir", str(run),
        "--input", str(run / "frames"), "--out", str(out)])
    assert code == 0
    return json.loads(out.read_text(encoding="utf-8"))


def _check(tmp_path: Path, baseline: Path, run: Path) -> tuple[int, dict]:
    out = tmp_path / "check.json"
    code = baseline_metrics.main([
        "check", "--baseline", str(baseline), "--out-dir", str(run),
        "--input", str(run / "frames"), "--out", str(out)])
    return code, json.loads(out.read_text(encoding="utf-8")) if out.exists() else {}


def test_freeze_records_required_fields_and_sha(tmp_path):
    run = _make_run(tmp_path)
    baseline = _freeze(tmp_path, run)
    assert baseline["version"] == 1 and baseline["corpus"] == "v6"
    expected_shas = [_sha(run / "frames" / "1.png"), _sha(run / "frames" / "2.png")]
    assert baseline["input"]["frameShas"] == expected_shas
    assert baseline["input"]["framesMatchAlignCache"] is True
    names = set(baseline["artifactShas"])
    assert {"input.json", "pageset.json", "class5.json", "class5-align.json",
            "class5-stitch.json", "skeleton.json", "printed-chain.json",
            "tab-geometry.json", "rhythm-geometry.json", "ir.json", "judgements.json",
            "events.ndjson", "metrics.json", "song.gp5"} <= names
    assert baseline["artifactShas"]["song.gp5"]["sha256"] == _sha(run / "song.gp5")
    assert baseline["cacheVersions"]["artifacts"]["stitch"] == 4
    assert baseline["codeState"]["countGlyph"]["active"] is True
    assert baseline["evidence"]["closure"]["closedBarlines"] == 1
    assert baseline["evidence"]["ink"]["adopted"] == 1
    assert baseline["evidence"]["dualCut"]["bandAdopted"] == 0
    assert baseline["generation"]["provider"] == "stub"
    assert baseline["metrics"]["structure"]["measures"] == 1
    assert baseline["metrics"]["structure"]["notes"] == 3
    assert baseline["metrics"]["eval"]["available"] is False


def test_check_stable_across_out_dir_and_timestamps(tmp_path):
    run_a = _make_run(tmp_path, suffix="-a", generated_at="2026-11-11T00:00:00Z",
                      read_ms=111, call_order=("a", "b"))
    run_b = _make_run(tmp_path, suffix="-b", generated_at="2026-11-11T09:09:09Z",
                      read_ms=999, call_order=("b", "a"))
    baseline_path = tmp_path / "baseline.json"
    baseline_metrics.main(["freeze", "--corpus", "v6", "--out-dir", str(run_a),
                           "--input", str(run_a / "frames"), "--out", str(baseline_path)])
    code, result = _check(tmp_path, baseline_path, run_b)
    assert code == 0, result["differences"]
    assert result["differences"] == []


def test_check_reports_artifact_metric_and_evidence_differences(tmp_path):
    run_a = _make_run(tmp_path, suffix="-a")
    baseline_path = tmp_path / "baseline.json"
    baseline_metrics.main(["freeze", "--corpus", "v6", "--out-dir", str(run_a),
                           "--input", str(run_a / "frames"), "--out", str(baseline_path)])
    run_b = _make_run(tmp_path, suffix="-b", audit_bar_errors=2, notes=5, ink_adopted=2)
    _write_json(run_b / "judgements.json", {"alarms": [{"rule": "A2"}], "readMode": "model"})
    code, result = _check(tmp_path, baseline_path, run_b)
    fields = {item["field"] for item in result["differences"]}
    assert code == 1
    assert "metrics.structure.audit" in fields
    assert "metrics.structure.notes" in fields
    assert "artifactShas.judgements.json.stableSha256" in fields
    assert "evidence.ink" in fields


def test_freeze_and_check_report_missing_artifact(tmp_path):
    run = _make_run(tmp_path)
    baseline = _freeze(tmp_path, run)
    (run / "class5.json").unlink()
    current = baseline_metrics.collect(run, run / "frames", "v6")
    assert current["artifactShas"]["class5.json"]["present"] is False
    differences = baseline_metrics._compare(baseline, current)
    assert any(item["field"] == "artifactShas.class5.json.present"
               for item in differences)


def test_check_rejects_unreadable_baseline(tmp_path):
    out = tmp_path / "check.json"
    code = baseline_metrics.main(["check", "--baseline", str(tmp_path / "missing.json"),
                                  "--out-dir", str(tmp_path), "--out", str(out)])
    assert code == 2
    assert "error" in json.loads(out.read_text(encoding="utf-8"))
