# 023 · webui 第二轮重构计划

> 实施中。2026-12-31 按 `remove-shit` 审查 `9f32f6a` 的 [webui](../../webui/)，覆盖自有实现、头文件、构建、测试和相关现行文档。[第一轮重构](archive/021-refactor-1.md)和[本轮 C10、T1–T3](archive/023-refactor-2-completed.md)已归档。接口与分层以 [001](001-architecture.md) 为准。

**修错与等价重构分开提交**，避免同时改动接口语义和内部结构。

各清单按影响从高到低排列，同级先做回归风险低的项。高影响涉及凭据、数据完整性或本轮任务决策，中影响涉及可用性、错误响应或跨模块维护，低影响为局部重复和说明偏差。风险按改动涉及的调用方、线程与平台评估。

## 一、代码问题

### 高影响

#### C11 · 整份配置保存重复遍历队列并反向依赖任务层（已完成，等价，风险中）

[`config`](../../webui/src/config/config_store.cpp) 只校验基础字段并负责持久化。[`tasks::ConfigUpdate`](../../webui/src/tasks/queue_control.cpp) 统一校验整份请求并规范化队列和基建方案，直接提交也会拒绝无效文档。[HTTP](../../webui/src/http/http_api_config.cpp) 比对、热更新、保存和响应共用同一份结果。空闲时不复制旧队列。

[配置测试](../../webui/tests/test_config.cpp)、[自动连接测试](../../webui/tests/test_start_coordinator.cpp)和[热更新测试](../../webui/tests/test_tasks.cpp)覆盖首错顺序、未知键透传、旧文件读取与只读探测、校验失败无副作用、写盘失败保留原文和逆序补偿。Linux 下用 GDB 统计单次成功 PUT 的 `validate_task_queue` 调用，空闲时仅新队列一次，运行中新旧队列各一次。常规组、Native 组和 Stub HTTP/WS 冒烟均通过。

#### C12 · Native 符号表重复声明且擦除了槽位类型（等价，风险高）

[CoreNative::load](../../webui/src/core/core_native.cpp) 为同一组导出维护 `Fn*` 别名、`Api` 成员和 `void**` 地址表。改用 `decltype(&Asst…)` 声明成员，按成员真实类型接收解析结果，局部表全部成功后再交给实例。保留一次列全缺失符号、运行时装载、回调边界和 D20 不卸载策略。当前 daemon 失败后不会在同一实例重试，不增加重试机制。

与 [022](022-library-loading-checks.md) 的装载诊断分开。用 `slow_core.cpp` 和缺符号测试库校验成功与失败路径，在 Linux 和 Windows 复核调用约定、动态依赖及慢截图并发测试。

### 低影响

| 编号 | 风险 | 等价简化与验收 |
| --- | --- | --- |
| C13 | 低 | 已随 [M5.0](002-mvp.md) 完成。关卡目录和任务注册表共用 `schedule::server_for_client_type`，[回归测试](../../webui/tests/test_game_calendar.cpp)覆盖六种客户端的目录、Fight 和 Recruit 结果及未知值回落。各资源目录保留自己的译名回退规则。 |
| C14 | 低 | 已完成。[EventNormalizer](../../webui/src/bus/event_normalizer.cpp) 的非精选 `SubError` 和未知 `SubExtra` 共用 `fill_subtask_fallback`，只将非空字符串 `subtask/what/why` 写入 `params`，单独保留原始 `details`。[回归测试](../../webui/tests/test_event_normalizer.cpp)覆盖字段省略、两种兜底事件的名称与级别、精选事件和 OperBox 内部事件。 |
| C15 | 中 | 已完成。Copilot 和识别接口统一从 [DaemonContext](../../webui/include/app/daemon_context.h) 取数据目录。[prepare_decisions](../../webui/src/http/http_api_control.cpp) 使用上下文注入的 `StageCatalog`，锁外读取资源，回锁后复核。[回归测试](../../webui/tests/test_start_coordinator.cpp) 注入本地关卡目录和可控时钟，验证识别接口与 Fight 预检共用库存快照，读取期间换队列返回 `409 task_structure_locked`，不发布旧决策、不追加任务。 |

## 二、测试问题

下列项调整测试本身。各修错项的回归用例与对应代码一起提交，优先扩展已有夹具。

| 编号 | 影响 | 风险 | 现状与改法 |
| --- | --- | --- | --- |
| T4 | 低 | 低 | 已完成。[物品图标](../../webui/tests/test_item_catalog.cpp)和[干员头像](../../webui/tests/test_operator_catalog.cpp)共用 [PNG 夹具](../../webui/tests/catalog_png.h)。先确认普通文件可读、建链成功且通过链接能读到相同的有效 PNG，再验证目录拒绝读取。缺少权限或文件系统不支持建链时明确报告跳过该分支，其他建链错误使测试失败。 |

## 三、文档与注释问题

| 编号 | 影响 | 风险 | 校正依据 |
| --- | --- | --- | --- |
| D1 | 中 | 低 | [001 的 Adapter 表](001-architecture.md#maacoreadapter) 和 [接口注释](../../webui/include/core/maa_core_adapter.h) 仍把 extras 名称写成触控模式。按 [extras_name](../../webui/src/tasks/connect_request.cpp) 区分指定模拟器配置名与 MaaFw 等触控模式，具体名单只保留在 [连接参数](001-architecture.md#连接参数)。 |
| D2 | 中 | 低 | [001 的工具箱说明](001-architecture.md#工具箱一次性任务与识别结果) 泛指所有工具 `task_chain` 都带来源。[TaskChainExtraInfo](../../webui/src/bus/event_normalizer.cpp) 在观察回调前直接返回。明确生命周期事件与 `extra` 的差异，[active_task_id](../../webui/include/tasks/task_run_tracker.h) 也应注明禁用项可经 `once` 获得映射。 |
| D3 | 中 | 低 | C11 已同步 [001](001-architecture.md) 和相应头文件中的校验归属。随 C4、C7、C8、C10 核对缓存验证与等待边界、停机预算和重启提示。当前 `get` 的定时等待未传停止令牌，冷却期间也不会自动预约到期刷新。 |
| D4 | 低 | 低 | [AGENTS.md](../../AGENTS.md) 的 Native 子集说明还缺干员和物品目录，测试范围以 [CTest 分组](../../webui/tests/CMakeLists.txt) 和四个 `native` 用例为准。 |

## 四、实施顺序与完成条件

C13–C15 按模块独立提交，C12 单列跨平台验证。T4、D1–D4 随对应模块更新，保留 021 历史记录。

每批运行 `cmake --build build` 和 `ctest --test-dir build --output-on-failure`。涉及路由、WS 或停机的批次，再用 `--no-gui --skip-core` 冒烟确认启动窗口、任务启停、事件顺序和关停。Native 子集单列结果，未启用时明确标记跳过。保持 HTTP 先于 core 装载、回调只投递、鉴权边界、Stub 降级和配置版本不变。
