"""alphaTab 审计：真审计（规格 §4.4；计划任务 12，没装 Node/alphaTab 时跳过）+ 进程启动闸。"""

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

import guitarpro as gp
import pytest

from aiaomr.writers import audit as audit_mod
from aiaomr.writers.audit import audit, audit_passed
from aiaomr.writers.gp5.writer import GP5Writer
from tests.writers.test_gp5 import four_quarters, make_ir, measure

ALPHATAB = os.environ.get("ALPHATAB_PATH", "")
HAVE_NODE = shutil.which("node") is not None
HAVE_ALPHATAB = bool(ALPHATAB) and Path(ALPHATAB).exists()
needs_alphatab = pytest.mark.skipif(
    not (HAVE_NODE and HAVE_ALPHATAB),
    reason="需要 node 与 ALPHATAB_PATH 指向 alphaTab.core.mjs",
)


@needs_alphatab
def test_legal_gp5_has_zero_errors(tmp_path: Path) -> None:
    path = tmp_path / "ok.gp5"
    GP5Writer().write(make_ir([measure(1, beats=four_quarters())]), str(path))

    result = audit(path)

    assert result["available"] is True
    assert audit_passed(result) is True
    assert result["notes"] >= 4


@needs_alphatab
def test_wrong_bar_duration_is_caught(tmp_path: Path) -> None:
    song = gp.Song()
    song.tracks.clear()
    song.measureHeaders.clear()
    track = gp.Track(song, number=1, name="Bass")
    track.strings = [gp.GuitarString(number=i + 1, value=v) for i, v in enumerate([43, 38, 33, 28])]
    song.tracks.append(track)
    song.newMeasure()
    voice = track.measures[0].voices[0]
    for _ in range(3):  # 4/4 里只放三拍
        gp_beat = gp.Beat(voice, duration=gp.Duration(gp.Duration.quarter),
                          status=gp.BeatStatus.normal)
        gp_note = gp.Note(gp_beat, value=3, string=1)
        gp_beat.notes.append(gp_note)
        voice.beats.append(gp_beat)
    path = tmp_path / "bad_bar.gp5"
    gp.write(song, str(path), encoding="cp936")

    result = audit(path)

    assert result["available"] is True
    assert result["barErrors"] >= 1


def test_audit_skips_node_when_alphatab_missing(monkeypatch, tmp_path: Path) -> None:
    """alphaTab 不可用时不该白起 node 子进程。"""
    monkeypatch.delenv("ALPHATAB_PATH", raising=False)
    monkeypatch.setattr(audit_mod, "DEFAULT_ALPHATAB", tmp_path / "missing.mjs")
    monkeypatch.setattr(audit_mod.shutil, "which", lambda name: "node")
    spawned: list[list[str]] = []

    def fake_run(args, **kwargs):
        spawned.append(list(args))
        raise AssertionError("alphaTab 不可用时不应启动 node 子进程")

    monkeypatch.setattr(audit_mod.subprocess, "run", fake_run)
    result = audit_mod.audit("any.gp5")

    assert result["available"] is False
    assert "alphaTab" in result["reason"]
    assert spawned == []


def test_audit_spawns_node_when_alphatab_present(monkeypatch, tmp_path: Path) -> None:
    marker = tmp_path / "alphaTab.core.mjs"
    marker.write_text("export {};", encoding="utf-8")
    monkeypatch.setenv("ALPHATAB_PATH", str(marker))
    monkeypatch.setattr(audit_mod.shutil, "which", lambda name: "node")
    spawned: list[list[str]] = []

    def fake_run(args, **kwargs):
        spawned.append(list(args))
        return subprocess.CompletedProcess(
            args, 0, stdout='{"available": true, "pitchMismatch": 0, "barErrors": 0}',
            stderr="",
        )

    monkeypatch.setattr(audit_mod.subprocess, "run", fake_run)
    result = audit_mod.audit("any.gp5")

    assert result["available"] is True
    assert len(spawned) == 1 and spawned[0][0] == "node"
