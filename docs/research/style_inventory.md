# Staff 语料风格/来源盘点

日期：2026-12-22  
范围：`assessment/P/`（20 个单元：16 ready + 4 dev-only）与 `assessment/V/`（5 个单元）。

## 结论（先说重要的）

1. **有 staff truth 的单元画面几乎全是 GP 风格**：5 个干净 truth 单元 + `tenshi` 压力集，共 6 个；其中 4 个 P、2 个 V。  
   - 干净 5 单元 = 15 页；加 `tenshi` = 32 页。  
   - 视觉上均为 Guitar Pro 风格排版/字形；没有看到 MuseScore/Sibelius/Finale 等独立刻印风格。**但“画面像 GP”不等于“有 GP 源文件/已确认软件”**，见第 5 点。
2. **真正的“其他渲染风格”主要是 alphaTab**：4 个 P 单元（`aitsura`、`go_go_maniac`、`plan_b`、`yuushinron`）由 alphaTab 1.8.4 从 GP8 源渲染；它们**都没有 staff truth**（只有 measure/TAB truth）。
3. **“少量其他风格”还有一个 `parade`**：钢琴大谱表截图，dev-only，无 truth，不属于 bass staff 主数据。
4. 因此：之前说“3 种印刷风格”不准确。更准确的说法是：
   - **刻印/渲染风格**：staff truth 几乎只有 **GP 一种**；alphaTab 是另一种但无 staff truth；`parade`/PDF-only 也不进主 truth。
   - **来源/获取类型**：干净 5 truth 单元 = 3 个真实扫描（`kletka`/`night_dancer`/`old_man`）+ 1 个 GP8 导出（`staff_gallery`）+ 1 个 V 视频截图（`hanabi`）；加 `tenshi` 后 V 为 2 个。
5. **“GP 源/truth”要单独看**：
   - `da_shi_sui_xiong_kou`、`stay_with_me`、`yuai` **没有 truth，也没有 GP 源**；画面是 GP-style，但录制时用的软件无法从仓库证实。
   - `hanabi`、`tenshi` 有用户提供的 `.gp` truth，但图片仍是视频截图，**画面软件未证实**。
   - `kletka`/`night_dancer`/`old_man_and_sea` 是 `source.kind=scan`，**没有 `.gp` 源**；只有 GP truth（`.gp`）。
   - `staff_gallery` 明确是 GP8 PNG 导出；`slur_tie_slide_stress` 也是 GP8 PNG，但无 staff truth。
   - 结论：**不要让“有 GP truth”或“画面像 GP”被写成“已确认由 GP 软件渲染”**；严格说只能写 GP-style / GP-derived truth。
   - **字体补充**：`fire_bird`、`ishizue_no_kakan`、`parade_yorushika`、`sore_de_boku_wa_ongaku_o_yameta` 的 PDF 都内嵌 `GPBravuraRegular`；其 name table 显示 GPBravura v1.204 是 Bravura 的 OFL 改名/子集（© 2016 Steinberg，Reserved Font Name `Bravura`）。所以 GP8 属于 **Bravura 家族**，不是第四种独立字体设计；`staff_gallery` 是 GP8 PNG，无字体名，但同属 GP8 渲染链。

> 对论文：RQ1 获取链比较仍成立（同单元内配对，控制内容和 GP 风格）；但**跨刻印风格/字体泛化基本未测**。claim 必须限定为 “GP-style bass staff corpus”，不能写“印刷 OMR 通用鲁棒”。若要把“风格”作为真正维度，需要给 alphaTab 或独立公共谱面补 staff truth（成本另计）。

## P 单元

| 单元 | 状态 | 页 | 来源/渲染 | staff truth | 备注 |
|---|---|---:|---|---|---|
| `aitsura_zenin_dousoukai` | ready P | 7 | GP8.1.4 源 → **alphaTab 1.8.4** | 无 | 其他渲染器；无 staff truth |
| `black_shout` | ready P | 5 | GP8.0.0 + PDF（Qt 5.15） | 无 | GP8 风格 |
| `doukoukai` | ready P | 7 | GP8.1.5 + PDF | 无 | GP8 风格 |
| `eternal_flame` | ready P | 6 | GP8.1.5 + PDF | 无 | GP8 风格 |
| `fire_bird` | dev-only | 5 | PDF-only（GPBravura 等；推测 GP 导出） | 无 | 无 truth |
| `go_go_maniac` | ready P | 10 | 旧二进制 GP → **alphaTab 1.8.4** | 无 | 其他渲染器；无 staff truth |
| `ishizue_no_kakan` | dev-only | 5 | PDF-only（GPBravura 等） | 无 | 无 truth |
| `kletka` | ready P | 3 | 真实扫描（400dpi；GP 风格） | **有** | 主 truth |
| `moujiki_natsu` | ready P | 5 | GP8.1.5 + PDF | 无 | GP8 风格 |
| `night_dancer` | ready P | 4 | 真实扫描（600dpi；GP 风格） | **有** | 主 truth |
| `old_man_and_sea` | ready P | 1 | 真实扫描长图（600dpi；GP 风格） | **有** | truth 仅覆盖 17/58 小节 |
| `parade` | dev-only | 1 | 钢琴大谱表截图 | 无 | 非 bass；无 truth |
| `parade_yorushika` | ready P | 6 | GP8.1.0 + PDF | 无 | GP8 风格 |
| `plan_b` | ready P | 16 | GP8.1.1 → **alphaTab 1.8.4** | 无 | 6 弦 guitar；无 staff truth |
| `seiza_ni_naretara` | ready P | 5 | GP8.1.5 + PDF | 无 | GP8 风格 |
| `slur_tie_slide_stress` | ready P | 2 | GP8 PNG 导出 | 无 | 仅 measure/slur stress；无 staff truth |
| `sore_de_boku_wa_ongaku_o_yameta` | dev-only | 5 | PDF-only（GPBravura 等） | 无 | 无 truth |
| `staff_gallery` | ready P | 3 | GP8 PNG 导出（600dpi） | **有** | 主 truth |
| `tenkyuu` | ready P | 9 | GP8.1.0 + PDF | 无 | GP8 风格 |
| `yuushinron` | ready P | 5 | GP8.1.5 → **alphaTab 1.8.4** | 无 | 其他渲染器；无 staff truth |

## V 单元

| 单元 | 状态 | 页 | 来源 | staff truth | 备注 |
|---|---|---:|---|---|---|
| `da_shi_sui_xiong_kou` | dev stress | 17 | 视频截图（Bilibili） | 无 | 无 truth、无 GP 源；画面 GP-style，软件未证实 |
| `hanabi` | ready V | 4 | 视频截图（游戏/演奏视频） | **有** | 用户提供 GP truth；画面软件未证实 |
| `stay_with_me` | dev stress | 12 | 视频截图 | 无 | 无 truth、无 GP 源；画面 GP-style，软件未证实 |
| `tenshi_ni_fureta_yo` | ready V (fail) | 17 | 视频截图（Bilibili） | **有（stress）** | 用户提供 GP truth；结构门既有 fail；仅 stress |
| `yuai` | dev stress | 7 | 视频截图 | 无 | 无 truth、无 GP 源；画面 GP-style，软件未证实 |

## 对论文的影响

- **RQ1（同内容、同单元内变化获取链）**：5 个干净 truth 单元里，扫描 3、GP8 导出 1、V 截图 1。获取链和来源类型是部分耦合的（不是每个单元都能生成所有自然来源），但受控 C1–C4 可在每个单元内配对，因此 RQ1 的 acquisition 对比仍然有效。应报告 “source/acquisition 类型” 分组，不要把它全部叫“style”。`da_shi` 等无 GP 源的 V 单元只用于 acquisition/stress，不用于“GP 软件”归因。
- **RQ2/RQ3 泛化**：没有任何非 GP 刻印单元的 staff truth。分类器在 5 个 GP 单元间 LOO 的结果不能说明跨字体/刻印泛化。alphaTab 4 个单元没有 staff truth，最多作为 **renderer-shift stress**（需先补 staff truth 才能进准确率）。
- **可写的 limitation**：  
  > Our staff-truth evidence covers a single visually GP-style engraving family, with variation mainly in acquisition/source (scan, direct export, video screenshot). Original software is unverified for some scan/video units; cross-engraving/font generalization is not established; four alphaTab-rendered P units lack staff truth and are reserved for future work.
- **若要扩风格**：最低成本是给 1–2 个 alphaTab 单元补 staff truth（同源 GP/alphaTab 渲染，成本可控），或加入独立公共谱面；不要用合成字体变体冒充真实刻印多样性。
