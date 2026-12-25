# 工具与探针实跑结果（2026-12-14）

环境：Windows；`.venv\Scripts\python.exe`（Python 3.10.11）；`build\ninja\src\cli\aiaomr.exe`（Release 快照，`HEAD=e8d9a1b` + 11 个未提交修改）；所有命令只读评估/写 `build/tmp/audit/`。原始产物在 `build/tmp/audit/probes/`。

## 1. 检查脚本（真实退出码/输出）

```text
$ .\.venv\Scripts\python.exe tools\check_layers.py --verbose
ok: 409 个源文件，层契约、行数与目录结构均通过
EXIT=0
（注：只遍历 src/**；include/** 不查；MeasureCrop 白名单正则可被别名绕过；声明的 ctest label=health 不存在。）

$ .\.venv\Scripts\python.exe tools\check_config_defaults.py --quiet
summary recognition.toml: checked=7  ok=6  drift=0 skip=1 spec_covered=6/7
summary purify.toml:      checked=13 ok=13 drift=0 skip=0 spec_covered=13/13
summary skeleton.toml:    checked=24 ok=24 drift=0 skip=0 spec_covered=2/24
summary measure.toml:     checked=9  ok=9  drift=0 skip=0 spec_covered=0/9
summary total: configs=4 checked=53 ok=52 drift=0 skip=1 spec_covered=21/53
EXIT=0
stderr note: skeleton_spec.md 未找到匹配 SkeletonOptions 的“默认”表；measure_spec.md 未找到匹配 ReadOptions 的“默认”表。

$ .\.venv\Scripts\python.exe tools\check_spec_counts.py
thresholds=114 groups=8 config_options=2 runtime_only=4 keys=24
ok 阈值组 = spec: 8 vs 8
ok config 键 = spec: 24 vs 24
PASS: spec 阈值/键/配置项数字与代码、配置一致
EXIT=0

$ .\.venv\Scripts\python.exe tools\check_format.py
src/measure/staff/beam/scan.cpp: changed lines are not clang-format clean
src/skeleton/measure_split.cpp: changed lines are not clang-format clean
src/skeleton/system/lines.cpp: changed lines are not clang-format clean
src/skeleton/tests/unit/test_tab_line_recovery.cpp: changed lines are not clang-format clean
EXIT=1
（只检查 changed-vs-HEAD 行；不查未跟踪文件。）

$ .\.venv\Scripts\python.exe tools\check_tidy.py
scope = 10 .cpp (changed vs HEAD)
total warnings=13 errors=0 skipped=0 failed=7
check_tidy: PASS (report only; use --strict to fail)
EXIT=0
stderr: 7 个 TU clang-tidy exited 1 (analysis failed)；对应行显示 [error] 但统计为 0 warning/0 error。

$ .\.venv\Scripts\python.exe tools\assessment\check_units.py
ready      P/kletka
ready      P/night_dancer
ready      P/old_man_and_sea
dev-only   P/parade  # truth=null
ready      P/staff_gallery
dev-only   V/da_shi_sui_xiong_kou  # truth=null
ready      V/hanabi
dev-only   V/stay_with_me  # truth=null
dev-only   V/yuai  # truth=null
summary: dev-only=4, ready=5
EXIT=0
```

## 2. 关键探针（lead + verify-audit）

### 2.1 tie 链（写层校验与实际装配）

- `build/tmp/audit/probes/lead/tie_after_rest.json`（note→rest→tie→rest）：
  `aiaomr write --score-doc ... --out ...gp5 --json` → `write.done` bytes=1472、`lossy=false`、exit 0；`tie_after_rest.gp5` 解析为 normal-rest-**tie**-rest。
- `build/tmp/audit/probes/verify/dead_tie.json`：normal→dead→tie→rest 同样写出、`lossy=false`。
- `empty_tie.json`：仅 `incomplete_beat` warning/lossy；validate 对 kEmpty 不清 `last_fret`，放行 tie。
- 跨小节 tie（night_dancer，verify-audit 实跑）：
  `aiaomr run --input assessment\P\bass\night_dancer\images --out build/tmp/audit/probes/verify/night_dancer --class P --provider stub --no-review --json --dump ... --dump-level full`
  → truth 6 条跨小节 tie（bars 13/53/92/94/98/100 beat 0）输出 **0 条**；`write.done` 在 crop 9/35/72/74/78/80 报 6×`tie_dropped`；crop↔展开小节映射完全对应。
- 说明：`aiaomr write` 只走 validate/encode，不经 `assemble_layout`；它证明写层校验放行，装配行为由 night_dancer 与静态路径证明。

### 2.2 staff_gallery：87 cells vs truth 88 小节（归因：尾格过滤）

- `aiaomr run --input assessment\P\bass\staff_gallery\images --out ... --class P --until skeleton --provider stub --dump --dump-level json`
  → `systems=23 cells=87 expanded_measures=87 warnings=30`；`printed_chain_broken` 8 处（27≠26、31≠30、36≠35、38≠37、51≠48、63≠61、66≠64、85≠83）。**pre-WIP 88-cell 快照 `build/tmp/assess_final2/P/staff_gallery/dump/skeleton/skeleton.json` 同样有这 8 条**，说明它们与尾格丢失无关（印刷号弱锚定/printed=0 的 pre-existing 问题）。
- verify-audit 柱扫描（`probes/verify/colscan.py`，page_002 staff y862..985、tab y1098..1236）：
  系统 9 竖线 run `59-63, 1555-1558, 3075-3079, 3797-3801`；滤波前盒宽约 `1495/1521/722`。
  `src/skeleton/measure_split.cpp:370-383` 以“尾格宽×2 < 中位数”丢掉 `722` 的 bar 26（`722×2=1444<1495`）；truth bar 26（6/8）丢失；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格）。
- 系统 9 实际有 bar 24/25/26；当前 JSON 仅有 24（box x174..1536）、25（x1568..3074）；`clip_header` 把首格左缘 61→174 是正常裁切；`clip_header` erase 在 staff_gallery/kletka 未见触发迹象。
- 12-05 `assessment/review/report.json`：staff_gallery `status=pass`、`staff_bars_present=true`、`write.lossy=true`（88 bars 基线）。当前 WIP 未重跑完整 truth 门。

### 2.3 配置覆盖（P 类）

- `cfgA`：`enable_denoise=true, min_deskew_deg=0.5`；`cfgB`：`enable_denoise=false, min_deskew_deg=4.0`。
  在 `P/kletka/images/page_001.png`、`--until purify --dump --dump-level crops` 下，两跑 `dump/purify/page_001.purified.png` SHA256 均为 `0ECFF778D9F019696349BD4B41299EDA16FC0CABADD1A1C2793CB10F21705A7A`。
- 代码：`prepare_purify_options` 对 P 强制 `enable_denoise=false`、`min_deskew_deg=max(cfg,2.0)`（`pipeline_stages.cpp:112-118`）；`--stitch-domain` 默认 `ordered_sequence` 使 config 的 `stitch_domain` 恒被覆盖（`:68-74`、`options.hpp:49`）。

### 2.4 CLI 参数 / 事件 / 离线 recognition

- 退出码实测：非法 `--until`→1、非法 `--class`→1、非法 `--rows`→1；非法 `--dump-level`/`--review-level`→2；缺必填项→106；未知选项→109；无子命令→3。与 outline §3 的 0/1/2/3 不一致。
- `run --class auto --provider stub --until recognition`（kletka page1）：
  `recognition.done {"class":"P","confidence":0.0,"provider":"fallback","rows":[]}`，stderr `stub response path is not configured`，exit 0；CLI/config 均无 `stub_path` 入口。
- `run --class P --provider bogus --until recognition`：`provider=class-hint`，exit 0（provider 校验在 class_hint 早退之后）。
- kletka 全链路（`--until write --json`，8 线程默认）：
  total=2.12 s；staff=0.735 s；measure wall=0.305 s；`measure_rests_sum=1.895 s`（逐格耗时和）；原始事件/耗时归档 `build/tmp/audit/probes/lead/kletka_run/{events.jsonl,stderr.txt,wall_ms.txt}`（迁移后复测 wall=2.08 s）；audit 未跑。
  `write.done` warnings：“GP5 无独立 final 小节线，按 double 写出（1 处）”“反复结束次数不可读，按 x2 写出（2 处）”；`lossy=false`。
- night_dancer 同 run：`write.done.lossy_reasons`=8 个 `{code,message}` 对象；`run.finished.lossy_reasons`=8（数字）。
- `--dump --dump-level json`（kletka 3 页）：仍在 `dump/purify/` 写 `page_001..003.purified.png`（约 331–366 KB/页）与 `annotations.json`；skeleton/measure 级只写 JSON。
- `--no-review --dump`（night_dancer）：仍发 `review.render` 事件，`review_render_ms=17.748`。
- `--class P --rows tab --detect-systems --until skeleton`（kletka page1，归档 `probes/verify/tabonly*.out`）：purify 产出 7 个 `rows=[tab:5]` 系统；skeleton exit 1，仅 `E_SKELETON_FAILED: no measure crop produced`，无根因 warning。（lead 早期 old_man 探针同结论，但未归档产物。）
- `--review-group` 未校验且参与 `fs::remove_all(review_root / review_group / song)`（`pipeline.cpp:73-77`）；含 `..`/绝对路径可越界删除。本审计**未执行**危险探针。

## 3. 复核结论一览（verify-audit，12 条）

| # | 结论 | 最终判定/修正 |
|---|---|---|
| 1 | 跨小节 tie 断链 | confirmed（night_dancer 6→0，6×tie_dropped） |
| 2 | 休止/空拍不清、dead 入链 | 机制 + write 探针 confirmed；“空拍不清”仅 validate；运行时条件 |
| 3 | 单 TAB 线空 vector 下标 | confirmed 静态 UB；当前语料未触发 |
| 4 | 多行 `keep=false` 降级 | conditional；当前 P 语料全 legacy staff+tab，未触发；rests 为整格图+首行线位 |
| 5 | audit 双偏移 | conditional；137/137 staff/crop 同宽 ⇒ local_box.x=0，当前未触发 |
| 6 | rejected evidence 进 symbol mask | confirmed（night_dancer rests.evidence 571 个拒绝框） |
| 7 | `clip_header` erase 与 87/88 | erase 条件成立但**不是** 87/88 原因；87/88 = `measure_split.cpp:370-383` 尾格宽过滤丢 bar 26 |
| 8 | TAB-only 跳过 | 机制 confirmed；整页 TAB-only 是泛化报错，非静默成功；混合页才静默 |
| 9 | CLI 覆盖 config | confirmed（cfgA/cfgB SHA 相同；stitch_domain 被默认值覆盖） |
| 10 | 事件 lossy/退出码 | confirmed（write.done 数组 vs run.finished 计数；退出码 1/2/3/106/109） |
| 11 | HOLDOUT/DEV 与 truth | 重叠属实但 split_of 优先 holdout，当前不污染；无 GP5 truth，但有 audit/stitch 最小 truth |
| 12 | writers 读 `crop.time_*` | confirmed 契约违反；生产 CLI 两源相等，影响仅非 CLI/注入调用 |
