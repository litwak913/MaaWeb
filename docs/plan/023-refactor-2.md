# 023 · webui 第二轮重构计划

> 待实施。2026-12-31 按 `remove-shit` 审查 `9f32f6a` 的 [webui](../../webui/)，覆盖自有实现、头文件、构建、测试和相关现行文档。[021](archive/021-refactor-1.md) 已归档，接口与分层以 [001](001-architecture.md) 为准。

建议先修持久化、活动缓存和 Fight 状态不一致，再合并重复校验与派发逻辑。**修错与等价重构分开提交**，避免同时改动接口语义和内部结构。

各清单按影响从高到低排列，同级先做回归风险低的项。高影响涉及凭据、数据完整性或本轮任务决策，中影响涉及可用性、错误响应或跨模块维护，低影响为局部重复和说明偏差。风险按改动涉及的调用方、线程与平台评估。

## 审查基线

- Linux 开发构建通过。`ctest --test-dir build --output-on-failure` 在允许本机回环监听的环境中通过常规组，195 个用例、3388 条断言。未设置 `MAAWEB_TEST_CORE_DIR`，`maaweb-native-tests` 为 **Skipped**。
- C10 使用临时程序链接 `MaaWebUIInternal` 验证。请求直接调用绑定后的 API 钩子，运行态用 Stub 或手工登记的活动映射，网络用假传输。并发次数和耗时只说明本次现象，不作为验收阈值。其余项来自静态对照。

## 一、代码问题

### 高影响

#### C10 · 连续保存时重启提示与运行值脱节（语义待明确，风险中）

[restart_hint](../../webui/src/config/config_store.cpp) 比较前后两份文档，[头文件](../../webui/include/config/config_store.h) 描述的是与运行值比较。用初始端口 9527、无 CLI 覆盖的配置，依次保存 9528、9528、9527，得到 `true / false / true`。

建议按头文件定义，以 [启动时生效的监听地址和 token](../../webui/src/app/daemon_app.cpp) 为基准，预期为 `true / true / false`。CLI 覆盖警告仍比较本次修改前后，清空 token 后重启会重新生成。先在 001 明确语义，再修改实现和 `test_config.cpp`。若确定只提示本次修改，则仅校正注释并保留现有结果。

#### C11 · 整份配置保存重复遍历队列并反向依赖任务层（等价，风险中）

[HTTP 预检](../../webui/src/http/http_api_config.cpp) 调用 [validate_config](../../webui/src/config/config_store.cpp)，丢弃其中的规范化队列，再直接调用 `validate_task_queue`，最后 `ConfigStore::apply` 又校验一次。含队列的成功请求将新队列完整处理三遍。`config` 引入 `tasks/task_queue.h`，任务侧又依赖配置，与 001 的依赖方向不符。

先完成 C2、C6。将配置基础字段判定留在 `config`，由 `tasks/queue_control` 组合基础校验与队列规范化，返回可直接比对、下发和提交的同一份结果。收窄写入入口，避免公开可跳过校验的原始 JSON 提交函数。保留原先直接调用 `apply` 的校验保障，迁移调用点和测试时明确区分原文与规范化结果。

验收时确认新队列只校验和规范化一次，旧队列按需读取。多字段错误仍按原顺序报告，校验失败不触发断连或改参，写盘失败保留原配置并逆序补偿已下发的参数，未知键原样保留。启动读旧文件和壳只读探测不走 PUT 严格校验。

#### C12 · Native 符号表重复声明且擦除了槽位类型（等价，风险高）

[CoreNative::load](../../webui/src/core/core_native.cpp) 为同一组导出维护 `Fn*` 别名、`Api` 成员和 `void**` 地址表。改用 `decltype(&Asst…)` 声明成员，按成员真实类型接收解析结果，局部表全部成功后再交给实例。保留一次列全缺失符号、运行时装载、回调边界和 D20 不卸载策略。当前 daemon 失败后不会在同一实例重试，不增加重试机制。

与 [022](022-library-loading-checks.md) 的装载诊断分开。用 `slow_core.cpp` 和缺符号测试库校验成功与失败路径，在 Linux 和 Windows 复核调用约定、动态依赖及慢截图并发测试。

### 低影响

| 编号 | 风险 | 等价简化与验收 |
| --- | --- | --- |
| C13 | 低 | [关卡目录](../../webui/src/resources/stage_catalog.cpp) 的 `client_server` 与 [任务注册表](../../webui/src/tasks/task_registry.cpp) 的 `server_for_client_type` 重复。提取无业务依赖的纯映射，核对六种客户端的目录、Fight 和 Recruit 结果及未知值回落。各资源目录保留自己的译名回退规则。 |
| C14 | 低 | [EventNormalizer](../../webui/src/bus/event_normalizer.cpp) 的非精选 `SubError` 和未知 `SubExtra` 重复组装 `subtask/what/why` 和 `details`。只合并共同构造，核对空字段省略、原始详情、各自级别、精选事件和 OperBox 内部事件。 |
| C15 | 中 | [DaemonContext](../../webui/include/app/daemon_context.h) 已带数据目录，Copilot 和识别绑定又单独接收路径，统一从上下文取值。[prepare_fights](../../webui/src/http/http_api_control.cpp) 在缺少关卡目录时临时构造 `StageCatalog`，生产装配始终提供该对象。测试显式注入本地关卡目录和可控时钟，再移除临时构造。保持锁外读取资源、回锁复核，验证读取期间换队列返回 `409 task_structure_locked` 且没有追加任务。 |

## 二、测试问题

下列项调整测试本身。各修错项的回归用例与对应代码一起提交，优先扩展已有夹具。

| 编号 | 影响 | 风险 | 现状与改法 |
| --- | --- | --- | --- |
| T1 | 中 | 低 | [test_activity_source.cpp](../../webui/tests/test_activity_source.cpp) 的“全失败保留旧数据与冷却”没启动 worker，直接 `refresh_once` 绕过冷却。保留坏响应不覆盖正文的断言，用现有 `AtomicClock`、`Gate` 和 `get` 验证冷却内请求数不变、到期只补拉一次、并发读取先于放行返回。关联 C4、C8。 |
| T2 | 中 | 低 | [test_start_coordinator.cpp](../../webui/tests/test_start_coordinator.cpp) 的自动连接成功场景未持 `runtime_mutex` 就提交并检查 `pending`，worker 可能先结束。与同文件启动失败用例一致，在锁内提交并检查瞬时状态，解锁后等待终态，用零延时 Stub 重复运行。 |
| T3 | 中 | 低 | [test_http_server.cpp](../../webui/tests/test_http_server.cpp) 用回调睡眠 150 ms、析构至少 100 ms 推断 join，调度延迟足以误报。用受控回调和独立销毁线程验证回调退出先于析构完成，超时只用于防挂起。 |
| T4 | 低 | 低 | [test_item_catalog.cpp](../../webui/tests/test_item_catalog.cpp) 删除图标后未检查 `create_symlink` 的错误，建链失败时缺文件也能通过。检查前置条件，允许建链的平台验证指向合法 PNG 的链接被拒绝，缺权限时明确报告该分支未执行。同步核对干员头像用例。 |

## 三、文档与注释问题

| 编号 | 影响 | 风险 | 校正依据 |
| --- | --- | --- | --- |
| D1 | 中 | 低 | [001 的 Adapter 表](001-architecture.md#maacoreadapter) 和 [接口注释](../../webui/include/core/maa_core_adapter.h) 仍把 extras 名称写成触控模式。按 [extras_name](../../webui/src/tasks/connect_request.cpp) 区分指定模拟器配置名与 MaaFw 等触控模式，具体名单只保留在 [连接参数](001-architecture.md#连接参数)。 |
| D2 | 中 | 低 | [001 的工具箱说明](001-architecture.md#工具箱一次性任务与识别结果) 泛指所有工具 `task_chain` 都带来源。[TaskChainExtraInfo](../../webui/src/bus/event_normalizer.cpp) 在观察回调前直接返回。明确生命周期事件与 `extra` 的差异，[active_task_id](../../webui/include/tasks/task_run_tracker.h) 也应注明禁用项可经 `once` 获得映射。 |
| D3 | 中 | 低 | 随 C4、C7、C8、C10、C11 同步 [001](001-architecture.md) 和相应头文件。写清缓存验证与等待边界、停机预算、重启提示和校验归属。当前 `get` 的定时等待未传停止令牌，冷却期间也不会自动预约到期刷新。 |
| D4 | 低 | 低 | [AGENTS.md](../../AGENTS.md) 仍写 Copilot 待做，Native 子集说明也漏了干员和物品目录。按 [002](002-mvp.md) 区分已完成的单作业功能和待验真机执行，测试范围以 [CTest 分组](../../webui/tests/CMakeLists.txt) 和四个 `native` 用例为准。 |

## 四、实施顺序与完成条件

1. **运行时行为**。C10 单独确认接口含义，其他批次可以独立推进。
2. **等价简化**。C11 在队列回归用例稳定后实施。C13–C15 按模块独立提交，C12 单列跨平台验证。T4、D1–D4 随对应模块更新，保留 021 历史记录。

每批运行 `cmake --build build` 和 `ctest --test-dir build --output-on-failure`。涉及路由、WS 或停机的批次，再用 `--no-gui --skip-core` 冒烟确认启动窗口、任务启停、事件顺序和关停。Native 子集单列结果，未启用时明确标记跳过。保持 HTTP 先于 core 装载、回调只投递、鉴权边界、Stub 降级和配置版本不变。
