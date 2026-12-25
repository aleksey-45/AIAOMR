# Python 评估测试删除审阅（只读）

## 1. 口径 / 范围 / 快照

- **范围**：`python/aiaomr_assess/tests/test_*.py` 共 **19 个文件**（`conftest.py` 只作 helper 参考，不计入 19 个文件）；静态计数 **109 个 `def test_`**、**3,579 行**。`test_cli.py::test_review_root_rejects_uncontrolled` 有 2 个参数，按 pytest 收集口径为 **110 个 test item**（未运行 pytest，仅静态计数；与 AGENTS §1 的 110 passed 口径一致）。生产侧 `python/aiaomr_assess` 非测试代码 61 个 `.py`、13,818 行，供 delta/调用方判断。
- **快照**：2026-12-25，`HEAD=7ade3e72`；`git status --short -- python/aiaomr_assess/tests` 为空，**Python 测试全部已提交、无未提交改动**（工作树未提交改动集中在 C++、工具与 docs）。最近测试相关提交：`139ebfe5`（12-25，GP7 读取缓存 + expected manifest hash 4 行）、`ba901cae`（12-25，`test_cli` guard 隔离）、`d385cd44`（12-24，GP7 迁移重写若干测试）、`2ce17faa`（12-23，新增 `test_expected_tracks.py` 369 行、`test_signature_metrics.py` 609 行）、`75365df2`（12-22，新增 `test_rest_nominal_duration.py` 119 行）。
- **方法**：只读测试、生产实现/调用方、`conftest.py` 与 git 历史（含此前三轮 TEST-DELETE 删除内容）；未运行 pytest、未联网、未做任何 git 写操作、未改删任何测试/源码，只写本文件。外部原则引用 `build/tmp/test_deletion_review/principles.md`（Dodds / Google / Microsoft / Fowler / Vocke 与本仓库 AGENTS §2.1）。判断以 **delta coverage** 为核心：同一分支/同一值已被更强或等价测试覆盖的才建议删；低层算法本身是真实产品行为，不因“不是 CLI/public”自动删（principles §4）。
- **保守边界**：12-22 至 12-25 新加/刚改的测试（rest nominal、expected_tracks 数据检查、signature 矩阵、GP7 缓存）默认保留主体，只在有等价保护时提出断言级精简；不把“测试数量/行数”当 KPI。
- **计数口径**：下表的“tests”按 pytest item 计（parametrize 展开后），“行”为删除的 test 块或断言行（含紧邻 setup 时粗略计；不含空行/导入重排）。

## 2. 高置信可删表

| # | 文件 / test（行号） | 可删/精简对象（断言摘要） | 类别 | 已有等价覆盖 / 证据 | 风险（删后什么生产错误不会被抓） | 预计减少 |
|---|---|---|---|---|---|---|
| H1 | `test_signature_metrics.py::test_compare_signature_meta_pure_interface`（L506–515） | **整 test 删除**：legacy 两 meta 相等时 `mode=="legacy"`、`clef/key/time.status=="pass"` | 零增量 / public 纯函数 smoke | 生产唯一调用方是 `skeleton_metrics.py:197` 的 `_signature_metrics`（grep 全仓仅此一处）；`test_legacy_global_meta_splits_clef_key_time_and_keeps_merged_gate`（L61–82）经该调用路径已断言 `mode=="legacy"`、三个子项 pass、gate、`scope_mode`。纯函数返回结构若变，`_signature_metrics` 会 KeyError/失败，L61–82 先抓到。本测试输入更简单（fifths=0、expected key 缺 `major`、两侧 `key_changes` 均空）；`major` 不参与 key_ok 已由 `test_major_not_scored...` L129–140 覆盖（expected False vs actual True 即同一比较分支），初始声明归一化也由该测试覆盖 | 直接 `compare_signature_meta(...)` 的裸返回结构（顶层 `clef/key/time` 键）不再独立钉住；若仓库外有脚本单独 import 该纯函数，才需要另设调用方测试。仓库内无此调用方 | **1 test / 10 行** |
| H2 | `test_signature_metrics.py::test_legacy_global_meta_splits_clef_key_time_and_keeps_merged_gate`（L81–82） | 删 2 行：`only = skeleton_mod._clef_key_time_ok(...)`；`only.status=="pass"`、`gate is True` | 重复 helper / 旧兼容别名重复 | `_clef_key_time_ok` 只是 `_signature_metrics(...)["clef_key_time_ok"]` 的一行委托（`skeleton_metrics.py:266–269`）；别名契约由 `test_skeleton.py::test_clef_key_time_metric_passes_with_wired_meta`（L27–35）保留；该测试 L65–79 已断言合并 `clef_key_time_ok` pass/gate 与子项 | 无生产漏检：`evaluate_skeleton` 用 `_signature_metrics`（`skeleton_eval.py:104`），全仓调用 `_clef_key_time_ok` 的只有测试；别名仍由 test_skeleton 守护 | 0 test / 2 行 |
| H3 | `test_thresholds.py::test_missing_or_bad_thresholds_file_raises`（L32–33、L38–39） | 删 rest loader 的重复两条：缺文件 `"不可读"`、坏 TOML `"TOML 解析失败"` | 同 helper 同分支重复 | `load_measure_thresholds` 与 `load_rest_thresholds` 都是一行委托到 `load_threshold_toml`（`measure_dump.py:34–37`、`rests_dump.py:289–292`），同一 `[measure]` 段；measure loader 的两条同断言同在 L29–39；rest 自身默认键集仍由 L46–47 的缺键断言覆盖 | 若 rest wrapper 以后单独加 try/except 吞错，rest 文件级 fail-loud 不再被此测试抓；当前无自有逻辑，且正常路径由 rest 评估测试读取真实阈值覆盖 | 0 test / 4 行 |
| H4 | `test_staff_slide_pairs.py::test_kind_alias_and_cross_bar_pair_not_counted`（L83–87）+ `test_legacy_slur_range_alias_normalized_and_deduped`（L100） | 删 helper 中间结果断言：`entries[0]["kind"]`、`entries[1].from_bar/to_bar`、`expected_slide_pairs(...)=={1:1}/{1:0}`、`len(normalized_slide_pairs(...))==1` | 纯 helper 中间步骤 / 与 evaluate 结果重复 | 紧随其后的 `staff.evaluate`：L88–91 断言 shift actual==1、legato pass、整体 pass，L101–105 断言 dedupe 后 expected==actual==1、`slur_arcs.expected==0`。评分只按 bar 计数，kind 别名失败会使 expected 与 actual 不等、cross-bar 未排除会使 legato expected=1/actual=0、去重失败会使 expected=2/actual=1，三者都会让这些 status 失败；`slur_arcs.expected==0` 同时覆盖别名不计入独立 slur | `normalized_slide_pairs` 的返回字段形状（`from_bar/to_bar/from_string...`）不再被独立钉住；只要评分行为正确，字段改名/内部重排不再误报。**L63–65 不在此项**：其中 1-based→0-based beat 转换只有那条断言守护，留待 M6 单独判断 | 0 test / 6 行 |
| H5 | `test_expected_tracks.py::test_current_expected_files_are_per_track_clean_and_validate`（L70–72、L79–95、L103–113） | 删 fixture 数据自检/重复字段断言共 31 行：legacy key 不存在、`time_signatures` 为 list、`staff==0`、clef 合法、初始 key fifths/major、`key_changes` 纯 change、truth 归一化逐项相等、go_go 8 条硬编码 key 列表、moujiki major=false、plan_b track=="guitar" | fixture 数据自检 + 已被 `validate_expected` 覆盖的逐字段检查 | 保留 L59–67 的“16 个文件逐个 `validate_expected`，errors==[]”，即已由生产校验函数（`core/expected.py:80–195` → `signature_meta.validate_expected_signature_meta`）检查 tracks/staves 形状、clef/key、全部 key_changes 缺/多/序/重/冗余/初值冲突/courtesy/unknown/major、shared time 全量；对应**每个错误分支**由同文件 5 个 validate 测试（L121–373）钉住。保留 L68 的 `truth.track_count==1`（校验完整性前提）、L73–78 的 `tracks` 与 `manifest.instrument` 对账（`plan_b=="guitar"` 仍在这里被抓）、L96–102 的 manifest hash；只删上述重复数据断言 | 失去两项**数据审计**价值而非生产行为：① 迁移状态守卫（某个 expected 若退回 legacy 全局 meta，`validate_expected` 仍合法接受、此处不再报）；② 独立 truth 锚点（truth 与 expected 同向漂移时 `errors==[]` 可能仍过，硬编码列表/moujiki major 能抓到；go_go 的具体 8 条值删后没有保留断言兜底，plan_b 的 guitar 仍由保留的 L78 兜底）。`validate_expected` 的运行时错误保护不受影响 | 0 test / 31 行 |

**高置信合计：1 个 test item / 53 行。** 其中 H1 是唯一建议整 test 删除的项；H2–H5 均为“删断言、保留 test”；H5 是最大行数来源（31/53）。

## 3. 中置信 / 可精简表

| # | 对象 | 建议 | 依据 / 等价保护 | 风险 / 取舍 | 预计减少 |
|---|---|---|---|---|---|
| M1 | `test_staff_truth.py::test_legato_slide_truth_does_not_count_as_independent_slur`（L188–199，整 test） | 可整 test 删；若重视真实回归血缘则保留 | `test_staff_slide_pairs.py::test_slur_expected_only_counts_independent_slurs`（L162–179）对同一 `expected_slur_arcs` 的 kind 过滤更全覆盖：5 条 slur_ranges（缺省 slur、显式 slur、hammer、pull、legato_slide）下 `expected==2`、actual slur=1、observed fail、`legato_slide_to.expected==1`；若 legato_slide 被误计为独立 slur，expected 会变 3，新测试立刻 fail。本 test 是 `a3027f24` 对 night_dancer bar51 的真实回归（只用 legato_slide 一条、expected=0），该分支与 newer 测试相同 | 丢掉“仅 legato 一条”的 night_dancer 形状锚点（expected 显式为 0）；行为分支已由 newer 测试覆盖。保守可保留为回归名 | 1 test / 12 行 |
| M2 | `test_rest_nominal_duration.py::test_dotted_half_nominal_and_full_bar_rule_uses_ticks`（L80–88，trim 第二段） | 删 full-bar 精确字典块（9 行）；保留 L75–79 dotted-half nominal→half | 该块断言 `pickup_cell["rests"] == [{"kind":"whole","duration_ticks":480,"tick":0,"full_bar":True}]`。`full_bar` 在 `expected_rest_cells` 产出后**没有任何评分/报告消费者**（grep 仅 `rests_metrics.py:43–54` 产出与 `rest_dump` actual 保存；`rests_eval.py` 只用 `kind`）。且此输入 `duration=1`，`nominal_kind_from_duration(1)` 本来就是 `whole`，即使 full-bar 分支被删、kind 也不变——该断言主要钉住的是未消费字段与内部字典形状。真正的整小节 whole 由 `test_rest_metrics` 的 synthetic cell2（ticks 1920 无 duration→fallback whole）与 evaluate 通过覆盖 | 不再直接钉 `full_bar` 字段/弱起 sole-rest 的 full_bar=True；未来若报告开始消费 `full_bar`，需补 public 断言。该文件 12-22 新增，故列中置信而非高 | 0 test / 9 行 |
| M3 | `test_expected_tracks.py::test_current_expected_files_are_per_track_clean_and_validate`（L96–102） | 可选删 6–7 行 manifest sha256 对账（skeleton/measure） | 纯 fixture 数据自检：运行时评分/校验都不读 `expected/manifest.json`（grep 仅 `make_expected.py` 写入与本测试读取）；hash 由 `hashlib` 在测试内直接重算。它只发现“expected 改了但 manifest 没刷新”的发布数据陈旧，不是生产行为；139ebfe5 刚加，故保守放中 | 删后 expected manifest 陈旧不再有测试告警（`make_expected.py --check` 也不查 hash）；若团队把 manifest 当发布契约应保留 | 0 test / 6–7 行 |
| M4 | `test_rest_wiring.py::test_evaluate_measure_autoloads_rests`（L47） | 不建议裸删；改为引用 `rests_mod.REST_ABLATION` 或断言非 None / 含 unavailable | 字面量 `"unavailable (template matcher is no-op)"` 复制自 `REST_ABLATION`，合法改文案会误报；但该行同时验证 `evaluate_measure` 把 `rest_ablation` 接线到顶层（`measure_eval.py:453`）、并流向 review 报告，删掉后接线变 None 不会被抓 | 若改为常量引用：0 行减少、保留接线保护；若直接删：少 1 行，失去弱接线保护 | 0 test / 0–1 行 |
| M5 | `test_rest_wiring.py::test_evaluate_measure_autoloads_rests`（L55–58） | 可 trim 4 行：`rest_glyph_f1.value==1.0`、`rest_cell_exact.actual==2`、`rest_fabrication.actual==0`、`all(rest_ not in failures)`；保留 L46 status、L49–54 dump_present/gated/variant/status/gate | 各 rest 指标的值/分支在 `test_rest_metrics.py`（L119–176）与 `test_rest_nominal_duration.py`（L91–111）以 evaluate_rests 层全覆盖；L46 pass + L50 gated True 已证明自动装入了正确 expected 且全部 rest 硬门通过；L58 与 status pass 重复（任何 rest_ gate 失败都会使 status=fail） | 不再用具体计数二次确认“自动装入的是预期的 2 个 rest cell”；若 wiring 误读了别的 rest 文件但恰好全对，仍会通过。弱保护，低风险 | 0 test / 4 行 |
| M6 | `test_staff_slide_pairs.py::test_legacy_list_normalized_and_legato_gate_passes`（L63–65） | 可删 3 行 exact tuple 列表；**至少保留/改测 `from_beat/to_beat` 0-based**（不要全删该语义） | 评分只按 bar 计数，evaluate L66–73 已验证两条 legato 的 expected=actual=2、kind 别名与整体 pass；唯一不在评分链路的是 legacy list 1-based beat→0-based 的转换与 helper 返回字段，这是低层归一化算法，不是完全零增量 | 删整块会丢唯一的 beat 归一化断言（若同时 dict/legacy 去重逻辑依赖 beat，可能漏）；行数仅 3，建议低优先或不删 | 0 test / 3 行 |
| M7 | `test_measure_truth_scope.py::test_full_scope_out_of_scope_detections_count_as_fabrication`（L16） | 可删 1 行 `expected["truth_scope"]["kind"]=="full"` | 断言的是 conftest 固定 fixture 的值（`expected_two_cells()` 本就是 full），不是生产输出；此后 L19–30 才是被测行为 | 无；纯 fixture 自检 | 0 test / 1 行 |
| M8 | `test_review_fixes.py::test_truth_conflicts_excluded_from_accuracy_and_diff`（L35–36） | 可删 2 行 `tab_note_f1.status=="pass"`、`fabrication.actual==0`；保留 L34 status==pass 与 L38 diff_cells==[] | `evaluate_measure` 的 status 对任何 gate fail 都会是 fail（`measure_eval.py:366–383`）；冲突格排除若失效，L31–33 注入的多音会让 fabrication=1 且 status fail，L34 已抓。两行只重复列出具体门 | 诊断可读性略降；若 status 聚合本身写坏而漏掉 fail，另有 `test_measure_metrics.py::test_tab_fabrication_fails` 抓 status fail，但此 test 不再直接报具体指标名 | 0 test / 2 行 |
| M9 | `test_assess_trust_report.py::test_update_review_index_summary_uses_current_report_units`（L190–192） | 建议只删前两行 `index["summary"]["pass"]==1`、`index["exit_code"]==0`；保留 `index["run"]=="new-run"` 与后面的 formal/gate | 同一 `_update_review_index_summary` 的 summary/exit_code 复制已由 `test_review_fixes.py::test_update_review_index_summary`（L114–115）覆盖；本 test 的独特价值在 stale unit 清理/顺序/C++ 字段保留/formal-gate（L178–189、L193–196） | 无生产漏检（同 helper 的赋值已由另一测试覆盖）；若未来两 test 的 report fixture 分叉，可能降低一处数值多样性，但 summary/exit_code 是纯透传 | 0 test / 2–3 行 |
| M10 | `test_signature_metrics.py::test_legacy_global_meta_splits_clef_key_time_and_keeps_merged_gate`（L77–78） | 可删 `submetrics=={...}` 2 行；保留循环里的各子项 status/gate 断言 | `submetrics` 就是 L236–254 从同一 `statuses` 导出的冗余视图，无独立分支；L67–79 已逐项断言 pass/gate | 若报告消费方依赖 `submetrics` 映射形状，不再显式钉；映射由 statuses 派生，低风险 | 0 test / 2 行 |
| M11 | `test_signature_metrics.py::test_report_markdown_and_c6_show_signature_submetrics_and_gate_summary`（L581–584） | 低优先：可删 `len(cells)==21` 与 `cells[9:15]==[...]` 4 行；保留 L578–580 表头名、L585–589 子表/汇总文字 | 行内列位置是版式实现细节，合法加/重排列会误报；用户可见契约（子项名出现在表头、子项表与 gate 汇总结论）由其余断言覆盖 | 若团队把“21 列固定顺序”视为报告兼容契约，应保留；否则可删 | 0 test / 4 行 |
| M12 | `test_cli.py`（L75–79） | 非删 test：去掉单值 `@pytest.mark.parametrize("kind", ["root"])` 残留，改为普通函数 `bad_root = tmp_path`，保留 L83–85 断言 | 上一轮裁剪留下的单元素参数化，只增装饰器/字典映射复杂度，无参数化收益；行为测试必须保留（`_clean_review_root` 的根自身拒绝只有它覆盖） | 无行为损失 | 0 test / 约 4 行 |

**中置信合计：1 个 test item / 约 49–51 行**（含 M1；M4 若只改引用则少 1 行、M11/M12 可选；49 为 M3 取 6 行、M4 只改引用的下限）。与高置信合并约 **2 个 test item / 102–104 行**（约占总测试行 2.9%、item 1.8%；110→108 items，3,579→约 3,475–3,477 行）。

## 4. 明确保留、但容易被误删的测试与理由

1. **`test_thresholds.py` 两 test 主体必须保留**：它**不是**默认值表/常量复制，而是“阈值文件缺失、坏 TOML、缺 `[measure]` 键、float 当 int、字符串当数值都必须 `ThresholdError` 不得静默回退默认值”的 fail-loud 回归（L29–54）。只有 H3 的 rest 文件级重复两条可删；缺键与类型检查分别守两套默认键集，不能整删。建议同时保留错类型数值/整数两个反例。
2. **`test_rest_wiring.py` 两 test 主体保留**：`evaluate_measure` 自动从 `dump/measure/rests.json` + `annotations.rests.json` 装载（唯一跨层集成保护）与非 JSON 损坏降级不崩溃（L61–66，`dump_present False`、`warnings` 含 `不可解析`）都只有这里覆盖；下层 `test_rest_metrics`/`test_rest_nominal_duration` 是直接调 `evaluate_rests`，不验证 wiring。H3/H4 只动字面量和重复数值。
3. **GP7 truth 真实读取与缓存回归整体保留**：`test_gp7_truth.py` 的 kletka/old_man/staff_gallery 金值（含 implicit rest、slides、tuplet ticks、duration histogram）、`_prepare_skeleton` 对 JSON-truth 单元取 `.gp`（L90–98）、多轨 source 9 轨读取（L101–112）、缓存跨 loader 复用 + size/mtime 失效（L115–146）均守真实读取/陈旧缓存 bug，12-25 新加，**不可因金值多/直接 monkeypatch `_read_gpif`/`_FILES` 而删**。缓存测试唯一抓“同一路径只解析一次、改文件后不返旧值”。
4. **`test_expected_tracks.py` 其余 5 个 validation 测试全部保留**：`validate_expected` 是生产 CLI `_prepare_*` 的数据错误出口（`cli_prepare.py:337/360`，错误退出码 2），错误文案是用户可见诊断。key 缺/多/序/重/冗余/m1 初始/courtesy/unknown/major、clef 结构、shared time 全量、track/staff shape 与多轨 truth gap（显式 T30 缺口，不当已验证）、legacy 兼容的 dirty/missing 反例，各自分支不同；**不要**为了合并长度而压缩成表驱动或删旧兼容。H5 只删 current-data 的重复自检，不动这些 error 分支。
5. **`test_signature_metrics.py` 的 16 个测试只删 H1**：以下均易被当“重复/过细”误删而应保留——`major` 不评（L129–140）、`unknown≠0` 与缺 key=未冻结（L143–172）、全部 key/clef changes 缺/多/序/重/冗余/初值冲突（L175–235、279–299）、courtesy 不算 change（L252–271）、time 全量非只第一条（L302–340，真回归）、按 `(track,staff)` 对齐而非顺序/乐器（L348–426）、piano 双 staff 交换（L428–455）、单 scope 跨 schema 兼容 + 多 scope 待 T30 pending（L458–503）、P gate vs V record（L85–121）、C6 老报告 N/A 不伪造 pass/0（L592–609）。多 scope pending 是“不静默通过”边界，不可删。
6. **`test_staff_slide_pairs.py` 的 pending / record-only / 双计回归保留**：无 truth annotation 时 expected=None、gate=False、status pass（L135–145）；旧 dump 无 `slide_pairs` 时 expected 已知、actual=None、gate=True、status pending（L148–159）——二者是不同拒绝/降级路径；`single_slides` 不匹配也只 record、不影响 verdict（L202–225）；`truth_marks` 防 pair 与 raw single 双计（L182–199）。只删 H4 的 helper 重复字段。
7. **`test_measure_metrics.py` 的 6 test 全保留，尤其 `_deterministic` 接 rests**（L99–126）：虽直接调 private `_deterministic`，但它是唯一守“双跑 rests hash 一致→pass、变→fail、第二跑缺 rests→只比 measure 且不冒充确定性证据”的测试，删了 stale/漏比不会抓。`test_deterministic_mismatch_fails`、`test_multirest_empty_columns_covered`、`all_abstain`、fabrication FP 均为独立反例。
8. **`test_measure_slides.py` 5 test 全保留**：exact pass、缺一侧 fail（`actual=1/expected=2` 不得靠 precision 1.0 混过）、expected=0 时误报 fail、方向错 fail、同一音 in+out 计 2 条。五种硬门边界互不替代。
9. **`test_rest_nominal_duration.py` 保留 5 个主体**：JSON truth 保留 raw `duration` 与缩放 ticks（L14–36）、nominal 优先 7 拍映射（L58–61）、旧 expected 无 duration 回退 ticks（L64–70）、evaluate_rests 的 fixed 全对 vs legacy fail 对照（L91–111）、以及 `_beats_equal`（L114–119）。最后一项虽测 private helper，但它是唯一验证“旧 expected 无 duration 仍通过校验 / 两边都有 duration 不同要失败”的规则；生产 `validate_measure_expected` 当前无其它 Python 测试。**不要删**；如重构，建议改由 public `validate_measure_expected` 覆盖而非丢覆盖。只考虑 M2 的 full-bar 精确字典块。
10. **`test_report_c6.py` 7 test 全保留**：tie 6/6 回归、formal/gate/lossy/strict 同框分列、分组宏平均与 dev-only/holdout N/A、checks/warnings/calibration 复算、skeleton+expected artifact 结构推导（printed 链/measure count/time/多小节）、缺失数据显式 N/A 非假 0、`write_report` 加 contract 不改 verdict 且原地迁移。此前 2c867098 已删过一轮旧 fallback 子测试，剩余均有用户可见报告/契约价值。
11. **route/CLI 集成测试保留**：`test_staff_measure_route.py` 5 test 分别守 staff+measure 都 pass、staff pass/measure slide fail→unit fail、staff fail/measure pass→仍 fail、pending 透传带 `staff:` 前缀、`class_match==False` 硬门；虽与 `test_measure_slides` 下层重叠，但“同一次 dump 复用 + 状态合并”的失败面不同（principles §4 “多一层不自动重复”）。`test_assess_trust_report.py` 4 test（formal 不隐藏 gate、无 final_gp 不降级、runner 异常产 error report 写 review/index、index 以本次 report 重建）、`test_assess_recognition_stub.py` 5 test（auto+stub 命令、无 env class-hint 不传裸 stub、unset env 错 class 仍 fail、class_match 进 staff 硬门、main 级真实 class_match）各有独有路径。
12. **`test_cli.py` 安全与页语义全保留**：`review_root_for` 拒绝 `..` 及 absolute 绕过、`_clean` 拒绝仓库/语料/任意目录并保留内容、`_clean_review_root` 只删已知产物、`_clean_review_root` 根自身拒绝、preserve/scan 模式与混合 sources/页序、frame_order 声明 vs manifest 来源；H3/M12 之外不动断言。安全拒绝路径是高风险回归。
13. **`test_skeleton.py` 3 test 保留（含 alias 一条）**：`_structure_f1`（marks 缺项 fail）、`_multirest_metric`（pending/wired/pass/fail）是唯一直接覆盖；`test_clef_key_time_metric_passes_with_wired_meta`（L27–35）保留作为旧别名唯一幸存测试（H2 删 signature 侧重复），不要两个都删。
14. **`test_measure_truth_scope.py` 两 test 保留**：full scope 范围外新音计入 fabrication（防静默忽略）vs `printed_range` 只记录不计 fabrication（防 truth 缺口误判）是相对的两条口径；`actual_notes_total == actual_notes + 1` 是 review 计数契约。只删 M7 一行 fixture 自检。
15. **`test_staff_truth.py` 其余 10 个保留**：heads missing、bars missing、accidental mismatch、counts override、多谱表逐行 clef/crop、hanabi 压缩 truth 不误报 missing bars、slur pass/pending、`derive_counts` beam 归纳；`test_evaluate_fails...` 是不同失败面；`test_multi_staff...` 同时验 staff 行裁片裁切（下行 clip actual=1、missing[0].staff==1）。M1 仅涉 legato 那一个重复分支。
16. **`test_review_fixes.py` 两 test 保留**：`truth_conflicts` 从准确率/ fabrication / diff_cells 排除并保留计数（L29–49，唯一 truth 冲突路径）；index 摘要 test 虽与 trust index 部分重叠，但 `report` 路径、`measure` 指标摘要、`truth_conflicts` 列表只有它断言（M8/M9 只是重复行）。`test_gp7_truth.py`/`test_expected_tracks.py` 的“金值多”不是删除理由——它们是真实 GPIF 解析、tuplet/implicit rest 与单轨 truth 契约。

## 5. 跨文件重复覆盖

| 行为 | 测试 A | 测试 B | 判定 |
|---|---|---|---|
| slur_ranges 非 slur kind（尤其 legato_slide）不计独立 slur | `test_staff_truth.py::test_legato_slide_truth_does_not_count_as_independent_slur`（L188–199） | `test_staff_slide_pairs.py::test_slur_expected_only_counts_independent_slurs`（L162–179），同一 `expected_slur_arcs` 过滤，覆盖 default/explicit slur、hammer、pull、legato_slide | **重复分支**，M1 可二选一；B 更全覆盖，A 有 real-data 回归血缘 |
| 签名 legacy 相等路径 / 纯接口 | `test_signature_metrics.py::test_legacy_global_meta_splits...`（L61–82，经 `_signature_metrics`） | 同文件 `test_compare_signature_meta_pure_interface`（L506–515，直调纯函数） | **同一路径**，后者零增量：H1 整 test 删 |
| `_clef_key_time_ok` 兼容别名 | `test_signature_metrics.py` L81–82（synthetic legacy） | `test_skeleton.py::test_clef_key_time_metric_passes_with_wired_meta`（L27–35，真实 night_dancer expected + wired meta） | **同名别名两次 smoke**；保留 B，删 A（H2） |
| 阈值文件级错误（缺文件/坏 TOML） | `test_thresholds.py` measure loader L30–39 | 同 test rest loader L32–33、38–39，同 helper 同 section | **同分支**；保留 measure，删 rest 重复（H3）；rest 缺键另留 |
| `normalized_slide_pairs` kind/cross-bar/dedupe 结果 | `test_staff_slide_pairs.py` L83–87、L100 helper 断言 | 同文件紧随的 `staff.evaluate` L88–91、L101–105 | **helper 输出已被 evaluate 指标包含**；删 helper 重复（H4）；L63–65 beat 转换保留判断（M6） |
| rest 全对时各指标值 | `test_rest_wiring.py` L46–58 | `test_rest_metrics.py` L119–143、`test_rest_nominal_duration.py` L91–111（evaluate_rests 层） | 两层：wiring 的 `dump_present/gated/status/自动装载` 唯一，保留；只把重复数值/失败列表断言当 M5 trim |
| `_update_review_index_summary` 的 summary / exit_code / stages | `test_review_fixes.py` L101–125 | `test_assess_trust_report.py` L151–196 | 同 helper；summary/exit_code 直接重复（M9 可删）；A 守 `report`/measure 摘要/truth_conflicts，B 守 stale 清理/顺序/C++ 字段保留/formal/gate，**两面互补，保留两 test** |
| formal 与 gate 分列 / degraded | `test_assess_trust_report.py` L70–104（C5 生产报告字段/notes/markdown） | `test_report_c6.py` L78–119（C6 contract verdict + 行 + gate 文案） | 生产者 vs 消费者契约，不同层；**保留**（不是重复） |
| expected meta 校验（expected vs truth） | `test_expected_tracks.py` 5 个 validate 测试 | `test_signature_metrics.py` key/clef/time 评分（actual vs expected） | 一个守数据合法性错误文案，一个守评分比较/门；**镜像但不同函数/失败面，都留**；H5 不动 validate 测试 |
| slur arcs pass/pending/fail | `test_staff_truth.py` L169–185（pass、pending） | `test_staff_slide_pairs.py` L162–179（expected 过滤 + fail） | pending/无 truth 仅 staff_truth；fail 与过滤重在 slide_pairs；**只 legato-only 重叠（M1）** |
| deterministic / rests hash | `test_measure_metrics.py` L80–126（public mismatch + private rests 3 分支） | `test_rest_wiring.py` L38–58（rests 自动装载后 status pass） | 不同失败面（hash 不一致 vs rest 指标门）；**均保留** |
| 多轨 truth 9 轨 / per-track expected | `test_gp7_truth.py` L101–112（读 source 轨名/tempo） | `test_expected_tracks.py` L68、L73–78（当前 expected 仅单轨 + track==instrument） | 一个读取多轨 source，一个约束 expected；**互补，保留** |

## 6. 汇总与 Top 建议

### 6.1 数字汇总

- 高置信：**1 个 test item（H1）/ 53 行**；中置信：**1 个 test item（M1）/ 约 49–51 行**（其中 M4 若只改常量引用则为 0 行、M11/M12 可选）。
- 全部采纳（含 M1；M11/M12/M6 等为可选项）约 **110→108 items**、**3,579→约 3,477 行**（−102±2 行，约 −2.9% 行 / −1.8% items）。若只采纳高置信：110→109 items、少 53 行（约 −1.5%）。
- 保留主体：采纳两项删除后 **108 个 item 中 107 个 test 定义仍在**（多数仅删少量重复断言），只有 H1、M1 两个整 test 被删；**没有**大规模可整删的整 test——此前 12-19/12-22 三轮 TEST-DELETE 已把低价值 fallback/默认值/表驱动整测试删过一轮，剩余多为真实回归/拒绝路径/报告契约；新增 12-23 两大文件主体有效，只裁 fixture 自检与纯接口 smoke。

### 6.2 19 文件逐文件结论（静态核对；defs→items）

| 文件 | defs | 结论 / 动作 |
|---|---:|---|
| `test_assess_recognition_stub.py` | 5 | 全留；auto+stub、class-hint、unset-env 错 class、main 集成各有独有路径 |
| `test_assess_trust_report.py` | 4 | 全留；M9 可删 index summary/exit_code 2–3 行重复 |
| `test_cli.py` | 7（8 items） | 全留（安全拒绝/页语义/frame order）；M12 去单值 parametrize（非删） |
| `test_expected_tracks.py` | 6 | 5 个 validate 全留；current-data test 保留 test，H5 删 31 行重复数据自检，M3 可选 manifest 6–7 行 |
| `test_gp7_truth.py` | 6 | 全留（真实读取/缓存/tuplet/implicit rest/多轨/prepare skeleton） |
| `test_measure_metrics.py` | 6 | 全留（含 `_deterministic` rests 3 分支、multirest、abstain、fab） |
| `test_measure_slides.py` | 5 | 全留（5 个滑音硬门分支） |
| `test_measure_truth_scope.py` | 2 | 全留；M7 删 1 行 fixture 自检 |
| `test_report_c6.py` | 7 | 全留（tie/formal/分组/calibration/N/A/structure/report_io） |
| `test_rest_metrics.py` | 5 | 全留（FP、whole/half、tab clear 列/evidence、abstain） |
| `test_rest_nominal_duration.py` | 6 | 全留 5 主体 + `_beats_equal`（可 retarget 不删）；M2 删 full-bar 精确块 9 行 |
| `test_rest_wiring.py` | 2 | 全留主体；M4 改常量引用，M5 可删 4 行重复数值 |
| `test_review_fixes.py` | 2 | 全留；M8 删 2 行重复门断言 |
| `test_signature_metrics.py` | 16 | H1 整删 1；H2 删 alias 2 行；M10 删 submetrics 2 行；M11 可选 4 行；余 15 test 全留 |
| `test_skeleton.py` | 3 | 全留（alias 唯一幸存 + structure_f1 + multirest） |
| `test_staff_measure_route.py` | 5 | 全留（合并/双向失败/pending/class_match） |
| `test_staff_slide_pairs.py` | 9 | 全留 test；H4 删 helper 重复 6 行；M6 L63–65 低优先 |
| `test_staff_truth.py` | 11 | 留 10；M1 二选一可删 legato 重复 test（1/12） |
| `test_thresholds.py` | 2 | 两 test 全留；H3 删 rest 文件级重复 4 行 |
| **合计** | **109（110 items）** | 高 1 test/53 行；中 1 test/49–51 行；总计约 2 test/102–104 行 |

### 6.3 Top 建议（按收益/风险比）

1. **先删 H1 `test_compare_signature_meta_pure_interface`**：唯一零增量整 test（1/10 行），现有 legacy 测试与 `_signature_metrics` 生产调用路径等价覆盖；风险最低。
2. **再修 H5 `test_current_expected_files...`：保留 validate 循环、删 31 行数据自检**。最大行数收益，不损任何运行时校验分支；若团队把“16 个 expected 必须都是 per-track、truth 锚点”视为发布契约，则只删其中被 `errors==[]` 直接覆盖的 L79–95（17 行）与 L70–72（3 行），保留 L103–113 锚点（保守退路 20 行收益）。
3. **H2/H3/H4 的 helper/别名/重复错误断言（共 12 行）**：`_clef_key_time_ok` alias 留 test_skeleton 一条；阈值 rest 文件错误留缺键测试；staff_slide 只留 evaluate 结果与 beat 转换（M6 暂不动）。
4. **M1 与团队确认后二选一**：若同意“newer 全面覆盖旧 legato-only 回归”，删 `test_staff_truth.py::test_legato_slide_truth...`（1/12）；若强调 night_dancer bar51 回归血缘，就保留它，不把它算作删除收益。
5. **可选 M2/M3（共 15–16 行）**：full-bar 内部字典块与 manifest hash 都是“未来改结构会误报、当前生产不消费”的项；分别等报告消费者/发布契约确认后再动。M4 不要裸删 `rest_ablation`，改为常量引用即可。
6. **不要动**第 4 节 16 类保留项与第 5 节互补层测试——特别是阈值 fail-loud、rest 自动 wiring、GP7 缓存/真实读取、expected/truth 校验错误文案、signature key-unknown/courtesy/pending、measure 滑音 5 分支、rest nominal 回退、staff route、report N/A 与 `write_report` 原地迁移。它们删后分别会漏掉静默回退、错误分类/未知值当 0、陈旧缓存、多轨/范围外误判、降级/拒绝路径或报告契约的具体生产错误。

> 限制：本报告为静态只读审阅，未运行 pytest/覆盖率，test item 数为 `def test_` + 唯一多值 parametrize 静态推算；行数收益是对建议删块/断言的直接计数（不含连带 import/空行整理）；测试执行结果与真实失败历史除 git 记录外未重跑验证。
