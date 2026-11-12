# corpus：乐谱图片与真相（统一目录）

> 2026-11-12 起，所有乐谱测试样例统一放在本目录，一个曲目一个文件夹：
> `images/`（乐谱图片/视频帧）+ `truth/`（对应真相 gp5）或 `truth-user.json`（用户手写真值 JSON）。
> 不再在 tests/fixtures、corpus/truth、out/tmp 等分散存放乐谱样例。

## 现有样例清单

| 曲目 | 目录 | 图片 | 真相 | 状态 |
|---|---|---|---|---|
| 打上花火（class-5，4 帧） | `class5-hanabi/` | `images/1..4.png` | `truth/打上花火.gp5` + `truth-user.json` | ✅ 完整（用户 truth） |
| 雨爱（class-5，7 帧） | `class5-yuai/` | `images/01..07.*` | — | ⏳ 待用户补 truth |
| Stay With Me（class-5，12 帧） | `class5-stay-with-me/` | `images/01..12.jpg` | — | ⏳ 待用户补 truth |
| NIGHT DANCER（class-3） | `class3-night-dancer/` | —（用户大图/测试样例另行提供） | `truth/NIGHT DANCER.gp5` | ✅ truth 在 |
| Клетка（class-3） | `class3-kletka/` | — | `truth/Клетка.gp5` | ✅ truth 在 |
| 老人与海（class-3） | `class3-old-man/` | — | `truth/老人与海.gp5` | ✅ truth 在 |
| 六兆年（class-3） | `class3-rokunen/` | — | — | ⏳ 仓库里没有 truth gp5（此前 bench 跑的是历史产物/外部语料），待用户补 |

## 约定

1. 新增曲目：`corpus/<song-key>/{images/,truth/}`；`song-key` 用短英文小写连字符。
2. 图片：原始输入帧/页，按顺序命名（`01.png`、`02.png`…），不缩放、不裁剪。
3. 真相：优先放 `truth/<曲名>.gp5`；用户手写 JSON 放 `truth-user.json`；两者都没有时目录留空并在上表标 ⏳。
4. 工具/测试引用路径应通过一个统一入口（重建时实现，如 `tools/corpus.py --song <key>`），不要硬编码散落的路径。
5. `corpus/` 下图片与真值入库；不要把临时回放 calls/产物写进来（仍放 `out/tmp/`）。

## 迁移说明（2026-11-12）

- 原 `corpus/truth/*.gp5` → 已移入各曲目 `truth/`（打上花火归 class5-hanabi）。
- 原 `out/tmp/frames`（花火 4 帧）、`out/tmp/yuai/frames`（7 帧）、`out/tmp/stay-with-me/input`（12 帧）→ 已移入对应 `images/`。
- 原 `out/tmp/truth/hanabi-user.json` → `class5-hanabi/truth-user.json`。
- 既有代码/工具中引用旧路径（`corpus/truth/`、`tests/fixtures/pages`、`out/tmp/frames` 等）会在"从零重建"时统一改到本目录；归档前的对照基线可用 git tag `pre-archive-staff-inmeasure` 查旧路径。
