# 021 重构审查 · 已完成项归档（T4–T6）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

- **T4 `df5ab95`**：明确 `start()` 的连接和队列检查由 daemon 负责，Stub 也会检查。连接测试按调用 ID 等待结果，回放测试按实际任务 ID 检查链的开始、完成顺序及 `finished_tasks`。移除对演示脚本、固定版本串和设备名的依赖，以及提交失败和停止后的固定等待。
- **T5 `f028cec`**：以 `Recruit.extra_tags_mode` 验证描述符的数字枚举序列化，保留类型唯一性、全局派生字段排除与参数校验。删除队列自反断言。公招快照按 MaaWpfGui `_autoRecruitTagList` 独立核对候选顺序，覆盖外服缺少「远程位」「输出」时的过滤和本地化。
- **T6 `476f075`**：分别对 `Official`、`YoStarEN` 用屏障同步 8 个线程首次读取，每份快照都与直接从文件构建的结果比对。自动启动测试控制 EventBus 分发和运行锁，覆盖取消发生在成功回调前、回调后但启动前两种顺序。按调用 ID 确认协调器已处理结果，等待工作线程退出和事件排空后检查未追加、未运行、无失败广播。

## 验证

- Linux `build`、`build-embed` 均构建成功。设置 `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"` 后，两套构建的默认组各 113 个用例通过，真实 Native 组各 2 个用例运行通过。未连接真实设备，未在 Windows 或 macOS 实测。
- `build` 中 T6 的冷缓存并发与取消自动启动用例连续运行 100 轮通过。此次只修改测试与注释，生产逻辑保持不变。

---

## 原审查条目存档

### T4. 把 `CoreStub` 私有行为和演示脚本当成“公共 Adapter 契约”
- **严重度：中｜修复风险：低**
- **位置**：`webui/include/core/maa_core_adapter.h:74-75`；`webui/tests/test_core_adapter.cpp:121,142-160,186-193,246-306,325-366,613-618`。
- **证据与减法**：
  - 任务参数公共断言、Stub 运行中改参回放验证和参数校验注释已随 [C17](021-refactor-1-c17.md) 修复。`start` 的连接和非空队列前置检查仍是 Stub 行为，需在接口注释与测试中区分。
  - `test:325-366` 锁死演示回放脚本精确 `3+12=15` 个事件和第 0～11 下标的消息类型，`version()=="stub"`、`"STUB-DEVICE"` 也逐字对拍——Stub 演示脚本加一个事件就大面积红，对真 core 零防漂移作用。保留 1 条粗粒度回放冒烟 + 跨实现不变量（如 `TaskChainStart` 先于对应 Completed、`finished_tasks` 覆盖提交 id）即可。
  - `test:186-193` 未装载调 `async_connect` 已同步返回 `<=0`，却再 `sleep_for(50ms)` 断言无事件，纯自证耗时，删 sleep 并入同步返回值用例。

### T5. 显然测试与常量镜像断言占比高，维护时只增“改表必红”噪声
- **严重度：中｜修复风险：低**
- **位置与减法**：
  - 测试入口已随 [T2](021-refactor-1-t1-t2.md) 移至 `test_main.cpp`，同时删除了 `CHECK(true)` 冒烟用例。
  - `webui/tests/test_tasks.cpp:70-209`：约 100 多行把 `task_registry.cpp` 静态表的 20 数量、8 个结构化类型名单、`default/enum/min` 原样抄进断言。保留 `describe_task_types` 1 个代表类型/字段验证 JSON 键与类型序列化，以及 `:327-458` 真正测校验分支的用例。
  - `test_tasks.cpp:656-658`：由同一个 `b` 构造两份完全相同对象再断言 `same_queue_structure` 为真，纯自反恒真测试，删。
  - Stub 与注册表的类型名单对照测试已随 [C17](021-refactor-1-c17.md) 删除。
  - `webui/tests/test_recruit_tags.cpp:176-188`：`expected_prefer` 由生产常量 `kPreferCandidateTagIds` 生成，再去断言由同一常量生成的 `prefer_tag_ids`，纯同义反复，根本没独立验证 WPF 16 个 Tag 的内容和顺序。把期望改成独立字面量数组，并补一个“客户端缺其中 2 个候选 Tag 时按原顺序剔除”用例。`:131-141` 对 4 行路径字面量的对拍信号极低，可并入主快照测试。

### T6. 自证性假想时序与“暖缓存伪并发”测试给人虚假信心
- **严重度：中｜修复风险：低**
- **位置**：
  - `webui/tests/test_recruit_tags.cpp`：线程启动前缓存已暖好、线程内命中缓存分支、client_type 不变，名字叫“并发读取”却完全没测冷缓存并发重建；改为多线程同时冷读未缓存客户端键并校验每次完整快照，否则改名如实描述。
  - `webui/tests/test_start_coordinator.cpp:351-355`：取消后固定 sleep 80ms 再断言未启动——若未来出现延迟 100ms 的错误启动 bug 测试照样绿。用可控 worker 同步屏障/在协调器处理完该 call_id 后确认再断言，不靠魔法时长证阴性。
