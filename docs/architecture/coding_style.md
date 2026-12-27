# C++ / API / 测试风格（AGENTS §3 细节）

`AGENTS.md` 只保留摘要；本文件是审查/实现的详细清单。与 outline/contracts 冲突时以 outline/contracts 为准。

## C++ 风格

- C++20；4 空格缩进；行宽 100；`snake_case` 函数/变量，`PascalCase` 类型，成员 `_` 后缀，常量 `kPascalCase`。
- 头文件 `#pragma once`；include 顺序：本层 public → 其它层 public → 标准库 → 三方库。
- 值语义/`const`/RAII；不裸 `new/delete`；不全局可变状态；不隐式所有权。
- 跨层 API 返回 `Result<T>`，不抛异常；内部可使用异常但必须在边界转成 `Error`。
- `enum class`；不用魔法数字，参数进 `configs/` 或 registry；单位写进类型/注释（px/deg/tick）。**决策阈值禁用绝对 px/luma/chroma**，见 [threshold_policy.md](threshold_policy.md)。
- 注释写“为什么”，不写“是什么”；禁止 markdown/过多历史；公开 API 须简短 doc comment；标识符英文，文档/注释中文。

## API 与数据

- API 只收/返回值类型；不传指针句柄、不暴露内部容器布局、不保存调用方引用。
- 结果可序列化：中间 JSON 带 `schema_version`；字段稳定、可排序、可 diff；`Error` 失败与 `Abstain{reason}` 判不准分开，不用空值混淆。
- 缓存键 = 输入 sha256 + 层版本 + 参数版本；损坏当 miss，不缓存失败。
- 确定性：同一输入重复运行，稳定字段（除时间/耗时/路径）必须一致。
- 容器默认 `vector`；固定长度 `array`；有序 `map`；纯查找 `unordered_*`；输出/golden 不依赖 `unordered_*` 迭代序。
- 禁用/慎用：`vector<bool>`（用 `vector<uint8_t>`）、`valarray`、`list/forward_list`、需更新键的 `priority_queue`、浮点键 map；位集合/掩码用 `bitset`/`vector<uint8_t>`/`BitMatrix`。
- 预分配 `reserve`；`string_view`/`span` 不跨调用保存；不用指针/对象身份当键。
- 中间结构/dump 的字段、坐标帧、单位与证据归属按 [module_contracts.md](module_contracts.md)；单格 reader/helper 只收 `MeasureInput`/`MeasureNeighbor`（投影只在 measure 阶段编排入口：`src/measure/api/cells.cpp`、`row_cells.cpp`）；measure 只按 `tools/check_layers.py` 白名单读窗口 `MeasureCrop` 几何字段，像素只从窗口 `MeasureCropImages` 取（整曲 `SkeletonResult` 不含像素）。

## 测试

- 目录：每层 `src/<layer>/tests/{unit,api,fixtures}`；跨层按需 `tests/{integration,golden,assessment}`，共享 fixture `tests/fixtures`，header-only 工具 `tests/support`；diagnostics/opt-in 不进默认 ctest。
- C++ 用 Catch2；Python 用 pytest；默认离线 stub。每层至少：API 契约、错误/弃权、中间导出测试。
- 图像/JSON 对比用 golden；更新 golden 必须说明原因并保留旧样本。`purify/report.json` 的 `duration_ms/*_ms` 是允许的非稳定计时字段，比较前先归一化。
- 测试必须抓真实失败模式：不测实现细节、不写恒真断言；删测试要说明谁覆盖该失败模式；优先不变量/多尺度，不堆大段快照或重复字段。
- assessment 每曲一目录（`assessment/<class>/<instrument>/<unit>/`）、路径 ASCII；有 truth 才进准确率门；C3 扰动协议必须显式 `--provider stub --stub-path tools/assessment/fixtures/stub/{P,V}`。
- 新增阈值/修改判定必须按 [threshold_policy.md](threshold_policy.md) 给 rule_id/单位/推导或 measured 分布/多尺度验证/C4 状态；不得用单个 C3 条件通过代替泛化证据。
