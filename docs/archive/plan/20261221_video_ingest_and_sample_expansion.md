# 视频采集与 assessment 样本扩充计划（2026-12-21）

状态：**暂缓**（2026-12-21 讨论定稿；本次只落文档，未改代码/语料）。
启动条件：需要补 S/V 真值单元、开始做桌面端入口，或自动采集成为样本扩充的瓶颈时再启动。
修订：2026-12-21 补充 GUI 全量范围——桌面 GUI 不只视频入口，P3 拆为 GUI 基线 + 视频入口。

范围：视频获取、自动 V/S 采集、桌面壳（WebView2）与 assessment 样本扩充。
**不改六层读谱逻辑与阈值，不改现有 assessment 语料**；新增单元属于 C1（扩充测试集），
不设准入门，也不得拿来冒充泛化证明。

## 0. 目标与用户工作流

用户给出视频（URL 或本地文件）后只等结果：程序自动拿到视频帧 → 自动判 V/S、选完整页或拼长图
→ 本地 OMR → `.gp5`；同时能把这批结果落成标准 `assessment/{V,S}/<instrument>/<id>` 单元用于评估。

```text
用户：打开应用 → 登录视频网站 → 选中一个视频 → 点「读取」 → 等进度条 → 得到 .gp5 / 审核图
程序：获取/接收视频帧 → 自动判 V/S → 自动选页或拼长图 → 质量门 → 现有 OMR 链 → 写出/评估
```

不做前提：用户不需要选时间点、不需要翻页、不需要装浏览器插件、不需要手工拼长图。
人工选时间点仅作为高级 override / 失败兜底，不是默认流程。

非目标：自动生成 truth；直播/短视频抓取；绕过登录、付费、DRM、地区或广告；做通用下载器；
修改读谱判定或调阈值；把 V/S 语料提交进仓库。

## 1. 现状（2026-12-21 盘点）

| 类别 | 单元数 | 真值 | smoke |
|---|---|---|---|
| P | 6 | 4（kletka / night_dancer / old_man_and_sea / staff_gallery） | 2（parade、slur_tie_slide_stress） |
| V | 5 | 2（hanabi / tenshi_ni_fureta_yo） | 3（da_shi / stay_with_me / yuai） |
| S | 0 | — | — |

- 共 11 单元、6 个 GP5 真值；全部在 dev。`parade` 还是钢琴 smoke；V 只有 2 个真值。
- `C3 109/109`、多尺度网格 154/156 是同一批单元的回归/扰动，不是独立样本；按
  [threshold_policy.md](../../architecture/threshold_policy.md) 不能作为泛化证据。
- S 的 `purify_scroll` 实现路径存在，但**没有评估单元、没有真实长图回归**；`--class S` 的页面
  语义（`ordered_scroll`、`source_frames`、manifest 字段）没有先例，首个真实 S 单元很可能暴露问题。
- 当前 V 单元是“一页一张图”（`ordered_sequence` + `preserve_input_pages: true`）；
  雨爱 = 7 张，da_shi/tenshi = 17 张，说明一个 V 单元本来就不需要很多图。

## 2. 已定决策（讨论结论）

| 问题 | 结论 |
|---|---|
| V 与 S 的区别 | 由**产物形态**决定，不由来源平台决定。V = 一图一完整页、按页序排列；S = 连续滚动长图（一张或多张 tall image），由 `purify_scroll` 切段/重拼。同一视频可产出 V 或 S。 |
| S 怎么来 | **必须自动化**：S 不是天然存在的文件。自动滚动截图，或对滚动视频自动抽帧、估垂直位移、拼接；不能要求用户手截几十张有重叠的图。 |
| 采集工具放哪 | 独立于六层读谱链的 **capture / ingest 组件**（C++20 + OpenCV），由 CLI 或桌面壳编排；不改 `recognition→…→writers` 的判定与阈值。 |
| 获取视频 | GUI：内嵌 WebView2 里用户自己登录、播放、选视频，注入 JS 取帧；批量/离线：本地视频（录屏或可选 `yt-dlp` 下载）→ 同一 C++ ingest；手动截图/录屏作为兜底。 |
| 浏览器插件 | 不作为默认方案（用户侧繁琐、分发/站点 DOM 维护成本高；也不适合自动 S 采集）。只保留“手动截图→导入”的兜底。 |
| Tauri / Rust | 不引入。Tauri 在 Windows 上就是 WebView2 的壳；直接 C++ 调 WebView2 SDK 即可。 |
| Qt | **不是必须**。Windows 主力下，C++ + WebView2 可同时承载本地 HTML/JS 界面与站点登录窗口，不需要 Qt；如未来要 Linux/macOS GUI 且要稳定播放，再评估 Qt WebEngine 或 CEF（都自带 Chromium），当前不引入。 |
| 登录与凭证 | 用户在**内嵌 WebView 自己的持久 profile** 里登录（扫码/Google）；程序不碰密码、不导出 cookie；提供清除登录态入口。需要 1080P 时用户必须有登录态。 |
| 用户入口 | 默认全自动，一条命令/一次点击；不要 `probe → 选时间点 → run` 的强制两步。探索式 override 可选。 |
| GUI 范围 | 桌面 GUI **不只是视频入口**：基线覆盖现有 WebUI/CLI 能力（选图与排序、元数据、P/V/S 与 rows、进度、review 浏览、lossy/strict 与错误、`.gp5` 导出），再加批量/历史/设置；视频采集是新增输入源。全部走 CLI `--json` 事件与产物，GUI 不复制业务、不做第二套管线。 |
| truth | 采集只产出图像；truth 仍来自 GP5（作者授权/自有）、人工核对或合成渲染。**不把检测器输出当真值**。 |
| C1 口径 | 扩样是 C1 扩充测试集，不设准入门、不阻塞其它工作；但对外写论文/宣称泛化，需要一批未参与调参的独立评估集（研究口径，不是工程门）。 |

## 3. 产物契约

采集产物直接就是 assessment 单元，不另造格式：

### 3.1 V 单元

- `images/page_001.png …`：一图一完整页，按时间顺序；`frame_order: "top_to_bottom"`。
- `manifest.json`：`class: "V"`、`source.kind: "video_screenshot"`、`stitch_domain: "ordered_sequence"`、
  `preserve_input_pages: true`、`instrument`、`strings`（已知时）、`truth`、`eval_scope` 等；
  与现有 V 单元（hanabi/tenshi/yuai…）同构。
- `truth: null` → 只做 smoke/页面语义；有 GP5 → 冻结 measure/staff expected 后才算真值单元。

### 3.2 S 单元（首个真实单元时定稿）

- `images/page_001.png …`：一张或多张**长图**（连续滚动内容），不是多张独立页截图。
- `manifest.json`：`class: "S"`、`source.kind: "scroll_long_image"`；**不写 `stitch_domain`**（`cli_pages`
  按 `ordered_scroll` 处理；`preserve_input_pages` 不设）；单张长图时 `frame_order` 可不声明。
  首个真实 S 单元需核对 `check_units --strict`、页面语义 gate 与 `purify_scroll` 的
  `source_frames/source_id`；必要时在 P2 修评估侧口径，不在采集端造特例。

### 3.3 采集侧证据（与 assessment 单元分开，优先放 `capture/` 或 `build/tmp/`）

- 来源：platform（bilibili/youtube/local）、URL、标题、作者、时长、视频 id/分P/章节、
  capture 时间、权限/许可备注。
- 选帧：时间点（请求/实际）、实际分辨率与清晰度、稳定页/滚动段判定、offsets/confidence、
  被丢弃的转场/广告/静止段；失败的明确 reason。
- 供人工复核的 contact sheet；**不能只留一张拼好的图而不留 provenance**。

## 4. 自动采集要做成什么

### 4.1 自动 V（稳定页提取）

- 输入：本地视频或浏览器回传的帧序列；先用低分辨率/低抽帧率做运动与时序分析。
- 用垂直位移、画面稳定性、突变检测区分：稳定页、翻页/切场、滚动、静止/无关段。
- 每个稳定段选**最清晰、最完整**的一帧；过滤转场帧、半页、光标移动帧；按时间排序去重。
- 质量门：实际分辨率、清晰度（模糊/压缩）、页完整性、是否覆盖整首；不达标拒绝，不静默收坏页。
- 选择不得依赖 OMR 检测结果（避免“只采系统已擅长的样本”）；只用通用图像指标。
- 可选：同一首歌多个片段/分P合并成一个单元（顺序按时间），分P 元数据写入 source。

### 4.2 自动 S（滚动长图）

- 检测连续滚动段：相邻帧垂直位移同向、连续，区别于翻页/回顶/广告。
- 抽帧：按滚动速度自适应，保证相邻帧重叠足够（例如 ≥30–50% 视口；阈值用比例，不用绝对 px）。
- 裁掉/遮蔽**不随内容滚动**的固定 UI（播放器条、水印、弹幕、固定标题）；固定条带的检测要有证据。
- 在空白行接缝；处理回弹、暂停、重复帧、滚动速度变化；遇到翻页/切场/回顶切分成另一张长图。
- 拼接校验：无断层、无重复行、方向一致、重叠阈值满足；不达标报错/拒收，不硬拼。
- 输出长图 + offsets/confidence + 丢弃段；之后交给 `aiaomr run --class S`。

### 4.3 自动判 V/S

- 由内容运动判定，不靠平台或文件名：稳定整页 → V；连续滚动 → S；混合视频可分别产出两类或取主类。
- 失败/低置信 → 明确 `needs_review` 或跳过，不产出“看起来像”的单元；人工 override 可强制 `--mode v|s`。
- 采集阈值同样遵守 threshold_policy：用比例/线距/重叠率等相对量，新增判定阈值要说明来源、可复核；
  不得用失败样本取中值。

## 5. 架构（C++ 侧）

```text
desktop/（Windows 桌面壳，P3）           ← C++ + WebView2 SDK
    │  本地 HTML/JS UI（选图/参数/进度/review/导出基线）+ 站点登录窗口
    │ 用户登录、选视频、点「读取」；JS 注入取 <video> 帧（原生分辨率）→ WebMessage 回 C++
    ▼
ingest/（新独立组件，C++20 + OpenCV）     ← 自动 V/S 分析、选页、拼接、质量门、manifest、采集证据
    │ 输出 images/ + manifest.json（或内存帧）
    ▼
cli/（编排）→ recognition → purify → skeleton → measure → assemble → writers
```

- 新组件不进入六层；六层不得 include 它，它也不 include 六层内部头。GUI/CLI 只做编排。
- **C++ 实现**：产品链不引入 Python/Rust/Node 运行时。覆盖盘点等 dev 工具仍可用 Python。
- 桌面壳选 **WebView2**（Windows 10/11；运行时随 Edge/可带固定版）；不引入 Qt；不用 Tauri。
  `desktop/` 落地前同步 outline/AGENTS 的范围声明（当前 GUI 后置/不做）。
- GUI 基线功能以现有 WebUI（`tools/webui/README.md`）与 CLI 选项/`--json` 事件为准：
  选图与排序、元数据、P/V/S、`--until`/`--strict`/`--config`、进度/错误、review 图与 JSON 浏览、
  `lossy`/`warnings`/`measures` 摘要、`.gp5` 导出/打开目录、批量/历史/设置。
  文件对话框、打开目录等系统集成由 C++ host 提供（Win32 `IFileDialog` 等），不需要 Qt。
- 登录态放 WebView2 的 `userDataFolder`（`%LOCALAPPDATA%` 下）；不写仓库、不写日志；
  消息白名单、域名白名单，不向远端页面暴露本地文件/任意命令。
- 下载 `yt-dlp` 只作为 CLI/批量入口的可选外部依赖，不进产品运行链；GUI 默认不需要它。
- 批量/离线入口可以是 `aiaomr capture auto --source <url|file> --out <dir>`（薄 CLI，编排 ingest）；
  GUI 走同一 ingest 与同一 CLI/事件（`--json`），不复制业务逻辑。

## 6. 分阶段与验收

### P0 覆盖盘点（可先做，不改语料）

- dev 工具读现有 manifest/expected，输出覆盖矩阵：class、truth/smoke、source.kind、图片来源、
  清晰度、layout/strings、已覆盖特征；列出空格与最近缺陷对应的格子。
- 验收：只读；不改 assessment/阈值；报告可复跑。后续采样以矩阵驱动，不按视频数堆量。

### P1 自动 V（离线，本地视频）

- `ingest` 最小状态机：稳定页/翻页/滚动判别 → 选页 → 质量门 → V 单元输出。
- 先拿“雨爱”这类翻页视频验证：自动结果应与人工 7 张的页数、顺序、完整性一致；
  用合成帧序列覆盖 稳定页/转场/回弹/重复/无页 等边界。
- 验收：`check_units --strict`、`aiaomr run --class V --until measure` 可跑；
  输出 contact sheet 与选帧证据；不达标的页被拒而不是静默收下；不依赖 OMR 结果选页。

### P2 自动 S（离线，滚动视频）+ S 评估路径

- 滚动检测、自适应抽帧、固定 UI 处理、接缝、质量门；产出真实长图。
- 先补 **S smoke ≥3**（真实滚动视频/长图），再争取 **S truth 1–2**（有 GP 的来源）。
- 用首个真实 S 单元核对 `purify_scroll` 与 assessment 的 S 口径；暴露的评估侧/语义问题一并修。
- 验收：`aiaomr run --class S --until measure` 有真实结果；`check_units --strict`、页面语义 gate 通过；
  无漏行/重复行/切音符；丢弃/失败有原因。不得靠手工拼图假装自动 S。

### P3 桌面 GUI 基线 + WebView2 视频入口（Windows）

- **P3a GUI 基线（不依赖视频功能）**：把现有 WebUI + CLI 能力迁入桌面壳——
  多图/目录选择、拖拽与预览、排序；P/V/S 与 rows、`--until`、`--strict`、`--config`、元数据
  （title/artist/tabber/tempo/tuning/fret-count/clef-transpose）、输出目录；运行进度（消费 CLI
  `--json` 事件）、取消/重试、退出码与错误；review 逐阶段图/JSON 浏览（缩放/平移）；
  `lossy`/`warnings`/`measures` 摘要；`.gp5` 导出/打开目录；批量队列、历史、设置（默认路径、
  已保存的元数据；不保存密钥）。
- **P3b 视频入口**：在 `desktop/` 加内嵌站点 WebView2；登录持久化；站点 profile（B 站/YouTube）；
  用户选视频 → 「读取」→ JS 自动 seek/取帧 → `ingest` 自动 V/S → 现有 OMR → 进度/结果/导出；
  采集产物可选落成 assessment 单元。
- GUI 边界：只编排与展示；不重写识别/判定，不做第二套管线；不在 GUI 内置谱面编辑器
  （要手改另立计划）；系统集成用 C++ host，不因此引入 Qt。
- 先做 spike 再铺 UI：B 站登录持久化 + 抓一帧 1080P；YouTube 登录、广告与抓帧；
  canvas 污染时退回 CDP 截图；实测 Google 登录是否被拦。
- 验收：
  - 基线：现有 WebUI 的全部功能在桌面壳可用（多图/预览/P/V/进度/review/lossy/导出），同一 CLI 跑通；
    元数据、`--until`、`--strict`、`--config` 均有入口；
  - 视频：B 站、YouTube 各至少 1 个真实视频端到端跑完；登录重开仍有效；实际分辨率 ≥ 所需阈值；
  - 失败有明确 reason；无 Python/Rust/Node 运行时；不记 cookie/密码；Windows 10/11。

### P4 样本扩充与真值（持续）

- 按 P0 矩阵补格：优先 S（0→有）、V 真值（2→4–6）、P 真值（4→5–6）与来源/渲染/清晰度多样性；
  目标起点（不是门槛）：truth 单元 10–12、S smoke ≥3 且 S truth ≥1–2、≥2–3 种制谱/渲染来源。
- truth 来源：作者授权并附 GP/GP5；自有 GP；公有领域/授权曲目自渲染（合成，明确标 synthetic）；
  由 GP 生成 staff truth / expected 后冻结；无 truth 只记 smoke。
- 同一作品不同视频不重复计独立样本；按作品分组去重；V/S 仅本地保留、不入库；论文/公开数据集需
  授权或改用公版/合成子集。若对外宣称泛化：另备 20–30 首未参与调参的独立评估集（研究口径）。
- 不新增/伪造 truth；不让检测器输出充当 truth；不把本次新样本用于调阈值后仍称独立评估。

## 7. 风险与未决问题

- **YouTube 在嵌入 WebView 的登录/风控**：Google 可能拦截嵌入式 UA/登录；需 P3 先实测，必要时
  单独打开 accounts.google.com 窗口或保留 `yt-dlp`/本地文件入口。B 站扫码登录一般可行。
- **播放/取帧兼容性**：WebView2 在 Windows 是 Chromium 系，B 站/YouTube 的 MSE 播放与 canvas
  取帧需实测；canvas 污染/DRM 要退回 CDP 截图；视频清晰度需 ≥720P/1080P（游客 480P 很可能不够）。
- **站点变化/广告/分P**：YouTube 广告、B 站分P/试看/弹窗；适配在站点 profile，不写死进 core。
- **自动判定可靠性**：滚动速度变化、回弹、固定 UI、重复谱线、转场都可能误判；必须质量门 +
  人工复核通道；宁可拒收。真实样本不足前不宣称自动 V/S 稳定。
- **S 路径现状**：0 单元、无真实回归；首个 S 单元会暴露 `purify_scroll`/gate 的问题，需预留修复。
- **实现成本**：C++ WebView2 + ingest 是新模块；先 spike（P1/P2 离线）+ 最薄桌面壳，避免先铺大 UI。
- **GUI 范围膨胀**：桌面端容易把参数、编辑、批量、设置全塞进来；P3a 以现有 WebUI + CLI 能力为基线，
  新功能单列；坚持只编排 CLI，不因文件对话框/表单/图像查看引入 Qt 或第二套业务逻辑。
- **平台范围**：WebView2 仅 Windows；Linux/macOS GUI 与稳定播放未定，届时再评估 Qt WebEngine/CEF；
  不因为 GUI 把主链绑上 Qt。
- **合规边界**：登录/自动取帧仍受站点协议与素材版权约束；V/S 语料仅本地，公开使用需授权或换公版；
  不绕 DRM/付费/广告。详见 README「使用边界与版权」。
- **未决**：桌面壳是否最终随产品分发/单 exe？`ingest` 放 `src/` 还是独立 target？`yt-dlp` 是否
  随 CLI 提供？S 单元 `stitch_domain`/`frame_order` 最终 manifest 口径？均在启动时按当时规范定。

## 8. 明确不在本次范围

- 本计划暂缓：不改 `src/`、`include/`、`tools/`、`assessment/`、阈值/证据；不建 GUI/ingest。
- GNU/Linux/macOS 桌面 GUI、GUI 内谱面编辑、自动更新、安装器不在本计划。
- 不做浏览器插件、Tauri/Rust、Qt；不做直播、付费/会员内容、DRM/广告绕过。
- 不用采集改动读谱判定；不新增/伪造 truth；不把新样本当泛化证明。
- 不清理/迁移旧评估单元；不修改 `assessment/V/` 原图与 truth。

## 9. 启动时先看

- [assessment.md](../../architecture/assessment.md)：单元/manifest/页面语义/评分口径。
- [purify_spec.md](../../spec/purify_spec.md) 与 [purify_system_contract_spec.md](../../spec/purify_system_contract_spec.md)：
  V/S 流程、`stitch_domain`、系统行契约。
- [threshold_policy.md](../../architecture/threshold_policy.md)：阈值/px/证据纪律（采集阈值同样适用）。
- [tools/webui/README.md](../../../tools/webui/README.md) 与 [event_schema_spec.md](../../spec/event_schema_spec.md)：
  GUI 基线功能清单、CLI `--json` 事件契约。
- `assessment/{P,V}/*/*/manifest.json`：V 单元现状；`python/aiaomr_assess/cli/cli_pages.py`：页面语义 gate。
