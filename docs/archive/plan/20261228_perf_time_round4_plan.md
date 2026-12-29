# 时间性能 Round 4 计划：被否决/搁置方案复审（2026-12-28）

状态：已完成（结果见 [Round 4 报告](../../reports/20261228_perf_time_round4.md)）。前置：`8eae34ed`
（round 3 干净窗口 follow-up；最终 exe `5EE083CB`）。用户要求「再看看过去有没有被否决的方案，
分析，换个角度再做一遍看看」。不改阈值/判定/truth/输出格式；无新 config/spec 键；输出逐字节等价。

## 1. 范围

- 复审历史 NO-GO/被否/评估过但没做/回退项：S2 线程（cv=1）、TAB slide 两视图去重、staff T4 8U ink、
  rest_dots、rest scan_line、rows.symbols、head coarse、skeleton/purify 页级并行、灰度/量化、
  review PNG 压缩、AVX2/LTCG、11-28 §13 非问题等。
- 只做：有明确重开条件或换角度后低风险、可逐字节验证、能在同窗 A/B 证伪的项。

## 2. 实验与决定

1. **E1 TAB slide 扩展视图安全去重**（12-25 建议 #4 / round 3 只做 base band-ink 复用）：保持
   Hough 输入逐像素不变，去扩展 RGB 拷贝 + 整幅 min/max、空块早退。等价 PASS；34 单元 ABBA
   wall −0.37%、measure −0.69%（噪声）→ **无收益，回退**。
2. **E2 phase-aware OpenCV 线程预算**（S2/旧 11-28 X1 的新角度）：仅在外层并行区（measure
   cells/pairs、review/dump 输出并行）把 OpenCV 池收 1，join 后恢复；串行段保持 `min(hw,8,2n)`。
   等价 PASS；34 单元 sweep **CPU −12.6%~−17.4%、wall 中性/不确定**；direct plan_b CPU −15.1%、
   wall −0.6%（rep2/3）；串行 cv 扫描 cv8/12 更差 → 保持 2n。**保留**（CPU/能耗优化，非 wall）。
3. **E3 staff T4 8U ink**：现 template_* 占 staff 子计时 24.2%（<40% 重开阈值）→ **不重开**。
4. 其余：分析记录，不改（详见报告 §1/§5）。
5. 附带修复：harness `\\?\` 清理路径（`892651ef`）+ 回归测试（pytest 131/1）。

## 3. 验收

- 最终 exe `AF73C574`：8 C++ 套件 470 cases / 110,919 assertions、pytest 131 passed / 1 skipped、
  health 7/7；34 单元 review 树 vs 5EE083CB data 0、statuses 一致；direct plan_b rep2/3 PASS；
  `git diff --check` / check_layers / check_format 干净。
- 报告：`docs/reports/20261228_perf_time_round4.md`；残余与未验证见报告 §8。

## 4. 结果摘要

E2 保留：相对 round-3 最终 `5EE083CB`，34 单元 jobs=4 sweep CPU −12.6%（窗口 2）/ −17.4%（窗口 1），
wall 两窗口 −8.7% / +4.4%（环境漂移，不声明收益）；分阶段 measure −9.9%、audit −11.5%、rests −6.7%、
dump −6.4%（窗口 1）。E1 负结果（回退）；T4 不重开；harness 修复。详见报告。
