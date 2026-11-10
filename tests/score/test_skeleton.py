"""骨架读取的测试（规格 §2.2 S-01/S-05、§2.2.1 兜底；计划任务 8 的五个用例）。

另含 class-5 计数字形多小节休止路径（F4）：合成页 + 合成图像，不跑模型。
"""

from __future__ import annotations

import json
from pathlib import Path
from types import SimpleNamespace

import numpy as np
from PIL import Image

from aiaomr.cli import stage_skeleton
from aiaomr.kernel.config import load_config
from aiaomr.kernel.contracts import (
    Crop, MeasureBox, MultiRestSection, Page, PageSet, System,
)
from aiaomr.measure.global_facts import HeaderFacts
from aiaomr.providers.base import VisionResponse
from aiaomr.score.locate.skeleton import page_region
from aiaomr.score.skeleton.read import (
    apply_header,
    apply_structure,
    apply_ts_inference,
    default_skeleton,
    read_skeleton,
)

#: 合成页的几何：一格 300 px、一个系统 4 格高（与 count 判据的"格"一致）。
DEG = 20.0


class FakeProvider:
    def __init__(self, content: dict) -> None:
        self.content = content
        self.calls = []

    def read(self, request):
        self.calls.append(request)
        return VisionResponse(
            content=json.dumps(self.content, ensure_ascii=False),
            usage={"prompt_tokens": 100, "completion_tokens": 20},
            duration_ms=3,
        )


def make_crop(tmp_path: Path, name: str = "header.png") -> Crop:
    path = tmp_path / name
    Image.new("RGB", (200, 80), "white").save(path)
    return Crop(path=str(path), box=[0, 0, 200, 80], kind="sheet", px=16000, deg=17.0, has_clef=True)


FULL = {
    "timeSignature": {"beats": 4, "beatType": 4},
    "keySignature": "BMajor",
    "tempo": 96,
    "tuning": [28, 33, 38, 43],
    "stringCount": 4,
    "title": "打上花火",
    "artist": "DAOKO",
}


def test_header_is_read(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    skel = read_skeleton(make_crop(tmp_path), FakeProvider(FULL), cfg)

    assert skel.title == "打上花火"
    assert skel.artist == "DAOKO"
    assert skel.timeSignatures[0].beats == 4
    assert skel.keySignatures[0].key == "BMajor"
    assert skel.tempos[0].bpm == 96
    assert skel.tuning == [28, 33, 38, 43]
    assert skel.provenance.timeSignatures == "read"
    assert skel.provenance.tempos == "read"


def test_skeleton_usage_is_reported_for_budget(tmp_path: Path) -> None:
    """骨架调用也要进预算：usage 必须交给编排层记账（§7）。"""
    cfg = load_config("deepseek_flash")
    usages = []

    read_skeleton(make_crop(tmp_path), FakeProvider(FULL), cfg, on_usage=usages.append)

    assert usages == [{"prompt_tokens": 100, "completion_tokens": 20}]


def test_continuation_system_does_not_create_change_events(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    skel = read_skeleton(make_crop(tmp_path), FakeProvider(FULL), cfg)
    before = (len(skel.timeSignatures), len(skel.keySignatures), len(skel.tempos))

    # 续行系统没印拍号/调号：模型返回 null，必须继承而不是产生变化事件
    facts = HeaderFacts(timeSignature=None, keySignature=None, tempo=None)
    apply_header(skel, facts, measure=17)

    assert (len(skel.timeSignatures), len(skel.keySignatures), len(skel.tempos)) == before


def test_changed_time_signature_is_recorded(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    skel = read_skeleton(make_crop(tmp_path), FakeProvider(FULL), cfg)

    apply_header(skel, HeaderFacts(timeSignature={"beats": 2, "beatType": 4}), measure=29)

    assert skel.timeSignatures[-1].measure == 29
    assert skel.timeSignatures[-1].beats == 2


def test_title_falls_back_to_filename(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    content = dict(FULL, title=None, artist=None, tempo=None)
    crop = make_crop(tmp_path, name="打上花火.png")

    skel = read_skeleton(crop, FakeProvider(content), cfg)

    assert skel.title == "打上花火"
    assert skel.provenance.title == "filename"


def test_tempo_defaults_to_120(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    content = dict(FULL, tempo=None)

    skel = read_skeleton(make_crop(tmp_path), FakeProvider(content), cfg)

    assert skel.tempos[0].bpm == 120
    assert skel.provenance.tempos == "defaulted"


def test_ts_inference_from_bar_durations(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    skel = read_skeleton(make_crop(tmp_path), FakeProvider(dict(FULL, timeSignature=None)), cfg)

    # 拍号推断所需的最少小节数在 apply_ts_inference 里固定为 3（不再是配置参数）。
    apply_ts_inference(skel, [3, 3, 3, 4], min_measures=3)

    assert skel.timeSignatures[0].beats == 3
    assert skel.provenance.timeSignatures == "inferred"


def test_key_signature_is_normalized(tmp_path: Path) -> None:
    """模型常写 "Bb major"，要规范成 Guitar Pro 的 "BbMajor"。"""
    cfg = load_config("deepseek_flash")
    content = dict(FULL, keySignature="Bb major")

    skel = read_skeleton(make_crop(tmp_path), FakeProvider(content), cfg)

    assert skel.keySignatures[0].key == "BbMajor"


# ---- class-5 计数字形多小节休止（F4，不跑模型）---------------------------------

#: 打上花火整曲 68 格网格的号链（1/8/17 段首可信号 + 缺 72 的那一格靠前后夹）。
WHOLE_SONG_TRUSTED = {
    1: 1, 2: 17, 3: 18, 4: 23, 5: 25, 6: 26, 7: 33, 8: 45, 9: 46,
    10: 72, 11: 84, 12: 85,
}


def _system(system_id: int, y0: float, count: int, first_index: int) -> System:
    staff = [y0 + DEG * line for line in range(5)]
    measures = [
        MeasureBox(index=first_index + offset, printed=None,
                   x0=100.0 + 300.0 * offset, x1=400.0 + 300.0 * offset, width=300.0)
        for offset in range(count)
    ]
    return System(
        id=system_id, page=1, y0=y0, y1=staff[-1], staffLines=staff,
        tabY0=y0 + 160.0, tabY1=y0 + 240.0, tabLines=[],
        measures=measures, headerX0=20.0, headerX1=90.0,
    )


def _page_set(boxes_per_system: list[int]) -> tuple[PageSet, np.ndarray]:
    """一串系统各带若干显示格；系统间距 240 px，使上一系统的谱线不落进下一系统的计数字形带。"""
    systems, first = [], 1
    for position, count in enumerate(boxes_per_system):
        systems.append(_system(position + 1, 120.0 + 240.0 * position, count, first))
        first += count
    width = int(200 + 300 * max(boxes_per_system))
    height = int(120 + 240 * (len(boxes_per_system) - 1) + 320)
    canvas = np.full((height, width), 255, np.uint8)
    page = Page(path="", width=width, height=height, deg=DEG, systems=systems)
    return PageSet(pages=[page], **{"class": 5}, degGlobal=DEG), canvas


def _with_count_glyphs(canvas: np.ndarray, pageset: PageSet, indexes: set[int]) -> Image.Image:
    """在指定显示格上方画一个大号方块（落在计数数字判据内），表示"这条是休止条"。"""
    arr = canvas.copy()
    for page in pageset.pages:
        for system in page.systems:
            for box in system.measures:
                if box.index not in indexes:
                    continue
                top = int(round(system.y0 - 3.0 * DEG))
                left = int(round(box.x0)) + 40
                arr[top: top + 40, left: left + 20] = 0
    return Image.fromarray(arr)


def _facts(image: Image.Image) -> SimpleNamespace:
    return SimpleNamespace(page_regions={1: page_region(image)}, printed={}, multiRest=[],
                           timeSignature=None, keySignature=None, clef=None)


def _chain(trusted: dict[int, int]):
    entries = [SimpleNamespace(anchor_bar=index, value=value)
               for index, value in trusted.items()]
    return SimpleNamespace(entries=entries)


class _Reporter:
    def __init__(self) -> None:
        self.events: list[tuple[tuple, dict]] = []

    def emit(self, *args, **kwargs) -> None:
        self.events.append((args, kwargs))

    def named(self, name: str) -> list[dict]:
        return [kwargs for args, kwargs in self.events if len(args) > 1 and args[1] == name]


class _Ctx:
    """只喂 class-5 骨架路径需要的字段；不提供 provider 时不会调用模型。"""

    def __init__(self, pageset, image, tmp_path: Path, *,
                 input_class: int = 5, printed_chain=None) -> None:
        self.args = SimpleNamespace(input_class=input_class)
        self.cfg = SimpleNamespace(provider=SimpleNamespace(max_concurrency=4))
        self.pageset = pageset
        self.images = [image]
        self.printed_chain = printed_chain
        self.out_dir = tmp_path / "out"
        self.out_dir.mkdir(parents=True, exist_ok=True)
        self.song = "测试曲"
        self.reporter = _Reporter()


def _sections(skeleton) -> list[tuple[int, int]]:
    return [(section.measure, section.count) for section in skeleton.multiRest]


def test_class5_count_glyph_path_finds_four_sections(tmp_path: Path) -> None:
    """整曲页：4 段休止（段首 + 条数都来自号链，计数字形只给"这里有条"）。"""
    pageset, canvas = _page_set([12])
    image = _with_count_glyphs(canvas, pageset, {1, 4, 7, 10})
    ctx = _Ctx(pageset, image, tmp_path, printed_chain=_chain(WHOLE_SONG_TRUSTED))
    skeleton = default_skeleton("T", 4)

    counted = stage_skeleton._apply_count_multirest(ctx, skeleton, _facts(image))

    assert counted is True
    assert _sections(skeleton) == [(1, 16), (4, 2), (7, 12), (10, 12)]
    assert [(s.page, s.system) for s in skeleton.multiRest] == [(1, 1)] * 4


def test_class5_rejects_model_section_without_count_glyph(tmp_path: Path) -> None:
    """F3 补格后的 structure 假段（row7m5/count6）必须被"没有计数大号字形"闸掉。"""
    pageset, canvas = _page_set([12])
    image = _with_count_glyphs(canvas, pageset, {1, 4, 7, 10})
    ctx = _Ctx(pageset, image, tmp_path, printed_chain=_chain(WHOLE_SONG_TRUSTED))
    skeleton = default_skeleton("T", 4)
    skeleton.multiRest = [MultiRestSection(page=1, system=1, measure=2, count=6)]

    stage_skeleton._apply_count_multirest(ctx, skeleton, _facts(image))

    assert _sections(skeleton) == [(1, 16), (4, 2), (7, 12), (10, 12)]
    assert ctx.reporter.named("skeleton.multirest_rejected") == [
        {"level": "warn", "sections": [{"measure": 2, "count": 6}]}
    ]


def test_class5_model_sections_survive_when_count_glyph_confirms(tmp_path: Path) -> None:
    """第 1 页（4 系统）：号链覆盖不足时模型给的 3 段，经计数字形确认后保留。"""
    pageset, canvas = _page_set([7, 5, 5, 7])
    image = _with_count_glyphs(canvas, pageset, {1, 8, 17})
    ctx = _Ctx(pageset, image, tmp_path, printed_chain=None)
    skeleton = default_skeleton("T", 4)
    skeleton.multiRest = [
        MultiRestSection(page=1, system=1, measure=1, count=16),
        MultiRestSection(page=1, system=2, measure=8, count=2),
        MultiRestSection(page=1, system=3, measure=17, count=12),
    ]

    counted = stage_skeleton._apply_count_multirest(ctx, skeleton, _facts(image))

    assert counted is False
    assert _sections(skeleton) == [(1, 16), (8, 2), (17, 12)]
    assert ctx.reporter.named("skeleton.multirest_rejected") == []


def test_class5_skips_structure_model_when_chain_covers(tmp_path: Path, monkeypatch) -> None:
    """号链覆盖达 0.75：不叫结构模型，4 段由计数字形 + 号链确定性给出。"""
    pageset, canvas = _page_set([12])
    image = _with_count_glyphs(canvas, pageset, {1, 4, 7, 10})
    ctx = _Ctx(pageset, image, tmp_path, printed_chain=_chain(WHOLE_SONG_TRUSTED))
    monkeypatch.setattr(stage_skeleton, "make_provider", lambda args, out: object())
    monkeypatch.setattr(stage_skeleton, "read_skeleton", lambda *args, **kwargs:
                        default_skeleton("测试曲", 4))

    def _boom(*args, **kwargs):
        raise AssertionError("号链覆盖足够时不该调用结构模型")

    monkeypatch.setattr(stage_skeleton, "build_page_crops", _boom)
    monkeypatch.setattr(stage_skeleton, "read_structure", _boom)

    skeleton, sources, _read_facts = stage_skeleton._read_all(ctx, [])

    assert _sections(skeleton) == [(1, 16), (4, 2), (7, 12), (10, 12)]
    assert sources["multiRest"] == "count_glyph"


def test_class5_falls_back_to_structure_model_without_chain(
        tmp_path: Path, monkeypatch) -> None:
    """号链覆盖不足：保留结构模型兜底，3 段过计数字形闸后留下、来源如实写 model。"""
    pageset, canvas = _page_set([7, 5, 5, 7])
    image = _with_count_glyphs(canvas, pageset, {1, 8, 17})
    ctx = _Ctx(pageset, image, tmp_path, printed_chain=None)
    bars = [
        (1, SimpleNamespace(row=1, measure=1, count=16)),
        (1, SimpleNamespace(row=2, measure=1, count=2)),
        (1, SimpleNamespace(row=3, measure=5, count=12)),
    ]
    monkeypatch.setattr(stage_skeleton, "make_provider", lambda args, out: object())
    monkeypatch.setattr(stage_skeleton, "read_skeleton", lambda *args, **kwargs:
                        default_skeleton("测试曲", 4))
    monkeypatch.setattr(stage_skeleton, "build_page_crops", lambda *args, **kwargs: [object()])
    monkeypatch.setattr(stage_skeleton, "read_structure",
                        lambda *args, **kwargs: (bars, [], None))

    skeleton, sources, _read_facts = stage_skeleton._read_all(ctx, [])

    assert _sections(skeleton) == [(1, 16), (8, 2), (17, 12)]
    assert sources["multiRest"] == "model"


def test_apply_cv_overwrites_like_before_for_class3(tmp_path: Path) -> None:
    """class-3 不变：CV 覆盖不足时照旧用空事实覆盖模型段（四曲 sha 口径）。"""
    pageset, canvas = _page_set([4])
    image = Image.fromarray(canvas)
    ctx = _Ctx(pageset, image, tmp_path, input_class=3)
    skeleton = default_skeleton("T", 4)
    skeleton.multiRest = [MultiRestSection(page=1, system=1, measure=2, count=9)]

    sources = stage_skeleton._apply_cv(ctx, skeleton, _facts(image))

    assert skeleton.multiRest == []
    assert sources["multiRest"] == "pending"


def test_apply_cv_overwrites_with_cv_facts_when_readable(tmp_path: Path) -> None:
    pageset, canvas = _page_set([4])
    image = Image.fromarray(canvas)
    ctx = _Ctx(pageset, image, tmp_path, input_class=3)
    skeleton = default_skeleton("T", 4)
    facts = _facts(image)
    facts.printed = {1: 1, 2: 6, 3: 7, 4: 8}
    facts.multiRest = [(1, 5)]

    sources = stage_skeleton._apply_cv(ctx, skeleton, facts)

    assert _sections(skeleton) == [(1, 5)]
    assert sources["multiRest"] == "cv"


def test_apply_cv_keeps_class5_model_sections_when_unreadable(tmp_path: Path) -> None:
    """class-5：CV 覆盖不足时不许再拿空事实清掉模型/计数字形路径的段。"""
    pageset, canvas = _page_set([4])
    image = Image.fromarray(canvas)
    ctx = _Ctx(pageset, image, tmp_path, input_class=5)
    skeleton = default_skeleton("T", 4)
    skeleton.multiRest = [MultiRestSection(page=1, system=1, measure=2, count=9)]

    sources = stage_skeleton._apply_cv(ctx, skeleton, _facts(image))

    assert _sections(skeleton) == [(2, 9)]
    assert sources["multiRest"] == "pending"  # 占位，由 _read_all 按实际提供者改写


def test_apply_structure_reports_out_of_range_bars(tmp_path: Path) -> None:
    """越界行/小节不再静默丢弃：记 warning 事件（行号、行内小节、实际格数）。"""
    pageset, _canvas = _page_set([5])
    skeleton = default_skeleton("T", 4)
    emitted: list[tuple] = []

    apply_structure(
        skeleton,
        [(1, SimpleNamespace(row=1, measure=6, count=12)),
         (1, SimpleNamespace(row=9, measure=1, count=4))],
        pageset,
        emit=lambda *args, **kwargs: emitted.append((args, kwargs)),
    )

    assert skeleton.multiRest == []
    dropped = [kwargs for args, kwargs in emitted if args[1] == "skeleton.structure.dropped"]
    assert dropped == [{"level": "warn", "bars": [
        {"row": 1, "measure": 6, "count": 12, "reason": "measure_out_of_range",
         "measures": 5},
        {"row": 9, "measure": 1, "count": 4, "reason": "row_out_of_range", "rows": 1},
    ]}]

