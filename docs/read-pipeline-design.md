# read 阶段并发与设备设计契约（2026-11-09）

> **2026-11-09 晚修订**：GPU 代码因包体约束（发布包 ≤500 MB）已整体移除；本文件中 C1/C2 的 GPU 部分
> （单 GPU 上下文、`ncc_peaks` GPU 实现、peaks payload）**暂缓**，作为将来重启时的设计参考。
> **仍然有效**：C4 重叠契约、C5 可观测、C6 缓存与版本，以及 §4 回落矩阵中与 CPU 相关的条目。
>
> 用途：T22（真实重叠）与 read 并发改造开工前的**前置契约**。两份实现都必须遵守本文；
> 与规格冲突时以 `docs/spec-v3.md` 为准（本文只细化 read 阶段的并发/可观测设计，不改判据）。
> 背景教训：T9 的"池 + 父进程 TAB 重叠"当初只写成了实现顺序，没有写成可验收的契约，导致实测
> read ≈ 池 + TAB 的**加法**（20.8 s）而不是 max（~13 s）。

## 1. 目标与非目标

- 目标：read 阶段的并发结构**可验收**——任一时刻只有一个 GPU 上下文、父进程与池/GPU 真正流水、
  所有等待点可计量；GPU/CPU 两路径产物逐字段等价。
- 非目标：不改任何业务判据/阈值；不引入深度模型；不做跨阶段重排（locate/skeleton 结构不动）。

## 2. 当前结构事实（2026-11-09）

- 几何 CV 在 `ProcessPoolExecutor`（spawn，14 worker）里跑；worker 内 `read_system_rhythm` 的
  `head_scan` base band NCC 占 child CPU ~72%。
- 父进程同时跑 plan + TAB 两遍链（81 裁片字形扫描，~9.3 s），设计意图是与池重叠。
- GPU 约束（spec §1.8）：上下文不得每 worker 一份 → GPU 只能集中在主进程专职线程或 1 个专职 GPU 进程。
- 实测：read 20.8 s ≈ 池 12.5 + TAB 9.3（部分重叠）；这是要修的核心。

## 3. 契约条款（编号，测试可引用）

### C1 单设备单上下文

- GPU 上下文只在**主进程的专职 GPU 生产者线程**（A′）或**1 个专职 GPU 进程**（A″）里创建；
  spawn worker **禁止** import GPU 后端（由测试断言 `import` 图与 `sys.modules`）。
- 每次 run 至多一次 `create_backend()`；初始化失败 → 整个 run 走 CPU，不再重试。

### C2 设备无关算子接口

- 唯一接口：`ncc_peaks(band, templates, floors, window) -> BasePeaks | None`。
- CPU 实现（现有 `scan_band` + `_local_maxima_sparse`）与 GPU 实现（`gpu_backend.compute_peaks`）
  必须共用：阈值比较、tie/排序（模板序 × row-major、同分取先出现）、`candidates_from_peaks` 重建、
  `recheck_borderline` 策略。**禁止两份候选筛选/排序实现**。
- `None` 表示"该 band 设备不可用/校验失败"→ 调用方必须能走原 CPU 路径（逐 band 粒度回落）。

### C3 版本化 payload ABI

- `BasePeaks` 传输信封：`magic + abiVersion + templateCount + box(h,w) + window + checksum +
  arrays(templateIndex int16, y int32, x int32, score f32, borderline mask)`。
- 解包方校验全部字段；任一不符 → `bad_payload` 回落（该 band CPU 重算），不得崩溃或静默错用。
- ABI 变更必须 bump `abiVersion`；payload 不落盘、不进缓存、不改 `System`/缓存格式。

### C4 重叠契约（read 的关键）

- read = 生产者流水：每个系统独立化，GPU 生产者**算完一个 band 就 submit 一个 worker 任务**，
  不"先全算后提交"。
- 父进程的 plan/TAB 任务与池/GPU 并行；`collect` 只 join 未完成结果，**不得**在提交后插入同步等待
  （crop 渲染、plan、TAB 都必须在 GPU/池工作期间进行）。
- 硬性验收：`read_wall ≤ max(池/GPU 关键路径, 父进程任务) + 1.0 s`；由 T21 时间线报告给出三项实测值。

### C5 可观测优先

- 必测时间点（metrics/事件，debug 级也可，但必须存在于代码）：`read.submit.first/last`、
  `read.pool.first_done/all_done`、`read.gpu.init/band_done`、`read.tab.plan_start/end`、
  `read.scan.start/end`、`read.collect.start/end`、`read.wall`。
- 每个回落点发 `gpu.fallback`（reason 见 spec §10.4）；不改变退出码/产物。
- 没有时间线数据的优化不得作为验收依据（禁止"理论上应该重叠"）。

### C6 缓存与版本

- GPU/CPU 共用同一缓存键（产物等价）；缓存信封必须含 `version + inputSha256 + layoutKey`
  （已有页面/号链/骨架/画像/class-5 信封沿用）。
- 算子/检测器代码变化必须 bump 对应版本；GPU 路径不得产生"只有 GPU 能读"的缓存。

## 4. 失败与回落矩阵

| 情况 | 行为 | 事件 |
|---|---|---|
| 无 GPU / 无 cupy / `--no-gpu` / `AIAOMR_GPU=0` / `CUDA_VISIBLE_DEVICES=-1` | 启动廉价探测即判 CPU，不 import cupy | `gpu.fallback`(disabled/no_device/no_backend) |
| 后端 init 失败 / OOM | 该 run 走 CPU；已提交 band 结果保留 | `gpu.fallback`(init_failed/oom) |
| payload 校验失败 / borderline 复核异常 | 该 band 走 CPU 重算；其余 band 不受影响 | `gpu.fallback`(bad_payload) |
| GPU 结果与 CPU 复核不一致（borderline 之外） | 该 band 回退 CPU + warning（首版加断言式日志） | 同上 |

## 5. 验收门（每个实现任务都必须过）

1. 四曲 16 artifact sha：GPU 路径 vs `--no-gpu` 路径互等；CPU vs golden 等；
2. heads 逐字段：ND 27 系统、六兆年、gallery、class-5 页 1；
3. 两跑确定性：同输入 GPU 两跑逐字段相同；
4. 无 GPU 机器：全量 pytest 绿（GPU 用例 skipif）；`import aiaomr.cli` 不 import cupy；
5. 性能：`read_wall` 达到任务门槛（G3b ≥20%；T22 max 化；10 s 计划里各里程碑数）；
6. 事件流：seq 连续、run.finished 唯一、回落不改退出码。

## 6. 开工前评审清单（G3b/T22 每次改 read 都要对一遍）

- [ ] GPU 上下文是否只有一处创建？worker 是否可能 import 后端？
- [ ] 是否只替换 `base band NCC + local maxima`，其余检测器 CPU 原样？
- [ ] Candidate 重建/排序/tie 是否仍只有一份共享实现？
- [ ] payload ABI 是否版本化 + 全字段校验 + `bad_payload` 回落？
- [ ] 提交后是否有同步等待点（渲染/plan/TAB）？在哪、多长？
- [ ] 所有等待点是否有计时？`read_wall ≤ max(...) + 1.0 s` 是否实测？
- [ ] 四曲 sha / heads / 两跑确定性 / 无 GPU CI 是否都过？
- [ ] 缓存是否与 CPU 共用键、是否 bump 版本？

## 7. 已知欠账 → 任务映射

| 欠账 | 任务 |
|---|---|
| `select_device` 在 run 启动真实 init GPU（warm 回归） | **G3b 第一项**：改 cheap probe，`create_backend()` 只在 read 阶段 |
| read 重叠只是"提交顺序"、无验收 | **T22**（T21 数据先行） |
| TAB 父路径 9.3 s 串行 | **T26** |
| 90 模板全扫、GPU 10.8 s 串行 | **T25/T27** |
| read 无可观测时间线 | **T21**（audit）→ 落地为 C5 的常驻计时 |
| GPU 缓存/版本策略未定 | 本文 C6；G3b/T22 实现时遵守 |
