# MaaCore C API 头文件副本

**核对基线**：[MaaAssistantArknights v6.23.5（`c5a3115dd3`）](https://github.com/MaaAssistantArknights/MaaAssistantArknights/tree/c5a3115dd3d4fc7cd4d0c7d6e74974dfa5a8bb7f/include)。本目录的 `AsstCaller.h`、`AsstPort.h` 与该提交 `include/` 下的同名文件逐字节一致。同步时原样复制两份文件并更新基线。

**用途**：头文件提供编译期声明与 ABI 类型依据。[CoreNative](../../../src/core/core_native.cpp) 用 `decltype(&AsstXxx)` 确定函数指针签名，运行时通过 `dlopen` / `LoadLibraryW` 加载 MaaCore 动态库，构建期不链接该库。

**内部枚举**：公开头未定义 `AsstMsg` 与 `InstanceOptionKey` 的枚举值。[asst_msg.h](../asst_msg.h) 和 [maa_core_adapter.h](../maa_core_adapter.h) 分别按上游 `src/MaaCore/Common/` 下的 `AsstMsg.h` 和 `AsstTypes.h` 维护副本。

**许可证**：两份头文件保留上游 **AGPL-3.0** 许可证与归属。MaaWeb 整体许可证另行决定，见[后续需求](../../../../docs/plan/003-backlog.md)。
