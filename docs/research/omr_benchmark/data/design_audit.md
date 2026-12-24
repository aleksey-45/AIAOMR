# design_audit 记录（report.html v3 / task-49 + task-51 审计同步）

工具：`design_audit`（渲染后的页面度量）。
目标：`build/tmp/omr_benchmark/final/report.html`（v3；主单元 = gallery_without_tab，6 张内嵌图，约 1.77 MB；新增“AIAOMR 扣分审计”小节与更正后的 fig5/根因）。
路径说明：工具对本地绝对/相对路径报 “resolves outside the workspace”，故用
`python -m http.server 8766 --bind 127.0.0.1 --directory build\tmp\omr_benchmark\final`，以
`http://127.0.0.1:8766/report.html` 审计；审计结束后临时服务已停止（旧的 8765 残留进程已清理）。HTML 内嵌全部图片，离线双击即可打开。
v1（staff_gallery 报告）的审计记录保存在 `archive/design_audit_staff_gallery_v1.md`。

## 最终结果（report.html v3，task-51 重建后）

| viewport | 结果 | Type sizes | Non-neutral colors |
|---|---|---|---|
| 1200 px | **No violations across 400 elements.** | 12.5, 13, 14, 15, 18, 28 px | none |
| 390 px | **No violations across 400 elements.** | 12, 12.5, 13, 14, 15, 17, 24 px | none |

v3（task-51）相对 v2 新增“AIAOMR 扣分审计”小节（表 4–7、relaxed、homr/TAB 对比、优先级）、更正后的 fig5 图注/根因与 fig5 脚注；重建后（report.html 1,772,203 B，含 6 图）审计结果仍为 0 / 0。fig4/fig6 字节未变（sha 前缀 `eeb43ef86f6c` / `eb5de980c715`），fig5 更新为 `13635424ae3a`（293,782 B）。

## 迭代与修复

| 轮次 | 发现 | 处理 |
|---|---|---|
| 1（v2 初版，1200） | 仅 1 项 low `line-length`：3 个文本块 >75 字符/行（最长 103）：`td.txt`、`code`、`code` | 表 3 的 SMT 长备注缩短（细节移到表下 note）；生成命令注释缩短；长 inline code（SMT 路径、`meta.key_changes` 表达式、sha256 全值、oemer 命令）缩短或移到 note；`gallery_without_tab_staff_eval.py` 等路径改为短引用 |
| 2（1200） | 仍 1 项 low：`code`，最长 84（命令块首行注释 + 长 inline 定义行） | 命令块注释 "# 1) extract + verify whiteout metrics ..." 再缩短；成功后为 0 |
| 3（最终，1200 / 390） | **0 violations** | — |
| 4（v3 重建，1200 / 390） | 0 violations（新增审计表 4–7 与更正文案后复核） | — |

- 390 px 始终为 0（仅 6 个响应式字号）；无 contrast / 圆角 / 中文 mono / spacing-grid 项。
- 页面风格延续 v1：白底、无卡片/阴影/渐变；正文 15 px、图注/注释 14 px、表格 13 px、副标题 18 px、主标题 28 px、代码 12.5 px；文字均中性墨色。

## 工具原始输出（最终）

```text
http://127.0.0.1:8766/report.html at 1200px
No violations across 400 elements.
Type sizes: 12.5, 13, 14, 15, 18, 28px
Non-neutral colors: none
```

```text
http://127.0.0.1:8766/report.html at 390px
No violations across 400 elements.
Type sizes: 12, 12.5, 13, 14, 15, 17, 24px
Non-neutral colors: none
```

## 备注

- 图像/文字截断另由 `whiteout_figure_layout_check.json`（matplotlib 文本 bbox：fig4 50 / fig5 32 / fig6 21 个文本，0 重叠、0 越界）、`read_image` 逐张与 `verify_deliverables.py`（6 张内嵌 PNG 与 charts 字节一致）复核；见 `qa_notes.md`。
- `report.html` 1.71 MB 是 6 张 220 dpi PNG base64 内嵌（自包含单文件）的代价；SVG 与 2x PNG 另存于 `charts/`。
