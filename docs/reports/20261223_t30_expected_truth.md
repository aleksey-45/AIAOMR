# T30 expected/truth 与 key/clef changes 全量校验（2026-12-23）

状态：**expected 旧全局 meta 已迁到 per-track/staff（`meta.tracks`）；key_changes 清理为纯
change；`validate_expected` 已用 `core/signature_meta` 全量核 key changes/shared time
（clef changes 结构校验，truth 当前无 clef changes 可对账）；pytest 104 passed；
`make_expected.py --check` skeleton=16 / measure=16 / failed=0。** 本轮不改 C++、不改
`assessment/**/images` 或 `truth/**` 原始数据，不 build。

## 1. 改动

### 1.1 expected/skeleton.json 迁移（16 个单元）

- `meta` 从旧全局
  `{clef,key,time_signatures,clef_changes,key_changes,string_count}` 迁为
  `{time_signatures,tracks,string_count}`：
  - `tracks=[{track, staves:[{staff, clef, key, clef_changes, key_changes}]}]`（T23 dump 同形）；
  - 当前 16 个单元均为单轨单 staff：`plan_b` 为 `track="guitar"`（manifest instrument=guitar），
    其余 15 个为 `track="bass"`；`staff=0`；
  - `time_signatures` 保持顶层 shared（不按轨各存）；
  - 旧全局 `clef/key/clef_changes/key_changes` 字段删除，避免双源真值；T03 的 legacy
    expected fallback 仍保留给未迁移文件。
- `key_changes` 清理为纯 change（`measure=1` 且等于初始 key 的条目是初始声明，不是 change）：
  - `go_go_maniac`：9 → 8（删 m1 `fifths=-4`；保留 m33/69/92/129/178/180/191/218）；
  - aitsura/black_shout/doukoukai/eternal_flame/moujiki/parade/plan_b/seiza/tenkyuu/
    yuushinron/tenshi：1 → 0（仅 m1 首调）；
  - kletka/night_dancer/old_man_and_sea/hanabi：原本已为 0；`clef_changes` 原本全为 0。
- 每个单元 `expected/manifest.json` 的 `files["skeleton.json"]` sha256 按新内容刷新；
  `expected_version`/`frozen_at` 未改（`tools/assessment/make_expected.py`
  `--freeze-measure` 仍硬编码 `expected_version=1`，工具不在本轮写域；若 lead 要统一
  升版需同步工具与所有 expected，见 §5）。
- `expected/measure.json` 未改。

### 1.2 `validate_expected`（core/expected.py + core/signature_meta.py）

新增 `signature_meta.validate_expected_signature_meta(...)`，`validate_expected` 在
truth/pages/systems/multi_rests 对账后调用它（传 truth key_changes/time_signatures/
track_count；`truth_tracks_available=1`，truth loader 当前只读 track 0）：

- **形状**：`meta.tracks` 非空 list；`track` 非空字符串且不重复；`staves` 非空；
  `staff` 非负整数且 `(track, staff)` 不重复；staff 必含
  `clef/key/clef_changes/key_changes` 字段。也校验扁平 `meta.staves` 同类形状。
  旧全局 legacy meta 仍兼容读取（不强制 tracks），但字段语义同样校验。
- **key**：
  - 初始 `key.fifths` 必须等于 truth 首调（m1）；expected key 为 `unknown`/缺失而 truth
    已知时 fail（unknown 不得当 0 或通过）；
  - `key_changes` 全量对账 truth（truth 首条初始声明先归一化去掉）：缺失/多余按
    `(measure,fifths)` 多重集报错；顺序必须按 measure 升序；同 measure 重复、与生效值
    相同的冗余、m1 与初值冲突、非对象条目、`fifths` 缺失（`unknown` 变化值）均报错；
  - expected `key_changes` 必须是纯 change：measure=1 初始声明、courtesy 记录都报错；
  - `major`：expected 携带的 `key.major` 或 change 条目 `major` 若存在必须与 truth 一致
    （`moujiki_natsu` truth major=false 被保留）；缺省允许。major 只冻结 truth，
    不参与 T03 准确率，生产端恒 true 的 limitation 不变；
  - 缺 `key` 字段（legacy）或 `key_changes` 字段（per-track）都报错，不静默跳过。
- **clef**：有效 clef 仅允许 `bass/treble/unknown`；`clef_changes` 必须是纯 change：
  measure=1 初始声明、courtesy、非对象条目、非法 measure/乱序、同 measure 重复、与生效值
  相同的冗余、m1 与初值冲突都报错；change 值只允许 `bass/treble`（`unknown`/`alto` 报错）。
  **truth.py/GP5 当前不提供逐小节 clef_changes（track 无 per-measure clef 变化字段），
  所以 expected clef_changes 只做结构/语义校验，不与 truth 对账；这是显式缺口，不是静默
  通过。** 当前 16 个 expected 的 `clef_changes` 均为 `[]`，初始 clef 为 bass×15 +
  plan_b treble；T20/T23 若引入 treble/clef 变化需同时补 truth 或明确 expected 冻结来源。
- **time**：顶层 shared `time_signatures` 必须是 list；全量条目（含首值）与 truth 比较，
  缺失/多余/顺序/重复/冗余/courtesy/非法均报错；不再只比第一条或只在 `truth_scope=full`
  时比长度。当前 16 个 expected 全量等于 truth（`seiza` 108→2/4、109→4/4；`plan_b`
  1/4→4/4）。
- **per-track truth 缺口显式**：expected scope 数 > `truth_tracks_available=1` 时直接报错
  （如 `expected meta 有 2 个 track/staff scope，但 truth 仅 1 轨（truth.py 当前只读
  track 0）；多轨 truth 对齐缺口显式，暂不对账 key/clef changes`）；truth GP5 实际多轨时
  消息带 `GP5 共 N 轨，loader 只读 track 0`。多 scope 只做结构校验，不把单轨 truth 套到
  每个 scope。当前 16 个 expected 均 1 scope，通过。

### 1.3 truth / 报告接口

- `truth.py` `TruthSource` 增加 `track_count` / `track_names`（只读 GP5 元信息，解析仍
  只读 track 0；不改 raw truth 文件、不改 key/time/empty 语义）。`cli_skeleton` 的
  `truth` 记录回填这两个字段，便于报告显式看到 truth 轨数缺口。
- C6/report 代码本任务未再改（T03 已展示签名子项）；report 通过上述 expected truth 信息
  与 validation 错误可见 truth 缺口。

## 2. night_dancer / tenshi 额外 key_changes 核对

用 PyGuitarPro 直接读 truth GP5 header 核对（只读）：

- `P/night_dancer`：m1..102 全部 `keySignature=(-2, 0)`；m70..78 逐小节均为 `(-2, 0)`。
  truth `key_changes` 只有 m1 `fifths=-2`；expected 清理后为 `[]`。
  旧 CLI dump 的 actual `meta.key_changes=[m73:-3, m76:-2]` 是**检测端多报**，不是 truth
  缺变化，也不是 expected 脏数据。
- `V/tenshi_ni_fureta_yo`：m1..131 全部 `(-2, 0)`；m32..47 逐小节均为 `(-2, 0)`。
  truth 只有 m1 `-2`；expected 清理后 `[]`；旧 actual 的 m34/38/42/46/78/82/86/90/96/100
  （-3/-2 交替）同样是检测端多报。

处置：**不改 expected/truth 去掩盖检测多报**；expected 保持与 truth 一致的空 change 列表。
T03 的 `key_ok/key_changes` 会继续暴露这些 extra，T21 修检测端（lead 已安排）。本轮只把
expected/truth 侧核对结论与 evidence 写入本报告；`validate_expected` 当前 16/16 通过。

## 3. 验证（真实命令/结果）

```powershell
$env:PYTHONPATH='python'
.venv\Scripts\python.exe tools\assessment\make_expected.py --check
# summary: skeleton=16 measure=16 failed=0

.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q
# 104 passed in 1.62s（T03 原 98 + test_expected_tracks.py 新增 6）
```

- 新增 `python/aiaomr_assess/tests/test_expected_tracks.py`（6 tests）：
  1. 当前 16 个 expected 全部 per-track/staff、无 legacy 字段、manifest hash 一致、
     key_changes 纯 change 且与 truth 归一化序列一致、`validate_expected` 全 0 错误
     （go_go 8 条、moujiki major=false、plan_b guitar 显式断言）；
  2. key 错误注入：缺测/多余/乱序/同 measure 重复/冗余/初始声明/courtesy/unknown 变化值/
     初始 unknown/初值 fifths 错/初始 major 错/change major 错/major 缺省允许/缺字段；
  3. clef 变化结构：合法变化通过、非法 clef、非真实变化值（alto/unknown）、初始声明、
     courtesy、重复、冗余、乱序；
  4. shared time：错值/多余/缺失/顺序/courtesy/重复/非 list、seiza 多条变化后一条错；
  5. per-track 形状 + 多 scope truth 单轨缺口（含 GP5 共 3 轨消息）+ 重复 track/scope/
     缺字段/非法 staff；
  6. 旧 legacy expected（无 tracks）干净时通过、含 m1 初始声明或缺 key 仍报错。
- T03 兼容：T03 的 98 tests 全过；把迁移后的 expected（tracks-only）对旧全局 dump 复跑
  `_signature_metrics`：`P/kletka`/`P/old_man_and_sea` 仍 pass（`single_scope_compat`），
  `P/night_dancer` 仍 fail 在 `key_ok: extra=m73:fifths=-3,m76:fifths=-2`（与 T21 待修
  一致）。`test_clef_key_time_metric_passes_with_wired_meta` 等旧单轨用例保持通过。
- 未重跑 C++/staff truth（本轮不 build）；现有 `build/tmp/cp2_truth/report_*.json`
  5/5 pass（kletka/night_dancer/old_man_and_sea/staff_gallery/hanabi，CP2 记录）。本轮仅改
  Python 评估/expected 数据与 truth 元信息字段，不触碰 staff truth 路径/C++，该 5/5 不受
  本改动影响；T31 全量门禁时再重跑。

## 4. 接口（给 T23/T31）

- expected `meta` 形状（T23 dump 应同形）：
  ```json
  "meta": {
    "time_signatures": [{"measure": 1, "beats": 4, "beat_type": 4}],
    "tracks": [
      {"track": "bass", "staves": [
        {"staff": 0, "clef": "bass", "key": {"fifths": -2, "major": true},
         "clef_changes": [], "key_changes": []}
      ]}
    ],
    "string_count": 4
  }
  ```
- T23 若输出 `meta.tracks`（或扁平 `meta.staves`）同形，T03 会按 `(TrackId, staff)` 对齐；
  time 继续顶层 shared；TAB 不进 tracks。T23 完成前旧 dump 仍走 T03 `single_scope_compat`
  （当前 16 个 expected 均单 scope，故过渡可用）。
- `validate_expected` 已是 `make_expected.py --check` / assess prepare 的入口；后续 T23
  的 per-track dump 可在评估侧用 `signature_meta.compare_signature_meta` 对齐。

## 5. 未验证 / 缺口（显式保留）

1. **truth 仍单轨（track 0）**：`TruthSource` 不读其它轨，也没有 TrackId→truth track 映射
   （GP5 track name 如 `Bass (Akiyama Mio)` / `Distortion Guitar` 与模型默认 TrackId
   `bass`/`guitar` 不是同一命名空间）。T30 只对当前 16 个单 scope expected 做了对账；
   多轨/多 staff expected 会显式报 truth 缺口错误。其它轨 truth 补齐前不宣称其它轨准确率。
2. **truth 无逐小节 clef_changes**：GP5 track 只有 `clefTranspose`（非 clef 枚举），无
   per-measure clef 变化；expected clef_changes 仅结构校验。T20/T23 若引入 treble/clef
   变化，需要另定 truth 来源或明确 expected 人工冻结依据。
3. **key_changes measure 口径**：truth `key_changes` 用 GP5 小节号；expected/actual 用
   显示格 measure。当前有 key_changes 的 `go_go_maniac` 的 `display_model=none`（1:1），
   无压缩冲突；若未来压缩单元有换调，需要 GP5→显示格映射后再对账（本轮未实现，未伪造）。
4. **T23 dump 未落地**：expected 已按约定形状迁移，但当前 C++ dump 仍只输出旧全局 meta；
   真实 per-track dump 的端到端验证要等 T23（本轮不 build、不改 C++）。
5. **expected_version**：保持 1，仅刷新 manifest skeleton hash；若需要按“重新冻结”纪律
   统一升 expected_version，需要同步 `tools/assessment/make_expected.py` 与 measure/
   skeleton 全部 expected（工具不在本轮写域），由 lead/T31 决定。
6. **staff truth 5/5**：未在本轮重跑（无 build）；本改动不触碰 C++ 与 staff truth 输入。
