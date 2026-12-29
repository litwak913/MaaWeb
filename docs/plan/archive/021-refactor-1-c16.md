# 021 重构审查 · 已完成项归档（C16）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-29。

## 完成记录

提交 `70c38d5` `refactor(http): unify API replies and simplify route registration (C16)`。

`HttpServer` 通过 `api_handler` 适配无参数与带请求体的钩子，所有 REST 响应经 `respond` 写入 `ApiReply` 的状态码、响应体和 Content-Type。错误体共用 `error_reply`。移除未装配时的伪状态和业务路由 501 分支，保留两个 Copilot 占位路由。`DaemonApp` 直接绑定公招词典快照，删除 `bind_resources_api` 及其源文件。

原审查后已新增 `HttpServer` 停机测试，只装配被测钩子。14 条已实现路由中，13 个同步钩子返回 `ApiReply`；`/api/shutdown` 由 HTTP 线程生成 202 响应，延时线程只执行 `void` 停机回调，保留去重、取消和 join 语义。

- 新增 HTTP 回归测试，验证 `503 core_not_ready`、自定义 Content-Type 和含零字节的请求体与响应体。
- `build` 与 `build-embed` 构建及全量 CTest 通过。未设置 `MAAWEB_TEST_CORE_DIR`，Native 子集未启用。
- Stub 冒烟：开发构建与重构前的 28 组响应逐一对比，状态码、响应体、Content-Type 和 Cache-Control 一致；嵌入构建的 API 响应也与基线一致。覆盖鉴权、SPA 回退、配置、词典、队列热更、下标溢出、截图、连接与任务控制、关机、404 和两个 501。WebSocket 收到 `connection`、`async_call`、`task_chain` 和 `subtask`。

---

# 原审查条目存档

### C16. `HttpServer` 14 个可选钩子是早期“冻结占位契约”遗留，路由表大面积机械复制
- **严重度：中｜修复风险：低**
- **位置**：`webui/include/http/http_server.h:24-80`；`webui/src/http/http_server.cpp:36-51`、`:243-417`；`webui/src/http/http_api_resources.cpp:8-13`。
- **证据**：
  - 生产 `DaemonApp` 总是注入全部 14 个业务钩子，`webui/tests` 没有任何地方实例化 `HttpServer`；但每条路由都保留 `!config.x → 501` 分支，`get_status` 还保留一份永不触发的伪 200 响应（`core_mode:"none"`，且漏了契约字段 `active_tasks`）。
  - 14 段包装 lambda 几乎逐行重复，其中 12 段把 Content-Type 写死为 `"application/json"`，无视 `ConfigReply::content_type`。
  - `ConfigReply` 名字停留在 M1；`http_server.cpp` 的 `set_json_error` 与 `http_reply.cpp` 的 `error_reply` 重复拼同一错误 JSON；`bind_resources_api` 整文件只为给单个 lambda 赋值。
  - `http_server.h:93` 注释说 `start()`“重复调用不做保护”，实现 `:604` 明明有 `running.exchange` 保护。
- **减法方案**：加文件内 `respond(res, reply)` 统一写 `status/body/reply.content_type` 和一个小型钩子路由注册助手；`ConfigReply` 改名 `ApiReply`，14 个钩子统一返回类型。删除业务路由上的未注入分支与伪 `get_status`（保留 `/api/copilot`、`/api/copilot/upload` 两个真实未实现端点的 501）。若想进一步消掉 `std::function` 成员表，可改成单个路由安装回调，但用本地泛型 helper 已足够减法。同步删 `bind_resources_api` 或保留直接注册，不维持空壳分层。
- **验证**：仓库内没有 `HttpServer` 裸实例测试依赖这些分支；改后做一轮 curl 冒烟即可。
