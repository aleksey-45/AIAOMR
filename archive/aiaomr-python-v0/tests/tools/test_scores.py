"""`tools/scores.py` 与 `tools/samples.py` 的测试（不依赖 node，不写 out/）。"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _load(name: str):
    """按路径加载 tools 下的脚本（tools/ 不是包，不能直接 import）。"""
    spec = importlib.util.spec_from_file_location(
        f"tools_{name}_under_test", ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


scores = _load("scores")
samples = _load("samples")


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def _bad_sample_root(tmp_path: Path) -> Path:
    """造一套有问题的样例根：坏 JSON / manifest 缺文件 / 坏 gp5 魔数 / 假密钥字样。"""
    root = tmp_path / "bad"
    (root / "tests" / "fixtures" / "staff" / "flags").mkdir(parents=True)
    (root / "tests" / "fixtures" / "staff" / "flags" / "present.png").write_bytes(b"png")
    _write(
        root / "tests" / "fixtures" / "staff" / "flags" / "manifest.json",
        json.dumps({"samples": [{"file": "present.png"}, {"file": "missing.png"}]}),
    )
    _write(root / "tests" / "fixtures" / "broken.json", "{not json")
    (root / "corpus" / "truth").mkdir(parents=True)
    (root / "corpus" / "truth" / "ok.gp5").write_bytes(
        b"\x18FICHIER GUITAR PRO v5.10" + bytes(8))
    (root / "corpus" / "truth" / "bad.gp5").write_bytes(b"NOT A GP FILE")
    _write(root / "fixtures" / "leak.txt", "DEEPSEEK_API_KEY=sk-test")
    return root


def test_list_prints_each_subcommand(capfd) -> None:
    assert scores.main(["--list"]) == 0

    out = capfd.readouterr().out
    for name in ("dump", "audit", "truth", "gallery", "degrade", "glyphs", "check"):
        assert name in out
    assert "真值" in out


def test_missing_or_unknown_subcommand_is_usage_error(capfd) -> None:
    assert scores.main([]) == 2
    assert scores.main(["nope"]) == 2

    err = capfd.readouterr().err
    assert "子命令" in err


def test_dry_run_dump_prints_command_and_output_target(capfd) -> None:
    assert scores.main(["--dry-run", "dump", "a.gp5", "-o", "truth.json"]) == 0

    out = capfd.readouterr().out
    assert "tools/dump.mjs" in out
    assert "a.gp5" in out
    assert "truth.json" in out


def test_dry_run_audit_passes_extra_arguments(capfd) -> None:
    assert scores.main(["--dry-run", "audit", "a.gp5", "--", "--strict"]) == 0

    out = capfd.readouterr().out
    assert "tools/audit.mjs" in out
    assert "a.gp5" in out
    assert "--strict" in out


def test_dry_run_truth_passes_required_arguments(capfd) -> None:
    code = scores.main([
        "--dry-run", "truth", "NIGHT DANCER.json",
        "--out", "out/tmp/NIGHT DANCER.gp5", "--song", "NIGHT DANCER",
    ])

    assert code == 0
    out = capfd.readouterr().out
    assert "tools/truth_to_gp5.py" in out
    assert "--truth" in out and "NIGHT DANCER.json" in out
    assert "--out" in out and "--song" in out


def test_dry_run_gallery_modes_use_right_scripts(capfd) -> None:
    for mode in ("build", "check", "gp5", "verify"):
        assert scores.main(["--dry-run", "gallery", mode]) == 0

    out = capfd.readouterr().out
    assert "tools/corpus/make_staff_gallery.mjs" in out
    assert "--check" in out
    assert "tools/corpus/make_staff_gallery_gp5.py" in out
    assert "tools/corpus/check_gallery_gpif.py" in out


def test_dry_run_degrade_glyphs_and_check(capfd) -> None:
    assert scores.main(["--dry-run", "degrade", "--variant", "jpeg_q25"]) == 0
    assert scores.main(["--dry-run", "glyphs"]) == 0
    assert scores.main(["--dry-run", "check"]) == 0

    out = capfd.readouterr().out
    assert "tools/make_degraded_corpus.py" in out
    assert "--variant" in out and "jpeg_q25" in out
    assert "tools/build_glyph_assets.py" in out
    assert "tools/samples.py" in out


def test_missing_node_reports_clear_error(monkeypatch, capfd) -> None:
    monkeypatch.setattr(scores.shutil, "which", lambda _name: None)

    assert scores.main(["dump", "a.gp5"]) == 2

    err = capfd.readouterr().err
    assert "node" in err.lower()
    assert "Node.js" in err


def test_check_samples_reports_each_problem(tmp_path: Path) -> None:
    root = _bad_sample_root(tmp_path)

    problems = samples.check_samples(root)

    assert any("broken.json" in item for item in problems)
    assert any("missing.png" in item for item in problems)
    assert any("bad.gp5" in item and "魔数" in item for item in problems)
    assert any("leak.txt" in item and "DEEPSEEK_API_KEY" in item for item in problems)
    assert not any("present.png" in item or "ok.gp5" in item for item in problems)


def test_repo_samples_are_clean() -> None:
    assert samples.check_samples(ROOT) == []


def test_samples_main_returns_exit_code(tmp_path: Path, capfd) -> None:
    assert samples.main([str(_bad_sample_root(tmp_path))]) == 1
    out = capfd.readouterr().out
    assert "broken.json" in out

    clean = tmp_path / "clean"
    (clean / "tests" / "fixtures").mkdir(parents=True)
    assert samples.main([str(clean)]) == 0


def test_check_exit_code_follows_samples(tmp_path: Path, capfd) -> None:
    """`scores.py check` 把 `samples.py` 的 0/1 原样透传出去。"""
    assert scores.main(["check", str(_bad_sample_root(tmp_path))]) == 1
    capfd.readouterr()

    clean = tmp_path / "clean"
    (clean / "tests" / "fixtures").mkdir(parents=True)
    assert scores.main(["check", str(clean)]) == 0
