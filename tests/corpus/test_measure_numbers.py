"""M1 真图门：印刷小节号链（四曲 + 打上花火页 1）——只报告/轻断言，不改产品行为。

首版允许缺号；这里锁的是"不能把负样本当号"：打上花火的 16/2/12 是休止条大号计数，
绝不能被当成印刷小节号；四曲的号链必须单调且只含正整数。
"""

from __future__ import annotations

from pathlib import Path

import pytest

from aiaomr.score.locate.page import locate
from aiaomr.score.locate.staff.numbers import read_printed_chain

ROOT = Path(__file__).resolve().parents[2]
SONGS = {
    "night-dancer": ROOT / "out/p1/NIGHT DANCER/input",
    "kletka": ROOT / "out/p1/Клетка/input",
    "rokunen": ROOT / "out/p1/六兆年/input",
    "old-man": ROOT / "out/p1/老人与海/input",
}
HANABI = Path(r"E:/Bass Guitar/AIAOMR/打上花火/打上花火#1.png")

pytestmark = pytest.mark.slow


def _first_page(directory: Path) -> Path | None:
    if not directory.exists():
        return None
    pages = sorted(directory.glob("*.png"))
    return pages[0] if pages else None


def _report(path: Path) -> dict:
    pageset, images = locate([str(path)], 3)
    chain = read_printed_chain(pageset, images)
    return {"pages": len(pageset.pages), "systems": sum(len(page.systems)
                                                        for page in pageset.pages),
            "chain": chain}


@pytest.mark.parametrize("song", sorted(SONGS))
def test_four_song_printed_chain_is_monotonic(song: str) -> None:
    path = _first_page(SONGS[song])
    if path is None:
        pytest.skip(f"缺少 {song} 输入图")
    result = _report(path)
    chain = result["chain"]
    values = [entry.value for entry in chain.entries if entry.value is not None]
    print(f"{song}: pages={result['pages']} systems={result['systems']} values={values}")
    print(f"{song} report: {chain.report()}")
    assert all(isinstance(value, int) and value >= 1 for value in values)
    assert values == sorted(values)


def test_hanabi_page1_chain_excludes_rest_counts() -> None:
    if not HANABI.exists():
        pytest.skip("缺少 打上花火#1.png")
    result = _report(HANABI)
    chain = result["chain"]
    values = [entry.value for entry in chain.entries if entry.value is not None]
    print(f"花火#1: systems={result['systems']} values={values}")
    print(f"花火#1 report: {chain.report()}")
    # 页首印刷号 1 必须能读出；16/2/12 是休止条大号计数，不许混进号链。
    assert 1 in values
    assert not ({16, 2, 12} & set(values))
    assert values == sorted(values)


def test_printed_chain_is_deterministic() -> None:
    path = _first_page(SONGS["night-dancer"])
    if path is None:
        pytest.skip("缺少 NIGHT DANCER 输入图")
    pageset, images = locate([str(path)], 3)
    first = read_printed_chain(pageset, images)
    second = read_printed_chain(pageset, images)
    assert first == second
