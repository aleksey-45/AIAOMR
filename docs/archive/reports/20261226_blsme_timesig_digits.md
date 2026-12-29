# BLSME 拍号数字原型（0–9，每数字两个候选）与 BLSME 材料整理（2026-12-26）

范围：只用 BLSME 五个字体生成拍号（time signature）数字 `timeSig0`–`timeSig9` 的统计原型；
每个数字固定两个 mean 候选（K=2），用 5 个字体穷举二划分选“最差 in-set NCC 最高”的一组。
这是 **glyph-level、clean、闭集** 的 BLSME 材料，不改产品模板/阈值/C++，不做真实页评估。

## 1. 结果

- 10 个数字 × 2 个 mean 原型 = **20 个原型**；全部 5 字体 × 10 数字闭集分类
  **50/50（100%）** 正确，每个字体 10/10；最差同字体 margin 0.151（digit 9 / Leland）。
- K=2 的 in-set 最差 NCC 范围 **0.927–0.967**；mean NCC 0.935–0.977。
- 因为 150 个“单类换划分”检查中闭集准确率都保持 5/5，K=2 最终由 max-min NCC 决定
  （同 worst 时 mean NCC 高者，再按规范分组序）。
- **2、4、7 的 K=2 最差 NCC 低于常用的 0.95 目标**（0.927 / 0.932 / 0.931），但闭集准确率
  仍 5/5；本轮按要求保留两个候选（K=3 时 2/4 为 .951/.952，7 为 .947）。
- LOO（留一字体重训）闭集准确率仍 50/50，但 NCC 明显降低（最差 0.731，digit 4）；
  证明这是闭集覆盖材料，不是未见字体泛化证明。

逐数字的簇、NCC、K=1/2/3 对比、LOO、margin 见
[`timesig_digits/README.md`](../../research/figures/blsme/timesig_digits/README.md)；完整
manifest（含字体版本/SHA-256、逐原型来源、pairwise NCC、源 bbox）在
[`manifest.json`](../../research/figures/blsme/timesig_digits/manifest.json)。

## 2. 方法

- 字形：SMuFL `timeSig0`–`timeSig9`（U+E080–U+E089）；512 px 渲染 → 裁 ink bbox → 等比
  缩入 128×128（内框 112 px）→ 居中 → z-score；与 `tools/font_templates.py` 其它套件同口径。
- 每个数字：对 5 个字体枚举 15 个二划分（`set_partitions`），每簇取 mean alpha 原型，
  按最差 in-set NCC 选优（复用 `select_mean_partition`）。
- 准确率：10 个数字的全部原型对所有字体字形做闭集最近原型 top-1；margin = 最高类分 −
  次高类分。LOO 每次留出一个字体、用其余 4 个字体重选 K=2 原型，再对留出字体分类。
- 字体：Bravura 1.38、Leland 0.80、Sebastian 1.400、Finale Maestro 2.7、Finale Engraver 1.4
  （SHA-256 记录在 manifest）；字体文件不入库。

## 3. 产物与目录整理

新增：

- `tools/font_timesig_digits.py`：只负责拍号数字套件（复用 `font_templates.py` 的渲染/
  归一化/划分原语；不修改其既有 suite）；输出 `manifest.json`、20 张 128×128 原型、
  `blsme_timesig_digits_contact_sheet.png`（1257×1886，5 字体 + 2 原型/行，标注簇来源、
  min NCC、acc、码位）。
- `docs/research/figures/blsme/timesig_digits/`：上述接触表、manifest、20 原型、README。
- `docs/research/figures/README.md`：研究图索引。

整理（`docs/research/figures/blsme/`）：

- 原来直接放在 `blsme/` 根下、与 `clef_acc/` 混在一起的符头/休止材料移入 **`head_rest/`**：
  `manifest.json`、`prototypes/*`、`blsme_head_rest_contact_sheet.png`（原
  `blsme_templates_contact_sheet.png`）、`README.md`；路径/链接同步更新。
- `clef_acc/` 保持原位；根 `README.md` 改为套件索引（head_rest / clef_acc / timesig_digits）；
  新增 `timesig_digits/`。
- 字体二进制、渲染中间物只在 `build/tmp/font_study/`（gitignore）；`docs` 只留派生图与统计量。
- 其他 docs 对 `figures/blsme/` 的引用仍指向根 README/目录，无需改论文材料。

留档图：`docs/research/figures/blsme/timesig_digits/blsme_timesig_digits_contact_sheet.png`。

## 4. 复现与验证

```powershell
# 字体在 build/tmp/font_study/fonts/（不入库）
.\.venv\Scripts\python.exe tools\font_timesig_digits.py
# -> build/tmp/font_study/timesig_digits_templates/
```

- 生成器重复运行产物一致（manifest/PNG hash 检查，见 §5）；
- `python -m py_compile tools/font_timesig_digits.py` 通过；历史 C++/pytest 门禁不受影响
  （本轮无 C++/include/truth 改动）。
- 生产代码净行数：**0**（新增仅为 dev-only 工具 + docs 图/清单/说明）。
- 未验证：真实页候选、低清/模糊/旋转/线残留/粘连、真实字体域外压力、K=3、产品接入、
  `font_template_export.py` 导出、阈值与 C4 证据；因此现在不能直接替换产品模板或宣称
  端到端收益。

## 5. 备注

- K=2 是本轮用户指定；如果坚持 BLSME 的 0.95 最差 NCC 门槛，建议把 2/4/7 提升为 3 个候选
  （或等真实退化/真实裁片出来后再定），不要为了过门槛静默改设计。
- 下一步若走产品接入：先做 `timesig_digits` 的导出格式（20 个原型如何分 proposal/
  verifier）、与当前 19 模板的候选级 A/B、16 单元 SHA/GP 对拍；字母与小节/TAB 仍按域
  另做，不与拍号数字混用同一分类头。
