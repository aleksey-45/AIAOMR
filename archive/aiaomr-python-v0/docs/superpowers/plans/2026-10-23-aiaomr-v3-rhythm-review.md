# 可疑五线谱节奏的 AI 盲复审（实验）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development (recommended) or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 对 NIGHT DANCER 第 1 页 7 个系统里"几何节奏与模型第一遍读数不一致"的 16 个可疑单小节，用一次**只看五线谱、只判节奏**的模型复审（把几何层读出的逐拍节奏作为参考给模型），在离线测量"复审能不能修对第一遍/参考的错"，并给出是否值得接线的 go/no-go 结论。

**Architecture:** L2 新增一个独立的节奏复审入口 `measure/rhythm_review.py`（新稳定前缀 prompt + 新 schema + `review_systems`），送出去的图是**抹掉 TAB 带的 staff-only 裁片**，提示词与 schema 都不含任何音高字段。L3 只提供两样输入：几何层 `read_system_rhythm` 的逐拍参考节奏、以及现有 `out/` 缓存的第一遍模型读数。工具 `tools/review/rhythm_review.py` 负责挑候选、抹白裁片、双臂（给参考/不给参考）调用、缓存、对照真值打分；**本计划不接 CLI、不写 IR、不发产品事件**。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pytest、Pillow；不引入新依赖，不引外部字体，不用 GPU。

**Spec:** `docs/spec-v3.md`（本计划新增 AD-06..AD-08、§3.2 三个数据结构、§4.2 一行 prompt、§5.2 一个常量；其余口径沿用 §2.4 读谱层、§3.4 AD-01..AD-05、§6.2 红线）。

## Global Constraints

- 真实模型调用只允许出现在 `measure/`（L2）；`score/`、`tools/` 不许自己发 HTTP（§2.0）。
- 不引入新依赖；不用 GPU；不引入 homr/oemer/Audiveris/litellm；不引 AGPL。
- Prompt 必须拆"稳定前缀 + 可变后缀"，前缀逐字节不变（V-11）；前缀文件里只允许 `{{promptVersion}}` 一个占位符。
- 模型回复一律严格 `json.loads` + pydantic 校验（G2/G3），禁止正则抠 JSON。
- 复审输出**只允许** `duration` / `dots` / `rest` / `unreadable`；出现 `pitch`/`string`/`fret`/`digit`/`notes`/音名 → schema 直接拒绝并走一次修复重问（最多 2 次尝试）。
- 盲读：复审请求**禁止**携带第一遍模型读数（AD-01）；几何参考节奏允许作为 claim/expected（骨架/几何事实本来就允许进提示词）。
- 不补、不猜：复审判不出就 `unreadable`，不许补休止/补拍。
- 本计划**不改 CLI 主流程、不写 IR、不发 `events.ndjson`、不更新 `docs/current-state.md`**；实验产物只落 `out/`（不入库）。
- 真实 API 调用（Task 6）必须先得到用户当次批准；硬预算 **¥0.08**、硬调用上限 **32 次**；超预算/超次数直接退出，不重试、不续跑。
- JSON 落盘一律先生成字符串再 `Path.write_text`（工具产物在 `out/`，不影响产品幂等规则）。
- 中文注释/中文文档；命名英文；提交用约定式前缀，一次提交只做一件事。

## Review Focus

1. **参考节奏本身就是错的**：几何层只在 p1 系统 1-5 标定过；系统 6-7 的参考在盒 16/20/21 上是错的。给模型参考后，它必须"发现参考与图不符时以图为准"，而不是照抄参考——否则复审没有价值。照抄参考的精确率基线是 13/16 = 0.8125，决策门 G1 要求 ≥0.875。
2. **五线谱有音符头但 TAB 没有数字**（六兆年 m27/32/42/69 这类连音后半/同音重复）：复审不能依赖"音数 == TAB 数字块数"，也不能因为没有 TAB 数字就少判一个音；staff-only 裁片 + 只交节奏的 schema 必须让这条路走通（物理上 TAB 墨迹已抹白，提示词/suffix 也不提 TAB/数字块/音数）。
3. **跨小节连音的第一拍**（ND m13 第 1 拍是 m12 的连音后半）：它仍然是一个有书写时值的音符头，复审必须按书写时值判，不能因为没有"新起音"就漏掉或改写。注意连音弧可能垂到谱表下方、被抹白裁掉——这不影响书写时值，属于可接受损失，但要写进报告说明。
4. **多小节休止盒**（ND 盒 1、盒 10）：里面没有可复审的节奏，不能被选成候选，也不能让模型把"休止条"读成一小节。
5. **模型返回带音高字段/旧 schema 习惯**：旧读谱 prompt 让模型习惯输出 `notes`、`string`、`fret`、`pitch`；新 schema 必须把这些当结构错误拒绝并修复重问，而不是"忽略多余字段"照收。

---

### Task 0: 规格补登（AD-06..AD-08、数据结构、prompt 行、常量、实验语料行）

**Files:**
- Modify: `docs/spec-v3.md`（§2.4、§2.6/§3.4、§3.2、§4.2、§5.2、§9.3）

**Interfaces:**
- Consumes: 现有 AD-01..AD-05（§3.4）、§2.4 读谱层、§3.2 中间结构、§4.2 prompt 模板、§5.2 常量表。
- Produces: 后续 Task 1-4 要引用的三条规则号、三个数据结构名、一个 prompt 文件路径、一个常量名。

- [ ] **Step 1: 在 §3.4 增加三条规则**

在 `AD-05` 行后追加（表格同列四格，写清楚"必须/禁止"）：

```markdown
| AD-06 | **节奏复审（实验，只审节奏）**：送出的裁片必须是 **staff-only**——把 TAB 带（末线下方 `_RHYTHM_REVIEW_TAB_MASK_PAD_DEG` 格起）整片抹白，谱号区与五线谱带保留；提示词与输出 schema **禁止**出现任何音高信息（`pitch`/`string`/`fret`/`digit`/`notes`/音名/调弦）；复审是盲读，**禁止**携带第一遍模型读数 |
| AD-07 | **几何参考节奏**：复审提示词可以且必须给出"几何层读出的逐拍节奏（参考）+ 拍号"；参考与五线谱不符时以图为准；参考错、复审改对是允许的，参考对、复审改错要记入误伤 |
| AD-08 | **实验阶段只报告不采纳**：复审结果一律不写 IR、不改 CLI、不发产品事件；"复审 vs 几何/第一遍读数"的差异只进 `out/review/rhythm-review-*.md`，是否接线由后续计划决定 |
```

- [ ] **Step 2: 在 §3.2 增加三个数据结构定义**

在 `MeasureRead`/`MeasureResult` 之后追加（照现有 pydantic 风格，字段不许出现音高）：

```markdown
`RhythmReviewBeat`：`duration: Duration`、`dots: int (0-2)`、`rest: bool`。
`RhythmReviewMeasure`：`index: int`、`beats: list[RhythmReviewBeat]`、`unreadable: bool = false`。
`RhythmReviewResult`：`callId: str`、`reviews: list[RhythmReviewMeasure]`、`usage: dict | null`、`errorCode: ErrorCode | null`。
```

并在 §1.6/§2.4 的 measure 层职责里补一句："节奏复审是独立实验入口，只消费 staff-only 裁片 + 几何参考节奏，不参与正式读谱。"

- [ ] **Step 3: 在 §4.2 prompt 表增加一行**

```markdown
| `measure/prompts/rhythm_review.md` | 稳定前缀：任务（只看五线谱/只判节奏）、输出 schema、禁止输出音高、参考节奏的用法；变量（小节号、拍号、参考节奏）在代码拼的 suffix 里；版本号 `rhythm-review-1` |
```

- [ ] **Step 4: 在 §5.2 增加一个常量**

```markdown
| 节奏复审裁片抹白 | TAB 带从"五线谱末线下方 0.50 格"起整片抹白；谱号区/五线谱带不得抹 | `measure/rhythm_review.py::_RHYTHM_REVIEW_TAB_MASK_PAD_DEG`（AD-06） |
```

- [ ] **Step 5: 在 §9.3 增加实验产物行**

```markdown
| `out/review/rhythm-review-*.md` | 节奏复审实验报告（双盲臂对照、候选表、成本）；不入库、不进语料门（AD-08） |
```

- [ ] **Step 6: 自查 + 提交**

Run: `grep -n "AD-06\|AD-07\|AD-08\|RhythmReview\|rhythm_review\|RHYTHM_REVIEW" docs/spec-v3.md`
Expected: 每一行都能对上；四个关键词都出现。

```bash
git add docs/spec-v3.md
git commit -m "docs(spec): 补登节奏复审实验规则 AD-06..AD-08 与接口"
```

---

### Task 1: L2 节奏复审 schema、prompt、请求与修复重问

**Files:**
- Create: `src/aiaomr/measure/prompts/rhythm_review.md`
- Create: `src/aiaomr/measure/rhythm_review.py`
- Modify: `src/aiaomr/kernel/contracts.py`（新增 `RhythmReviewBeat`/`RhythmReviewMeasure`/`RhythmReviewResult`）
- Test: `tests/measure/test_rhythm_review.py`

**Interfaces:**
- Consumes: `providers.base.VisionRequest`/`VisionProvider`/`ProviderError`、`kernel.config.Config`、`kernel.contracts.MeasureTask`/`Crop`、`kernel.ir.Duration`、`kernel.errors.ErrorCode`、`measure.read.max_tokens_for`、`measure.schema.SchemaError`。
- Produces:
  - `measure.rhythm_review.PROMPT_VERSION: str = "rhythm-review-1"`
  - `measure.rhythm_review.load_review_prompt(version: str = PROMPT_VERSION) -> str`
  - `measure.rhythm_review.build_review_suffix(hints: dict) -> str`（`hints` 里读 `measures: str`、`timeSignature: str`、`rhythmReference: str | None`）
  - `measure.rhythm_review.review_systems(tasks: list[MeasureTask], provider: VisionProvider, cfg: Config, emit=None) -> list[RhythmReviewResult]`
  - `kernel.contracts.RhythmReviewBeat`/`RhythmReviewMeasure`/`RhythmReviewResult`

- [ ] **Step 1: 写会失败的测试 `tests/measure/test_rhythm_review.py`**

至少 6 个测试（用现成 `tests/measure/test_read.py::FakeProvider` 的写法造 `FakeProvider`，`VisionResponse(content=json.dumps({...}), usage={"total_tokens": 10}, duration_ms=1)`）：

```python
def test_review_schema_accepts_rhythm_only():
    raw = json.dumps({"measures": [{"index": 6, "beats": [
        {"duration": "eighth", "dots": 1, "rest": False},
        {"duration": "eighth", "dots": 0, "rest": True},
    ]}]})
    response = validate_review(raw)
    assert response.measures[0].beats[0].duration == "eighth"


def test_review_schema_rejects_pitch_fields():
    raw = json.dumps({"measures": [{"index": 6, "beats": [
        {"duration": "quarter", "dots": 0, "rest": False, "notes": [{"fret": 3}]}
    ]}]})
    with pytest.raises(SchemaError):
        validate_review(raw)


def test_review_suffix_contains_reference_and_time_signature():
    suffix = build_review_suffix({
        "measures": "6",
        "timeSignature": "4/4",
        "rhythmReference": "eighth. 16th eighth eighth eighthr eighth eighthr eighth",
    })
    assert "4/4" in suffix
    assert "eighth. 16th eighth" in suffix
    assert "音高" in suffix and "不要输出" in suffix


def test_review_suffix_omits_reference_when_unavailable():
    suffix = build_review_suffix({"measures": "6", "timeSignature": "4/4",
                                  "rhythmReference": None})
    assert "机器读不出" in suffix


def test_review_systems_repairs_once_after_pitch_field():
    provider = FakeProvider([
        # 第一次：模型习惯性带 notes/fret → schema 拒绝
        {"measures": [{"index": 6, "beats": [
            {"duration": "quarter", "dots": 0, "rest": False,
             "notes": [{"fret": 3, "string": 2}]}]}]},
        # 第二次：只有节奏 → 通过
        {"measures": [{"index": 6, "beats": [
            {"duration": "quarter", "dots": 0, "rest": False}]}]},
    ])
    tasks = [_task(index=6, suffix_hints={...})]
    results = review_systems(tasks, provider, _cfg())
    assert len(results) == 1
    assert len(results[0].reviews) == 1
    assert provider.requests[1].prompt_suffix.count("failed validation") == 1
    assert "pitch" not in provider.requests[0].prompt_suffix.lower()


def test_review_systems_rejects_measure_index_mismatch():
    provider = FakeProvider([{"measures": [{"index": 7, "beats": []}]},
                             {"measures": [{"index": 7, "beats": []}]}])
    result = review_systems([_task(index=6)], provider, _cfg())[0]
    assert result.errorCode is not None  # 两次都对不上 → E_VLM_SCHEMA


def test_review_systems_refuses_crop_without_clef():
    task = _task(index=6)
    task = task.model_copy(update={"crop": task.crop.model_copy(update={"has_clef": False})})
    with pytest.raises(ValueError):
        review_systems([task], FakeProvider([]), _cfg())


def test_review_suffix_never_mentions_tab_or_note_counts():
    """五线谱有头/TAB 无数字的排版不能成为复审的依赖：suffix 不提 TAB/数字块/音数。"""
    suffix = build_review_suffix({"measures": "13", "timeSignature": "4/4",
                                  "rhythmReference": "quarterr eighthr eighth quarter eighth eighth"})
    assert "TAB" not in suffix
    assert "数字块" not in suffix
    assert "音数" not in suffix


def test_review_prompt_prefix_is_stable():
    prefix_a = load_review_prompt()
    prefix_b = load_review_prompt()
    assert prefix_a == prefix_b
    assert "{{" not in prefix_a
    assert "rhythm-review-1" in prefix_a
```

- [ ] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/measure/test_rhythm_review.py -q`
Expected: collection/import error（`aiaomr.measure.rhythm_review` 不存在）。

- [ ] **Step 3: 写 prompt 前缀 `src/aiaomr/measure/prompts/rhythm_review.md`**

固定开头（逐字节稳定，只留 `{{promptVersion}}`）：

```markdown
# Prompt: 五线谱节奏复审（rhythm-review）

版本：{{promptVersion}}。你是节奏校对员，不是音高识别员。

## 你会收到
一张**只有五线谱**的裁片（TAB 带已被抹白），一个拍号，和一段"机器从五线谱几何读出的节奏"作为参考。

## 你要做什么
只判断每一小节的节奏：逐拍的时值（whole/half/quarter/eighth/16th/32nd）、附点（0-2 个）、以及这一拍是不是休止。
参考节奏由图上的五线谱几何读出，可能有错：以图为准。参考对的地方保持，参考错的地方改对。

## 禁止
- 禁止输出任何音高信息：`pitch`、`string`、`fret`、`digit`、音名、调弦、TAB 数字，一律不许出现。
- 禁止输出 `notes` 字段；这个任务没有音高。
- 禁止因为"五线谱上有个音符头但 TAB 没有数字"而漏判：本任务不看 TAB。
- 禁止补休止、补拍、改拍号。判不出就整小节 `unreadable=true`。

## 输出
严格 JSON，不要任何解释文字：
{"measures":[{"index":<小节号>,"beats":[{"duration":"quarter","dots":0,"rest":false}],"unreadable":false}]}
每小节必须按请求里的小节号一一对应；`beats` 按时间顺序；非休止拍也要给（不要给 notes）。
```

- [ ] **Step 4: 实现 `src/aiaomr/measure/rhythm_review.py`**

签名与职责（照 `measure/read.py` 的结构，不重复 read 的业务逻辑）：

```python
_PROMPT_PATH = Path(__file__).parent / "prompts" / "rhythm_review.md"
PROMPT_VERSION = "rhythm-review-1"
_MAX_SCHEMA_ATTEMPTS = 2

def load_review_prompt(version: str = PROMPT_VERSION) -> str: ...

class ReviewBeat(_Model): duration: Duration; dots: int = 0; rest: bool = False
class ReviewMeasure(_Model): index: int; beats: list[ReviewBeat] = []; unreadable: bool = False
class ReviewResponse(_Model): measures: list[ReviewMeasure]

def validate_review(raw: str) -> ReviewResponse: ...  # 严格 json.loads；失败抛 SchemaError
def build_review_suffix(hints: dict) -> str: ...       # 小节号、拍号、参考节奏或"机器读不出"
def review_systems(tasks, provider, cfg, emit=None) -> list[RhythmReviewResult]: ...
```

要点：
- `ReviewBeat`/`ReviewMeasure`/`ReviewResponse` 的 pydantic 配置 `extra="forbid"`，所以 `notes`/`pitch` 等字段会触发 `SchemaError`；错误消息截断到 500 字返回模型（V-05b）。
- `build_review_suffix` 只输出三行左右：`请复核第 N 小节的节奏。`、`- 拍号：4/4`、`- 机器参考节奏（r=休止，.=附点；以图为准）：...`；并附一句"不要输出音高/弦号/品数/notes"。
- `review_systems` 复制 `read_systems` 的并发/emit/错误码结构，但用 `load_review_prompt()`、`build_review_suffix`、`validate_review`；`MeasureTask.crop.has_clef` 为假时抛 `ValueError`（RD-04 同样适用）。
- 把 `validate_review` 的 `ReviewMeasure` 转成 `kernel.contracts.RhythmReviewMeasure`（`usage`/`errorCode` 照 `MeasureResult` 填）。

- [ ] **Step 5: 跑测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/measure/test_rhythm_review.py -q`
Expected: 9 passed。

- [ ] **Step 6: 提交**

```bash
git add src/aiaomr/measure/prompts/rhythm_review.md src/aiaomr/measure/rhythm_review.py \
        src/aiaomr/kernel/contracts.py tests/measure/test_rhythm_review.py
git commit -m "feat(measure): 节奏复审 prompt/schema/请求（AD-06..AD-08）"
```

---

### Task 2: staff-only 裁片（TAB 带抹白）

**Files:**
- Modify: `src/aiaomr/measure/rhythm_review.py`（新增 `mask_tab_band`）
- Test: `tests/measure/test_rhythm_review.py`（追加测试）

**Interfaces:**
- Consumes: numpy 灰度数组、`System.staffLines`、裁片在原图中的 `box=(left, top, right, bottom)`。
- Produces: `mask_tab_band(image: np.ndarray, staff_lines: list[float], crop_box: tuple[float, float, float, float], pad_deg: float) -> np.ndarray`；返回同 shape 新数组，`row >= 末线 + pad` 的行全部置 255。

- [ ] **Step 1: 写会失败的测试**

```python
def test_mask_tab_band_blanks_everything_below_staff_plus_pad():
    image = np.full((200, 120), 255, np.uint8)
    image[40:44, 10:110] = 0      # 五线谱线（末线 44）
    image[70:160, 10:110] = 0     # TAB 带墨迹
    lines = [20.0, 32.0, 44.0]    # 末线 44
    masked = mask_tab_band(image, lines, (0.0, 0.0, 120.0, 200.0), pad_deg=0.5)
    # 末线下方 0.5*deg（deg 由行距推 = 12）= 44 + 6 = 50 → 50 行起全白
    assert masked[50:200, :].min() == 255
    assert np.array_equal(masked[:50], image[:50])   # 谱线与上方（含谱号）不动


def test_mask_tab_band_keeps_clef_area_untouched():
    image = np.full((200, 120), 255, np.uint8)
    image[10:40, 5:25] = 0        # 谱号字形（谱表内）
    masked = mask_tab_band(image, [20.0, 32.0, 44.0], (0.0, 0.0, 120.0, 200.0), 0.5)
    assert masked[10:40, 5:25].max() == 0
```

- [ ] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/measure/test_rhythm_review.py -q`
Expected: FAIL（`mask_tab_band` 未定义）。

- [ ] **Step 3: 实现 `mask_tab_band`**

`deg = (staff_lines[-1] - staff_lines[0]) / (len(staff_lines) - 1)`；`cut = int(floor(staff_lines[-1] + pad_deg*deg - crop_box[1]))`；`result[cut:] = 255`；`cut` 夹在 `[0, height]`。函数顶部加常量 `_RHYTHM_REVIEW_TAB_MASK_PAD_DEG = 0.50`（§5.2 已登记）。

- [ ] **Step 4: 跑测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/measure/test_rhythm_review.py -q`
Expected: 11 passed。

- [ ] **Step 5: 提交**

```bash
git add src/aiaomr/measure/rhythm_review.py tests/measure/test_rhythm_review.py
git commit -m "feat(measure): 节奏复审 staff-only 裁片抹白"
```

---

### Task 3: 工具纯逻辑（候选、参考格式、双臂评分、预算闸、dry-run）

**Files:**
- Create: `tools/review/rhythm_review.py`
- Test: `tests/tools/test_rhythm_review.py`

**Interfaces:**
- Consumes: `tools/review/check_glyphs.py::load_run`/`build_inputs`/`display_mapping`（用 importlib 加载，照 `tests/corpus/test_tab_machine.py` 的写法）、`score.staff.rhythm.read_system_rhythm`、`score.tab.read.read_tab_facts`（只为拿到裁片数组，机器读本身不参与评分）。
- Produces:
  - `ARRMS = ("with-reference", "without-reference")`
  - `Candidate`（frozen dataclass）：`bar: int`、`call_id: str`、`reference: tuple[tuple[str, int, bool], ...]`、`model_seq: tuple[...]`、`truth_seq: tuple[...]`、`image: np.ndarray`（原裁片灰度）、`staff_lines: list[float]`、`crop_box: tuple[float, float, float, float]`、`deg: float`、`has_clef: bool`、`time_signature: str`。
  - `candidates_from_run(run, geometry, mapping, truth) -> list[Candidate]`：只收"单小节 + 有第一遍读数 + 参考非空"的盒；参考/第一遍序列不同的进候选。
  - `format_reference(beats: list[tuple[str, int, bool]]) -> str`（`r` 后缀=休止，`.`=附点）
  - `candidate_bars(rows: list[dict]) -> list[int]`：输入行含 `multiRest`、`modelSeq`、`geomSeq`、`geomStatus`、`geomSumMatches`；输出不重复、升序的候选盒号（跳过多小节休止、跳过参考为空）。
  - `score_arm(records: list[dict], truth: dict[int, list], reference: dict[int, tuple | None]) -> dict`：`{"exact": int, "determined": int, "unreadable": int, "echos": int, "corrected": int, "broken": int, "exactRate": float, "echoRate": float}`；`corrected` = 复审==真值且参考!=真值；`broken` = 参考==真值且复审!=真值。
  - `estimate_cost(calls: int, per_call_yuan: float = 0.0015) -> float`
  - `_budget_guard(calls: int, max_calls: int, budget_yuan: float) -> None`（超限 `raise SystemExit(2)` 并打印中文原因）

- [ ] **Step 1: 写会失败的测试**

```python
def test_format_reference_keeps_rest_and_dots():
    assert format_reference([("eighth", 1, False), ("quarter", 0, True)]) == "eighth. quarterr"


def test_candidate_bars_skips_multi_rest_and_ignores_geometry_ok():
    rows = [
        {"bar": 1, "multiRest": True, "modelSeq": [], "geomSeq": [], "geomStatus": "unknown",
         "geomSumMatches": False},
        {"bar": 6, "multiRest": False, "modelSeq": [("eighth", 0, False)],
         "geomSeq": [("eighth", 1, False)], "geomStatus": "ok", "geomSumMatches": True},
        {"bar": 9, "multiRest": False, "modelSeq": [("quarter", 0, False)],
         "geomSeq": [("quarter", 0, False)], "geomStatus": "ok", "geomSumMatches": True},
    ]
    assert candidate_bars(rows) == [6]


def test_score_arm_counts_corrections_and_breakage():
    truth = {6: [("eighth", 1, False), ("16th", 0, False)]}
    reference = {6: ("eighth", 0, False)}
    records = [
        {"bar": 6, "arm": "with-reference", "review": [("eighth", 1, False), ("16th", 0, False)],
         "reference": reference[6], "unreadable": False},
        {"bar": 6, "arm": "without-reference", "review": [("eighth", 0, False)],
         "reference": reference[6], "unreadable": False},
    ]
    with_ref = score_arm([record for record in records if record["arm"] == "with-reference"], truth,
                         reference)
    assert with_ref["exact"] == 1 and with_ref["corrected"] == 1


def test_budget_guard_stops_before_any_call():
    with pytest.raises(SystemExit):
        _budget_guard(calls=33, max_calls=32, budget_yuan=0.08)


def test_reference_keeps_tied_continuation_beat():
    """m13 第 1 拍是 m12 的连音后半：它仍是一个书写时值的音符头，参考里不能少一拍。"""
    reference = format_reference([("quarter", 0, False)] * 4)
    assert reference == "quarter quarter quarter quarter"
    assert len(reference.split()) == 4    # 连音后半没有被丢掉
```

- [ ] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/tools/test_rhythm_review.py -q`
Expected: FAIL（模块不存在）。

- [ ] **Step 3: 实现纯逻辑 + dry-run CLI**

`python tools/review/rhythm_review.py --run out/nd-rerun-v2 --truth out/tmp/nd_truth_rerun.json --dry-run`
输出：候选数、每臂调用数、预计成本、两条臂的候选清单（盒号），退出码 0；**没有任何模型调用**（dry-run 分支在 provider 之前 return）。
预算闸：`--max-calls 32 --budget-yuan 0.08`；`calls = candidates * len(arms)`（缓存命中不计）。

- [ ] **Step 4: 跑测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/tools/test_rhythm_review.py -q`
Expected: 5 passed。

- [ ] **Step 5: 提交**

```bash
git add tools/review/rhythm_review.py tests/tools/test_rhythm_review.py
git commit -m "feat(tools): 节奏复审候选/参考/双臂评分/预算闸（dry-run）"
```

---

### Task 4: 工具真实调用路径（抹白裁片 + 缓存 + 报告）

**Files:**
- Modify: `tools/review/rhythm_review.py`
- Test: `tests/tools/test_rhythm_review.py`（追加）

**Interfaces:**
- Consumes: Task 1 的 `review_systems`、Task 2 的 `mask_tab_band`、Task 3 的 `Candidate`/`candidates_from_run`、`providers.registry.get_provider`、`tools/review/check_glyphs.py` 的 `load_run`/`build_inputs`。
- Produces: `run_arm(candidates: list[Candidate], provider: VisionProvider, out: Path, arm: str, force: bool = False) -> dict`（返回该臂的 `calls/cached/rejected/records`）；每臂 `out/rhythm-review/raw/<arm>/<callId>.json`（含 `promptVersion`、`content`、`usage`、`suffixSha256`）；报告写 `out/review/rhythm-review-<UTC时间>.json` 与同名 `.md`。

- [ ] **Step 1: 写会失败的测试（FakeProvider 注入，不调网络）**

```python
def test_run_arm_uses_masked_crop_and_caches_raw(tmp_path, monkeypatch):
    # 用 monkeypatch 把 get_provider 换成返回 FakeProvider 的桩；给一条候选记录
    ...
    report = run_arm(candidates=[candidate], provider=fake, out=tmp_path, arm="with-reference")
    assert report["calls"] == 1
    assert (tmp_path / "raw" / "with-reference" / f"{candidate.callId}.json").exists()
    assert fake.requests[0].prompt_suffix.count("参考节奏") == 1


def test_run_arm_reuses_cache_without_second_call(tmp_path):
    ...  # 第一次跑完后再跑：calls==0，结果从缓存读
```

- [ ] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/tools/test_rhythm_review.py -q`
Expected: FAIL。

- [ ] **Step 3: 实现调用路径**

- 对每个候选：用 check_glyphs 的 `tasks/systems/images` 找到原任务裁片数组 → `mask_tab_band` → 写 `out/rhythm-review/crops/<arm>/<callId>.png` → 构造 `MeasureTask(crop=Crop(path=…, box=原 box, kind="reread", px=int(w*h), deg=…, has_clef=原 has_clef), hints={"measures": str(bar), "timeSignature": time_signature, "rhythmReference": ...}, callId=f"{arm}-{bar}")`。
- 调 `review_systems([task], provider, cfg)`；**先写 raw JSON 再解析**；解析失败记 `schemaError` 不抛。
- `--provider stub --replay-dir <dir>` 与 `--provider deepseek_flash --api-key $env:DEEPSEEK_API_KEY` 两种入口；真实 provider 以 `record_dir=out/rhythm-review/record` 记录原始请求/响应（工具产物）。
- 报告指标：每臂 `exact/exactRate/echoRate/corrected/broken/unreadable/schemaReject`，逐候选表（盒号、参考、复审、真值、第一遍模型、是否改对/改错/照抄）。
- 支持 `--report-only`：不调模型，只从 `out/rhythm-review/raw/**` 缓存重建报告（Task 6 Step 4 用）。
- 命令行兼容：`--arm with-reference|without-reference|both`（默认 both）；`--provider stub --replay-dir` 与 `--provider deepseek_flash [--api-key]`。

- [ ] **Step 4: 跑测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/tools/test_rhythm_review.py -q`
Expected: 7 passed。

- [ ] **Step 5: 提交**

```bash
git add tools/review/rhythm_review.py tests/tools/test_rhythm_review.py
git commit -m "feat(tools): 节奏复审调用路径/缓存/双盲臂报告"
```

---

### Task 5: 离线自检（不花钱）

**Files:**
- 无新文件（只跑命令与记录）。

- [ ] **Step 1: dry-run 候选与预算**

Run:
```bash
.venv/Scripts/python.exe tools/review/rhythm_review.py \
  --run out/nd-rerun-v2 --truth out/tmp/nd_truth_rerun.json --dry-run
```
Expected: 候选 16 个、两臂共 32 次调用、预计 ≤ ¥0.05、退出码 0。

- [ ] **Step 2: 全量测试**

Run: `.venv/Scripts/python.exe -m pytest -q`
Expected: 全绿（至少 613 passed / 4 skipped / 1 xfailed 的基线之上）。

- [ ] **Step 3: 记录到回答**

把 dry-run 输出、候选盒号、预计成本写进回答，**不要**在此任务里调用真实模型。

---

### Task 6: 真实 API 实验（需用户当次批准；预算是硬上限）

**Files:**
- 产物（不入库）：`out/rhythm-review/raw/**`、`out/review/rhythm-review-<时间>.json`、`out/review/rhythm-review-<时间>.md`

- [ ] **Step 1: 向用户确认预算与范围**

明确说："16 个候选 × 2 臂 = 32 次调用，按历史单价约 ¥0.05（硬上限 ¥0.08）；只跑 NIGHT DANCER 第 1 页，不改产品代码。" 得到"可以"才继续；否则停在这里并报告。

- [ ] **Step 2: 先跑 `with-reference` 臂（16 次）**

Run:
```bash
.venv/Scripts/python.exe tools/review/rhythm_review.py \
  --run out/nd-rerun-v2 --truth out/tmp/nd_truth_rerun.json \
  --arm with-reference --provider deepseek_flash --max-calls 16 --budget-yuan 0.04
```
Expected: 16 次调用内完成；raw JSON 全部落盘；报告里有 exact/echo/corrected/broken。

- [ ] **Step 3: 再跑 `without-reference` 臂（16 次）**

同命令 `--arm without-reference --max-calls 16 --budget-yuan 0.04`。
如果 Step 2 的实际花费已接近 ¥0.08 或出现预算拒绝，停止，不再跑第二臂，并在回答里说明。

- [ ] **Step 4: 跑出决策报告**

Run:
```bash
.venv/Scripts/python.exe tools/review/rhythm_review.py --report-only \
  --json-out out/review/rhythm-review.json
```
Expected: 生成 md/json，包含两条臂的精确率、照抄率、改对/改错数、`unreadable`、schema 拒绝数、按盒明细。

- [ ] **Step 5: 不提交任何代码（本任务只产生 out/ 产物）**

---

### Task 7: go/no-go 决策记录

**Files:**
- 产物：`out/review/rhythm-review-decision.md`（不入库）

**Interfaces:**
- Consumes: Task 6 的两份报告与真值。
- Produces: 一页决策记录，给下一份计划用。

- [ ] **Step 1: 按门逐条打分**

```markdown
| 门 | 阈值 | with-reference 实测 | 结论 |
|---|---|---|---|
| G1 精确率 | ≥ 0.875（≥14/16；照抄参考的基线是 13/16 = 0.8125） | | |
| G2 参考臂不差于无参考臂 | exact(with) ≥ exact(without) | | |
| G3 参考错时能改对 | 16/20/21 里 ≥1 个改对 | | |
| G4 unreadable+schema 拒绝 | ≤ 2/16 | | |
| G5 预算 | 调用 ≤32、花费 ≤¥0.08 | | |
| G6 输出零音高 | schema 拒绝全部带音高字段的回复 | | |
```

- [ ] **Step 2: 写结论**

三种之一：
1. **go**：G1-G6 全过 → 建议下一份计划"把复审接进 A1 报警出口"，并写明候选来源（几何 vs 第一遍读数不一致）、采纳规则（复审与几何一致才采纳；不一致进终裁）、预算/事件清单。
2. **有条件 go**：G2/G3 过但 G1/G4 差一点 → 下一份计划先扩 p1 系统 6-7 的几何标定/换提示词，再接线。
3. **no-go**：G2 或 G3 不过（模型照抄参考或改不动参考错）→ 记录"给参考会锚定"，下一份计划改成"不给参考的盲复审"或改做 A1 报警驱动。

- [ ] **Step 3: 在回答里贴出这张表与结论；不要改 `docs/current-state.md`**（实验未接线，等下一份计划）。

---

## 验收口径（本计划完成时）

- `pytest -q` 全绿（基线 613 passed / 4 skipped / 1 xfailed 之上）。
- dry-run：候选 16 个、两臂 32 次、预计成本 ≤ ¥0.05。
- （Task 6 获批并执行时）报告里两臂的 exact/echo/corrected/broken/unreadable 齐全，预算不超 ¥0.08。
- 没有任何产品代码路径被接线：CLI 行为、`events.ndjson`、IR、`docs/current-state.md` 均未变。

## 不做的事（Non-goals）

- 不接 CLI/A1 报警出口，不写 IR，不发产品事件，不改 `docs/current-state.md`。
- 不扩语料、不改定位层、不重跑 Клетка/老人与海（那两个旧 run 与真值小节数对不上，另案处理）。
- 不做提示词 A/B 的多轮调参；本计划只测两种臂（给参考/不给参考）各一轮。
- 不处理多小节休止盒、不处理非 4/4 拍号（p1 只有 4/4；拍号进 suffix 与报告，但不做新语料）。
