# 视觉 / 交付 QA 记录（v3 / task-49 + task-51；v2 基线记录保留在下文）

范围：`charts/fig4_whiteout_five_system.*`、`charts/fig5_whiteout_aiaomr.*`、`charts/fig6_whiteout_runtime.*`、更新后的 `final/report.html`（及 `report.md`）、`manifest.json`。
旧图 `fig1–fig3` 未改动（sha256 不变），其 v1 QA 记录保留在 `archive/qa_notes_staff_gallery_v1.md` / `archive/design_audit_staff_gallery_v1.md`。
方法：① `design_audit` 对渲染后的 `report.html` 在 1200 px / 390 px 审计；② 每张新图 `read_image` 直接看；③ matplotlib 文本 bbox 自动查重叠/越界；④ `verify_deliverables.py` 查交付物/断链/内嵌图字节/哈希/关键数字；⑤ 数据侧 `extract_whiteout_metrics.py` 重评 before/after GP5 与结构。

最终结论：**新图无截断、无重叠、无越界；report v3 在 1200 px 与 390 px 均为 “No violations across 400 elements”；无断链；149 项交付物检查 0 错误（v2 时为 126）。**

## 0. v3 增量（task-51：AIAOMR 扣分审计同步；内容以独立审计为准）

- **范围：**独立审计 `aiaomr_deduction_audit.md` + `audit_aiaomr/`（只读）；同步 `fig5_whiteout_aiaomr.*` 脚注/图注、report 的 AIAOMR 根因段、新增“AIAOMR 扣分审计”小节（表 4–7 / relaxed / homr / TAB / 优先级）、manifest（v3，audit 70 条 sourced 数值）、`design_audit.md`、`qa_notes.md`；`fig4`/`fig6` 字节未变（sha 前缀 `eeb43ef86f6c` / `eb5de980c715`），旧图 fig1–fig3 未动。
- **fig5 更正（`read_image` 复核）：**① 真实调号时间线 bar 61 +1(G)、62 0、63 −1(F)、64 −2(B♭)、65–88 0；before 的 `meta.key=−1` 全局 → 99 B→B♭ + 3 局部错误；after keyfix 只记 [63→−1, 67→0]，仍漏系统内 61/62/64/65。② 剩余 6 pitch 中 **5 个 key 时间线**（bar 61 F♯→F ×2；bar 65 回 0 B→B♭ ×1；bar 66 仍 −1 B→B♭ ×2），仅 bar 64 的 1 个是 G♭/G 同谱位临时记号。③ 节奏 115 = **58（3:2：66,67,68,71,72）+ 44（5:4/6:4：69,70）+ 6（bar14 符梁层级，stem2 beam_layers=2→1；dot 4/4 正确）+ 5（调号）+ 2（bars64–65 末拍双音拆分，非 tuplet；5 拍/4800）**；bar 72 4 rests 随 3:2 连带（320 vs 480），非独立 rest bug。④ 删除“bar 14 附点”“bars 64–72 tuplets/ties”“bar 72 附点 8 分”等旧表述；图例仍为 `vertical offset +0.30 for clarity`、脚注保留 “different input, not a same-condition baseline”。
- **fig5 视觉：**脚注 14 行（比 v2 多 3 行；figure 仍 1672×1298，axes 相应缩高，标签/标记仍清晰）；`read_image` 确认文字完整、无截断/重叠；bbox 32 texts / 0 issues。脚注明确 `115 = 58 + 44 + 6 + 5 + 2; main cause = tuplet durations 102/115 = 88.7%`。
- **report：**图 5 图注/根因段按审计重写（保留“v2 旧表述已废弃”标注）；新增“AIAOMR 扣分审计（独立审计；真实分数仍 .8225）”小节：表 4 A–E（含累计 CF .9120→.9799→.9892→.9969→1.0 与每对 +1/648）、表 5 relaxed（.8364/.8333/.8272/.9907/.8349）、表 6 homr（AIAOMR 多 63 FN = +58+10−5；homr 只错 5:4/6:4 + 少量 pitch/漏音）、表 7 TAB（TP −5 = bar61 2+bar64 1+bar65 2；同一 10 个 tick 错 bar / 110 对同源）、优先级 P0 3:2 → P1 5:4/6:4 → P2 bar14 beam → P3 key timeline → P4 dyad；pitch-only 仅 +3→.8272；明确“反事实仅诊断上界，真实 .8225”。
- **审计口径/更正：**`manifest.json` v3 新增 `audit` 块（70 条，源 `audit_aiaomr/audit_data.json` + pointer）、冲突 3 条（真实 key 时间线/剩余 pitch；节奏归因；反事实仅诊断）；`source_reports.primary.deduction_audit`、`data_sources.primary_audit`、deliverables 均指向审计文件。
- **重跑结果：**`design_audit` v3（1200/390 均 **No violations across 400 elements**；8766 服务已停、旧 8765 残留已清理）；`verify_deliverables.py` **149 checks / 0 errors**（含 audit 源、audit 70 条、report 关键审计措辞、fig5 新哈希、6 内嵌图、无 `**`/断链）；`whiteout_figure_layout_check.json`：fig4 50 / fig5 32 / fig6 21，0 issues。
- **未解决：**无。备注：fig5 脚注 14 行仍为 6.9pt 期刊式小字；report.html 1.77 MB（6 图 base64）；v3 未重复浏览器截图（design_audit 渲染 + read_image fig5 + verify 覆盖）。

## 1. fig4｜gallery_without_tab 五方（1672×1309，SVG 同步）

- `read_image` 初看发现：y 标签改为 `oemer 0.1.8 (OOD, 0.5x)` 后，左侧被画布裁掉（标签起点贴到 x≈0；matplotlib bbox 检查未报，因为 x0 略大于 −0.6 px）。→ 左边界 0.172→0.215，重绘后完整可见。
- 复核：五方数值（homr .9205/.9869/1.0000/79；AIAOMR .8225/.9907/.9487/77；Audiveris .8031/.9659/.7050/69；oemer .0751/.3356/.0286/3；SMT union .0638/.2417/.0138/2）与 `whiteout_metrics.json` 一致；oemer / SMT 的 strict 标签在标记上方，避免压连接线；Rest 的 1.0000 与 Exact 的 79/88 标签均在标记右侧、完整。
- 脚注 10 行完整：同页纯 staff 输入、oemer 0.5× 300 dpi、SMT union 主口径 + staff2-only 备选（0.0406 / 0.1565 / 0.0 / 2 of 88 / 387）、measures 46/62 vs 88、oemer content-only、耗时与 SMT GPU 争用。
- 自动 bbox：50 个文本，0 重叠 / 0 越界。

## 2. fig5｜AIAOMR keyfix 前→后 + staff_gallery 参考（1672×1298，SVG 同步）

- Rest 行 before=after=.9487：初版左右各标一个 `.9487` 略冗余 → 改为 before 空心环套 after 实心点 + 单个蓝色 `.9487` + 下方 “no change”；重看清晰。
- 脚注 13 行过密 → 删去与图内 callout 重复的 structure 段、合并末段，压到 11 行；图内保留 “Structure before & after: 23 systems / 88 of 88 cells / 648 of 648 noteheads / 648 of 648 notes; GP5 8718 B after (8714 B before)”。
- 根因措辞与重算一致：before 102 个 pitch 错误 = **99 个 B→B♭**（47→46 ×73、59→58 ×26）+ **3 个局部临时记号**（bar 61 F♯→F ×2、bar 64 G→F♯ ×1）；不再写 “102 个 B 全降 Bb”。`keyfix.md` 的 102/102 旧表述已在 manifest 记录澄清（F1 不变）。
- 采纳 lead 反馈：① 脚注明确写 `bar 61 F#->F x2; bar 64 G->F# x1; bar 65 B->Bb x1; bar 66 B->Bb x2`（此前小字易被读成 `Bb→Bb`）；② 图例 `(offset +0.30)` → `(vertical offset +0.30 for clarity)`；③ 脚注保留 “The staff_gallery TAB-assisted point (y+0.30) is a different input, not a same-condition baseline”；图注同步说明不同输入。
- 复核：before .6991/.8426/.9487/Exact 33、after .8225/.9907/.9487/77、TAB 参考 .8290/.9985/.9487/78 与 `whiteout_metrics.json` 一致；`Δ +0.1234 / +0.1481 / no change / +44 bars` 可读。
- 自动 bbox：32 个文本，0 重叠 / 0 越界。

## 3. fig6｜gallery_without_tab strict F1 vs 3 页墙钟（1518×1089，SVG 同步）

- `read_image` 复核：AIAOMR（3.17 s / .8225）、homr（59.24 s / .9205）、Audiveris（142.43 s / .8031）、oemer（235.36 s / .0751，OOD 0.5×）、SMT-fp（1151.97 s / .0638，OOD union，GPU contended*）五个标签互不重叠、均在图内；脚注 11 行完整。
- 明确写：as-shipped/异构硬件、SMT 与 oemer 争用 RTX 3060（非干净；同模型干净 staff_gallery 409.4 s）、oemer 输入 0.5× 300 dpi、AIAOMR 3.17 s = 3167 ms、**不画 Pareto 前沿**；按未归一化时间 AIAOMR 最快、homr strict F1 最高。
- 自动 bbox：21 个文本，0 重叠 / 0 越界。

## 4. report v2（task-49 基线；v3 增量见 §0）

- `design_audit` 迭代详见 `design_audit.md`：初版 1 项 low `line-length`（3 块，最长 103；表 3 SMT 长备注 + 生成命令注释 + 长 inline code）→ 缩短表 3 备注/移细节到 note、缩短命令注释与长 inline code（SMT 路径、`meta.key_changes`、sha256、oemer 命令）；再缩命令块首行注释后 → **1200 px: 0 violations / 400 elements；390 px: 0 violations / 400 elements**。
- 关键内容：主表 = gallery_without_tab 五方（图 4 / 表 1）；图 5 + 表 2 + 根因段；图 6 + 表 3；口径/限制/复现/溯源；附录 A = 旧 staff_gallery（图 1–3 / 表 A1–A2）。明确写了 **SMT 主表 union、staff2-only .0406 注**；**AIAOMR 纯 staff = 整页白掉 TAB（不是 23 条 strips）**；旧 strips 仅在附录 A。
- 断链/内嵌检查：`report.md` 6 个图片链接均可解析；`report.html` 6 个 `<img>` 均为内嵌 PNG，解码字节与 `charts/` 对应文件完全一致、尺寸与 manifest 一致；无外部图片；可见文本无 `**` 残留、无 TODO/占位符；关键数字（主结果、keyfix、SMT staff2-only、旧五方等）齐全。
- 版式沿用 v1（同为 520 px 正文栏、800 px 图宽、14 px 图注/注释、13 px 表格）；v2 未重复逐屏截图（v1 的版式截图在 `qa/`，样式/CSS 未变）；页面由 design_audit 渲染审计 + verify_deliverables 文本/链接/内嵌图检查覆盖。

## 5. 自动检查

- `whiteout_figure_layout_check.json`：fig4 50 / fig5 32 / fig6 21 个文本，0 overlap / 0 out-of-bounds；`figure_layout_check.json`（旧 fig1–3）：50 / 34 / 21，0 / 0。
- `build/tmp/bench_final/whiteout_metrics_check.json`：`all_ok = true`；truth 与 staff_gallery 字节相同（88/648/78）；before/after GP5 重评与 JSON 全部一致；18 条 F1 重算一致；pitch 99+3；before key −1/[] → after key 0/[63→−1,67→0]；before/after 结构 23 sys / 88 cells / 648 heads / 88 measures；before 8714 B / after 8718 B；wall sums。
- `build/tmp/bench_final/deliverables_check.json`：v2 时为 126 项检查 0 错误，v3 为 **149 项检查 0 错误**（含 audit）；manifest 403 条 sourced 数值（primary 232 + secondary 171）源文件全部存在；6 张图 PNG/SVG sha256 与 manifest 一致；6 个内嵌图与 charts 字节一致；关键数字齐全；无 `**`/占位符/断链。
- `manifest.json`：v2（当前已升 v3，新增 audit 块 70 条与 3 条审计更正）；主/副单元协议、全部数字源、6 图哈希、冲突与澄清（含 SMT union vs staff2、99+3 拆分、GP5 8714/8718、oemer 0.5×、truth 同源、跨单元不可比、旧冲突）。

## 6. 未解决 / 如实说明

- 无未解决的 audit / bbox / 断链问题；1200 px 与 390 px 均 0 violation。
- 说明：`design_audit` 对本地路径报 “resolves outside the workspace”，故经 `http://127.0.0.1:8765/report.html` 审计（临时服务审计后已停止）；`report.html` 内嵌全部 6 图（约 1.71 MB），离线可用。
- 图内脚注 6.9–7.0 pt 为期刊式小字（fig4 10 行 / fig5 11 行 / fig6 11 行），在 2x PNG 与 800 px 报告宽度下 `read_image` 可读；完整数值/口径同时写入 report 与 manifest。
- 数据限制（非视觉）：3 页 / GP8 派生 truth（非人工）/ 单轮 / 无 CI / 无 matched-coverage；SMT、oemer OOD 且小节切分失败；oemer 输入 0.5× 300 dpi；SMT 耗时受 GPU 争用（非干净）。详见 report 与 manifest。
