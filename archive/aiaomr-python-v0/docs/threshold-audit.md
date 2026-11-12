# 阈值审计：像素、deg、比例与 magic

> 2026-11-07：§5.2 的调参值明细已迁入 [detectors.md](detectors.md)（含来源/回归样本）；本文保留阈值审计方法与历史记录，不再逐条重复。

> 本文是**审计记录与改造建议**，不是规范。字段名、错误码、参数值以 [`docs/spec-v3.md`](spec-v3.md) 为准；本文与规范冲突时，以规范为准。
>
> 审计基线：commit `d375328`（2026-10-19）。全量测试 `pytest -q`：152 passed, 2 skipped, 1 xfailed。文中代码行号都基于这个基线。
>
> **2026-10-19 后续变更**：`score/locate/` 已按带拆成 `staff/` 与 `tab/`；`measure/tab_digits.py` 迁到 `score/locate/tab/digits.py` 并改成扫描法（不抹弦线）。本文提到 `tab_digits.py` / `locate.systems.py` 的行号与原型行为只代表审计当时，现状见 `docs/spec-v3.md` §1.5 与 `docs/current-state.md` §4。
>
> **2026-11-10 注**：`cli.py` 已拆成 `cli/` 包（骨架裁图现在是 `cli/crops.py::header_crop`）；`keysig_crop` 已随死代码清理删除（I7 中"调号裁片"一条不再适用）。本文其余条目仍是历史记录，不逐行刷新。
>
> 本文没有改动任何代码与规范。

## 0. 为什么写这份文档

定位层、裁片层、骨架裁图里散落着大量数字：有的是函数签名的默认值，有的是 TOML 里注册了却没有任何代码读的参数，有的是换到高分辨率页面后直接失效的经验值。它们都被归成了同一类问题——"magic number"。

但这个归类太粗。前两轮口头讨论出过一个错误倾向：**把所有数字都换成 deg（谱线间距）的倍数**。这个倾向是错的：

- R-03 只约束"与谱面几何尺度相关的行/列投影判据"，并不要求所有数字都跟着分辨率缩放；
- 抗锯齿合并容差、灰度切分、provider 接口上限、模型可读下限，本来就是像素/灰度/接口事实；
- 有些判据按 deg 写反而更错——本文第 3 节有一个可复现的反例。

所以本文把两个问题拆开：**单位形式**（px / deg / 无量纲比例 / 灰度）与**依据**（推导 / 标定 / 规格 / 测试）。前者决定它会不会随分辨率漂移，后者决定它是不是 magic。进 TOML 只让它是"可调参数"，不改变它是不是 magic。

## 1. 结论摘要

1. **真正该删的 magic 有 9 处**（"X 桶"）：凭空发明的间距、无推导的厚度代理、无理由的缩放容差、错误兜底、重复计算。它们不需要参数化，直接删。
2. **图像路径上有 6 个"假旋钮"**：TOML 有、`Config` 解析了、`tests/kernel/test_config.py` 断言了，但业务代码从不读。把范围扩到全部 30 个配置键后，**实际只有 12 个驱动行为**，其余 18 个不驱动（§5.10）。2026-10-19 已按"固定值写死、假参数删除"处置：30 键 → 11 键，见 §12。
3. **有 3 处按"分辨率自适应"写是错的**：抗锯齿合并、列合并、TAB 取样带 padding。deg 化会在低 deg 页缩水、高 deg 页放大。厚度上限更是实测在 deg≈35 的页上失效。
4. **有 7 条规格缺口**：R-02 的 px 与 R-03 冲突；R-04 的 0.45 规则没实现；R-06 的 64 MP 切片没实现；R-07 的错误码没抛；`min_deg_eff` 的 WARN 没有事件载体；L2 从不读 provider caps；骨架裁图绕过像素预算。
5. **"进参数表"不等于"消除 magic"**。一个阈值只有满足四种依据之一才算有据：推导、标定、规格、测试。当前的多数可调阈值连"单位形式"都没写清，标定状态更是空白。
6. **需要先改规范、再由代码跟进**：R-03 措辞要区分"几何判据"与"栅格化事实"；spec §5 参数表建议拆成"可调参数表 + 固定常量表"。这两件事只能由 Lead 做。

## 2. 审计方法与口径

### 2.1 扫描范围

| 类别 | 文件 |
|---|---|
| 定位层 | `src/aiaomr/score/locate/systems.py`、`bars.py`、`page.py`、`crops.py` |
| 裁片层 | `src/aiaomr/measure/crop_plan.py`、`tab_digits.py`（原型） |
| 骨架裁图 | `src/aiaomr/cli.py` 的 `_header_crop` / `_keysig_crop` |
| 配置 | `configs/default.toml`、`src/aiaomr/kernel/config.py` |
| 模型能力 | `src/aiaomr/providers/deepseek_flash/caps.py` |
| 审核工具 | `tools/review/overlay_boxes.py` |
| 冻结探针 | `scripts/p0_probe.py` |
| 排除 | `tests/fixtures/pages.py` 的合成页参数（测试数据，不是产品阈值）；`providers` 的厂商字面量（L1 合法，问题只在没被 `min` 消费）；绘图样式（字号、线宽、虚线步长） |

### 2.2 计数口径

按"位置 + 用途"聚合，同一处字面量的两个侧面只列一次并在备注里交叉引用。共 **62 条**：

| 桶 | 条数 | 处理方式 |
|---|---|---|
| P：应保持像素/灰度 | 11 | 补依据、锁测试，**不 deg 化** |
| D：应保持 deg | 5 | 进表或改 spec，**只对谱面几何** |
| R：应保持无量纲比例 | 11 | 进表 + 标注"初值待标定"或标定 |
| X：真 magic | 9 | 删除或换成推导 |
| 死参数 | 6 | 接线或删除 |
| 规格缺口 | 7 | 先改 spec，再改代码 |
| 审核工具 | 4 | 复用产品逻辑，避免漂移 |
| 冻结探针 | 9 | 不动 |

守卫类（`max(1, …)`、`len(centers) < 2` 等）与域常量（0–255、`1e6`、TAB 弦数 `{4,5,6}`、谱线 4 个间隔、MIDI）不计入 62 条，见 §5.9。

### 2.3 审计过程中的一次修正

第一版结论是"把像素阈值统一 deg 化"。这个结论在实测后被推翻：

- 抗锯齿间隙是**设备像素现象**，不随谱面 deg 缩放。deg=8 的页面用 `0.15×deg` 会把 2 px 间隙缩成 1 px（断线）；deg=35 会放大到 5 px（误并两条邻近线）。
- 厚度上限按 deg 缩放后，在高 deg 页上反而放过了真正的黑边（见第 3 节实测）。

修正后的原则是：**先用判定树选单位，再用依据类型判断是不是 magic**，而不是把所有数字统一乘 deg。

## 3. 关键实验：厚度上限代理在高 deg 页失效

`systems.py` 当前的厚度上限是：

```python
limit = max_thickness or max(6, int(round(2.5 * float(np.percentile(gaps, 25)))))
```

`gaps` 是全部谱线中心差，`P25` 大致等于 deg，所以这个代理约等于 `2.5×deg`。它没有任何推导或标定依据，且随分辨率放大失败。合成页复现：

```python
# 在仓库根目录运行；依赖 tests/fixtures/pages.py，仅作审计复现，不是验收测试
import numpy as np
from tests.fixtures.pages import page_with_systems, with_thick_band
from aiaomr.score.locate.systems import staff_lines

for deg, tab, y in ((12, 18, 300), (35, 52, 420)):
    arr = page_with_systems(n_systems=2, deg=deg, tab_spacing=tab, height=1200, system_gap=160)
    gaps = np.diff(staff_lines(arr))
    limit = 2.5 * float(np.percentile(gaps, 25))
    band = with_thick_band(arr, y=y, thickness=40)   # 40 px 黑条，模拟播放条/letterbox
    hit = [c for c in staff_lines(band) if abs(c - (y + 20)) < 5]
    print(f"deg={deg:>2}  P25={np.percentile(gaps,25):5.1f}  厚度上限={limit:5.1f}  40 px 黑条被当谱线? {bool(hit)}")
```

输出：

```text
deg=12  P25= 12.0  厚度上限= 30.0  40 px 黑条被当谱线? False
deg=35  P25= 35.0  厚度上限= 87.5  40 px 黑条被当谱线? True
```

结论：

- 同一张 40 px 黑条，在 deg=12 的页上被正确拒绝，在 deg≈35 的页上被吸成谱线。真实大图（NIGHT DANCER）的 deg≈35.5，正好落进失效区间。
- 按同一公式推算，打上花火 deg≈17.25 时上限≈43 px > 40 px（**推算，未实测**）。
- 正确做法不是"deg 化厚度上限"，而是回到 plan-v3 §10.3 教训 7 的绝对事实：真谱线 2–4 px，黑边/进度条 > 25 px。配置里已有 `locate.max_line_thickness_px = 25`，只是没被用。改为：删掉 `2.5×P25`，直接用 25 px 上限。

## 4. 两个正交维度

### 4.1 单位形式：这个数换分辨率后该不该变？

| 形式 | 判据 | 例子 |
|---|---|---|
| 像素 | 描述源图栅格化、接口限制、可读下限；换分辨率**不该**变 | 抗锯齿合并间隙、线宽、`max_side_px`、`image_bytes`、最小可读像素 |
| 灰度 | 8 bit 图像域，与几何无关 | 行切分阈值、墨迹判据 |
| deg | 谱面的排版单位；随扫描/导出分辨率成比例变化 | 谱带与 TAB 带间隔、裁片外拓、调号窄图尺寸 |
| 无量纲比例 | 与谱面大小无关的相对量 | 覆盖率、等距容差、间距比、裁片内比例 |
| 像素预算（MP） | 成本/接口契约 | `target_mp`、`max_page_mp`、`max_image_bytes` |

### 4.2 依据类型：什么才算"不是 magic"

一个阈值至少满足下面一条，才不算 magic：

| 依据 | 含义 | 当前例子 |
|---|---|---|
| **规格** | spec 明文定义 | `tab_spacing_ratio_min=1.2`（R-02）、`target_mp=1.6`（P0）、`min_deg_eff=12`（已确认） |
| **标定** | 有实测数据，能指到文档行 | `max_line_thickness_px=25`（plan-v3 §10.3 教训 7） |
| **推导** | 由本页已测量的量算出 | 例：`bar_band_pad_px = 线厚 + 1`；`spacing_tol = max(0.06, 2 / deg)` |
| **测试** | 正例 + 负例把物理假设锁死 | 例：40 px 黑条必须拒；挪动一条线 30% 必须不成系统 |
| 待标定 | 以上都不满足 | 当前多数比例阈值 |

**magic 的操作化定义**：单位形式不当且无依据，或单位形式合理但依据为空且没有测试锁死。只把数字搬进 TOML 不算消除 magic。

### 4.3 判定流程

对每个数字依次问：

1. 它随不随谱面分辨率变化？不随 → 像素/灰度；成比例 → deg；无关 → 比例。
2. 它描述的是"纸上的几何"还是"设备/接口的事实"？纸上几何 → deg；否则 → 像素/灰度/接口。
3. 它有依据吗？没有 → 要么给出推导式，要么补标定数据，要么写清"初值待标定"并补负例测试；如果连为什么存在都说不清 → 删。

## 5. 全量清单

行号基于基线 `d375328`。`依据`列写"待标定"表示当前无数据支撑，需要补。

### 5.1 P 桶：应保持像素/灰度（11 条）

| 编号 | 位置 | 值 | 形式 | 处理 | 依据 / 备注 |
|---|---|---|---|---|---|
| P1 | `systems.py:19` | `_ROW_MERGE_GAP = 2` | 像素 | 保留 px；优先由实测线厚推导 | 抗锯齿是设备像素现象，不随 deg 缩放。**不要 deg 化**。若推导：两遍扫描，先取线厚中位数，`merge = max(1, 线厚-1)` |
| P2 | `systems.py:30` | `P80 − 60`，clamp `60–200` | 灰度 | 进表 `locate.dark_*` | 8 bit 图像域；未标定。需"谱线灰度 150 + 界面 120"型 fixture 才能测到 |
| P3 | `systems.py:82` | 应使用配置的 `25` px | 像素 | 删代理，用 `max_line_thickness_px=25` | plan-v3 §10.3 教训 7 有依据；见第 3 节实测 |
| P4 | `bars.py:17` | `_COL_MERGE_GAP = 3` | 像素 | 保留 px 或 `线厚+1` | 同 P1。当前按列聚中心，抗锯齿会把一条线拆成两列 |
| P5 | `bars.py:22-23` | 取样带 `−2 / +3` | 像素 | 保留 px 或 `线厚+1` | 取样带必须盖住线宽 + 抗锯齿 |
| P6 | `crop_plan.py:113` | `right - left < 8` | 像素 | 保留 px，进表 `crop.min_piece_px` | 模型可读下限，不是谱面几何 |
| P7 | `cli.py:141` | `max(150, 14×deg)` 里的 `150` | 像素 | 进表 `skeleton.keysig_min_width_px` | 模型可读下限；deg≥11 时不生效，作为下限保留 |
| P8 | `tab_digits.py:21` | `high - low < 8` | 灰度 | 若接线：进表 | 空白页判据 |
| P9 | `tab_digits.py:86` | 掩码 `−4 / +5` | 像素 | 若接线：由检测到的线厚推导 | 线有抗锯齿边；写死 px 会随缩放漂 |
| P10 | `caps.py:15-17` | `max_side_px=8192`、`max_image_bytes=32MB`、`max_images_per_request=14` | 像素/接口 | 保留 L1 字面量，但必须被 `min(配置, caps)` 消费 | 规范 S-IF3；当前 `crop.max_side_px` 与 caps 都没被用 |
| P11 | spec R-06 | `64 MP` 切片阈值 | 像素预算 | 实现时进表 `locate.max_page_mp` | 当前未实现（见 I3） |

### 5.2 D 桶：应保持 deg（5 条）

| 编号 | 位置 | 值 | 处理 | 依据 / 备注 |
|---|---|---|---|---|
| D1 | `systems.py:125,131` | 谱带—TAB 间隔 `2–20 × deg` | 保持 deg；**改 spec R-02** | 代码对、spec 的 `60–400 px` 错。改由 Lead 执行 |
| D2 | `page.py:29` | `4 × deg` | 进表 `crop.header_strip_deg=4.0` | 4 是排版比例；外层的 `40–100` 是可读下限，**保持 px**，两种单位要拆开写 |
| D3 | `cli.py:117` | `+12` | 改 `~0.7×deg`，或直接复用已有 `crop.tab_pad_deg=1.0` | 语义是"不超过一格的外拓"；复用已有参数可少一个键 |
| D4 | `cli.py:141` | `14 × deg` | 进表 `skeleton.keysig_width_deg=14.0` | 谱号+调号+拍号占几格；与 P7 的 150 px 下限是两种性质 |
| D5 | `cli.py:143-144` | `1.5 × deg` | 进表 `skeleton.keysig_pad_deg=1.5` | 防切掉升降号 |

### 5.3 R 桶：应保持无量纲比例（11 条）

| 编号 | 位置 | 值 | 含义 | 依据状态 |
|---|---|---|---|---|
| R1 | `systems.py:21` | `_SPACING_TOL = 0.25` | 5 线等距容差 | 待标定；可改为推导 `max(0.06, 2 / deg)`（2 px 中心估计误差） |
| R2 | `systems.py:50,160` | `frac = 0.60` | 行覆盖率下限 | 规格已登记（§5），只差接线 |
| R3 | `systems.py:68` | `0.10 × 页宽` | 一行算"够长" | 待标定；plan-v3 教训 2 给的是"末行约 34%"，10% 是安全地板 |
| R4 | `systems.py:166` | `0.10 × 页宽` | 系统最小横向宽度 | 与 R3 同源，建议共用一个键 |
| R5 | `bars.py:15` | `0.75` | 小节线覆盖 TAB 带的比例 | 待标定；R-04 的 0.45 规则未实现（见 I2） |
| R6 | `bars.py:44` | `0.5 × 中位小节宽` | 多小节休止端头判据 | 待标定 |
| R7 | `systems.py:129` | `1.2 ×` | TAB 线距必须大于谱线距 | 规格 R-02，只差接线 |
| R8 | `tab_digits.py:104` | `0.35 × 弦距` | 数字块合并距离 | 待标定（原型） |
| R9 | `tab_digits.py:118` | `0.10–1.3 × 弦距` | 数字块宽度 | 待标定（原型） |
| R10 | `tab_digits.py:120` | `0.20–1.5 × 弦距` | 数字块高度 | 待标定（原型） |
| R11 | `tab_digits.py:33` | `mean > 0.5` | 谱线行判据 | 待标定（原型） |

### 5.4 X 桶：真 magic，应删或换推导（9 条）

| 编号 | 位置 | 值 | 为什么是 magic | 处理 |
|---|---|---|---|---|
| X1 | `systems.py:81` | `np.array([60.0])` | 只找到一条线时凭空发明 60 px 间距 | 删；`len(centers) < 2` 时跳过滤 |
| X2 | `systems.py:82` | `2.5 × P25(gaps)` | 无推导的代理，第 3 节实测失效 | 删；用 P3 的 25 px |
| X3 | `systems.py:68,166` | `max(20, …)` 的 `20` | 极小图守卫，真实页永不生效 | 删；比例项已足够 |
| X4 | `systems.py:172-176` | extents 算两遍 | 同一判据两个来源，改一处漏一处 | 合并为 `LineScan(centers, extents, deg)` |
| X5 | `crop_plan.py:59` | `abs(scale - 1) < 0.01` | 没有任何行为理由 | 删（永远 resize） |
| X6 | `crop_plan.py:25-27` | 死函数 `_strip_width` 里的 `4.0 × deg` | 函数从未被调用 | 删函数；引用条宽度由 `headerX1` 统一决定 |
| X7 | `cli.py:119-120` | 兜底 `80` px 横条 | 第一系统缺失时随便裁一条去问模型 | 删；按 spec 报 `E_SKELETON_UNREAD` |
| X8 | `tab_digits.py:52` | `tol_frac = 0.03` | 整图高度比例，随裁片外拓率漂移，不是几何量 | 改按弦距比例 |
| X9 | `tab_digits.py:19-23` | 独立灰度阈值 | 与 `systems.adaptive_cut` 两套切分，会漂移 | 共用同一组 `locate.dark_*` 配置键（L2 不能 import L3，只能共用配置） |

### 5.5 死参数（6 条）

| 编号 | 键 | 现状 | 处理 |
|---|---|---|---|
| H1 | `locate.line_frac_min` | 解析、断言，无人读 | 接线到 R2 |
| H2 | `locate.max_line_thickness_px` | 同上 | 接线到 P3 |
| H3 | `locate.tab_pair_gap_px` | 同上；且与 R-03 冲突 | 改名 `tab_pair_gap_deg`（D1），spec 同步 |
| H4 | `crop.max_side_px` | 同上；`caps.max_side_px` 也未被 min | 在统一裁图函数里 `min(配置, caps)`；`plan()` 加 caps 参数 |
| H5 | `crop.header_strip_px` | 只被死函数 `_strip_width` 读 | 接线到 D2；`page.py` 与 `crop_plan` 只留一处计算 |
| H6 | `read.min_deg_eff` | 全仓库无人读 | 用 `crop.deg`（已是 `deg×scale`）比较，低于阈值发 WARN；依赖 I5 的事件载体 |

### 5.6 规格缺口（7 条，需先改 spec）

| 编号 | 缺口 | 影响 | 建议 |
|---|---|---|---|
| I1 | R-02 写 `60–400 px`，R-03 禁止像素常量 | 代码按 deg 跑、参数表按 px 写，两边对不上 | 统一到 deg；改 R-02 与 §5 行名 |
| I2 | R-04 的 `0.45 × 中位小节宽` 未实现 | 当前靠"TAB 带贯穿"替代；反复线、播放光标竖线仍可能多切小节（`docs/current-state.md` §10 已登记） | 实现或从 spec 删；不能各说各话 |
| I3 | R-06 的 `>64 MP` 切片未实现 | 71.8 MP 的 `老人与海#1.png` 直接报错 | 加 `locate.max_page_mp=64`；切片须在找系统之前，是架构改动，单独任务 |
| I4 | R-07 的 `E_TAB_STAFF_MISSING` 从未抛出 | TAB 缺线的系统被静默丢弃，最后只报 `E_NO_SYSTEM` | 区分"不是系统"（沉默）与"是系统但 TAB 不完整"（报错） |
| I5 | `locate.page` / `locate.system` / `input.registered` 事件未实现 | `min_deg_eff` 的 WARN 没有载体 | 先补事件（spec §10.4 已定义） |
| I6 | S-IF3：L2 必须读 caps，实际没读 | 长边上限形同虚设 | 同 H4；注意 provider 目前是在 `plan()` 之后创建的，要么提前，要么先取 caps |
| I7 | 骨架/调号裁片绕过像素预算 | `_header_crop` / `_keysig_crop` 不缩放、不受 `max_side_px`/caps 约束 | 统一成一个 `fit_crop(image, cfg, caps)`；与 P10 同源 |

### 5.7 审核工具（4 条，检测性阈值）

| 编号 | 位置 | 值 | 处理 |
|---|---|---|---|
| J1 | `overlay_boxes.py:64-66` | `2.0×deg`、`1.0×deg` | 改用 `cfg.crop.staff_pad_deg/tab_pad_deg`；改完输出应与改前逐像素一致 |
| J2 | `overlay_boxes.py:96` | `max(2, 0.25×deg)` | "未配对系统"检测的判据；建议整体移进 `score/locate/systems.py`，工具只画 |
| J3 | `overlay_boxes.py:97` | `0.6–1.6×deg` | 同上 |
| J4 | `overlay_boxes.py:99` | `2×deg` 匹配容差 | 同上 |

绘图装饰（字号 `width/110`、虚线步长 12、线宽 2/3、文本偏移）不算阈值，不参数化。

### 5.8 冻结探针（9 条，不改）

`scripts/p0_probe.py`：灰度常量（`80/60/60–200`）、`cov > 0.85`、`0.5×med`、token 估算 `max(180, 1024×…/1.69e6)`、裁片 `±12`、band 坐标默认值、`mid-4`、resize 档 `0.45/0.70/1.30/1.60`、`max_tokens 4000/4500`（最后一项不是像素阈值，一并列出以免遗漏）。

处理：一处都不改（它复现的是 P0 冻结结论）。只加文件头声明"冻结证据，禁止用作产品阈值"，或整体移入 `scripts/frozen/`。

### 5.9 不计入 62 条的守卫与域常量

- 除零/退化守卫：`max(1, …)`、`len(centers) < 2`、`width/height <= 2`、`spacing <= 1`、`span <= 0.05`、`box 高度 < 8`。
- 域常量：8 bit 灰度 `0–255`、TAB 弦数 `{4,5,6}`、谱线 4 个间隔（`/4.0`）、MIDI 音名、`1e6`（MP 单位）。
- 测试夹具：`tests/fixtures/pages.py` 的 `deg=12`、`tab_spacing=18` 等，是测试数据。

### 5.10 全量配置键的消费状态（30 个键，不计入 62 条）

`kernel/config.py` 的 `_SCHEMA` 共 30 个键。逐个在 `src/` 里找消费点（排除 `config.py` 自身）后：

| 状态 | 数量 | 键 |
|---|---|---|
| 生效（改它行为会变） | 12 | `provider.max_concurrency`、`provider.thinking`、`provider.max_tokens_rule`、`crop.target_mp_min`、`crop.target_mp_max`、`crop.max_measures_per_call`、`crop.staff_pad_deg`、`crop.tab_pad_deg`、`budget.cny_per_8measures`、`skeleton.default_tempo`、`skeleton.default_key`、`skeleton.title_from_filename` |
| 仅记录（写进 meta/事件，不驱动行为） | 2 | `provider.name`（被 `--provider` 覆盖）、`provider.model`（请求实际用 `caps.model`） |
| 被 caps 遮蔽（同一参数另有一份真相） | 3 | `provider.retry_empty`、`provider.retry_http`（`client.py` 读 `caps.retry_*`）、`provider.temperature`（从未发进请求） |
| 完全未接线 | 13 | `crop.max_side_px`、`crop.header_strip_px`、`read.min_deg_eff`、`budget.precision`（`config.py` 的 `_MONEY_QUANT` 另有同值常量）、`locate.line_frac_min`、`locate.max_line_thickness_px`、`locate.tab_pair_gap_px`、`emit.encoding`（`writer.py` 硬编码 `ENCODING="cp936"`）、`adjudicate.max_rounds`、`retain.crops`、`skeleton.infer_ts_min_measures`（`apply_ts_inference` 定义后从未被调用）、`structure.change_min_run`、`run.inflight_grace_ms` |

三类根因：

- **规范先写、代码后写**：`adjudicate` / `structure` / `run` / `retain` / `infer_ts` 是 P2 或未实现功能的预留键，参数先落地；
- **两份真相**：provider 组与 `caps.py` 各存一份模型/重试/温度，`providers/registry.py` 的 `get_provider()` 根本没用 `cfg`；
- **接线遗漏**：locate 三键、`min_deg_eff`、`emit.encoding`、`budget.precision`、`max_side_px`、`header_strip_px`。

定位层不接收配置是可静态验证的：

```python
import inspect
from aiaomr.score.locate.systems import find_systems, staff_lines
from aiaomr.score.locate.page import locate

print(inspect.signature(find_systems))
# (arr, page_width, page_index=0, min_w=None, frac=0.6) —— 没有 cfg 参数
print(inspect.signature(staff_lines))
# (arr, frac=0.6, max_thickness=None) —— 同样是硬编码默认值
print(inspect.signature(locate))
# (pages, class_) —— 也不接收 cfg
```

所以 `locate.*` 三个键无论怎么改，定位结果都不会变。同类证据：`writers/gp5/writer.py` 的 `ENCODING = "cp936"` 与 `emit.encoding` 重复；`kernel/config.py` 的 `_MONEY_QUANT` 与 `budget.precision` 重复。

处理建议：本次不接线，直接删除（2026-10-19 决定，见 §12）。原建议保留在此仅供回溯：能接线的接线（图像路径 6 个 + `emit.encoding` / `budget.precision` 去重 + `infer_ts` 调用 `apply_ts_inference`）；provider 组改为"用 `cfg` 构造 caps"或"运行时 `min(配置, caps)`"；预留键在 spec §5 标注"预留，未接线"。

## 6. 目标参数草案

> 2026-10-19 更新：本节的"扩表"方案未采纳。实际采用"固定值写死 + 删除假参数"，
> 30 个配置键清理成 11 个，见 §12。下面的草案保留作设计参考。

原则：**deg 只测一次，其余用它的函数**；能推导的不进表；px 与比例分列，单位写清。

| 键 | 值 | 单位 | 依据 | 状态 |
|---|---|---|---|---|
| `locate.line_frac_min` | 0.60 | 比例 | 规格 §5 | 已有，接线 |
| `locate.spacing_tol` | 0.25 | 比例 | 待标定 | 新增 |
| `locate.min_ink_width_frac` | 0.10 | 比例 | 待标定 | 新增 |
| `locate.min_system_width_frac` | 0.10 | 比例 | 待标定 | 新增（与上一条同源，可合并） |
| `locate.line_merge_px` | 2 | 像素 | 栅格事实 + 测试 | 新增；优先改推导 |
| `locate.bar_merge_px` | 3 | 像素 | 栅格事实 + 测试 | 新增；优先改推导 |
| `locate.bar_band_pad_px` | 3 | 像素 | 栅格事实 | 新增；优先改推导 |
| `locate.max_line_thickness_px` | 25 | 像素 | 标定（plan-v3） | 已有，接线 |
| `locate.tab_spacing_ratio_min` | 1.2 | 比例 | 规格 R-02 | 新增 |
| `locate.tab_pair_gap_deg` | [2, 20] | deg | 规格（改后） | 替换 `tab_pair_gap_px` |
| `locate.bar_cover_frac` | 0.75 | 比例 | 待标定 | 新增 |
| `locate.multirest_end_frac` | 0.5 | 比例 | 待标定 | 新增 |
| `locate.max_page_mp` | 64 | MP | 规格 R-06 | 实现切片时加 |
| `locate.dark_percentile/offset/range` | 80 / 60 / [60,200] | 灰度 | 待标定 | 新增（可合成一个键） |
| `crop.header_strip_deg` | 4.0 | deg | 规格（改后） | 新增 |
| `crop.header_strip_px` | [40,100] | 像素 | 可读下限 | 已有，接线 |
| `crop.min_piece_px` | 8 | 像素 | 可读下限 | 新增 |
| `skeleton.header_pad_deg` | 0.7 | deg | 待标定 | 新增，或复用 `tab_pad_deg` |
| `skeleton.keysig_width_deg` | 14.0 | deg | 待标定 | 新增 |
| `skeleton.keysig_pad_deg` | 1.5 | deg | 待标定 | 新增 |
| `skeleton.keysig_min_width_px` | 150 | 像素 | 可读下限 | 新增 |
| `read.min_deg_eff` | 12 | 像素 | 已确认（spec §12） | 已有，接线 |

按上表逐条建键，净增约 17 个（新增 18 个、替换删除 1 个 `tab_pair_gap_px`），对比当前 40 个，见 `docs/current-state.md` §6 对参数膨胀的抱怨。压缩办法：merge / bar merge / band pad 三项归并成同一个"线厚推导"（−3），`header_pad_deg` 复用 `crop.tab_pad_deg`（−1），灰度三数合成一个键（−2），可降到净增约 11–13 个。原则是**能推导就不进表**。

## 7. 需要改规范的两处（Lead 执行）

### 7.1 R-03 修文（**待拍板，未改**）

现状只写"行/列投影阈值必须以 deg 为单位表达"，会把抗锯齿容差也逼成 deg。建议改为：

> R-03：与谱面几何尺度相关的行/列投影判据（覆盖率、谱线间距、带边界、外拓、厚度上限）**必须**写成 deg 的函数；描述源图栅格化事实的容差（抗锯齿合并、取样带 padding、最小可读像素、灰度切分）以像素或灰度为单位，**必须**在 §5 登记单位与依据。禁止裸写字面量。

### 7.2 §5 参数表拆成两张（**已落地，2026-10-19**）

- **可调参数表**（§5.1）：11 个键；
- **固定常量表**（§5.2）：物理不变量与写死的固定值，附出处。

这样"magic"有了可审计的定义：**没有依据列的数就是欠账**，一眼可见。

## 8. 施工批次与验收门

前置：I1–I7 拍板。§5 / §1.6 / §2.4 / §14 已于 2026-10-19 同步（§12.5）；R-03 措辞仍待拍板。

| 批次 | 内容 | 测试门 | 风险 |
|---|---|---|---|
| A | 删 X 桶（纯减法） | 40 px 黑条必须拒；单线页不崩；无系统页报 `E_SKELETON_UNREAD` | 低 |
| B | px 归位：P1/P4/P5 先试"线厚推导"，不行再进表；P3 接线 25 px | 物理假设测试；两档 deg 合成页 | 低 |
| C | 形式归位：D/R 桶进表，标"初值待标定" | 配置生效测试（override 改变结果）；`pytest -q` 全绿 | 中 |
| D | 补依据：两档真页（deg≈17.25 / 35.5）阈值敏感性 + 常量测试 | 真页 overlay 前后 diff；标定记录 | 中 |

通用验收门：

1. `pytest -q` 全绿（清理后 154 passed, 2 skipped, 1 xfailed）；
2. 每个被改的阈值至少有"配置/常量生效"或"物理假设"测试；
3. 批次 B/C 前后，对两档真实页跑 `tools/review/overlay_boxes.py`，框坐标差异逐条解释；
4. 不动 `docs/spec-v3.md`、`docs/plan-v3.md`、计划文件。

## 9. 待拍板

1. **R-02 用 px 还是 deg？**（建议 deg，保留代码现状，改 spec）
2. **R-04 的 0.45 规则实现还是删除？**
3. **R-06 的 64 MP 切片做不做？**（架构改动，单独任务）
4. **参数预算**：已决（2026-10-19）——不扩表；固定值写死、假参数删除，30 键 → 11 键，见 §12。
5. **`measure/tab_digits.py` 接不接？**（接 = 弦号由几何定，需 NIGHT DANCER 语料门；不接 = 移入 `legacy/`）
6. **阈值是否要进 golden 门**：当前没有真页面回归门，任何阈值改动都无法被现有测试验收（`docs/current-state.md` §8、§10 已列为缺口）。

## 10. 附录 A：复现命令

```bash
# 全量测试（基线）
.venv/Scripts/python.exe -m pytest -q

# 定位层单测
.venv/Scripts/python.exe -m pytest tests/score/test_systems.py tests/score/test_bars.py -v

# 第 3 节实验（把脚本存成临时文件后运行）
.venv/Scripts/python.exe out/tmp/thickness_probe.py

# 真页几何叠加图（人工审核）
.venv/Scripts/python.exe tools/review/overlay_boxes.py \
    --input "E:/Bass Guitar/AIAOMR/打上花火/1.png" --out out/review/打上花火_p1.png
```

## 11. 附录 B：未验证事项

- 打上花火 deg≈17.25 时 `2.5×P25` 的上限≈43 px 是**公式推算**，没有实测 40 px 黑条被接受。
- 高 dpi（600 dpi、deg≈70）下真谱线厚度没有实测；`25 px` 上限是否仍成立需要一次导出实测。
- 各比例阈值（0.75、0.25、0.5、14×deg 等）都没有在真页面上做过敏感性扫描。
- `tab_digits.py` 是原型，未在真实裁片上验证过精度；`tests/measure/test_tab_digits.py` 只测合成图。
- 本文没有评估"改阈值后对 P1 四首通过率的影响"——当前没有可用的真页面回归门。

## 12. 2026-10-19 处置记录：固定值写死、假参数删除

### 12.1 决定

1. **固定排版值不做参数**：`staff_pad_deg = 2.0`、`tab_pad_deg = 1.0` 写死成
   `src/aiaomr/measure/crop_plan.py` 的 `_STAFF_PAD_DEG` / `_TAB_PAD_DEG`。它们由 RD-11 规定，
   属于规范值而不是部署参数；做成参数只会让人误以为可以随便改。
2. **配置键从 30 个减到 11 个**：删除 19 个不驱动行为、重复或与规范矛盾的键。删除**不改变运行时行为**，
   因为被删的键本来就没有消费点（或由 `caps.py` / 代码常量承担同一职责）。
3. 顺带删掉死函数 `crop_plan._strip_width`；`providers/registry.get_provider()` 不再接收 `Config`
   （L1 的能力来自 `caps.py`，不该拿整个配置）。

### 12.2 删掉的 19 个键

| 键 | 原值 | 处置 |
|---|---|---|
| `provider.model` | `deepseek-flash` | 模型名只由 `caps.model` 提供；IR 的 `meta.model` 改为读 `provider.caps.model` |
| `provider.retry_empty` / `provider.retry_http` | 2 / 5 | 重试次数只由 `caps.retry_*` 提供（原先配置被忽略，两份真相） |
| `provider.temperature` | 0 | 从未发进请求，删 |
| `crop.max_side_px` | 4096 | 未接线；provider 上限由 `caps.max_side_px` 承担（S-IF3 仍未实现，见 I6） |
| `crop.header_strip_px` | [40, 100] | 未接线；`score/locate/page.py` 一直是硬编码 40–100，删键不改行为 |
| `crop.staff_pad_deg` / `crop.tab_pad_deg` | 2.0 / 1.0 | 写死成 `crop_plan` 常量（§12.1） |
| `read.min_deg_eff` | 12 | 未接线（WARN 未实现）；删键，语义留在规范风险清单里 |
| `budget.precision` | 0.0001 | 与 `kernel/config.py` 的 `_MONEY_QUANT` 重复，保留常量 |
| `locate.line_frac_min` | 0.60 | 未接线；`systems.py` 的默认值仍是 0.60 |
| `locate.max_line_thickness_px` | 25 | 未接线；当前仍是 `2.5×P25` 代理（X2 待修） |
| `locate.tab_pair_gap_px` | [60, 400] | 与 R-03 冲突；代码实际用 `2–20×deg`，删键 |
| `emit.encoding` | `cp936` | 与 `writers/gp5/writer.py` 的 `ENCODING` 重复，保留常量 |
| `adjudicate.max_rounds` | 2 | 复读/终裁未实现 |
| `retain.crops` | true | 裁片留存开关未实现 |
| `skeleton.infer_ts_min_measures` | 3 | `apply_ts_inference` 的默认参数已是 3，但该函数从未被调用 |
| `structure.change_min_run` | 3 | A11/A12 未实现 |
| `run.inflight_grace_ms` | 30000 | 阻断宽限未实现 |

### 12.3 保留的 11 个键

| 组 | 键 | 默认 | 作用 |
|---|---|---|---|
| provider | `name` | `--provider` | 选哪份 provider 文件，并写进事件/IR meta |
| provider | `max_concurrency` | 16 | 读小节线程池大小 |
| provider | `thinking` | false | 思考开关（读小节调用） |
| provider | `max_tokens_rule` | `400*measures+800` | 输出上限公式 |
| crop | `target_mp_min` | 1.6 | 裁片像素下限（P0 实测） |
| crop | `target_mp_max` | 1.6 | 裁片像素上限，超过按小节边界拆 |
| crop | `max_measures_per_call` | 8 | 单次调用小节数上限 |
| budget | `cny_per_8measures` | 0.0150 | 预算闸与记账单位 |
| skeleton | `default_tempo` | 120 | 速度读不出时的兜底 |
| skeleton | `default_key` | `CMajor` | 调号读不出时的兜底 |
| skeleton | `title_from_filename` | true | 曲名读不出时用文件名 |

### 12.4 为什么各层的参数会混在一起（根因）

1. **单一合并对象**：`load_config()` 返回一整个 `Config`，所有层共用一个实例，谁需要什么自己取。
   最省事，但层边界只靠自觉，配置本身不体现"这层能用哪些键"。
2. **§5 表按功能组而不是按层分**：`provider / crop / read / locate / budget / emit / adjudicate /
   retain / skeleton / structure / run` 是功能分组，`_SCHEMA` 逐行镜像它，于是"层"这个维度在配置里不存在。
3. **provider 只拆了文件、没拆对象**：`configs/providers/<name>.toml` 是按层拆的例外，但
   `ProviderConfig` 仍挂在同一个 `Config` 上，被 `cli` 一路传下去。
4. **历史叠加**：早期"每条教训都进表" + 未实现功能先建键 + provider 与 caps 两份真相，
   共同把 30 个键搅在一个文件里。

改进方向（本次未做）：让每层只接收自己那段配置，例如 `score/locate` 只接 `LocateConfig`、
`measure` 只接 `CropConfig`、`providers` 只接 `ProviderConfig`；这样"哪层的参数"由类型签名表达，
不再依赖人工约定。

### 12.5 规范同步（2026-10-19 已完成，用户授权改 spec）

- §5 拆成 **§5.1 可调参数**（11 键）与 **§5.2 固定常量表**；19 个删除键不再出现在参数表，provider 文件说明同步为 3 个策略参数。
- §2.4 RD-11：改成"固定 2 格 / 1 格（代码常量）"。
- §2.3.2：注明模型名、重试次数、单图上限只在 `caps.py` 声明，配置不重复。
- §7.1.3：`run.inflight_grace_ms` 标为"实现时再定"。
- §8 目录树：`retain.crops` 注释改成"当前总是保留，开关未实现"。
- §14：第 2 条 `read.min_deg_eff` 标为已删除。
- §1.6：`configs/default.toml` 与 `configs/providers/<name>.toml` 的职责改成"可调参数 / 策略参数"。

**仍未做**：R-03 措辞（§7.1）待拍板；真页面 golden 门仍未建。

### 12.6 回归门

- `tests/kernel/test_config.py::test_deleted_keys_are_rejected_as_unknown`：已删键再出现必须报"未知参数"。
- `tests/kernel/test_config.py::test_provider_specific_keys_may_not_live_in_default_toml`：provider 键位置约束仍在。
- `tests/measure/test_crop_plan.py`：断言 RD-11 常量等于 2.0 / 1.0。
- 全量 `pytest -q`：154 passed, 2 skipped, 1 xfailed。
- 已存在的 `out/` 产物与 `--resume` 不受影响（配置不写进产物，键名也不进入缓存路径）。
