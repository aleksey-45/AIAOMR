# slur_tie_slide_stress

- 来源：AIAOMR 自造 GP8 压力谱 `fixture/slur_tie_slide_clean_v4_48.gp`（SYNTHETIC，无版权素材）。
- 图片：由用户用 Guitar Pro 8 手动导出，原文件名 `slur_tie_slide_clean_v4_48#1.png` / `#2.png`；
  两页，3307×4677，300dpi；未修改像素。
- 状态：**dev-only，无 truth，暂不进入准确率门**。
- 用途：给 staff 的 tie / slur / slide 检测做人工对照与后续 truth 冻结；不是扫描鲁棒性门。

## 版面（48 小节，4 小节一 system）

| bars | 内容 |
|---|---|
| 1–8 | tie only；跨小节 tie bar2→3、6→7 |
| 9–24 | slide only；`sl.` 全部是 legato slide（origin-only flag 2：直线 + 弧线），无 destination in/out flag |
| 25–32 | slur only；长 slur bar28、32 |
| 33–40 | tie only；跨小节 tie bar34→35、38→39 |
| 41–48 | slur only；长 slur bar44、48 |

## 技法数量

- tie：60 组（120 端点；4 条跨小节）
- slur：28 条（24 条 4-beat + 4 条整小节 8-beat）
- slide：80 对 legato `sl.` + 8 条独立单音 out 斜线（bar9/12/13/16/17/20/21/24 最后一拍）
- 没有任何 beat 同时带两种技法；slide flag 只用 `{2, 4, 8}`，无 `1/16/32`

## 已知限制

- 没有 GP5 truth / staff_symbols_truth，也没有 expected；`check_units.py` 会报 `dev-only`。
- 当前 staff 的 slur/slide 评分尚无硬门；本单元先作为人工 review / 未来 truth 冻结的锚点。
- 不要把本单元当 P 类准确率门；P 类门仍是 night_dancer / old_man_and_sea / kletka / staff_gallery。

## 原始资产

- `fixture/slur_tie_slide_clean_v4_48.gp` — GP8 源文件（可重新导出 PNG）
- `fixture/slur_tie_slide_clean_v4_48_manifest.json` — 全部 tie/slur/slide 的逐小节位置
- `fixture/README.md` — 生成约束与两种 slide 的编码说明
