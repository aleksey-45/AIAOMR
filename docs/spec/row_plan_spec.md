# 行计划与乐器元数据规范（row plan / instrument spec）

> 状态：v0.1（2026-12-23，T10/T11）。对应 plan
> [20261222_multistaff_clef_acc_plan.md](../archive/plan/20261222_multistaff_clef_acc_plan.md) §3.1–3.2。
> 公共类型在 `include/aiaomr/common/instrument.hpp` 与 `include/aiaomr/common/row_spec.hpp`；
> recognition profile JSON 契约见 [recognition_spec.md](recognition_spec.md) 与
> [profile.schema.json](../../schemas/recognition/profile.schema.json)。

## 1. 公共类型

```cpp
enum class Instrument {
    kUnknown, kBass, kGuitar, kVocal, kKeys, kPiano, kTrombone, kTrumpet,
    kSopranoSax, kAltoSax, kTenorSax, kBaritoneSax, kSax, kDrums, kOther,
};
enum class RowDisposition { kKeep, kDrop };
using TrackId = std::string;
inline constexpr std::size_t kMaxRowsPerSystem = 16;

struct RowSpec {
    RowKind kind{RowKind::kStaff};        // staff|tab|number；不新增 kind
    Instrument instrument{Instrument::kUnknown};
    std::optional<TrackId> track;         // 显式 @track；空=默认分轨
    RowDisposition disposition{RowDisposition::kKeep}; // ~ = kDrop
    bool target{false};                   // 仅显式 `*`
    std::optional<int> transpose_semitones; // 显式移调覆盖（other/sax/未知变体必须给）
};
struct SystemBinding { int page{0}; int system{0}; }; // 1 起
struct SystemRowPattern { std::vector<RowSpec> rows; std::optional<SystemBinding> binding; };
struct RowPlan { std::vector<SystemRowPattern> patterns; };
```

- `RowKind` 仍是 `staff/tab/number`，在 `common/api.hpp`；布局/目标不靠新 kind 表达。
- `RowDisposition`：`kDrop` 行（`~`）参与布局/匹配/归属/切割，切完后才丢弃，不进
  measure/track/writers；`kKeep` 保留。
- `target` 由显式 `*` 或 flat rows 简写自动设置（§4），每 pattern 最多一个且必须是 kept staff 行；
  完整语法未给 `*` 时默认目标由下游按结构判定（有 TAB：TAB 上方最近 kept staff 且必须 bass；
  无 TAB：唯一 kept bass staff 或 `*`；否则报错）。
- `SystemBinding` 只由 CLI `@p.s:` 产生；recognition 给出的 per-system patterns 不带 binding，
  由 purify 按行数 + kind 序列 + 块类型证据匹配（T13；多个不同规格同时命中 → 歧义报错）。
- `kMaxRowsPerSystem = 16`：新 CLI grammar / RowPlan / manifest 上限。旧 flat `rows` 字段
  （recognition 旧响应与旧 profile 兼容投影）仍按 `recognition` 内部 `kMaxRows = 8` 解析；
  `--rows` flat rows 简写映射为单个未绑定 pattern（§4），完整语法与简写均允许最多 16 行。

## 2. 移调表（写谱 → 实音）

`sounding_midi = written_midi + transpose_semitones`：

| instrument | transpose |
|---|---:|
| bass, guitar | −12 |
| vocal, keys, piano, trombone | 0 |
| trumpet, soprano_sax | −2 |
| alto_sax | −9 |
| tenor_sax | −14 |
| baritone_sax | −21 |
| sax, other, unknown, drums | 无隐式值（`default_transpose_semitones` 返回 nullopt） |

- `resolve_transpose_semitones(instrument, explicit)`：显式覆盖优先，否则查表；返回 nullopt
  表示必须由调用方给显式量，**不默认 0**。
- `sax` 是泛称：无子类型/显式量不可作可写轨；`other` 必须有显式量；`drums` 无音高只能 `~`；
  `unknown` 不可作为可写轨最终状态（显式 `*` 目标行省略 instrument 时按默认 bass 处理）。
- `clef_transpose`（谱号/八度显示参数）与乐器 `transpose_semitones` 是分开的两个量；GP7 写层按 `Track/Transpose` 与逐 staff `Clef` 写出。

## 3. 默认分轨（`resolve_track_layout`）

`common::resolve_track_layout(pattern)` 返回 `TrackLayout{tracks[]}`：Track 按首次出现自上而下；
`row_indices` 是 pattern.rows 下标，其在 vector 中的位置即 staff 0/1…；instrument/transpose 已解析。

1. `kDrop`、`kTab`、`kNumber` 不参与分轨（number 仅为号行标记；TAB 归属由目标/后续任务处理）。
2. 显式 `@track`：同 id 的行归同一轨，顺序构成 staff 0/1…；同 id 出现冲突
   instrument/transposition → 报错。
3. 无显式 `@track`：每个可解析乐器一轨，id = instrument 名；仅 `keys`/`piano` 的**相邻两行**
   同乐器可合为一轨（staff 0/1）。
4. 同乐器隐式出现多行（非 keys/piano 相邻对，或非相邻、超过两行），或同乐器同时出现显式
   `@track` 与隐式行 → 歧义报错，必须显式 TrackId；不自动合并。
5. 隐式默认 id 与显式 track id 冲突 → 报错；`all`/`target` 为 `--write-tracks` 保留字，不可作
   `@track`。
6. kept staff 的 `unknown`、`drums`，或 `sax`/`other` 无显式移调 → 报错；`*` 且省略 instrument 的
   行按默认 bass 解析。隐式（无 `*`）目标行需调用方先补默认 bass。

## 4. CLI `--rows` 语法（T11）

完整语法：

```text
plan    := pattern (';' pattern)*
pattern := ['@' page '.' system ':'] row (',' row)*
row     := ['~'] kind [':' instrument] ['@' track] ['*']
```

- `kind ∈ staff|tab|number`；`instrument ∈ common::Instrument` 名（如 `bass`、`vocal`、
  `alto_sax`、`tenor_sax`、`trombone`、`keys`）；`track` 为可打印 ASCII（不含空格与 `, ; : @ *`）。
- 顺序固定：`~` → kind → `:instrument` → `@track` → `*`；其他顺序/多余字符报错。
- `@page.system:`（1 起，正整数）绑定页/页内 system；同一计划重复绑定 → 报错。
- 每 pattern 1..16 行；空 pattern、空行 token、空/非法 instrument/track、未知 kind 均报错。
- kept 行：`sax`、`other`（CLI 无 transpose 语法）→ 报错；`drums` → 报错（必须 `~`）；
  显式 `:unknown` → 报错（省略 `:instrument` 仍合法）。`~` 丢弃行可带任何 instrument。
- `*` 只能在该 pattern 的 kept staff 行，最多一个；放在 `~`/`tab`/`number` 报错。
- 完整语法不自动给 target：未给 `*` 的 kept staff 省略 `:instrument` 仍为 unknown，默认目标
  由下游按结构判定（§1）。`staff:bass,tab` 与 `staff,tab` 不同：后者走 flat rows 简写（§4.1）。
- 空白：结构符 `,` `;` `:` `@` `*` 两侧允许 ASCII 空白（如 `staff , tab`、`staff : bass, tab`、
  `staff : bass @ lead *`、`@ 1.2 : tab`、`staff, tab; @1.2: tab`），段/token 两端空白忽略。
  `track` 内部仍禁止空白；`~` 与 kind 之间不得空白；kind/instrument/page.system 内部不得空白。
- 错误统一为参数错误（退出码 3，JSON 模式 `run.failed.code=E_BAD_ARGUMENTS`），消息以
  `invalid --rows:` 开头。

### 4.1 flat rows 简写

整串 `--rows` 值（trim 后）仅由 `,` 分隔的 `staff|tab|number` token 组成（无 `~`/`;`/`:`/`@`/`*`）
时，视为 flat rows 简写：等价**单个未绑定 pattern**。必须恰好一个 `staff`；该行是目标
（`target=true`）、`instrument=bass`；其余 token 保持原顺序：

| 简写 token | 归一化 RowSpec |
|---|---|
| `staff` | kind=staff，instrument=bass，target=true，disposition=keep，无 `@track` |
| `tab` | kind=tab，instrument=unknown，target=false，disposition=keep，无 `@track`；下游归 target 轨 |
| `number` | kind=number，instrument=unknown，target=false，disposition=keep，无 `@track`（号行标记） |

- `staff,tab` 等价 `staff:bass*,tab`；`staff,number` 等价 `staff:bass*,number`。
- 简写必须能确定唯一目标：`staff` 数为 0（`tab`、`number`、`tab,number`）或大于 1
  （`staff,staff`、`staff,staff,tab`）一律报错，并提示改用完整语法（多 staff 需显式
  `:instrument`/`@track`/`*`）。
- 简写仍受每 pattern 1..16 行限制；`tab`/`number` 无额外限制（仍受 16 行总上限约束；结构合法性由下游按系统判定）。
  简写保持 token 顺序；TAB 须位于目标 staff 之下（skeleton 目标判定）。
- 含任何其它结构符或未知 token 时走完整语法：`staff:bass,tab`、`staff : bass, tab`、
  `staff, tab; @1.2: tab` 均为完整语法，不自动给 target。

示例：

```text
--rows "staff,tab"                      # 简写，等价 staff:bass*,tab
--rows " staff , tab "                 # 简写；结构符两侧空白
--rows "staff:bass,tab"                # 完整语法；不自动 target
--rows "staff : bass @ lead * , tab"   # 完整语法；结构符两侧空白
--rows "staff, tab; @1.2: tab"         # 完整语法；第一段 staff 省略 instrument=unknown
--rows "staff:bass,tab;staff:vocal,staff:bass,tab"
--rows "staff:bass,tab;~staff:vocal,staff:bass,tab"
--rows "~staff:vocal,~staff:trumpet,~staff:alto_sax,~staff:trombone,~staff:keys,~staff:keys,~staff:piano,~staff:piano,~staff:guitar,staff:bass,~staff:drums"
--rows "@2.1:staff:bass,tab;@2.2:staff:vocal,staff:bass,tab"
```

`--rows` 给出时 recognition **不再采用**行检测结果：有效计划就是 CLI 计划，不合并/不补齐/不覆盖。

## 5. 有效计划与 recognition 观察缓存

- `ImageProfile.row_plan` 是有效 RowPlan；`ImageProfile.rows` 保留为旧 flat 兼容投影
  （= 首个 pattern 的 kind 列表，含 kDrop；无 pattern 时为空）。`validate_profile` 强制
  `rows == legacy_rows(row_plan)`。
- `ImageProfile` JSON / 缓存 JSON `schema_version` 为 `"3"`：含 `rows` 与 `row_plan`；
  v1/v2 一律拒绝/缓存 miss，不做就地升级。
- AI 响应：新 `systems: [["staff","tab"], ...]`（per-system rows，每个 system 1..16 行）；
  旧 `rows: ["staff","tab"]` 仍接受并映射为单个未绑定 pattern。两者并存时优先非空 `systems`。
- `RecognizeOptions.row_plan_hint`：CLI 有效计划；public `recognize` 在观察完成后无条件覆盖
  `row_plan`/`rows`。旧 `rows_hint` 仅保留「观察为空时填」语义。
- 缓存只存原始 AI 观察（在 `recognize_with_transport` 内、施加 hint 之前）；CLI 计划永不写入
  缓存；缓存键不包含 `row_plan_hint`/`rows_hint`。缓存命中后仍先取观察、再施加 CLI 计划，
  缓存里的 AI rows 不能覆盖 CLI。
- 有 `--rows` + `--class`：class_hint 直接跳过 AI（不联网、不读 prompt），有效计划 = CLI 计划。
- 有 `--rows` + 无 `--class`：仍可调 AI 做 P/V/S 分类，但 AI 行只作为观察/缓存，绝不进入有效计划。

## 6. `--write-tracks`（T11 解析）

```text
--write-tracks target | all | <TrackId>[,<TrackId>...]   （默认 target）
```

- `target`：只写目标轨（默认，旧 target-only 产物不变）。
- `all`：写全部轨（含 target）。
- 显式 ids：按给出顺序精确选择；**不自动补 target**，不静默漏写；重复/空/非法/保留字 id 报错。
- T11 负责解析（`RunOptions.write_tracks`）与参数错误（退出码 3）；**T19B 已接线**：
  写阶段把选择映射到 `writers::WriteOptions.tracks`（`target`→空=旧默认目标单轨路径；
  `all`→装配后 `document.tracks` 全部 id，文档顺序；显式 ids→按给出顺序、未知 id 报
  `E_WRITE` 不落盘）。非 `target` 选择写前调用 `measure::read_measure_rows` 读取逐 kept
  staff 行并传入 `assemble_layout`；`--write-tracks target` 不读 T17 行且字节与默认一致。
  细节见 `gp7_format_notes.md` §1–§3 与 `write_stage.hpp` 的 `resolve_write_tracks`。
  `--musicxml` 复用同一轨选择（`write_musicxml` 的 `WriteOptions.tracks` 同语义）。
- manifest schema 预留可选 `write_tracks` 字符串与 CLI 同值；当前 CLI/事件/manifest
  写出**尚未**实际写入该字段（仅 schema/文档预留，T31 记录为缺口；写轨选择可经 CLI
  `run.started` 参数与写结果核对）。
- 仅整串恰为 `target`/`all` 时为关键字；`all`/`target` 不能作为 `@track` id。

## 7. 测试与验证

- `aiaomr_recognition_tests`：instrument 名称/移调表、RowPlan JSON roundtrip、validation（16 行/
  target/binding）、默认分轨成功与歧义、`systems` 解析与 16/17 行、v2 缓存 miss、CLI hint 覆盖
  stub AI、class_hint+CLI 跳过 AI、缓存观察不被 CLI 污染/缓存键不变、旧 rows 兼容。
- CLI：`--rows` flat rows 简写（目标 bass/tab/number、16 行、多 staff/无 staff 拒绝并提示完整
  语法）/完整语法 token/`~`/`:instrument`/`@track`/`*`/绑定/结构符两侧空白/非法输入；`run_cli`
  端到端（stub AI 被 CLI 覆盖、无 `--rows` 用 per-system 观察、flat rows `staff,tab,number`、
  `--write-tracks` 合法/非法、退出码 3）。
- 未验证项：T11 不验证目标 clef 几何（T15 已实现并基测）；多 staff 实际 purify/skeleton/
  measure 读取与写出由 T12–T19B 验收（Hello 目标/多轨 e2e 已跑；p7/p8 原件缺、p12/parade
  多 staff 完整阅读未验）；显式 transpose 目前只有 RowSpec/API，CLI 语法不提供。
