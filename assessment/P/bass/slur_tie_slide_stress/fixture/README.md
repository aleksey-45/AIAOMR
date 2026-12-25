# SLUR TIE SLIDE CLEAN V4 48

- 文件：`slur_tie_slide_clean_v4_48.gp`（新文件名，避免 GP8 打开旧标签页时导出旧内容）
- Guitar Pro 8 原生 `.gp`；**48 小节 × 8 个八分音符 = 384 个音符**；4/4；Bass 四弦；低音谱号 + TAB；4 小节一 system。

## 这版专门按 GP8 的两种 slide 区分

1. **`sl.`（legato slide，pair slide）**：只在 **origin** 写 flag `2`，destination 不写任何 in/out flag。GP8 画成 **斜直线 + 弧线 + `sl.` 文本**。本版共 **80 对**，全部在 bars 9–24。
2. **单个音/品数字旁的斜线（single-note slide）**：只在独立的自由音符上写 out flag `4`（outDown）或 `8`（outUp）。本版 **8 条**，分别位于 bars 9/12/13/16/17/20/21/24 的最后一拍；它们**不参与任何 `sl.` 对**，也不与 `sl.` 共用音符。

没有 `1`（shift slide）、没有 `16/32`（into from below/above），没有任何音符同时带 out+in flag —— 所以不会出现之前那种双斜线/双 `sl.` 的“筷子”。

## 布局

| 小节 | 内容 |
|---|---|
| 1–8 | tie only（2 个 4 小节 block；跨小节 tie：bar2→3、6→7） |
| 9–24 | **slide only**（4 个 4 小节 block；bars 9–12 是第一个 block：bar9 4 对 sl.+1 条 outUp；bar10/11 各 6 对 sl.；bar12 4 对+1 条 outDown；之后 block 同构） |
| 25–32 | slur only（长 slur 在 bar28、32） |
| 33–40 | tie only（跨小节 tie：bar34→35、38→39） |
| 41–48 | slur only（长 slur 在 bar44、48） |

## 数量与校验

- tie 60 组 / 120 端点
- slur 28 条（24 条 4-beat + 4 条整小节 8-beat）
- slide：**80 对 legato `sl.`** + **8 条 single out slash**
- GPIF flags 统计：`{2: 80, 4: 4, 8: 4}`；没有任何 `1/16/32`；无 beat 同时带 slur+tie/slide
- bars 9–12：每个 bar 都有 slide；tie=0、legato=0（都是 slide-only）
- alphaTab：48 bars / 384 notes；tie 120 端点、slur-origin 100、slide 音符 88

机器可读清单：`slur_tie_slide_clean_v4_48_manifest.json`。
