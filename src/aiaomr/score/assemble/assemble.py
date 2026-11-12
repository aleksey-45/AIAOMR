"""装配：把逐小节的读取结果拼成 IR（规格 §2.7 AS-01..AS-04）。

三件事：

- 多小节休止展开成 N 个空小节，并保留条数标记（AS-01）；
- 小节编号：IR 的 `index` 永远是连续的 1..N；`printed` 以印刷号优先、累加兜底（AS-03）；
- 编号对账：印刷号链冲突记 A7、多小节休止条数与前后印刷号差冲突记 A9（只记录不阻断）。

反复、房子、跳转只记录不展开（AS-02），P1 里结构先留空。
"""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone

from ...kernel.contracts import MeasureRead, Skeleton
from ...kernel.ir import IR, SCHEMA_VERSION, Judgement, Measure, Meta, Score, Source, Structure


def _default_meta() -> Meta:
    return Meta(
        provider="stub",
        model="stub",
        promptVersion="p0",
        schemaVersion=SCHEMA_VERSION,
        generatedAt=datetime.now(timezone.utc),
    )


def _default_source(class_: int) -> Source:
    return Source(**{"class": class_}, kind="image", files=[], inputSha256="")


#: 印刷号链与累加序号冲突（§6.1 A7）。
_RULE_PRINTED = "A7"
#: 多小节休止条数 ≤0 或与前后印刷号差不符（AS-01、§6.1 A9）。
_RULE_MULTIREST = "A9"


@dataclass(frozen=True)
class NumberingIssue:
    """一次编号对账问题：规则号、出问题的显示小节、声称值、期望值、原因码。"""

    rule: str
    measure: int
    claimed: int
    expected: int
    reason: str


def check_numbering(reads: list[MeasureRead]) -> tuple[NumberingIssue, ...]:
    """印刷号链 + 多小节休止展开的对账（AS-03/AS-01），返回 A7/A9 记录，不阻断装配。

    口径：`printed` 优先；缺号用"上一个印刷号 + 1"兜底；多小节休止段展开后，
    下一个可信号必须等于"段尾 + 1"，否则记 A9；普通号跳变/倒退/重复记 A7。
    """
    issues: list[NumberingIssue] = []
    last_printed: int | None = None
    # (休止段首号, 隐含的下一号, 条数, 显示小节号)：等下一个可信号到来时校验。
    pending: tuple[int, int, int, int] | None = None
    for read in reads:
        raw_count = int(read.multiRest)
        count = max(1, raw_count)
        if raw_count <= 0:
            issues.append(NumberingIssue(_RULE_MULTIREST, read.index, raw_count, 1,
                                         "multiRest_not_positive"))
        printed = read.printed
        once = None if last_printed is None else last_printed + 1
        start = printed if printed is not None else once
        if printed is not None and pending is not None:
            section_start, expected_next, claimed, pending_measure = pending
            if printed != expected_next:
                issues.append(NumberingIssue(
                    _RULE_MULTIREST, pending_measure, claimed, printed - section_start,
                    "multiRest_count_mismatch"))
            pending = None
        elif printed is not None and once is not None:
            if printed <= last_printed:
                issues.append(NumberingIssue(_RULE_PRINTED, read.index, printed, once,
                                             "number_not_increasing"))
            elif printed != once:
                issues.append(NumberingIssue(_RULE_PRINTED, read.index, printed, once,
                                             "number_gap"))
        if start is None:
            pending = None
            continue
        last_printed = start + count - 1
        pending = (start, last_printed + 1, count, read.index) if count > 1 else None
    return tuple(issues)


def _judgements(issues: tuple[NumberingIssue, ...], first_index: dict[int, int]) -> list[Judgement]:
    """编号对账问题 → IR.judgements（`measure` 用 IR 连续小节号，便于 GUI 定位）。"""
    now = datetime.now(timezone.utc)
    return [
        Judgement(
            id=f"{issue.rule}-m{issue.measure}",
            measure=first_index.get(issue.measure, issue.measure),
            rule=issue.rule,
            claimed=issue.claimed,
            expected=issue.expected,
            reason=issue.reason,
            model="assemble",
            promptVersion="",
            ts=now,
        )
        for issue in issues
    ]


def assemble(
    reads: list[MeasureRead],
    skeleton: Skeleton,
    source: Source | None = None,
    meta: Meta | None = None,
    structure: Structure | None = None,
    class_: int = 3,
) -> IR:
    """逐小节事实 + 骨架 → IR。"""
    numbering = check_numbering(reads)
    measures: list[Measure] = []
    first_index: dict[int, int] = {}
    last_printed: int | None = None

    for read in reads:
        first_index.setdefault(read.index, len(measures) + 1)
        count = max(1, int(read.multiRest))
        printed = read.printed
        if count > 1:
            for offset in range(count):
                measures.append(
                    Measure(
                        index=len(measures) + 1,
                        printed=None if printed is None else printed + offset,
                        rest=True,
                        multiRest=count if offset == 0 else 1,
                        beats=[],
                    )
                )
            if printed is not None:
                last_printed = printed + count - 1
            continue

        if printed is None and last_printed is not None:
            printed = last_printed + 1
        if printed is not None:
            last_printed = printed
        measures.append(
            Measure(
                index=len(measures) + 1,
                printed=printed,
                # 没有 beat 的小节（识别失败或多小节休止）写成休止小节；这不是"补音符"，
                # 只是把"这一小节什么都没读到"如实记成 rest。
                rest=bool(read.unreadable) or not read.beats,
                multiRest=1,
                beats=list(read.beats),
            )
        )

    # 骨架的拍号事件是 box 域（读链 MeasureRead.index）；Score/GP5/eval 消费 IR 小节号，
    # 多小节休止展开后两者不等，这里用 first_index 映射（measure=1 恒等，class-3 不变）。
    signatures = [
        signature if signature.measure == 1 else signature.model_copy(
            update={"measure": first_index.get(signature.measure, signature.measure)})
        for signature in skeleton.timeSignatures
    ]
    score = Score(
        title=skeleton.title,
        artist=skeleton.artist,
        tabber="",
        tuning=list(skeleton.tuning),
        stringCount=skeleton.stringCount,
        timeSignatures=signatures,
        keySignatures=list(skeleton.keySignatures),
        tempos=list(skeleton.tempos),
        clefTranspose=skeleton.clefTranspose,
        fretCount=skeleton.fretCount,
    )
    return IR(
        meta=meta or _default_meta(),
        source=source or _default_source(class_),
        score=score,
        skeletonProvenance=skeleton.provenance,
        measures=measures,
        structure=structure or Structure(),
        judgements=_judgements(numbering, first_index),
        build=None,
    )
