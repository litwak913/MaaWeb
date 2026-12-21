# asst/ —— MaaCore C API 头文件 vendor 副本

| 文件 | 上游 |
| --- | --- |
| `AsstCaller.h` | MAA 主仓 `include/AsstCaller.h` |
| `AsstPort.h` | MAA 主仓 `include/AsstPort.h` |

- **来源仓库**：`github.com/MaaAssistantArknights/MaaAssistantArknights`（本地参考副本 `~/Repo/MaaAssistantArknights`）
- **拷贝方式**：原样完整拷贝、不做任何修改；上游演进时重新拷贝同步（ABI 声明漂移是真风险，同步成本 = 一次 copy）
- **用途**：本仓库的接口事实来源（AGENTS.md 钦定）。Native 适配（dlopen + 函数指针表）以这里的声明为 ABI 依据；**无构建期链接**（规则 2/6：运行时 `dlopen`/`LoadLibrary`，头文件不是构建依赖）
- **许可证**：上游 MaaAssistantArknights 以 **AGPL-3.0** 许可发布，本目录文件适用其原始许可证与归属。MaaWeb 仓库整体许可证选择为独立决策（见 `docs/plan/003-backlog.md`）

注意：`AsstMsg` 枚举数值与 `InstanceOptionKey` 数值**不在**这两个公开头中（分别是 core 内部 `src/MaaCore/Common/AsstMsg.h` 与 `src/MaaCore/Common/AsstTypes.h`），由 `webui/include/core/asst_msg.h` 与 `maa_core_adapter.h` 自带常量副本（各 GUI 前端同款做法）。
