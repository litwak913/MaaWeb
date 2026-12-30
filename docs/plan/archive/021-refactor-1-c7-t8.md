# 021 重构审查 · 已完成项归档（C7、T8）

> 来源：`docs/plan/archive/021-refactor-1.md`（`webui` 重构审查报告）。
> 完成日期：2026-12-29。两项均独立提交，未启用 Native 子集的情况下 `build` 与 `build-embed` 全量 `ctest` 通过，`build` 另连续运行 5 次无抖动。
> 归档文件不再随活计划追改；未完成的 C* / T* / D* 项继续见 `docs/plan/archive/021-refactor-1.md`。

## 完成记录

| 编号 | 提交 | 落地摘要 |
| --- | --- | --- |
| C7 | `95b899a` `fix(bus): guard EventBus processing against sink and normalizer exceptions (C7)` | `EventBus::Impl::process` 统一加 `try/catch` 并记录错误日志（listener 内层兜底保留），`normalizer`、`broadcast`、`events_log` dump/write 抛异常不再导致 drain 线程 `std::terminate`，后续事件继续消费；补 normalizer 抛异常与广播/非法 UTF-8 落盘异常后继续消费的回归测试 |
| T8 | `38a89cf` `refactor(bus): remove drain_once seam and test real drain thread (T8)` | `test_event_bus.cpp` 全部迁移到 `start()` 后台 drain + 条件变量 `Collector`（等待精确条数，无 sleep）：顺序与 payload 透传、listener 扇出、停机残余排空均断言完整序列（含 10 条 heartbeat 精确顺序与 10 行 JSONL）；raw 未映射/非法/过滤用队尾普通事件作屏障确认前序处理完毕；保留空 `events_log` 降级用例，删除空 broadcast 与未 start 停机用例；从公共接口删除 `drain_once()` 和 `request_stop_and_drain` 的未启动排空分支（净删 23 行） |

---

# 原审查条目存档

### C7. `EventBus` 只给 listener 兜异常，normalizer / 广播 / 落盘异常会直接终止进程
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/bus/event_bus.cpp:48-116`、`:118-163`、`:212-220`。
- **证据**：`listener` 有单独 `try/catch`，而 `normalizer(raw)`、`broadcast`、`events_log->info` 都在 drain `std::thread` 内裸奔，任何异常逃逸即 `std::terminate`。另外公开测试缝 `drain_once()` 若在 `start()` 后调用，会与 drain 线程并发跑 `process`，破坏 `EventNormalizer` 单线程假设。
- **减法方案**：在 `process()` 外包一层统一异常日志兜底（listener 内层兜底可保留以保证后续 listener 不受影响）；结合 T8 删除测试专用的 `drain_once` 和未 `start()` 分支后，顺带消除误用面。

### T8. `EventBus` 测试依赖测试专用同步缝 `drain_once`，真实后台 drain 反而只被弱断言
- **严重度：中｜修复风险：中**
- **位置**：`webui/tests/test_event_bus.cpp:56-128,209-228`；`webui/include/bus/event_bus.h:57-58`；`webui/src/bus/event_bus.cpp:207-219`。
- **证据**：前 5 个用例全部不 `start()`、靠手动 `drain_once()` 驱动，且专门测了“未 start 时 request_stop_and_drain”这一生产不可达分支；唯一 `start()` 用例在结束时只检查日志里**出现过一次** heartbeat，没验证发了 10 条是否按序处理 10 条。`:227` 注释声称“停机后不再接受消费”，实际 `publish`/`drain_once` 仍可工作。`:105-114` 测空 `broadcast` 分支，而生产 `daemon_app.cpp:141` 恒传非空 lambda（空 `events_log` 则是真实降级，值得保留）。
- **减法方案**：把顺序、payload 透传、listener 扇出、停机残余排空迁移到 `start()` + 条件变量 Collector（等待精确条数，禁止 sleep）；保留空 logger 降级测试，删纯假想空 broadcast 用例并修正 `:227` 注释。测试迁走后从 `EventBus` 公共接口**删掉 `drain_once()`** 和 `request_stop_and_drain` 的未启动排空分支，纯减法生产代码并消除 C7 中提到的多线程误用隐患。
