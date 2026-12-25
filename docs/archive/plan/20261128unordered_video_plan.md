# 无序视频截图：按行切分 + 骨架按小节号排序（2026-11-28）

## 问题

V 类输入是视频截图（如 `assessment/V/bass/da_shi_sui_xiong_kou`，16 张 2560x1600，滚动谱面、
相邻截图重叠 1–4 小节、帧顶/底可能把某条系统切半）。此前 purify `stitch_systems` 假设帧按
输入顺序、且帧间能顺序拼接；截图文件名/输入顺序不可信时，系统行会被拼错或重复，下游小节
顺序/编号随输入顺序漂移。

## 方案（已实现）

1. **purify 行模式**（`PurifyOptions::row_mode`，默认 true，仅 V 的 system_stitch 路径）：
   - 逐帧按线距结构切出系统行（`extract_bands_structured`，避免 V 比例 gap 在“帧顶切在 TAB”时错配）；
   - 只保留完整行；跨帧同一行按内容 NCC 去重；帧顶/底切半的行先丢弃并记
     `row_partial_dropped`（后续再做上下合并）；
   - 去重后行按首次出现帧序打包成页（行序任意），行上方保留印刷号行；
   - **输入顺序可信检测**：按原输入顺序检查相邻帧（V 带 overlap / P2.5 线网格 merge /
     帧级列抽样 2D NCC ≥0.75）；可靠对 ≥ pairs−2 时自动回旧顺序 stitch，记
     `row_mode_skipped_ordered_input`；只有乱序/缺帧才走行模式。`row_mode=false` 强制旧路径，
     `row_mode_force=true` 跳过检测强制行模式（诊断用）。
2. **skeleton 按印刷小节号排序**（`options.video_scale=true`）：
   - 先收集所有页 systems，逐行 `detect_printed_chain` 取每行首个 >0 printed 作 key；
   - 缺号行按相邻已知号插值/首尾外推，全缺号保持原相对顺序；按 key stable 排序；
   - 排序后重建 system/measure 编号、meta.systems/号链/签名关联；跨页相邻行不用错页 band
     切 cell；排序生效记 `systems_reordered`，异常回退 `systems_reorder_failed`。
   - V 印刷号字高带按截图实测放宽：`video_printed_glyph_min_height_deg=0.80`、
     `max=1.70`、`video_printed_digit_accept=0.55`（configs/skeleton.toml + api.hpp 默认值）。
     注：初版定 0.70，实测会让 yuai 断笔碎片（高 0.77deg）通过字高门槛、误读后号链置 0，
     yuai printed 83→82；改 0.80 后 yuai 恢复 83/83，da_shi 有序/乱序样本与 0.70 等价
     （有序 printed 45、乱序 35/42 有号且非递减）。
3. **review 跟随排序**：
   - 乱序 V（skeleton 行序 ≠ 来源页 (page,band.y) 自然顺序）时，review 按排序后行序从来源页
     裁行、纵向拼新页（目标页高=来源页高位数，下限 4000px），页号按行序；item 按竖向重叠
     1:1 平移（bbox/polyline/points/quad），content/seam 夹入行 band；
   - P/S 与本来有序的 V 不触发，走旧逐页路径。

## 验证（2026-11-28）

- V/hanabi（已冻结语料）：自动回旧路径；purify page PNG / measure.json 与基线**逐字节一致**，
  staff 计数 heads 303/hollow 19/stems 303/**beams 105**/flags 35/hooks 35；全量 assessment pass。
- da_shi_sui_xiong_kou ordered（assessment 路径）：旧路径（14/15 相邻对可靠），6 页、49 systems/212 measures，
  review 5 页按行序输出（measure index 1–6/7–11/… 递增）。
- da_shi_sui_xiong_kou 乱序副本（随机文件名）：行模式，6 页、42 systems/182 measures；每行首个 printed
  35/42 有号且非递减（4,10,16,…,178；420/470 为误读，未过滤）。
- stay_with_me/yuai：自动回旧路径（30/120、16/83），全行有号且非递减。
- 全量 assessment：9/9 pass，exit 0（report `assessment/review/202611281620/`）。
- ctest 7/7、fixture 1246 头/25 空心、pytest 161 passed、ruff/spec counts 全过。

## 2026-11-28 18:xx 补充进度

- 有序/乱序输入现在都统一走“行候选 = 完整行 + partial 跨帧上下合并”：dssxk 16 帧
  48 完整行 + 8 partial，成功合并 2 条、丢弃 4 条、去重 6 条 → **44 unique 行**；
  ordered 旧路径因重复行（53 vs 44）自动回退 row mode。
- 旧顺序路径输出前增加行级内容去重（`system_duplicate_dropped`），dssxk ordered
  不再出现 49 systems 的重复行。
- V 印刷号字高下限从 0.70 调回 **0.80**（0.70 会让 yuai 的断笔碎片 7×10+5×4 单独过闸、
  把 `9` 读成 `4` 导致 yuai printed 83→82；0.80 下 yuai/stay/hanabi 与基线逐字节一致，
  dssxk 覆盖不退化）。
- 仍未解决：44 unique 行中 1 条合并行（跨帧接缝处）skeleton 行检测未识别（43 systems）；
  printed `82,82` 相邻重复、420/440/470 误读未过滤；partial 合并暂无单测；行间半透明
  UI 浮层仍会抬高页 adaptive cut。
- 当前基线：全量 assessment 9/9 pass；ctest 7/7；fixture 1246/25；dssxk ordered
  43 systems/183 measures，乱序副本 43 systems/183 measures。

## 已知限制/后续

1. 跨帧切半行仍未做上下合并，MVP 先丢弃并统计 partial（`row_partial_dropped` 明细在 warning）。
2. 有序 da_shi_sui_xiong_kou 走旧路径时仍有重复行（49 systems vs 行模式 42），属旧路径既有去重行为；
   dev-only 单元无 truth，暂不阻塞。
3. 印刷号仍有 420/440/470 误读（长号/计数大字串号），排序对这些行可能偏后；后续可加
   号值合理性/号链一致性过滤。
4. 行间仍可能残留视频半透明浮层（bilibili 面板），会抬高页 adaptive cut；按行抹白会误伤
   hanabi 高亮残留，需单独设计。
5. `src/purify/stitch/system.cpp` 已 1400+ 行，建议后续拆 `system_rows.cpp`。
