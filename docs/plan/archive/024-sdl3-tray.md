# 024 · M4 SDL3 托盘和关窗常驻

> Windows/Linux 托盘实现与已执行的平台验证归档于此。KDE 实机验收与真实慢装载复测仍由 [M4](../002-mvp.md#m4--desktop-壳--copilot) 跟踪。

2026-12-31 · [D24](../000-overview.md) · [架构](../001-architecture.md) · [里程碑](../002-mvp.md)

Windows、Linux 已接入。默认关窗退出，系统最小化行为不变。现有配置可在顶层 `gui` 中加入 `"close_to_tray": true`，下次启动桌面壳生效。保留 version 1，旧配置无需迁移。手动隐藏与此开关独立。隐藏期间保留原 WebView、页面和 WS。

## 实现阶段

| 阶段 | 实现 | 验收 |
| --- | --- | --- |
| T1 | vcpkg 固定 SDL 3.4.22，关闭默认 features，Linux 保留 dbus 并在顶层声明 `default-features: false` 关闭 dbus 默认 `systemd` feature。CMakeRC 嵌入由 favicon.svg 转换的透明 64×64 PNG。WebView 主循环每 50 ms 防重入地泵送 SDL 事件 | Linux、Windows 均已验证仅初始化 events |
| T2 | entry 单工作线程通过 CurlHttpClient 直连，首次立即查询，每 2 秒刷新；无正文启停，控制优先、禁止重复、不重试，完成后刷新。主线程更新菜单，失败原因记录 stderr 并显示 10 秒 | 回环测试及 Stub 通过 |
| T3 | Windows 子类化处理 WM_CLOSE 和会话结束；Linux 使用 GTK3 delete-event、destroy、hide 和 present。托盘不可用时禁止隐藏 | Linux、Windows 实测见下 |
| T4 | 200/503 状态头 X-MaaWeb-Pid 与子进程 PID 匹配才拥有 daemon，含 15 秒兜底。退出取消请求并回收工作线程，存活子进程按 X-MaaWeb-Expected-Pid 条件停机，错配返回 409 | 回环测试覆盖装载中、已就绪、缺失及错误 PID。真实慢装载超过 15 秒待复测 |
| T5 | D25/D26 保留三文件布局，--no-gui 不初始化 SDL 或托盘工作线程 | Linux 已检查清单并无显示启动；Windows 已检查清单并验证 --no-gui 启动 |

## Linux 技术依据

本地 SDL `release-3.4.22`（`4efb4a0d`）的 `src/tray/unix/SDL_tray.c` 通过 GTK3 动态加载 `libayatana-appindicator3.so.1` 或 `libappindicator3.so.1`。纯 D-Bus 后端在后续 `8c024f4f3` 引入。升级时需复核 SDL 的 AppIndicator ID、对象路径和 events-only 行为。

GIO 监听 `org.kde.StatusNotifierWatcher`，同时检查 Host 注册和包含本进程 PID 的托盘项。丢失时立即恢复隐藏窗口，重新注册后才可再次隐藏。Plasma 6.8.4 的 `kded6` Watcher 将 `IsStatusNotifierHostRegistered` 固定返回 `true`，因此识别到 Watcher 属于 `kded` 进程时，还要求会话总线上存在 `org.kde.StatusNotifierHost-*` 名称，并监听其 `NameOwnerChanged` 立即刷新；GNOME 等不拥有该名称的宿主仍按 Watcher 属性判断。GNOME 需要 AppIndicator 扩展。

## 验证记录

- GNOME Wayland：用户确认图标可见。通过真实 DBusMenu 触发开始、隐藏、恢复和退出。空队列显示“Start (No tasks enabled)”并写 stderr。
- X11：Xvfb + Openbox + 独立会话总线模拟 watcher。Alt+F4 后窗口取消映射，停止 watcher 后恢复映射；重启 watcher 后重新注册，再次隐藏和恢复通过。无 watcher 时关窗正常退出。尚未在 KDE 实机上验证。
- Linux 可用性模拟（独立 `dbus-run-session`）：用属性恒为 `true` 的假 watcher 分别以 `kded6` 和 `gnome-shell` 进程名运行。`kded6` 模式下宿主名称增删与 watcher 退出均触发可用性切换，`gnome-shell` 模式无宿主名称时仍按属性判断为可用。未在 KDE 6.8.4 实机复验。
- Linux x86_64：标准 vcpkg 安装在 libxcrypt 的 autoconf-archive 检查处中断。使用已有 vcpkg 依赖和本地 SDL 3.4.22 静态构建验证，未修改仓库依赖来源。CPack 压缩包仅有 MaaWeb、libMaaWebUI.so、libMaaWebDesktop.so。解包后清除显示环境，独立配置 Stub 验证启动、取消连接、运行、停止、拒绝错误 PID 及正常停机。
- CTest：普通和 Native 两组均通过，Native 使用 `MAAWEB_TEST_CORE_DIR=$HOME/maarel`。未执行真实游戏任务。
- Windows：2027-01-01 `windows-release` 构建、安装和 ZIP 打包通过，包内仅有 `MaaWeb.exe`、`MaaWebUI.dll`、`MaaWebDesktop.dll`，第三方依赖仅系统库与 MSVC 运行时。解包到无 core 的隔离目录启动：默认 GUI 正常开窗并由子进程监听 daemon，`--no-gui` 启停及 `POST /api/shutdown` 正常，stderr 为空。实机确认托盘图标与菜单、空队列禁用状态、默认关窗退出、`close_to_tray` 下 Alt+F4 隐藏与恢复、最小化后隐藏/显示还原、Explorer 重启后重新注册、注销会话结束、托盘不可用时禁止隐藏及退出清理（含隐藏状态退出）通过。SDL 通过 TaskbarCreated 重注册，当前版本仍无法程序化查询图标是否可见。

正式图标、macOS 和 [018 设置入口](../018-global-settings-parity.md) 后续处理。系统通知和 Overlay 不在本轮范围内。
