"""assessment CLI 的安全清理与页语义硬门测试（不跑真实流水线）。"""
from __future__ import annotations

from pathlib import Path
from types import SimpleNamespace

import pytest
from aiaomr_assess.cli import cli

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize("bad", [
    "..", "assessment/P", "assessment/review/../P", "build/tmp",
])
def test_review_root_rejects_uncontrolled(tmp_path: Path, bad: str) -> None:
    with pytest.raises(cli.UnsafeCleanError):
        cli.review_root_for(bad, root=tmp_path)
    # 绝对路径同样按 resolve 后的位置校验，不因写绝对路径而放行。
    with pytest.raises(cli.UnsafeCleanError):
        cli.review_root_for(str(tmp_path / bad) if bad else str(tmp_path), root=tmp_path)


def test_review_root_rejects_repo_root_and_system_dir(tmp_path: Path) -> None:
    with pytest.raises(cli.UnsafeCleanError):
        cli.review_root_for(str(ROOT))
    with pytest.raises(cli.UnsafeCleanError):
        cli.review_root_for(str(tmp_path), root=tmp_path)
    with pytest.raises(cli.UnsafeCleanError):
        cli.review_root_for(str(tmp_path / "assessment" / "P"), root=tmp_path)


def _make_safety_fixture(tmp_path: Path) -> tuple[Path, Path, Path, Path]:
    """建受控 review 根 fixture，返回 (review_root, unit_file, other_keep, corpus_keep)。"""
    review_root = cli.review_root_for(str(tmp_path / "assessment" / "review"), root=tmp_path)
    unit_file = review_root / "P" / "song" / "old.txt"
    unit_file.parent.mkdir(parents=True, exist_ok=True)
    unit_file.write_text("old", encoding="utf-8")
    other_keep = review_root / "other" / "keep" / "keep.txt"
    other_keep.parent.mkdir(parents=True, exist_ok=True)
    other_keep.write_text("keep", encoding="utf-8")
    corpus_keep = tmp_path / "assessment" / "P" / "keep" / "keep.txt"
    corpus_keep.parent.mkdir(parents=True, exist_ok=True)
    corpus_keep.write_text("corpus", encoding="utf-8")
    return review_root, unit_file, other_keep, corpus_keep


def test_clean_refuses_dangerous_paths_and_keeps_content(tmp_path: Path) -> None:
    review_root, unit_file, other_keep, corpus_keep = _make_safety_fixture(tmp_path)
    dangerous = [
        tmp_path,                       # 仓库根
        tmp_path / "assessment",        # 语料根
        tmp_path / "assessment" / "P",  # 语料单元目录
        review_root,                    # review 根自身
        review_root / "P",              # 组目录（非单元）
        tmp_path / "other" / "dir",     # 任意目录
    ]
    for target in dangerous:
        with pytest.raises(cli.UnsafeCleanError):
            cli._clean(target)
    assert unit_file.is_file()
    assert other_keep.is_file()
    assert corpus_keep.is_file()
    # 合法单元目录：只删 <review_root>/<P>/<song>，同根/语料内容保留。
    cli._clean(review_root / "P" / "song")
    assert not unit_file.exists()
    assert other_keep.is_file()
    assert corpus_keep.is_file()


def test_clean_review_root_only_removes_known_artifacts(tmp_path: Path) -> None:
    review_root, _unit_file, other_keep, corpus_keep = _make_safety_fixture(tmp_path)
    (review_root / "report.json").write_text("{}", encoding="utf-8")
    (review_root / "report.md").write_text("md", encoding="utf-8")
    (review_root / "index.json").write_text("{}", encoding="utf-8")
    cli._clean_review_root(review_root)
    assert not (review_root / "P").exists()
    assert not (review_root / "report.json").exists()
    assert not (review_root / "report.md").exists()
    assert not (review_root / "index.json").exists()
    # 非已知产物（other/keep）与语料目录保持不变。
    assert other_keep.is_file()
    assert corpus_keep.is_file()


@pytest.mark.parametrize("kind", ["root", "corpus"])
def test_clean_review_root_rejects_uncontrolled(tmp_path: Path, kind: str) -> None:
    bad_root = {
        "root": tmp_path,
        "corpus": tmp_path / "assessment" / "P",
    }[kind]
    keep = bad_root / "keep.txt"
    keep.parent.mkdir(parents=True, exist_ok=True)
    keep.write_text("keep", encoding="utf-8")
    with pytest.raises(cli.UnsafeCleanError):
        cli._clean_review_root(bad_root)
    assert keep.is_file()


def test_main_rejects_uncontrolled_review_root(tmp_path: Path, monkeypatch) -> None:
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    code = cli.main(["--exe", str(exe),
                     "--review-root", str(tmp_path / "assessment" / "P")])
    assert code == cli.EXIT_BAD_ARGS


# --------------------------- task-69：页语义硬门 / frame_order 语义 ---------------------------


def _page(unit, report):
    return cli.page_semantics_checks(unit, report)


def _gate_unit(manifest: dict, cls: str = "V", names: tuple[str, ...] = ("page_001.png",)):
    return SimpleNamespace(cls=cls, unit_id="u", manifest=manifest,
                           images=[Path(name) for name in names])


def test_page_semantics_preserve_mode_pass_and_fail() -> None:
    unit = _gate_unit({"stitch_domain": "ordered_sequence",
                       "preserve_input_pages": True},
                      names=("page_001.png", "page_002.png"))
    ok = _page(unit, {"pages": [{"source_id": "frame_000"},
                                 {"source_id": "frame_001"}]})
    assert ok["page_semantics_mode"] == "preserve_input_pages"
    assert ok["page_gate_ok"] is True
    # 单帧超高切页：同帧两页允许（1 帧输入 -> 2 页）
    split_unit = _gate_unit({"stitch_domain": "ordered_sequence",
                             "preserve_input_pages": True}, names=("page_001.png",))
    split = _page(split_unit, {"pages": [{"source_id": "frame_000"},
                                          {"source_id": "frame_000"}]})
    assert split["page_gate_ok"] is True
    # 混合 sources：直接 fail
    mixed = _page(unit, {"pages": [{"source_id": "frame_000+frame_001"}]})
    assert mixed["page_gate_ok"] is False
    assert any("sources 不唯一" in line for line in mixed["page_gate_failures"])
    # page_001 不是 frame 0 / 页序错
    bad_first = _page(unit, {"pages": [{"source_id": "frame_001"},
                                        {"source_id": "frame_000"}]})
    assert bad_first["page_gate_ok"] is False


def test_page_semantics_scan_mode() -> None:
    unit = _gate_unit({}, cls="P", names=("a.png", "b.png"))
    checks = _page(unit, {"pages": [{"source_id": "page_001.png"},
                                     {"source_id": "page_002.png"}]})
    assert checks["page_semantics_mode"] == "scan_pages"
    assert checks["page_gate_ok"] is True
    bad = _page(unit, {"pages": [{"source_id": "page_001"}]})
    assert bad["page_gate_ok"] is False


def test_frame_order_semantics() -> None:
    unit = _gate_unit({"frame_order": "top_to_bottom"},
                      names=("page_001.png", "page_002.png"))
    checks = cli.frame_order_checks(unit)
    assert checks["frame_order_semantic"] is True
    assert checks["frame_order_gate_ok"] is True
    unsorted = _gate_unit({"frame_order": "top_to_bottom"},
                          names=("page_002.png", "page_001.png"))
    assert cli.frame_order_checks(unsorted)["frame_order_semantic"] is False
    declared = _gate_unit({"frame_order": "top_to_bottom",
                           "frame_order_source": "manifest"},
                          names=("page_002.png", "page_001.png"))
    assert cli.frame_order_checks(declared)["frame_order_semantic"] is True
