# 023 · webui 第二轮重构完成记录

> 归档自 [webui 第二轮重构计划](../023-refactor-2.md)。审查基线为 `9f32f6a`，以下保留当时的验证环境与已修复的条目。

## 审查基线

- Linux 开发构建通过。`ctest --test-dir build --output-on-failure` 在允许本机回环监听的环境中通过常规组，195 个用例、3388 条断言。未设置 `MAAWEB_TEST_CORE_DIR`，`maaweb-native-tests` 为 **Skipped**。
- C10 使用临时程序链接 `MaaWebUIInternal` 验证。请求直接调用绑定后的 API 钩子，运行态用 Stub 或手工登记的活动映射，网络用假传输。并发次数和耗时只说明本次现象，不作为验收阈值。其余项来自静态对照。

## C10 · 连续保存时重启提示与运行值脱节（已修复，风险中，`e395866`）

[配置接口](../../../webui/src/http/http_api_config.cpp) 在绑定时保存启动生效的监听地址、token 和各自的 CLI 覆盖标记。[restart_hint](../../../webui/src/config/config_store.cpp) 按 [001](../001-architecture.md) 与启动值比较，仅在判断 CLI 覆盖警告时比较本次保存前后的文档。

[回归测试](../../../webui/tests/test_config.cpp) 验证无 CLI 覆盖、初始端口为 9527 时，连续保存 9528、9528、9527 的结果由 `true / false / true` 修正为 `true / true / false`，并覆盖 host 变化、token 修改或清空、字段缺省及 CLI 覆盖。

## T1–T3 · 测试修正

- T1（`349c3b1`）随 C8 修改活动缓存测试，启动 worker 并通过 `get` 验证冷却、到期单次补拉和并发读取。
- T2（`31264bd`）在 `runtime_mutex` 内提交自动连接并检查瞬时状态，解锁后等待终态。
- T3（`369c04d`）用受控回调与独立销毁线程核对回调退出和析构返回的先后顺序。

### 原审查条目

| 编号 | 影响 | 风险 | 现状与改法 |
| --- | --- | --- | --- |
| T1 | 中 | 低 | [test_activity_source.cpp](../../../webui/tests/test_activity_source.cpp) 的“全失败保留旧数据与冷却”没启动 worker，直接 `refresh_once` 绕过冷却。保留坏响应不覆盖正文的断言，用现有 `AtomicClock`、`Gate` 和 `get` 验证冷却内请求数不变、到期只补拉一次、并发读取先于放行返回。关联 C4、C8。 |
| T2 | 中 | 低 | [test_start_coordinator.cpp](../../../webui/tests/test_start_coordinator.cpp) 的自动连接成功场景未持 `runtime_mutex` 就提交并检查 `pending`，worker 可能先结束。与同文件启动失败用例一致，在锁内提交并检查瞬时状态，解锁后等待终态，用零延时 Stub 重复运行。 |
| T3 | 中 | 低 | [test_http_server.cpp](../../../webui/tests/test_http_server.cpp) 用回调睡眠 150 ms、析构至少 100 ms 推断 join，调度延迟足以误报。用受控回调和独立销毁线程验证回调退出先于析构完成，超时只用于防挂起。 |

## D4 · Copilot 进度说明

[AGENTS.md](../../../AGENTS.md) 已记录 Copilot 单作业功能。[真机执行记录](016-copilot-parity-p0.md)见 2027-01-02 的官服演习验收。D4 的 Native 测试范围说明已在[现行计划](../023-refactor-2.md#三文档与注释问题)中完成。
