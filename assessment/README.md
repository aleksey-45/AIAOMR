# assessment 语料索引

一个单元 = `assessment/<P|V|S>/<song_ascii>/`，结构见
[architecture/assessment.md](../docs/architecture/assessment.md)。所有路径 ASCII；中文/日文原名放
`manifest.json` 的 `source.origin_name`。

**帧顺序**：`manifest.json` 的 `images` 数组顺序就是处理顺序（V 类自上而下，`frame_order:
"top_to_bottom"` 显式声明）。`run_assessment.py` 把该数组逐个文件传给 CLI，不再传目录，
所以文件名怎么排都不会悄悄改变帧序。

**stitch 域**：`manifest.json` 可选 `stitch_domain ∈ {scan, ordered_sequence, video_row}`，
assessment 有值就原样传 CLI `--stitch-domain`（purify 拼接域）。当前：V/da_shi 用 `video_row`
（行模式跨帧 partial 合并），V/hanabi、stay_with_me、yuai 显式 `ordered_sequence`，P 单元省略
（保持旧行为）。缺省不传该参数，行为与旧版一致；未知值视为数据错误（退出码 2）。

## 当前单元

| class | id | 图片 | truth | 状态 |
|---|---|---|---:|---|
| P | `night_dancer` | 4 页 | `truth/night_dancer.gp5` | ready |
| P | `old_man_and_sea` | 1 页 | `truth/old_man_and_sea.gp5` | ready |
| P | `kletka` | 3 页 | `truth/kletka.gp5` | ready |
| P | `staff_gallery` | 3 页 | `truth/staff_gallery.gp5` | ready（GP8 合成必测；非扫描） |
| P | `parade` | 1 页 | — | dev-only（钢琴谱、无 TAB；P 类泛化 smoke） |
| V | `hanabi` | 4 帧 | `truth/hanabi.gp5` + `truth-user.json` | ready（真实 GP；107 小节 / 303 音 / 56 tie-in） |
| V | `yuai` | 7 帧 | — | dev-only（无 truth） |
| V | `stay_with_me` | 12 帧 | — | dev-only（无 truth） |
| V | `da_shi_sui_xiong_kou` | 17 帧 | — | dev-only（无 truth；行模式拼接 `stitch_domain: video_row`） |

## 缺口

- `rokunen`（六兆年）：本地归档 `archive/out/p1/六兆年/truth.json` 存在（`archive/` 不入库），但 `input/` 图片缺失，
  暂不建单元；补齐 7 张图后可建 `assessment/P/rokunen/`。
- `yuai` / `stay_with_me`：没有 truth，只能做 smoke/人工抽查，不进入准确率门。

## 校验

```bash
python tools/assessment/check_units.py
```

`check_units.py` 的 `ready / dev-only / incomplete / invalid` 与迁移计划一致；`--strict` 会把
`incomplete` 视为失败。人工审核图的输出位置与颜色规范见
[docs/architecture/manual_review.md](../docs/architecture/manual_review.md) 和
[docs/spec/manual_review_spec.md](../docs/spec/manual_review_spec.md)。
