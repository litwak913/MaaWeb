# 010 · M3 前端冒烟记录

- **2026-12-23 · Stub**：API/WS 脚本和无头 Chromium 均跑通连接、六链编排与执行、实时日志、热更新、拒绝重复启动、停止和再次启动。
- **2026-12-23 · Native**：Linux 下通过 MaaFw / MaaLinuxControlUnit 验证连接、截图、`StartUp`、`Award` 和 `Fight 1-7`。因 `MaaFwController::start_game` 为空实现，手动启动游戏并设置 `start_game_enabled=false`。
- **2026-12-24 · 前端**：补齐队列交互后，`pnpm check` 和 `pnpm build` 复验通过。
- M3 已关闭。剩余六链全流程、停止与反复启停验证统一在[里程碑](../002-mvp.md#native-真机待验不阻塞-m3)跟踪。
