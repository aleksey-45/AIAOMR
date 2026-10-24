"""读谱小节层的入口：裁片 → 一次模型调用 → 逐小节的结构化事实（规格 §2.4）。

这一层只负责"把像素变成结构化事实并校验形状"：不判断对错，不补写任何 beat（RD-10）。
四道闸的前三道在这里：G1 请求约束（prompt 里写 schema + 几何提示）、G2 严格 json.loads、
G3 pydantic 结构校验；第四道 G4 业务不变量在验算层。

弦号换算只在这里发生一次（RD-06b）：所有 TAB 的排版约定都是"顶线 = 第 1 弦 = 最高音弦"
（Guitar Pro 也用这个编号），而 IR 约定是 1 = 最低音弦，所以
`ir_string = stringCount - model_string + 1` 是必经的编号换算，不是纠正模型的"倒置"。
"""

from __future__ import annotations

import json
import re
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from ..kernel.config import Config
from ..kernel.contracts import MeasureRead, MeasureResult, MeasureTask
from ..kernel.errors import ErrorCode
from ..kernel.ir import Beat, Digit, Evidence, Note
from ..providers.base import ImageInput, ProviderError, VisionProvider, VisionRequest
from .schema import ModelResponse, SchemaError, validate

_PROMPT_PATH = Path(__file__).parent / "prompts" / "system.md"
_MAX_REPAIR_CHARS = 500
_MAX_SCHEMA_ATTEMPTS = 2


def load_prompt(version: str = "p0") -> str:
    """读稳定前缀（逐字节不变，为了命中缓存，V-11）。"""
    return _PROMPT_PATH.read_text(encoding="utf-8").replace("{{promptVersion}}", version)


def max_tokens_for(rule: str, measures: int) -> int:
    """按 `max_tokens_rule`（形如 `400*measures+800`）算本次调用的输出上限。"""
    match = re.search(r"(\d+)\s*\*\s*measures\s*\+\s*(\d+)", rule)
    if not match:
        return 4000
    return int(match.group(1)) * max(1, measures) + int(match.group(2))


_MIDI_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def midi_name(value: int) -> str:
    """MIDI → 音名（60 = C4），写进提示词让人和模型都不歧义。"""
    return f"{_MIDI_NAMES[value % 12]}{value // 12 - 1}"


def key_display(key: str) -> str:
    """`BMajor` → `B 大调`，提示词里按乐理写法给。"""
    for suffix, mode in (("Major", "大调"), ("Minor", "小调")):
        if key.endswith(suffix):
            return f"{key[:-len(suffix)]} {mode}"
    return key


def build_suffix(task: MeasureTask, cfg: Config) -> str:
    """可变后缀：先说要读哪几个小节，再把骨架定死的参考参数写在后面。

    参考信息（拍号、调号、谱号、调弦、弦号）一律由骨架给出，读小节的模型只负责
    "按这些参数把图上的音符翻译出来"，不负责判定它们（§2.2 骨架的职责）。
    """
    hints = task.hints or {}
    indices = [box.index for box in task.measures]
    string_count = int(hints.get("stringCount", 4))
    tuning = hints.get("tuning") or []
    numbers = "、".join(str(index) for index in indices)
    lines = [f"请识别第 {numbers} 小节。", "参考信息（由骨架确定，直接采用，不要修改）："]

    if hints.get("clef"):
        lines.append(f"- 谱号：{hints['clef']}；书写音高 = 发声音高，没有八度移调")
    if hints.get("timeSignature"):
        lines.append(f"- 拍号：{hints['timeSignature']}")
    if hints.get("keySignature"):
        lines.append(f"- 调号：{key_display(hints['keySignature'])}")
    if len(tuning) == string_count:
        strings = "、".join(
            f"第 {index + 1} 弦 {midi_name(tuning[string_count - 1 - index])}"
            f"({tuning[string_count - 1 - index]})"
            for index in range(string_count)
        )
        lines.append(f"- 调弦（TAB 自上而下）：{strings}")
    else:
        lines.append(f"- TAB 有 {string_count} 条线")
    lines.append("- 弦号由程序按数字所在的 TAB 线位置计算，不要输出 string")
    expected_blocks = hints.get("expectedBlockCount")
    if expected_blocks:
        lines.append(
            f"- TAB 带里本小节共有 {int(expected_blocks)} 个数字块（几何扫描，"
            "含括号连音块）；每个块都要给一个音符：连音后半用 tieFromPrevious=true "
            "标出，不许省略，也不许多给"
        )
    if hints.get("hasStrip"):
        lines.append("- 左边那条窄条是谱号/调号引用，不属于本段内容")
    return "\n".join(lines)


def _has_digit(note) -> bool:
    return bool(note.digit if hasattr(note, "digit") else note.get("digit"))


def _is_tied(note) -> bool:
    return bool(
        note.tieFromPrevious
        if hasattr(note, "tieFromPrevious")
        else note.get("tieFromPrevious")
    )


def _match_score(block: dict, note) -> float:
    """几何块与模型音的匹配分：非括号块对新的弹响，括号块对连音后半。"""
    tied_block = bool(block.get("tied"))
    tied_note = _is_tied(note)
    has_digit = _has_digit(note)
    if tied_block:
        if tied_note:
            return 1.2
        return 0.5 if has_digit else 0.2
    if tied_note:
        return 0.1
    return 1.0 if has_digit else 0.1


def pair_blocks_to_notes(notes, blocks: list) -> list[tuple[int, int]]:
    """块↔音的单调对齐（与 _geometry_strings 同一套 DP 打分）。

    返回 (block_index, note_index) 升序对；非括号块对新的弹响、括号块对连音后半，
    允许一侧缺项（连音后半没有新块、扫描多/少一个块）。A8 对账用它建立
    "模型音 ↔ 几何字形块"的对应，因此这里只做配对，不写弦号。
    """
    n_blocks, n_notes = len(blocks), len(notes)
    if n_blocks == 0:
        return []
    neg = -1e9
    dp = [[neg] * (n_notes + 1) for _ in range(n_blocks + 1)]
    move = [[None] * (n_notes + 1) for _ in range(n_blocks + 1)]
    dp[0][0] = 0.0
    for i in range(1, n_blocks + 1):
        dp[i][0] = dp[i - 1][0] - 0.3
        move[i][0] = "up"
    for j in range(1, n_notes + 1):
        penalty = -0.4 if _is_tied(notes[j - 1]) else -1.0
        dp[0][j] = dp[0][j - 1] + penalty
        move[0][j] = "left"
    for i in range(1, n_blocks + 1):
        for j in range(1, n_notes + 1):
            diagonal = dp[i - 1][j - 1] + _match_score(blocks[i - 1], notes[j - 1])
            up = dp[i - 1][j] - 0.3
            penalty = -0.4 if _is_tied(notes[j - 1]) else -1.0
            left = dp[i][j - 1] + penalty
            best, direction = diagonal, "diag"
            if up > best:
                best, direction = up, "up"
            if left > best:
                best, direction = left, "left"
            dp[i][j] = best
            move[i][j] = direction
    pairs: list[tuple[int, int]] = []
    i, j = n_blocks, n_notes
    while i > 0 or j > 0:
        direction = move[i][j]
        if direction == "diag":
            pairs.append((i - 1, j - 1))
            i, j = i - 1, j - 1
        elif direction == "up":
            i -= 1
        else:
            j -= 1
    pairs.reverse()
    return pairs


def _geometry_strings(notes, blocks: list, string_count: int) -> list[int | None]:
    """按几何扫描出的 TAB 数字块给每个音定弦号。

    模型不再报弦号（几何定坐标，模型读符号）。块按 x 从左到右、音按 beat 顺序，
    用单调对齐配对：非括号块对新弹响，括号块对连音后半；允许一侧缺项（连音后半
    没有新块、或扫描多/少一个块），缺块的音继承相邻音的弦号。完全不硬配。
    """
    count = len(notes)
    if not blocks:
        return [None] * count
    if len(blocks) == count and not any(block.get("tied") for block in blocks):
        return [int(block["string"]) for block in blocks]

    pairs = pair_blocks_to_notes(notes, blocks)

    strings: list[int | None] = [None] * count
    for block_index, note_index in pairs:
        strings[note_index] = int(blocks[block_index]["string"])
    last: int | None = None
    for index in range(count):
        if strings[index] is not None:
            last = strings[index]
        elif last is not None:
            strings[index] = last
    first = next((value for value in strings if value is not None), None)
    return [first if value is None else value for value in strings]


def _convert(
    parsed: ModelResponse,
    task: MeasureTask,
    hints: dict,
    multirest: dict[int, int] | None = None,
) -> list[MeasureRead]:
    expected = [box.index for box in task.measures]
    got = [measure.index for measure in parsed.measures]
    if got != expected:
        raise SchemaError(f"小节号不匹配：请求 {expected}，返回 {got}")

    string_count = int(hints.get("stringCount", 4))
    tuning = hints.get("tuning") or []
    geometry = hints.get("digits") or {}
    evidence = Evidence(
        system=task.system,
        crop=[float(value) for value in task.crop.box],
        call=task.callId,
    )

    reads: list[MeasureRead] = []
    for measure in parsed.measures:
        if measure.unreadable:
            reads.append(
                MeasureRead(
                    index=measure.index,
                    beats=[],
                    unreadable=True,
                    printed=measure.printed,
                    multiRest=measure.multiRest,
                )
            )
            continue
        beats: list[Beat] = []
        blocks = geometry.get(measure.index) or geometry.get(str(measure.index)) or []
        all_notes = [note for beat in measure.beats for note in beat.notes]
        geom_strings = _geometry_strings(all_notes, blocks, string_count)
        if all_notes and any(value is None for value in geom_strings):
            # 有几何块但对不上，或者根本没有几何块、模型又没给 string：不猜弦号，
            # 只把这一个小节标 unreadable，不拖垮同一张裁片里其它能读的小节。
            has_fallback = not blocks and all(note.string is not None for note in all_notes)
            if not has_fallback:
                reads.append(MeasureRead(index=measure.index, beats=[], unreadable=True))
                continue
        note_cursor = 0
        for beat in measure.beats:
            notes: list[Note] = []
            for note in beat.notes:
                assigned = geom_strings[note_cursor]
                note_cursor += 1
                if assigned is not None:
                    ir_string = assigned
                elif note.string is not None:
                    ir_string = string_count - note.string + 1
                else:
                    raise SchemaError("既没有几何弦号，模型也没有给 string")
                if not 1 <= ir_string <= string_count:
                    raise SchemaError(f"弦号越界：几何/模型给 {ir_string}，弦数 {string_count}")
                if len(tuning) == string_count:
                    # 权威音高由调弦 + 品数算（F-01）；模型的 pitch 只作为对账用。
                    pitch = tuning[ir_string - 1] + note.fret
                elif note.pitch is not None:
                    pitch = note.pitch
                else:
                    raise SchemaError("既没有调弦可算音高，模型也没有给 pitch")
                digit = (
                    Digit(value=note.digit, glyphs=len(note.digit), bound=True)
                    if note.digit
                    else None
                )
                notes.append(
                    Note(
                        string=ir_string,
                        fret=note.fret,
                        tie=note.tie,
                        tieFromPrevious=note.tieFromPrevious,
                        digit=digit,
                        techniques=[],
                        pitch=pitch,
                        pitchClaim=note.pitch,
                    )
                )
            beats.append(
                Beat(
                    duration=beat.duration,
                    dots=beat.dots,
                    rest=beat.rest,
                    notes=notes,
                    prov="read",
                    evidence=evidence,
                )
            )
        reads.append(
            MeasureRead(
                index=measure.index,
                beats=beats,
                unreadable=False,
                printed=measure.printed,
                multiRest=measure.multiRest,
            )
        )
    # 多小节休止的计数由 measure.multirest 单独读出来，这里覆盖模型在裁片里（看不到数字时）
    # 给的默认值；系统裁片本身仍是 RD-11 的 2 格外拓。
    if multirest:
        reads = [
            read.model_copy(update={"multiRest": multirest[read.index]})
            if read.index in multirest
            else read
            for read in reads
        ]
    return reads


def _read_one(
    task: MeasureTask,
    provider: VisionProvider,
    cfg: Config,
    multirest: dict[int, int] | None = None,
) -> MeasureResult:
    if not task.crop.has_clef:
        raise ValueError(f"裁片不含谱号区，禁止送出（RD-04）：{task.callId}")
    image_path = Path(task.crop.path)
    if not image_path.exists():
        raise ValueError(f"裁片文件不存在：{image_path}")
    image = ImageInput(image_path.read_bytes(), "image/png")

    suffix = build_suffix(task, cfg)
    attempts = 0
    last_error: SchemaError | None = None
    while attempts < _MAX_SCHEMA_ATTEMPTS:
        attempts += 1
        request = VisionRequest(
            call_id=task.callId,
            prompt_prefix=load_prompt(),
            prompt_suffix=suffix,
            images=(image,),
            max_tokens=max_tokens_for(cfg.provider.max_tokens_rule, len(task.measures)),
            thinking=bool(cfg.provider.thinking),
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            return MeasureResult(
                callId=task.callId, reads=[], usage=None, errorCode=exc.code
            )
        try:
            parsed = validate(response.content)
            reads = _convert(parsed, task, task.hints or {}, multirest=multirest)
        except SchemaError as exc:
            last_error = exc
            suffix = build_suffix(task, cfg) + " The previous reply failed validation: " + str(exc)[:_MAX_REPAIR_CHARS]
            continue
        return MeasureResult(
            callId=task.callId,
            reads=reads,
            usage=response.usage,
            errorCode=None,
        )
    return MeasureResult(callId=task.callId, reads=[], usage=None, errorCode=ErrorCode.E_VLM_SCHEMA)


def read_systems(
    tasks: list[MeasureTask],
    provider: VisionProvider,
    cfg: Config,
    emit=None,
    multirest: dict[int, int] | None = None,
) -> list[MeasureResult]:
    """按裁剪任务读小节；每个任务一次调用（裁切已经保证 ≤8 小节、≤1.6 MP）。

    `multirest`：measure 层单独读出的多小节休止计数（`{measure_index: count}`），
    读小节时会覆盖模型看不到数字时给的默认值。
    """
    if not tasks:
        return []
    workers = max(1, min(cfg.provider.max_concurrency, len(tasks)))

    def run(task: MeasureTask) -> MeasureResult:
        if emit is not None:
            emit("read", "read.call.started", callId=task.callId, system=task.system)
        result = _read_one(task, provider, cfg, multirest=multirest)
        if emit is not None:
            emit(
                "read",
                "read.call.finished",
                callId=task.callId,
                system=task.system,
                measures=len(result.reads),
                errorCode=result.errorCode.value if result.errorCode else None,
            )
        return result

    if workers == 1:
        return [run(task) for task in tasks]
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(run, tasks))
