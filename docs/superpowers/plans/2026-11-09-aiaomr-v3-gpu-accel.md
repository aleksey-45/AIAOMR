# AIAOMR v3 GPU 加速（默认开启）Implementation Plan

- 日期：2026-11-09
- 状态：**调查完成，待实施**。策略已生效（spec §1.3/§1.4/§1.8、`AGENTS.md` 红线），代码尚未接线，现网行为仍全程 CPU。
- 决策来源：用户 2026-11-09「GPU 优化成为默认选项，没有 GPU 时才不用」；据此把 `docs/plan-v3.md` D2 / §20-C 的「不上 GPU」改为「GPU 默认开启、无 GPU 静默回落 CPU」。
- 上游：`docs/spec-v3.md` §1.3/§1.8；热点与并行架构数据见 `2026-11-09-aiaomr-v3-perf-fix.md`（T13）。
- 硬约束（不变）：GPU 只用于**纯几何 CV**；深度模型 / AGPL / litellm 仍禁用；GPU 依赖只进可选 `gpu` extra、懒加载、不得进入 CLI 启动链；无 GPU 必须静默回落且产物等价。

---

## 0. 一句话结论

有 GPU 就用、没有就回落 CPU，策略本身不复杂；**复杂的是"用 GPU 换到多少墙钟"**。调查结论：唯一有收益潜力的加速点是每系统几何读数里的模板匹配（`matchTemplate` 占该阶段 CPU 约 72%），而本机 cv2 的 OpenCL 路线实测**更慢**，CUDA 路线要新增可选依赖并改进程模型。所以先做 G1 探针，用等价性 + 加速比说话，再决定是否产品化；G2（探测/回落骨架）无论如何都要做。

---

## 1. 环境实测（2026-11-09，本机）

| 项 | 实测 |
|---|---|
| GPU | NVIDIA GeForce RTX 3060 Laptop GPU，6144 MiB，驱动 572.83 / CUDA 12.8（`nvidia-smi` 可见，0% 空闲） |
| OpenCV | `opencv-python-headless 5.0.0.93`；`cv2.cuda.getCudaEnabledDeviceCount() == 0`——pip wheel 不带 CUDA |
| CUDA toolkit | **未安装**：`nvcc` 不在 PATH、`CUDA_PATH` 为空、无 `NVIDIA GPU Computing Toolkit\CUDA` 目录 |
| numba | 0.68.1 已装（`perf` extra），但 `numba.cuda.is_available() == False`（缺 CUDA toolkit / cuda-bindings） |
| 其他后端 | `cupy` / `torch` / `onnxruntime` 均未安装 |
| OpenCL | `cv2.ocl.haveOpenCL() == True`，默认设备 = 本机 RTX 3060（无需新依赖） |

结论：**当前没有任何可直接使用的 GPU 加速后端**；两条候选路线要么装 CUDA toolkit/组件（CuPy / numba-cuda），要么用 OpenCV 自带 OpenCL（零依赖，见 §2）。

## 2. 实测：OpenCL（零新依赖）路线不可行

600×3000 uint8 灰度带 + 40×40 模板，`cv2.matchTemplate`，20 次均值（先 warm 一次）：

| 场景 | CPU（numpy 数组） | OpenCL（`cv2.UMat`） | 结论 |
|---|---|---|---|
| `TM_CCOEFF_NORMED`，真实墨迹风格带 | 43.11 ms | **119.48 ms** | OCL 慢 2.8× |
| `TM_CCORR`，同上 | 15.26 ms | **113.51 ms** | OCL 慢 7.4× |
| `TM_CCOEFF_NORMED`，随机噪声带 | 32.20 ms | **106.40 ms** | OCL 慢 3.3×，逐位置最大差 **0.00252** |

两点否定理由：① 在 NVIDIA 的 OpenCL 驱动上 cv2 T-API 的 matchTemplate 比 CPU 慢 2.5–7×（即使把带子常驻 GPU，单次执行仍更慢）；② 数值不一致到 0.0025 量级，会翻动 0.70/0.55 这类分数阈值的判定，违反 §1.8 的产物等价要求。**不走 OpenCL 路线**，不保留开关。

## 3. 热点、收益上限与集成点

来自 perf-fix T13（ND 真实 27 系统、`--until read`，14 worker 的 spawn 进程池）：

- 可 JIT 的 Python 循环合计只占约 12% 串行 CPU（所以 CPU numba 已判负）；**matchTemplate 占 72%**，全部是 cv2 C 代码。
- 几何任务粒度 = **系统带**：`score/rhythm_second_opinion.py::submit_geometry` 把每个系统的谱线带 PNG + System JSON 交给 `ProcessPoolExecutor`（spawn，`max_workers = min(系统数, cpu*3/4)`），worker 里 `read_system_rhythm` 调 `score/locate/staff/head_scan.py`（NCC，约 630 次匹配/系统）与 `score/locate/tab/digit_scan.py`（CCORR）。
- 墙钟口径：ND 冷跑 27.5 s（locate 2.19 / skeleton 0.69 / **read 20.83**），且 ND 读小节模型调用 0 次——**read 阶段基本全是本地几何**。
- 粗算上限：matchTemplate 占 72%，若 GPU 批处理把这段做到 1/10，单系统约 5 s → 1.8 s，read 20.83 s → 8 s 量级；实际受 GIL、H2D/D2H、批量调度与 worker 数影响，**必须 A/B 实测，不能按理论值验收**。
- 候选加速范围（按收益排序）：① `head_scan` 的 NCC（主战场）；② `digit_scan` 的 CCORR；③ `_local_maxima_sparse` 等小算子——暂不搬，收益 <1.25 s 上限（T13 已证）。
- 架构约束：GPU 上下文不能在每个 spawn worker 各建一份（14 个 context × 数百 MB 显存，6 GB 卡直接爆；T13 已量过 numba import 的 worker 启动成本）。GPU 模式必须走"单上下文 + 批处理"，这会同时改并行结构（T14 线程池思路可复用：cupy 运算释放 GIL）。

## 4. 依赖候选（G1 前不定案）

| 候选 | 许可证 | 本机安装路径 | 风险 |
|---|---|---|---|
| **CuPy** `cupy-cuda12x==14.2.0` | MIT | PyPI 有 `cp310-win_amd64` wheel（98.9 MB）；要求 numpy≥2.0,<2.6（本仓 2.2.6 兼容）+ `cuda-pathfinder`；本机无 toolkit，需 `cupy-cuda12x[ctk]` 从 PyPI 拉 CUDA 组件（数 GB），或用户自装 CUDA Toolkit 12.x | NCC 要自己实现（FFT/直接卷积），浮点等价性需门；依赖体积大 |
| numba-cuda 0.30.4 | BSD-2 | win wheel 约 1.9 MB；`[cu12]` 额外拉 cudart/nvcc/nvrtc；`numba` 已在 `perf` extra | 官方已进维护模式，推荐迁移 numba-cuda-mlir；自写 kernel 成本更高 |
| OpenCV + CUDA（自编译） | Apache-2.0 | 无官方 wheel | 不可接受（构建/分发成本） |
| OpenCL（`cv2.UMat`） | — | 零依赖 | 实测更慢（§2），否 |

推荐：**G1 用 CuPy（MIT）** 先验证批量 NCC 的等价性与速度，numba-cuda 仅作备选；`[ctk]` 还是"要求前置 CUDA toolkit"由 G1 报告的安装体积/启动耗时数据决定。

## 5. 默认开关与回落契约（G2 实现，spec §1.8）

- **探测顺序**：显式关闭（flag/config/env）→ 驱动与设备可见 → 后端懒导入 → 小算子自检（一次真实 NCC）→ 固定设备。任一步失败/超时 → CPU + `warning`，退出码与产物不变。
- **参数**：`compute.device = auto|cuda|cpu`（默认 `auto`，放进 `configs/default.toml` 并登记 §5.1）；CLI `--no-gpu`（登记 §2.10）；环境变量 `AIAOMR_GPU=0` 作为逃生口。实现前不得先加参数（配置校验会拒未知键）。
- **事件/指标**：`gpu.detected`（info）、`gpu.fallback`（warning，带原因：`no_device`/`no_backend`/`init_failed`/`oom`）、`metrics.json` 记录实际设备与后端版本（§8.2/§10.4 登记后再写）。
- **不变量**：探测、回落、加速失败**不改变**任何业务判据、阈值、IR、`.gp5`、报警与退出码。
- **测试**：无 GPU 机器（CI/本机默认）全量 pytest 必须全绿；GPU 路径全部 `skipif`；回落注入两种——`AIAOMR_GPU=0` 与"伪造后端 import 失败"。

## 6. 任务

### G1（R&D，Lead；写作用域 `out/tmp/gpu-probe/`，不改产品代码）

- 在隔离环境装 CuPy（记录下载体积、import 耗时、显存占用），实现批量 NCC 原型：一个系统带的 630 次多尺寸/多角度匹配一次批处理，对比 CPU `cv2.matchTemplate` 的**候选集与阈值判定**。
- 真实样本：ND / 六兆年 / 打上花火 的系统带（`out/<song>/` 已有产物可直接用），至少 10 个系统。
- 判据（三条全过才产品化）：
  1. 等价：逐系统 CPU 与 GPU 的候选集合一致、阈值判定零翻转；分数最大差 ≤1e-3（超出则改用"GPU 出候选 + CPU 局部复核"方案再测）；
  2. 速度：匹配阶段（含 H2D/D2H）≥5×；
  3. 端到端：`--until read` 同负载 A/B 墙钟收益 ≥20%（ND 为准，另跑一首确认方向）。
- 产出：`out/tmp/gpu-probe/REPORT.md` + 探针脚本；**负结论也算完成**（照 T13/T15 惯例记录，保留 G2 骨架、暂不产品化）。

### G2（geometry-owner）探测/回落骨架（无前置，可与 G1 并行）

- 新模块 `score/locate/compute.py`（目录/模块登记 spec §1.5/§1.6）：设备探测、后端选择、警告事件、回落；只做基础设施，**不放任何业务判据与阈值**。
- 参数/flag/事件按 §5 的契约登记（§5.1/§2.10/§8.2/§10.4 + `configs/default.toml` + 配置校验测试）。
- GPU 依赖在 G1 定案前**不落** `pyproject.toml`；G1 选型确定后，按 AGENTS 红线三处同时登记（pyproject / spec §1.4 / AGENTS）。
- 门：无 GPU 全量 pytest 全绿；四曲 16 artifact sha 全等；冷/热跑不劣化 >2%（探测走 CPU 路径必须 no-op）；`--no-gpu` 与缺包注入均回落。

### G3（page-owner，gate：G1 正结论）几何 GPU 调度化

- 方案二选一（G1 报告给数据后定）：A 单 GPU 上下文 + 线程池（cupy 释放 GIL，复用 T14 思路）；B 系统批队列 + 单 GPU 进程。
- 把 NCC/CCORR 批处理接进 `read_system_rhythm` 的调用点；CPU/GPU 两条路径共享同一份候选筛选、阈值与排序逻辑（禁止两份实现）。
- 门：四曲 16 artifact sha 全等；ND `--until read` 同负载 A/B ≥20%（不达标回滚，只保留 G2）；显存峰值 ≤4 GB（6 GB 卡要留桌面余量）；class-5 第 1 页指标不降。

### G4（Lead）默认开启与验收

- 默认 `auto`；有 GPU 机器跑全量 pytest + 四曲 e2e + class-5 页；无 GPU 机器/CI 全量；README、`docs/current-state.md`、spec §8.2/§10.4 同步。
- 门：GPU 机器 read 阶段墙钟收益 ≥20%，四曲 16 artifact sha 全等、审计 0/0 与交付语义不降；无 GPU 机器全绿；`gpu.fallback` 在无 GPU 时的行为与现在逐字节一致（除新 warning 事件）。

## 7. 风险与止损

- **浮点翻转判定**：GPU 与 CPU 的 NCC 分数差可能翻动阈值 → 只允许"容差内决策一致"，必要时对 GPU 候选做 CPU 局部复核（仍远快于全量 CPU）；等价门不过就停，不调阈值迁就。
- **6 GB 显存 + 桌面占用**：批大小按可用显存动态上限，OOM 回落 CPU 并记 warning；不得把 OOM 变成失败退出。
- **笔记本 3060 功耗/温度墙（实测 80°C）**：收益不稳定，以同负载 A/B 为准，不以微基准为准。
- **依赖体积与启动成本**：`[ctk]` 是 GB 级安装；只在 GPU 分支懒加载，CLI 启动链与离线测试不得触发 import。
- **与 14 进程池争抢**：GPU 模式下 worker 数、带宽与 CPU 预/后处理要重新定标，可能抵消收益——G1/G3 的 e2e 门就是止损线。
- **不可牺牲**：阈值/判据、报警与交付语义、离线回放、成本口径、`--resume` 幂等。

## 8. 待决（G1 后由 Lead 定）

1. 后端：CuPy vs numba-cuda（看 G1 等价性与速度数据）；
2. CUDA 供给方式：`gpu` extra 带 `[ctk]`（一键但数 GB）vs README 要求前置 CUDA Toolkit 12.x；
3. 进程模型 A（线程池共享上下文）vs B（单 GPU 进程批队列）；
4. `gpu` extra 是否写进 README 默认安装命令（默认安装必须仍能在无 GPU 机器跑通）。
---

## 附：G1 结果与选型决策（2026-11-09 晚，task-18 + task-19）

### 结论：CuPy-only 达标，选 CuPy 作默认 GPU 后端

| 项 | 数值 |
|---|---|
| 实现 | im2col + cuBLAS GEMM（不用 RawKernel，也不用 cupyx.scipy.signal）：H2D → 按 8 行 im2col → 一次 GEMM 算 90 模板分子 → fp64 积分图逐 shape 分母 → 阈值 + 稀疏邻域最大值 → 只 D2H 稀疏 peak |
| ND band（321×4152，90 模板，warm 中位 5 次） | **367–490 ms** vs CPU 单线程 2054–2505 ms → **4.2–6.6×**（门槛 ≤683 ms，余量 1.4–1.9×） |
| 组件 | numerator 254–348 ms + peaks 116–150 ms |
| 显存 | pool peak **469 MiB used / 1275 MiB pooled**（<2 GB） |
| 正确性 | 定义域响应 maxdiff 7.41e-5；GPU 111 peak 与 CPU 非退化 peak **111/111**；**13/13 band 的 heads 逐字段全等**（ND×3、六兆年×6、gallery×2、class-5×2；score 差 ≤1.7e-6）；两跑 peak 逐元素相同 |
| class-5 deg17（155×2212） | **69–150 ms，7.5–8.2×**，heads 相等；需 `COND_STD=0.02`（窗口 std 下限）过滤视频近零方差噪声峰（未过滤 1.44M peaks → 过滤后 346/554，heads 不变） |
| 跳过/回落 | `CUDA_VISIBLE_DEVICES=-1` → 打印 SKIP、exit 0；无 GPU 走 CPU |

### 重要更正：CuPy 并不省安装体积

本机 venv 实测 `cupy 149 MiB + nvidia 运行时 2,265 MiB = 2,416 MiB`，与 torch 2.5 GB 同量级。
选 CuPy 的理由是**单一后端、无 DL 框架、后续可用 RawKernel 继续压 0.40→0.25 s**，不是体积。
且 CuPy 在无 CUDA toolkit 的机器上仍需 `[ctk]`（NVRTC/头文件；Lead 首次探针在未装 ctk 时连
`cumsum` kernel 都编译失败），所以 **gpu extra 的安装说明必须写清这一点**。

### 决策

1. **后端**：CuPy（MIT）为默认/唯一产品后端（G3 用）；torch 仅作评估用第二后端，不进产品依赖。
2. **进程模型**：单 GPU 上下文只在主进程/专职 GPU 进程；peaks 塞进 `_read_task` payload；
   GPU 阶段与进程池流水重叠（G3 实测 A/B 定）。
3. **收益预期（G3 门槛）**：ND `--until read` 同负载收益 ≥20%（CuPy 每 band 0.40 s ×27 ≈ 10.8 s，
   与池重叠后目标 read 20.83 → ~11–13 s）；若要把 read 再压 4–5 s，可再评估 torch 第二后端。
4. **待登记**：`COND_STD` 进 `docs/detectors.md`（class-5/近零方差窗口过滤，需四曲 sha 钉住）；
   gpu extra 版本/安装方式在 G2/G3 后与 pyproject/spec §1.4/AGENTS 同时登记。
---

## 附：G3 集成设计结论与 Lead 决策（2026-11-09 晚）

设计文档（453 行，含精确行号/实测）：`out/tmp/gpu-proto/G3-design.md`。要点：只替换
`head_candidates.py` 的 base band `scan_band`（child CPU ~72%）；ledger 带、accept/NMS、heads/measure、
stems/beams/flags/dots/ties 全留 CPU；Candidate 由共享 `candidates_from_peaks` 从稀疏 peak 重建
（模板序×row-major、score 用 GPU 值、floor 边界 ±2e-3 → cv2 精确复核）；`_read_task` 加 peaks blob
（ND ≤2.2KB、class-5 ≤6KB，不落盘）；调度 A′：专职 GPU 生产者线程逐系统算完即 `pool.submit`，
与 T9 plan+TAB 重叠；回落矩阵覆盖无 GPU/无 cupy/显式关闭/visible=-1/init/OOM/payload 校验失败。

**Lead 决策（2026-11-09）**：

1. **事件契约**（已写入 spec §10.4）：`gpu.detected` 只在**真实后端初始化成功后**发（至多一条）；
   启动时廉价探测可发 `gpu.fallback`（`disabled`/`no_device`/`no_backend`，不 import 后端）；
   read 阶段初始化/使用失败发 `gpu.fallback`（`init_failed`/`oom`/`bad_payload`）。因此 G2 的
   "run_command 里 select_device→注册 CuPy 工厂"不成立，改为：run 启动只做 cheap probe，
   **CuPy import/init 放到 read 阶段**（warm 1.5 s 不被 2.55 s import 破坏）。
2. **新增 reason** `bad_payload`（mid-run peaks 校验失败）→ 已进 §10.4/REASONS；回落只影响该 band。
3. **borderline 复核默认开**（±2e-3 → 涉及模板 cv2 精确复核；可配置关闭，默认 on）。
4. **gpu extra 登记**：`gpu = cupy-cuda12x==14.2.0`，`gpu-ctk = cupy-cuda12x[ctk]==14.2.0`；
   默认安装不含；README 写清无 CUDA Toolkit 需 gpu-ctk（约 2.4 GB）。已同步 pyproject/
   spec §1.4/AGENTS 红线。

**任务拆分**：

- **G3a（page-owner）**：`score/locate/staff/gpu_backend.py` + `compute.py` 后端工厂登记 +
  `candidates_from_peaks` + GPU local maxima/`_COND_STD` + 单测（skipif、CPU 等价、回落）；
  只做后端与纯函数，**不接线管线**。
- **G3b（page-owner，gated on G3a）**：`rhythm_second_opinion.py`/`stage_read.py` 的 A′ 调度、
  peaks blob payload、worker 跳 base scan、e2e A/B ≥20%、四曲 16 sha。
---

## 附：发布约束（2026-11-09 追加）

GPU **不进默认发布包**：默认 wheel/sdist 无 CUDA 依赖；`gpu` extra = `cupy-cuda12x`（≈100 MB wheel）+
用户自备 CUDA Toolkit 12.x；**不发布 `[ctk]` 变体**（2.4 GB，已从 pyproject 移除）。
因此 G3b/G4 的验收与发布承诺以 **CPU 路径**为基线（见 `2026-11-09-aiaomr-v3-10s.md` §6）；
GPU 路径只在"用户已装可选 extra"时生效，自动探测、静默回落、产物等价。
