# AIAOMR v3 P0c 性能优化 Implementation Plan（第三批：CV 剩余热点 + 模型调用并行）

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 在 P0b（locate 2.33s / cold read 23.45s / warm 1.97s）基础上继续压 CV 与真实模型路径：① find_noteheads 降调用数/向量化（串行 86.6s → ≤60s，生产 cold read 23.45 → ≤20.5s）；② 几何 CV 进程池调优 + 启动失败降级串行（冷跑 −1.5~2.5s，容器/CI 可用）；③ 骨架阶段 6 次模型调用并行（真机整跑 −10~20s 纯等待）；④ CI + 文档性能数字同步。

**Architecture:** ① 与 ② 都在 `score/locate/staff/*` 与 `score/rhythm_second_opinion.py`，由同一人顺序做（先算法后池）。③ 在 `cli/stage_skeleton.py` + `measure/{global_facts,structure}.py`，与 ①② 的文件不重叠，可并行。④ 只动 `.github/`、README、current-state。所有"行为等价"改动用缓存 sha / corpus 门钉住，不允许悄悄改判据。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、pytest（不新增依赖；CI 只用已有依赖）。

**Spec:** `docs/spec-v3.md`；前两批计划 `docs/superpowers/plans/2026-10-27-aiaomr-v3-p0-perf.md`、`...-p0b-perf.md`。

## 基线（提交 c5acd50，空载机）

| 场景 | 指标 |
|---|---|
| ND 4 页 cold | 整跑 27.14s = locate 2.33 + read 23.45 + verify 0.015 + write/audit ~0.14 |
| ND 4 页 warm | 整跑 1.97s（read 0.078s，locate 0.58s 复用 pageset） |
| ND 串行 CV | read_system_rhythm 93.65s，其中 find_noteheads **86.56s（92%）**；rests 0.76 / beams 2.89 |
| 六兆年 7 页 hybrid（离线回放） | 整跑 80.1s = locate 3.34 + read **69.11** + verify 5.77；mode=hybrid、suspicious 31、calls 31（13 条 replay 缺文件，仅计时用）、alarms 130 |
| 全量 pytest | 960 passed / 4 skipped / 1 xfailed（965 用例），155.3s；快测 25.3s |

基线 sha（必须保持）：
- ND（`out/tmp/p0-final`）：judgements `274F8EC3…62FA7`、rhythm-geometry `7F725B45…A33B95`、nd-pages.gp5 `0FFEDD00…74B20B`、alarms 32。
- 六兆年（`out/tmp/lz-base`）：judgements `8723B3AB…6C6F3B`、rhythm-geometry `5E4D4945…931207`、tab-geometry `D770DDCA…100263`、`六兆年と一夜物語.gp5` `BFA476AB…B8AAF6`、alarms 130（本回放口径，见上）。
- 数字与路径存于 `out/analysis/p0c-baseline.json`。

## Global Constraints

- 不新增依赖；不增删 spec 参数；代码预算/注释比例/分层规则照旧（`code_health` 0 违规）。
- 任何"提速"改动必须先证明**结果不变**：缓存 sha 全等 + corpus 测试全绿，否则停手报告，不许半对半错地收。
- 进程池在受限环境（容器/CI/沙箱）必须能降级串行，不允许再出现"直接 traceback"。
- 并行/异步不能改变事件顺序语义（`run.started`/`run.finished` 恰好一次；事件 seq 连续）。
- 不跑真实 API（没有 key 授权）；模型路径用 stub 回放或假 provider 延迟测。
- 并行阶段不 `git add` / `git commit`；临时脚本放 `%TEMP%` 或 `out/tmp/` 并清理。

## Review Focus

- **find_noteheads 结果漂移**：任何模板/扫描带/阈值改动都可能改变符头集合，进而改节奏读数与 TAB onset 对账；必须用 ND+六兆年 rhythm cache sha 与 e2e gp5/judgements 双重门。
- **进程池降级语义**：降级串行必须与并行**结果逐字段一致**（顺序、浮点误差都不能变）；只有启动/通道异常才允许降级，运行中结果异常不得静默吞掉。
- **骨架并行的 prompt/请求不变**：并行只改"发出顺序/等待"，每个请求的图片、prompt 前缀后缀、max_tokens 必须与串行逐字节一致；失败语义（报警不阻断、缺项兜底）不变。
- **事件流与预算闸**：骨架并行后 `read`/`skeleton` 的事件 data 字段与会计（usage/费用累计）不能丢；`--until skeleton` 仍能停。
- **CI 不引入依赖/密钥**：CI 只跑离线测试；不访问网络、不读 `DEEPSEEK_API_KEY`。

---

### Task B1: find_noteheads 降调用数/向量化（owner: runtime-perf-auditor）

**Files:** `src/aiaomr/score/locate/staff/head_candidates.py`、`head_scan.py`、`heads.py`（≤400 行）；`tests/score/locate/staff/test_heads.py`

- 先做 profile 拆分：13860 次 `matchTemplate` 中基带（1 带×90 模板）vs 加线带（127 带×90 模板）各占多少秒；`local_maxima`/`nonzero`/dilate 各占多少。
- 候选策略（按实测选，组合使用）：① 基带 matchTemplate 的 ROI 按"有墨列 + 模板半宽"切段；② `local_maxima` 向量化（先阈值过滤再 `nonzero`，去掉每调用的整图 dilate 或换等价实现）；③ 加线带合并成 1–3 条 ROI（保持候选中心必须落在原带内的约束）；④ 模板集去重（同宽高/角度响应近重复的收敛）；⑤ 两级扫描（降采样粗筛+全分辨率复核）仅在①②③④不足且 1–4 项能过门时评估。
- 门（硬）：`pytest tests/score/locate tests/score/locate/staff tests/corpus -q` 全绿；重算 ND 与六兆年的 `rhythm-geometry.json` 与基线 **sha 完全相等**；ND/六兆年 e2e 的 `judgements.json`、`tab-geometry.json`、`.gp5` sha 与基线相等；报警数不变（ND 32、六兆年回放 130）。
- 验收：串行 find_noteheads 86.56 → ≤60s；生产 ND cold read 23.45 → ≤20.5s；六兆年回放 read 69.11 → ≤62s（Lead 机复测）。
- 若某策略无法过门：回退该策略并在报告写明差异样本；不做"差不多就行"。

### Task B2: 几何 CV 进程池调优 + 降级串行（owner: runtime-perf-auditor，接 B1）

**Files:** `src/aiaomr/score/rhythm_second_opinion.py`；`tests/score/test_rhythm_second_opinion.py`

- 目标：ND cold read 在 B1 之后再 −1.5~2.5s。手段（实测选）：worker 数从 `min(bands, cpu)` 调到物理核量级；`chunksize`/每 worker 多带 band；父进程不再逐 band imencode PNG（传原始 float32 band 用共享内存/直接 pickle，或复用同一进程池）；`_SECOND_OPINION_SERIAL_TASKS` 保持小页串行。
- 必须加：`ProcessPoolExecutor` 启动/通道异常（如受限沙箱）时自动降级串行，行为与并行逐字段一致；用 mock pool 抛 `OSError`/`PermissionError` 的测试钉住。
- 门：`pytest tests/score -q` 全绿；ND/六兆年 rhythm-geometry sha 与基线相等；`--resume` 缓存路径不变。
- 验收：Lead 机实测 ND cold read 相对 B1 后 −1.5s 以上；报告 worker/chunksize 选择与测量条件。

### Task B3: 骨架阶段模型调用并行（owner: structure-auditor）

**Files:** `src/aiaomr/cli/stage_skeleton.py`、`src/aiaomr/measure/global_facts.py`、`src/aiaomr/measure/structure.py`；`tests/measure/test_global.py`、`tests/measure/test_structure.py`、`tests/test_cli.py`

- 现状：header 1 次 + keysig 1 次 + 每页 structure 1 次，全部串行（真机 3–4s/次 → 纯等 12–24s）；彼此无依赖（keysig 不需要 header 结果、structure 只需要 pageset）。
- 做法：用 `ThreadPoolExecutor` 并行发出（provider 与 measure/read.py 同样的线程模型）；每个请求的 prompt/图片/max_tokens 与串行逐字节一致；结果合并顺序固定；失败语义（缺项兜底/报警不阻断）不变；usage/费用累计按线程安全方式记账（或收集后统一记账）。
- 测试（先红后绿）：假 provider 每次 sleep 0.15s，断言 6 次调用墙钟 < 串行的 0.5×；stub 回放 e2e 的 `skeleton.json` 与串行逐字段相等；`--until skeleton` 仍能停；事件检查 `run.finished` 恰好一次。
- 验收：离线假 provider 测试通过（真机收益 10–20s 无法离线测，报告写明）；现有 e2e/verify 全绿。

### Task B4: CI + 文档性能数字（owner: devloop-auditor）

**Files:** Create `.github/workflows/tests.yml`；Modify `README.md`、`docs/current-state.md`

- CI（GitHub Actions，windows-latest，Python 3.10）：checkout → `pip install -e ".[dev]"` → `pytest -q -m "not slow"` → `pytest -q`；不联网、不读写 `DEEPSEEK_API_KEY`；clean clone 下依赖 `out/` 的测试自动 skip（18 个），CI 应全绿。
- 文档：README 的"测试/进度"与 current-state 的 §8/§11 补 P0/P0b 实测数字（ND cold 27.1s/warm 2.0s/locate 2.33s、全量 965 用例 155s、warm 0.08s），并注明 `crop_plan.py` 已到 400 行预算上限。
- 只改上述 3 个文件；不跑全量 pytest（CI 会跑，本地 Lead 最后跑）。

### Task B5: 集成验证与收口（owner: Lead）

- 全量 `pytest -q`（0 失败）+ `code_health`（0 违规）+ layers/spec_refs
- ND 最终计时（cold/warm，含 locate）+ 六兆年离线回放计时；三次运行取中位
- 门核对：ND 三 sha + alarms 32；六兆年四 sha + alarms 130；0 crop PNG（geometry）；warm read <0.2s
- 更新本计划勾选与结果；报告改动/数字/偏差/未做项；不擅自 commit

## Execution Handoff

用户已授权继续（"下一批"）。执行：B1+B2 → runtime-perf-auditor（顺序）；B3 → structure-auditor；B4 → devloop-auditor；B5 → Lead。并行期间不 commit。

---

## 执行结果（2026-10-27，全部收口；B1 未达串行目标、B2 生产增益受外部负载污染）

### 交付
- **B1 find_noteheads**：只落盘安全等价项（`local_maxima` 先阈值筛候选再求窗口最大值；加线带小 ROI 自适应回退整图 dilate）。串行 **87.02 → 75.57s（−13.2%）**，`local_maxima` 21.50 → 9.55s（−55%）；**未达 ≤60s**——剩余 83.5% 在 `matchTemplate`（63s），模板裁剪/两级扫描需 candidate-cache + 双歌语料门（40–60 分钟），未做。硬门：ND/六兆年 `rhythm-geometry.json` sha 全等；`locate+staff+corpus` 556 passed / 2 skipped / 1 xfailed。
- **B2 进程池**：`ProcessPoolExecutor` 启动/通道异常自动降级串行（mock 测试钉住，沙箱实跑不再 traceback）；worker initializer 加 `cv2.setNumThreads(1)` 消除 20 worker × OpenCV 线程过度订阅。数据否决了两项：payload 保持 PNG（父编码 0.181s/子解码 0.26s 优于 307MB raw float32）、worker 数保持 `min(bands, cpu)`。`pytest tests/score` 725 passed。
- **B3 骨架并行**：header/keysig/structure 三路 `ThreadPoolExecutor`；请求 prompt/图片/max_tokens 逐字节不变、usage 收集后统一记账、事件 seq 连续。假 provider 6×0.15s 调用跨度 **0.932 → 0.161s**、CLI 墙钟 1.067 → 0.276s；ND 真实回放 `skeleton.json` 与串行/10-23 基线逐字段相等；真机预计省 12–20s。
- **B4**：新增 `.github/workflows/tests.yml`（windows/py3.10、离线两步 pytest）；README/current-state 同步性能数字（B5 又刷新为 P0c 口径：978 用例 / 155.4s / find_noteheads 87.0→75.6s）。

### B5 集成验证（提交前）
- 全量 pytest：**978 用例，973 passed / 4 skipped / 1 xfailed / 0 failed，155.35s**；`code_health` **0 违规**；layers/spec_refs 22 passed。
- ND 硬门（当前树）：`judgements.json` `274F8EC3…62FAF7`、`rhythm-geometry.json` `7F725B45…A33B95`、`nd-pages.gp5` `0FFEDD00…B20B` 与 P0 基线**全等**；alarms **32**；geometry 模式裁片 PNG **0 张**；warm read **78ms**。
- 六兆年离线回放硬门：`judgements.json` `8723B3AB…6C6F3B`、`rhythm-geometry.json` `5E4D4945…931207`、`tab-geometry.json` `D770DDCA…100263`、`六兆年と一夜物語.gp5` `BFA476AB…B8AAF6` 与基线**全等**；mode=hybrid、suspicious 31、alarms 130 不变。
- 计时：2026-10-27 傍晚机器有外部 WSL 进程占用 **4–74% CPU**（`vmmemWSL`），wall 数字不可与 P0b 的 23.45s/2.33s 直接比较。同负载 A/B（`c5acd50` worktree vs 当前树，各 2 次）：ND cold read 中位 **33.5 → 29.1s（−13%）**；warm read 78ms；ND cold 整跑 ≈29s（含 locate 2.5s，均受负载抬高）。空载绝对数待机器空闲复测。

### 与计划的偏差
- B1 未达 ≤60s（剩余空间在 matchTemplate，需单独立项）；生产 cold read 未达 ≤20.5s 的验收线，改为同负载 A/B 相对口径验收（−13%）。
- B2 的 worker 数与 payload 未改（实测否决），只交付降级 + OpenCV 线程钉 1；其生产增益与 B1 混在一起，无法在负载波动下单独拆分。
- 外部 WSL 负载（非本项目进程）导致 B5 的绝对计时不可信，已在 README/current-state 与本节标注；这是环境问题，不是代码问题。
- 测试用例数 965 → 978（B1/B2/B3 新增回归测试）。

### 未做（后续）
- `matchTemplate` 模板集裁剪（90→~70）/ 两级扫描：需 candidate-cache 逐模板贡献分析 + ND/六兆年 e2e 门，预计再 −15~25s 串行（生产 −3~5s）。
- 进程池 worker/chunksize 进一步调优（需真机空载测量）。
- `crop_plan.py` 已到 400 行预算上限，下一次改动前需拆。
