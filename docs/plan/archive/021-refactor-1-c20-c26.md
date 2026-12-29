# 021 重构审查 · 已完成项归档（C20–C26）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

| 条目 | 提交 | 结果 |
| --- | --- | --- |
| C20 | `6b668f4` | 事件分派与固定 `what` 映射改为静态表，先查消息再解析 JSON。`details` 按引用读取，链额外参数排除 `uuid`。按链和轮次清理主题缓存，简化终态跟踪。 |
| C21 | `3ac7e17` | 只读探测和启动共用主文件及备份读取，版本不支持时仍拒绝。POSIX 用 `mkstemp` 创建私有文件，写入前确认 `0600`，清理前保存替换失败原因。 |
| C22 | `044d5ff` | 每次重建快照时，每份词条文件最多解析一次，客户端自身语言复用 `client_name`。删除重复索引、异常处理和缓存容量分支，空 provider 直接返回不可用。 |
| C23 | `daf073d` | 目录探测与测试共用平台库名，缺件信息只写入 `detail`。装载错误码不变，失败由调用方记录，更新锁序说明。 |
| C24 | `b5c7a3e` | 执行和结构比较直接使用规范化队列。注册表只为 `SwitchTheme.themes` 补默认值；启动和热更新在参数副本上原地覆盖派生字段。 |
| C25 | `ab84fd6` | 精简 WS 队列、壳探测结果和 HTTP 包装，统一按值传递 `DaemonContext`。`core_mode` 由已发布的 Adapter 提供，发布前仍返回 `503 core_not_ready`。 |
| C26 | `0c945aa` | 管道初始化失败拒启，注册失败回滚，析构时恢复原信号处理方式并等待在途回调退出。Windows 改用原子等待和通知，避免直接删锁导致丢失唤醒。日志目录检查使用 `error_code`，等级名由 spdlog 提供。 |

同步处理了 T1、T6、T9 中与这些改动直接相关的测试。首次测试还复现了自动连接失败时 `pending` 已清除、`start_failed` 尚未送达的时序问题，C20 将该断言改为同时等待状态和事件。其余测试待办保留在原报告。

## 验证

- Linux 的 `build` 和 `build-embed` 均构建通过。两套 CTest 均设置 `MAAWEB_TEST_CORE_DIR`，各通过 112 个用例、1558 条断言，包含 Native 安全子集和真实公招资源。未连接真实设备或运行游戏任务。
- 两种构建均在隔离目录通过 Stub HTTP/WS 冒烟：来源鉴权、SPA 路由和缺失资源、连接、启动、单条与批量热更新、自然完成、再次启动、停止、断开、关机。WS 确认当前链沿用 `CE-6`，排队链采用 `AP-5`。目录模式另验空 `index.html` 返回 404。
- 两种构建均验证 Stub 收到 `SIGINT`、Native 收到 `SIGTERM` 后正常停机。Linux 独立程序注入 `pipe2`、`F_GETFL`、`F_SETFL`、两次 `sigaction` 注册失败，验证回滚和处理器恢复；限制文件描述符或阻塞主日志目录时 daemon 均拒启并返回 1。Windows、macOS 未实测。

---

## 原审查条目存档

### C20. `EventNormalizer` 用 29 连字符串 `if` 代替静态表，msg 分派写两遍，且有重复深拷贝与清理漏网
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/bus/event_normalizer.cpp:44-73`、`:110-217`、`:343-356`、`:364-435`、`:497-512`、`:522,561`；`webui/src/tasks/task_run_tracker.cpp:210-239`。
- **证据与减法**：
  - `classify_extra` 约 90 行里 28 项只是固定 `what → {kind, level}`，改成静态数组/哈希表 + 6~8 行查找，仅 `RecruitResult` 的 `level>=5` 保留一段特判，净删约 70–80 行。
  - `mapped_msg` 13 项和后面 `switch(msg)` 13 项完全重复，删掉不可达的 `default` 分支路径。用一张 `AsstMsg → Category` 表先查类别（未命中直接 `Unmapped`，**再 parse JSON**），既消一次 switch 又严格保留“未映射 msg 即使带坏 JSON 也记 `unmapped` 而非 `invalid`”的现行契约。
  - `details_object` 返回 `const json&`（缺失返回函数内 static 空对象），消掉多处整棵 `details` 深拷贝（如 `:522` 与 `:561` 的两次拷贝）。
  - `TaskChainExtraInfo` 过滤信封字段时把上游自动注入的 `uuid` 一并排除；`switch_theme_targets_` 在收到无 `taskid` 的 `{}` `TaskChainStopped`（此时 `erase(0)` 擦不到真实 id）或 `AllTasksCompleted` 时清空兜底。
  - `TaskRunTracker` 删掉重复三次的 `int_or_zero`、同条件重复的 `payload.value("task_chain",...).empty()`、两个分支完全相同的 `update_active_status`，以及算完写进 `chain.status` 后马上 `chains_.clear()` 根本无人读的 `keep_completed` 死计算。

### C21. `ConfigStore` 写盘错误码被清理动作覆盖，0600 权限设置时机过晚，`.bak` 恢复逻辑复制两份
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/config/config_store.cpp:290-325`、`:347-358`、`:375-423`、`:454-494`。
- **证据与减法**：
  - `rename(tmp,file,ec)` 失败后 `remove(tmp,ec)` 成功会把 `ec` 清成 0，最终报 `"原子替换失败: Success"`（`:416-420`）。先保存 `rename_ec` 或用独立 `rm_ec`。
  - 含 token 的 `.tmp` 先按默认 umask（常是 0644）写完全文再 `chmod 0600`（`:389-413`），同机其他用户存在读取窗口；打开文件后、写内容前设置权限即可。
  - `Impl::read_document` 是一行透传包装，内联删除。
  - `read_config_readonly` 与 `load_and_init` 复制了约 35 行主文件/`.bak` 解析与错误拼接。抽一个内部纯读取函数共用，但必须保留“主文件 JSON 合法而 version 不支持时**不采纳 `.bak`**”这一特殊分支与现有日志语义。

### C22. `RecruitTagCatalog` 同一文件解析两遍，多层重复兜底和只为假想场景存在的缓存分支
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/resources/recruit_tag_catalog.cpp:39-75`、`:96-113`、`:129-189`、`:219-248`。
- **证据与减法**：
  - Official/Bilibili 时客户端词条文件与 `kLabelSources[0]` 是同一个 `recruitment.json`，却解析两遍；直接复用解析结果（顺带动 `TagTable` 只为 label 表构建从未读取的 `entries` vector）。
  - `cache.size() >= 8` 清缓存以 `client_type` 为键，而生产 provider 只会返回 6 个合法客户端之一，正常最多 6 个键；删掉该伪容量管理，并明确 provider 返回合法 `client_type` 的前置约定。空 provider 现在还会拿 `""` 去拼 `global//resource/...` 读盘，改为开头直接返回 `unavailable`。
  - 内层 `parse_tags_file` 已包 `try/catch` 且 parse 用了 `allow_exceptions=false`、字段都判了 `is_string()`，外层又包一层；`is_directory` 预检、`has_tags_object` 内层判空、`is_regular_file || ec` 都有冗余分支。保留一层异常边界和真实判空即可。

### C23. `CoreNative` / `core_paths` 有一批只服务旧注释或未读字段的结构
- **严重度：低｜修复风险：低**
- **位置**：`webui/include/core/core_native.h:10-17,27-30`；`webui/src/core/core_native.cpp:190-261,407-412,428-430`；`webui/include/core/core_paths.h:16`；`webui/src/core/core_paths.cpp:12-77`。
- **证据与减法**：
  - `core_native.h:10-11` 声称 6 个 `kLoadCode*` 供“daemon 分派、契约测试断言”，实际 daemon 只按 `core_dir_explicit` 分派，测试从不读它们；它们只在 cpp 内被转成 `std::string` 放进 `CoreLoadResult.code` 再打日志。删除 6 个多余常量、直接保留契约要求的 code 字面量，或改为测试真正断言 `code`（二选一，别维持假注释）。
  - `CoreDirProbe.missing` 生产无人读取，只服务测试里 `missing.size()` 断言，而同一内容已拼进 `detail` 又重复打日志；删字段，测试改验 `detail` 中的关键缺失项。
  - `find_core_lib` 三个平台分支各造一个只有 1 个元素的数组再 range-for；直接定义单个 `kCoreLibName` 后做一次 `is_regular_file`（函数缩到约 8 行）。
  - `load` 内 10 处带 `elapsed_ms()` 的 debug 进度日志信息密度低，失败原因最终又在调用方重打；保留装载开始/完成和失败日志即可。任务参数归一化已随 [C17](021-refactor-1-c17.md) 合并。
  - 重写 `core_native.h:27-30`“核内调用不持锁做耗时事”的失实线程模型注释（`load`、`disconnect` 都持锁）。

### C24. 已规范化队列上的“非布尔 enabled 视为 true”与派生字段重复拷贝
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/tasks/task_queue.cpp:131-158`、`webui/src/tasks/task_executor.cpp:26,34-42,100-104`、`webui/src/tasks/task_registry.cpp:369-407`；`SwitchTheme` 默认值在 `task_queue.cpp:82-91`。
- **证据与减法**：
  - `task_queue` 和 `task_executor` 仍将非法非布尔值当成启用。按规范化契约直接 `.at("enabled").get<bool>()`、`.at("params")`，`same_queue_structure` 用 `value("name", std::string{})` 可删掉一半迭代器查找和 `entry_name` 辅助。
  - `with_derived_task_params(type, json params, ...)` 调用方传参时拷一次、按值参数又拷一次，且非 object 重置 `{}` 掩盖上游错误。改为 `void apply_derived_task_params(type, json& params, client_type)` 原地覆盖写（覆盖写已足够，不必先 strip），`strip`/`apply` 共用规则判断。`server_for_client_type` 收入匿名命名空间，删掉只为它准备的 `"unknown" → "CN"` 防御测试。
  - `SwitchTheme.themes` 的默认值已经存在 descriptor 的 `default_value` 里，却又在通用队列规范化器里按类型字符串硬编码补一次，且放在参数校验之后（依赖 `required=false` 才碰巧生效）。移到 `task_registry` 的参数规范化小步骤并在校验前执行，保持“只补这一项默认、不注入其他字段”的契约。

### C25. 一批可直接删的死字段、单次包装与重复声明（适合一个小 commit）
- **严重度：低｜修复风险：低**
- **清单与位置**：
  - `WsFrameQueue::empty()` 全仓零调用；构造默认参数 `limit=256` 无人省略使用且与 `http_server.cpp:29` 重复，`limit==0?1:limit` 钳制也无真实输入来源（`ws_frame_queue.h/.cpp`）。删 `empty()`、默认参数和零值钳制。
  - `DaemonProbeResult::status` 只写不读；`ShellTarget::base_url` 生产只在内部拼 `window_url`，改成局部变量；`webui_version/core_mode` 若生产诊断不读可一并收窄（`main/shell_target.h/.cpp`）。
  - `http_server.cpp` 的 `make_ws_frame`、`read_file` 各只调用一次，内联（`read_file` 保留非空语义）；`heartbeat.cpp` 的 `now_epoch_ms` 单次包装可内联。
  - `task_registry.h` 的 `field_kind_name` 只在同 cpp 内使用，移入匿名命名空间并从公开头删掉；`find_task_type` 的 `type.empty()` 特判冗余（表内无空串）。
  - 重复声明：`connect_request.h:3,10-12` 已 include 又前向声明 `MaaCoreAdapter`。
  - `DaemonContext` 使用不一致：`http_api_control.cpp:22-23` 与 `http_api_tasks.cpp:18-20` 写 `ctx_ref` 形参再立即拷成 `ctx`；`bind_*_api` 统一按值接收轻量视图。停机回调已随 C16 改为只捕获 `request_shutdown`。
  - `DaemonApp` 里 `core_mode` 字符串引用与 `core_adapter` 双源同步维护，全生产只有一处读取；可改成由已发布 adapter 或启动期固定值推导，删 `std::string&` 成员。

### C26. `signals` 与 `logging` 的小型错误处理与死锁块
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/main/signals.cpp:18-74`、`:81-133`；`webui/src/main/logging.cpp:31-45,68-98`。
- **证据与减法**：
  - `signals`：`pipe2`/`fcntl` 不检查返回值，管道创建失败时 `wait()` 的 `read(-1)` 立即失败，按“宁可误停”分支让 daemon 装配完成后立刻退出并返回 0。`pipe2` 失败状态应让 `install_shutdown_handler` 返回 false，走已有拒启出口。
  - `ShutdownSignal` 析构只 close fd，不恢复 `SIG_DFL`/注销 Windows handler、不清全局 `g_shutdown`；栈对象析构后到进程退出前来信号存在 UAF 窗口。先注销 handler、再置空指针、最后 close fd；`install_shutdown_handler` 部分注册失败也应回滚。
  - Windows `request()` 中 `{ const lock_guard lock(mutex_); }` 空块锁完立即释放，纯摆设，删。
  - `logging`：`fs::is_directory`（`:42`）与 `if (ec || !fs::is_directory(debug_dir))`（`:95`）使用抛异常重载且在 `try` 外，权限/ENAMETOOLONG 会绕过“返回 false/nullptr”的契约；改用已存在的 `error_code ec`。删掉第二个手抄 `level_name` switch，直接用 `spdlog::level::to_string_view`（核实输出字面量为 `"error"`）。
