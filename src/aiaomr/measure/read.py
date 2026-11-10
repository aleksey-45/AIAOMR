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
from ..kernel.contracts import MeasureResult, MeasureTask
from ..kernel.errors import ErrorCode
from ..kernel.ir import SCHEMA_VERSION
from ..providers.base import ImageInput, ProviderError, VisionProvider, VisionRequest
from . import prompt_registry
from .convert import convert_measures
from .schema import SchemaError, validate

_PROMPT_PATH = Path(__file__).parent / "prompts" / "system.md"
#: 读小节 prompt 的版本（注册表是唯一真相；落盘调用记录用它，V-08）。
PROMPT_VERSION = prompt_registry.version_for("system")
_MAX_REPAIR_CHARS = 500
_MAX_SCHEMA_ATTEMPTS = 2


def load_prompt(version: str = PROMPT_VERSION) -> str:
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
        lines.append(
            f"- 谱号：{hints['clef']}；低音谱号书写音高比发声音高高一个八度"
            "（pitch 报发声音高 = 书写音高 − 12）"
        )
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
    # 非 TAB 报警复读只追加报警本身（AD-01）：不带上一遍读出的任何音符或响应。
    for alarm in hints.get("alarmReread") or []:
        lines.append(
            f"- 盲读复读报警 {alarm['rule']}（第 {int(alarm['measure'])} 小节）："
            f"claimed={alarm['claimed']}，expected={alarm['expected']}"
        )
    return "\n".join(lines)



def concurrency_limit(cfg: Config, provider: VisionProvider) -> int:
    """并发上限 = min(配置值, 厂商 caps)：不许硬编码或绕过厂商限制（V-07、V-12）。"""
    caps = getattr(provider, "caps", None)
    caps_value = getattr(caps, "max_concurrency", None)
    limit = int(caps_value) if caps_value else int(cfg.provider.max_concurrency)
    return max(1, min(int(cfg.provider.max_concurrency), limit))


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
    usage_total: dict[str, int] = {}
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
            prompt_version=PROMPT_VERSION,
            schema_version=SCHEMA_VERSION,
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            return MeasureResult(
                callId=task.callId, reads=[], usage=usage_total or None, errorCode=exc.code
            )
        # 已付费的调用都要进账本：失败重试同样累加 usage（口径同 rhythm_review）。
        for key, value in (response.usage or {}).items():
            if isinstance(value, int):
                usage_total[key] = usage_total.get(key, 0) + value
        try:
            parsed = validate(response.content)
            reads = convert_measures(parsed, task, task.hints or {}, multirest=multirest)
        except SchemaError as exc:
            last_error = exc
            suffix = build_suffix(task, cfg) + " The previous reply failed validation: " + str(exc)[:_MAX_REPAIR_CHARS]
            continue
        return MeasureResult(
            callId=task.callId,
            reads=reads,
            usage=usage_total or None,
            errorCode=None,
        )
    return MeasureResult(
        callId=task.callId, reads=[], usage=usage_total or None,
        errorCode=ErrorCode.E_VLM_SCHEMA,
    )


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
    workers = max(1, min(concurrency_limit(cfg, provider), len(tasks)))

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
