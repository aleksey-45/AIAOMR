"""真图 fixtures 的 session 级缓存（计划 2026-10-27 Task 5：测试提速）。

只缓存确定性检测结果，不改变任何断言与覆盖；缓存对象按只读约定使用，测试不得原地修改。
所有 fixture 都是惰性的：`pytest -m "not slow"` 不请求它们，不会触发真图计算。
"""

from __future__ import annotations

import contextlib
import importlib
import importlib.util
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any

import pytest

from tests.fixtures.fakes import FakeReporter, make_ctx  # noqa: F401 - make_ctx 供测试直接 import
from tests.fixtures.staff import StaffCase, load_cases

ROOT = Path(__file__).resolve().parents[1]
CHECK_GLYPHS = ROOT / "tools" / "review" / "check_glyphs.py"


def patch_cached(
    module_name: str,
    attr: str,
    by_id: dict[int, Any],
    *,
    hit_when: Callable[..., bool],
    replay: Callable[..., Any],
) -> Callable[[], contextlib.AbstractContextManager[None]]:
    """上下文管理器工厂：期间 `module_name.attr` 对 `id()` 命中的对象返回缓存结果。

    `hit_when(*args, **kwargs)` 判断是否可用缓存；否则走 `replay(original, *args, **kwargs)`
    调原实现。只替换"同一输入的确定性计算结果"，报告逻辑与断言仍跑生产代码。
    """
    module = importlib.import_module(module_name)
    original = getattr(module, attr)

    @contextlib.contextmanager
    def patch():
        def cached(*args, **kwargs):
            hit = by_id.get(id(args[0])) if args else None
            if hit is not None and hit_when(*args, **kwargs):
                return hit
            return replay(original, *args, **kwargs)

        setattr(module, attr, cached)
        try:
            yield
        finally:
            setattr(module, attr, original)

    return patch


@pytest.fixture
def fake_reporter() -> FakeReporter:
    """假 Reporter：`events` 是 `(stage, event, data)` 三元组，`named()` 按事件名取 data。"""
    return FakeReporter()


@pytest.fixture(scope="session")
def nd_cases() -> list[StaffCase]:
    """5 张 NIGHT DANCER 真图系统：整个 session 只解码一次（5 张 PNG + manifest）。"""
    return load_cases()


@pytest.fixture(scope="session")
def nd_symbols_plain(nd_cases: list[StaffCase]) -> dict[str, dict[str, Any]]:
    """每 case 的"裸"检测链（符头不屏蔽休止框），供符干/横梁/符尾/附点门与 all_heads 复用。"""
    from aiaomr.score.locate.staff.beams import find_beams, incident_counts
    from aiaomr.score.locate.staff.dots import find_dots
    from aiaomr.score.locate.staff.flags import find_flags
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems

    cached: dict[str, dict[str, Any]] = {}
    for case in nd_cases:
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        beams = find_beams(case.arr, case.system, case.deg, stems)
        cached[case.name] = {
            "heads": heads,
            "stems": stems,
            "beams": beams,
            "incidents": incident_counts(stems, beams),
            "flags": find_flags(case.arr, case.system, case.deg, stems, beams),
            "dots": find_dots(case.arr, case.system, case.deg, heads),
        }
    return cached


@pytest.fixture(scope="session")
def nd_symbols_rest_first(nd_cases: list[StaffCase]) -> dict[str, Any]:
    """生产路径 `rhythm._read_symbols` 的完整结果（休止先出），供休止门与两个 report 复用。"""
    from aiaomr.score.staff.rhythm import _read_symbols

    return {case.name: _read_symbols(case.arr, case.system, case.deg) for case in nd_cases}


@pytest.fixture(scope="session")
def read_system_results(nd_cases: list[StaffCase]) -> dict[str, Any]:
    """每 case 的 `read_system` 结果：音高验收、报告与 determinism 的对比基准。"""
    from aiaomr.score.staff.read import read_system

    return {
        case.name: read_system(
            case.arr, case.system, case.key_signatures, case.clef_transpose, case.deg
        )
        for case in nd_cases
    }


@pytest.fixture(scope="session")
def patch_rhythm_symbols(
    nd_cases: list[StaffCase], nd_symbols_rest_first: dict[str, Any]
) -> Callable[[], contextlib.AbstractContextManager[None]]:
    """上下文管理器：期间 `rhythm._read_symbols` 对真图数组返回缓存结果，其它入参走原实现。

    onsets 路径与 supplementary 补充信息不缓存（它们不是"同一输入"）。
    """
    by_id = {id(case.arr): nd_symbols_rest_first[case.name] for case in nd_cases}

    def hit_when(arr, system, deg, onsets=None, supplementary=(), cut=None,
                 group_beam_layers=False):
        return cut is None and onsets is None and not supplementary

    def replay(original, arr, system, deg, onsets=None, supplementary=(), cut=None,
               group_beam_layers=False):
        return original(arr, system, deg, onsets=onsets, supplementary=supplementary,
                        cut=cut, group_beam_layers=group_beam_layers)

    return patch_cached(
        "aiaomr.score.staff.rhythm", "_read_symbols", by_id,
        hit_when=hit_when, replay=replay,
    )


@pytest.fixture(scope="session")
def patch_read_system(
    nd_cases: list[StaffCase], read_system_results: dict[str, Any]
) -> Callable[[], contextlib.AbstractContextManager[None]]:
    """上下文管理器：期间 `read.read_system` 对真图数组返回缓存结果（报告打分用）。"""
    by_id = {id(case.arr): read_system_results[case.name] for case in nd_cases}

    def hit_when(arr, system, key_signatures, clef_transpose, deg=None, onsets=None):
        return onsets is None

    def replay(original, arr, system, key_signatures, clef_transpose, deg=None, onsets=None):
        return original(arr, system, key_signatures, clef_transpose, deg, onsets)

    return patch_cached(
        "aiaomr.score.staff.read", "read_system", by_id,
        hit_when=hit_when, replay=replay,
    )


def _load_tool():
    """按路径加载 `tools/review/check_glyphs.py`（保持脚本单入口，不在测试里重写）。"""
    spec = importlib.util.spec_from_file_location("check_glyphs_conftest", CHECK_GLYPHS)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    try:
        spec.loader.exec_module(module)
    finally:
        sys.modules.pop(spec.name, None)
    return module


@pytest.fixture(scope="session")
def check_glyphs_parts(tmp_path_factory) -> Callable[[Path], Any]:
    """按 run 目录缓存 `check_glyphs.build_inputs` 的结果（裁片写 tmp，不再写共享 out/tmp）。

    缺 `pageset.json` 的真实 run 产物时返回 None，由调用方按原有 skip 逻辑跳过。
    """
    from aiaomr.kernel.config import load_config

    tool = _load_tool()
    cache: dict[Path, Any] = {}

    def get(run_dir: Path):
        run_dir = Path(run_dir)
        if run_dir not in cache:
            if not (run_dir / "pageset.json").exists():
                cache[run_dir] = None
            else:
                run = tool.load_run(run_dir)
                out_dir = tmp_path_factory.mktemp(f"check-glyphs-{run['dir'].name}")
                tasks, systems, images = tool.build_inputs(
                    run, load_config("deepseek_flash"), out_dir=out_dir
                )
                cache[run_dir] = (tool, run, tasks, systems, images)
        return cache[run_dir]

    return get
