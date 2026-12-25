# 测试删除审阅：外部资料口径（2026-12-25 查阅）

只读网络资料后提炼的判断标准。外部资料是原则参考，不替代本仓库 AGENTS.md 的测试纪律与真实失败历史。

## 1. 测行为，不测实现细节

- **Kent C. Dodds, “Testing Implementation Details”（2020-08-17）**：实现细节是代码的使用者（终端用户/调用开发者）通常不会使用、看到或知道的东西。测实现细节会造成两类错误：重构合法时测试误报（false negative），以及代码真坏时测试仍过（false positive）。测试应更接近软件真实使用方式；不要为测试造出“第三个用户”。  
  https://kentcdodds.com/blog/testing-implementation-details
- **Google Testing Blog, “Testing on the Toilet: Test Behavior, Not Implementation”（2013-08-05）**：以 Calculator 为例：只断言 `add` 的返回值可以在换实现后仍通过，真正要测的是用户可观察的行为/契约，而不是内部写法。  
  https://testing.googleblog.com/2013/08/testing-on-toilet-test-behavior-not.html
- **Microsoft Learn, “Unit testing best practices for .NET”（更新 2026-11-06）**：单元测试应验证 public-facing 行为；私有方法通常是实现细节，应通过调用它的 public 方法验证最终结果。高覆盖率本身不能证明高质量；过高的覆盖率目标会快速产生递减收益。还建议最小输入、一个 Act、避免测试里写复杂控制逻辑。  
  https://learn.microsoft.com/en-us/dotnet/core/testing/unit-testing-best-practices

## 2. 只测可能坏的东西；删掉没有增量覆盖的测试

- **Martin Fowler, “Is TDD Dead?” Episode 4 “Costs of Testing”（2014-05-27）**：Kent Beck 提出 **delta coverage（增量覆盖）**——这个测试提供了哪些其它测试没有的独特覆盖？**零增量覆盖的测试应删除，除非它提供某种沟通/文档目的**。同一件事用多种方式测试是耦合，而耦合有成本。Kent 的另一心理测试是“只测可能出错的东西”；Martin Fowler 的过测信号是“改代码时花在改测试上的力气比改代码还多”。  
  https://martinfowler.com/articles/is-tdd-dead/
- **Martin Fowler / Ham Vocke, “The Practical Test Pyramid”（2018-02-26）**：单元测试应覆盖非平凡代码路径（正常+边界），但不要与实现绑得太紧；测试 public 接口；在合适的最低层测，避免跨层重复测试同一行为；测试太多/太靠近实现会难以维护并在重构时误报。  
  https://martinfowler.com/articles/practical-test-pyramid.html

## 3. 测试气味（用于“合并/精简”，不能只为行数删）

- **Assertion Roulette**：一个测试里许多无说明的断言；**Eager Test**：一个测试调用被测对象多个方法/测太多事；**Lazy Test**：多个测试用同一 fixture 检查同一方法的不同字段，通常应合并/精简；**Duplicate Assert / Duplicated Code**：同断言或同 setup/断言结构反复出现。  
  https://dl.acm.org/doi/fullHtml/10.1145/3463274.3463335
- 这些气味是精简/重构信号，不等于整测试无价值；若它守护真实 bug/契约，保留并改善可读性。

## 4. 落到本仓库的删除判据（结合 AGENTS.md §2.1）

- **优先删除**：
  1. 零增量覆盖：已有更强测试覆盖同一分支/同一值/同一行为，或只断言同一对象不同字段的“Lazy Test”重复。
  2. 平凡/实现镜像：常量/枚举名字映射/默认值表/help 文案/硬编码规则集合/纯值工具/fixture 数据自检/纯内部 helper 中间步骤/库自身行为；删后若生产代码坏，测试也抓不住。
  3. 合法重构会误报、真实破坏却抓不到的测试：例如断言默认字段值、同一个 map 的每个键、内部函数逐个调用次序。
  4. 旧兼容重复场景：同一行为已在当前契约/端到端测试中覆盖，旧路径仅为了保留旧行为而重复测。
- **保留**：
  - 真实 bug 回归（能说出曾被它抓到的错误，或当前改动针对的失败）。
  - 用户可见 API/CLI/退出码/JSON/XML/`.gp` 输出、序列化/字节/往返契约。
  - strict/lossy 拦截、不落盘、安全拒绝、畸形输入、失败/降级路径、负例。
  - 关键几何/阈值/状态机边界、跨层契约、共享协议。
- **测试可以测低层算法**：本仓库是分层 OMR 流水线，低层模块的几何/模板/检测行为是真实产品行为，不因为“不是 public CLI”就自动删除；只删“不测行为、只测实现/常量/重复”的。
- **多一层测试不自动重复**：低层单元测试守具体分支，CLI/API 测试守集成接线/用户可见输出，二者若覆盖不同失败面可都保留；只有当高层测试完全包含同一行为、且低层或高层其中之一删后仍有等价保护，才建议删较弱的重复。
- **工作树有未提交改动**：对新增/刚改的测试默认保守；可能是本轮 bug 的回归网。删除建议需指出被哪个现存测试取代、删掉后哪一个具体生产错误会漏检。
- **测试数量/行数不是目标**：本次只报“可删/可精简/保留”，删除量不是 KPI；宁可少删也不删掉独特覆盖。
