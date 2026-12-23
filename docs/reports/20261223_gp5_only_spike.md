# T05 GP5-only 格式 spike（2026-12-23）

范围：合成文档 + PyGuitarPro 0.11 dev oracle + 现有 C++ writer `write` 旁路/字节检查；不改产品代码，
不使用真实裁片/模板。产物：`build/tmp/gp5_spike/`。`gp5-spike` 在报告前因 429 中断，保留的
`probe_01_multitrack.py` 已由 lead 复跑，另补 `probe_02_full_grid.py`（见下）。

## 1. 结论摘要

| 问题 | 结论 | 证据 |
|---|---|---|
| 多轨 GP5 容器 | **可行**；trackCount=N，逐轨 block，measure 只写一次共享 header，之后 measure bodies 按 **(小节 × 轨)** 时间优先排列 | probe_01 全 PASS |
| 单轨/目标轨字节兼容 | 3 轨文件中的 Bass track block 与单轨对照 **逐字节相同**（158B）；Bass 的每个 measure body 也逐字节相同；单轨 golden 可保持 | probe_01 all PASS |
| 多轨 header | 全曲仅一份 `MeasureHeader`；key/time/repeat/barline 跨轨共享；三轨引用同一 header | probe_01 |
| MIDI channel/program | 每轨 primary/effect 成对；用到的通道写 GM program，打击乐写 -1，其余写 25；控制表 64 项 | probe_01 |
| 非吉他 notation-only | 可行：`flags2=0x02`（仅 notation，无 tablature/chord diagram）；`fretCount=36`、7 弦虚拟调弦、fret 0–36 可覆盖 **MIDI 0..127** | probe_02 all PASS |
| 非吉他的 string/fret 表示 | GP5 仍只能 string+fret；需把写谱/实音 pitch 映射到虚拟弦/调弦网格。7 弦高→低 `[108,90,72,54,36,18,0]`，fret 0..36 可覆盖全部 128 个 MIDI 值 | probe_02 |
| 钢琴双谱表 | `clefTranspose=0, secondary=12` 能被写入并被 PyGuitarPro 读回；但 GP5 `Note` **无 per-note staff**；真正 GP5 客户端的双谱表显示/归属**未验证** | probe_02 metadata only |
| per-track 写谱调号 | **不能**：key 属于共享 MeasureHeader；模型无 track-level key | probe_01 共享 header；PyGuitarPro `models.py` |
| 乐器半音移调 | 未发现字段：Track 仅有 `clefTranspose` / `clefTransposeSecondary`；无 chromatic transpose；MIDI program 不是移调。故“写谱移调记谱 + 回放正确”不能靠已知字段同时保证 | PyGuitarPro 模型/GP5 笔记 |
| GP5-only 投影建议 | **实音/实调**投影：canonical 保留写谱 pitch/key/transpose；GP5 输出实音 + 全局实调 key。MusicXML 后置再保留原印刷移调记谱 | 见 §4 |

## 2. Probe 01：多轨容器与单轨 parity

命令：`$env:PYTHONPATH='python'; .\.venv\Scripts\python.exe build\tmp\gp5_spike\probe_01_multitrack.py`
（输出全文见终端；脚本内合成 1 轨最小 golden 与 3 轨 Bass+Voice+Trumpet 文档）。

结果（关键 PASS）：

- 单轨：PyGuitarPro 对照与当前 C++ writer golden 字节相同（1466B，`c11f93c8…`）。
- 3 轨：trackCount=3、measureCount=2、PyGuitarPro 读回 3 tracks；仅一份 2 条共享 `MeasureHeader`，
  三轨引用同一 header 对象；m1 4/4 C major/repeat open，m2 4/4 Bb major/repeat close/double bar。
- track metadata：Bass name/Bass、channel 0/1、program 33、flags2 `0x43`、clef `[ -12, 12 ]`；
  Vocal/Voice、ch2/3、prog 53、flags2 `0x2`、clef `[0,0]`；Trumpet/ch4/5、prog 56、`0x2`、`[0,0]`。
- 轨区字节：仅首轨 block 前有 1 字节 0 占位；全部轨后 1 个 0；所有 track block 可精确切分。
- measure body 顺序 `(m1t1,m1t2,m1t3,m2t1,m2t2,m2t3)`；header 区域与单轨 control 完全相同；
  Bass track block/measure bodies 与单轨 control 相同；MIDI 用途见上；PyGuitarPro round-trip
  保留每轨每音 `(string, fret, realValue)`；notation-only 读回 tablature=False、notation=True、
  chord diagrams off；Bass 原有 tablature/notation/diagram 保持。
- 3 轨 measure 区恰好比 1 轨 control 多 addition track bytes（delta=314, added=314）；仅
  trackCount/轨道区/MIDI 分配变化，directions/master reverb/counts 不变。

含义：T19D 的写层结构可按“header 一次 → N 个 track block（仅首轨前加占位，全部轨后加尾 0）→
时间优先的 N 轨 measure body”实现；目标-only（N=1）保持旧字节路径，不把多轨改动泄进目标 golden。

## 3. Probe 02：虚拟 7 弦覆盖 MIDI 0..127 + notation-only

命令：`$env:PYTHONPATH='python'; .\.venv\Scripts\python.exe build\tmp\gp5_spike\probe_02_full_grid.py`

- 7 弦调弦（PyGuitarPro 高→低）`[108, 90, 72, 54, 36, 18, 0]`，`fretCount=36`、fret 0..36。
- 生成 32 小节、每拍一个音、音高覆盖 MIDI 0..127；`flags2=0x02`、clef 0/secondary 12。
- PyGuitarPro 读回：`covered=True count=128 min=0 max=127`；strings 高→低保持
  `[108,90,72,54,36,18,0]`；tablature=False、notation=True、fretCount=36；clef 0/secondary 12。
- 映射规则（T19D 可固化）：对 pitch p，在高→低弦中找 `0 <= p - tuning <= 36` 的第一条，
  fret=p-tuning。该规则确定、无需查表；实现时把低→高 internal tuning 反转写 GP5。

边界：

- 这是 7 弦虚拟网格，不是乐器真实指法；只用于 notation-only 音高承载。对真实吉他/贝斯 TAB 轨
  必须保留其真实 tuning/string/fret，不应用虚拟网格。
- 该网格只验证 PyGuitarPro 读写；GP5 5.x 实际客户端渲染/谱号/和弦显示未验证。
- 写作层现有 `validate_gp5_format` 的 4..7 弦、tuning 0..127、fret 0..36 范围可容纳本方案；
  非吉他轨需要 `flags2=0x02`，不是当前 `0x43`；目标 Bass 仍 `0x43`、原始 tuning 不变。
- 7 弦覆盖 0..127 用 fret 0..36；若未来抬高到更高音，需重新验证。

## 4. 移调/调号限制与建议

- PyGuitarPro `MeasureHeader`（key/time/barline/repeat）为“over multiple tracks”的共享结构；
  probe_01 证明多轨只有一份 header。故 GP5 **不能**给 Bb trumpet 写 D 调写谱 key 而给 bass
  写 C 调写谱 key；所有轨同一 key/time。
- PyGuitarPro `Track` 只有 `clefTranspose`/`clefTransposeSecondary`，没有乐器 chromatic
  transpose 字段；MIDI channel instrument program 不改音高。故没有发现“写谱 transposed 记谱 +
  回放正确”的可编码方式。
- 建议 GP5 首版：canonical 保留写谱 pitch/key 与 `transpose_semitones`；GP5 写实音：
  `sounding_midi = written_midi + transpose`，所有轨写谱 key 换算为实调并校验一致，写唯一全局
  concert key。这样 sax/trumpet 回放音高正确，但 GP5 谱面是实音记谱（非原印刷移调谱）。
  MusicXML 后置可用写谱 pitch/key + `<transpose>` 保留原记谱。
- 若产品要求 GP5 同时显示原印刷移调记谱且回放正确，本 spike 未找到字段支持；需改范围/后置格式，
  或在真实 GP5 客户端/其它 reader 另做格式研究。

## 5. 钢琴双谱表/多 voice

- probe_02 写入 `clef=0, secondary=12` 的“Piano”单轨；PyGuitarPro 读回这两个字段，但不提供
  per-note staff；probe 的 7 弦单轨 notes 全部读回，无法证明 GP5 客户端会按 staff 1/2 分派音符。
- 当前 canonical 模型亦无多 voice；T19D 不能仅凭这两个字段承诺一轨两 staff 的显示/归属正确。
- 建议 T19D 按 T05 风险处理：非吉他双谱表作为一个 track 仅保留为**格式待验证**能力；在真实
  GP5 reader/显示证据补齐前，要么仅支持单谱表其它轨，要么在默认分轨规则中改拆两轨并回评审。
  本轮不把双谱表作为 M2 完成的前提。

## 6. 对 T19D/T19B 的实现输入

- T19D 新增：多轨 track loop、共享 header/时间优先 measures、通道/program 分配、notation-only
  `flags2`、虚拟 7 弦映射、全局实调 key 投影与冲突报错；单轨目标路径保持 golden。
- T19B：`--write-tracks target|all|ids` 决定 N；`all`/显式轨写一份多轨 GP5；不支持/超界显式
  E_WRITE/lossy；不得在 pipeline 过滤非吉他轨。
- 未验证项必须保留：真实 GP5 客户端渲染、piano 双谱表/多 staff 归属、任何未覆盖的谱号/标记、
  `--strict` 下 lossy 具体覆盖清单。

## 7. 未完成/限制

- 未比较实际 Guitar Pro 5/MuseScore 渲染；仅 PyGuitarPro 0.11 读回/字节。
- 未验证 per-track transpose 的任何 RSE/隐藏字段；结论基于公开/已读模型。
- 未验证 MIDI 通道超出首 16 通道/端口分配的多轨复杂场景；probe 用 3 轨 ch0..5。
- 非吉他 `clef` 显示与 concert pitch 的谱号选择待 T19D 实测；钢琴双谱表见 §5。
