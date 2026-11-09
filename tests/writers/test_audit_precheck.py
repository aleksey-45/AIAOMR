"""审计阶段的进程启动闸：alphaTab 不可用时不该白起 node 子进程。"""

from __future__ import annotations

import subprocess
from pathlib import Path

from aiaomr.writers import audit as audit_mod


def test_audit_skips_node_when_alphatab_missing(monkeypatch, tmp_path: Path) -> None:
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
