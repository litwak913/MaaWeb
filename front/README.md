# front · MaaWeb 前端

MaaWeb 的 Svelte 5 单页应用（SPA）。所有页面渲染归本目录，C++ 侧（webui daemon）只产出 JSON API 与静态文件，不做 SSR（决策 D4/D18，见 `docs/plan/000-overview.md`）。

## 技术栈

- **Svelte 5 + Vite + TypeScript**（`mount` API、runes）
- **Tailwind CSS 4**（`@tailwindcss/vite`，CSS-first 配置，见 `src/app.css`）
- **shadcn-svelte**（nova 风格；组件按需拷入 `src/lib/components/ui/`，经 `pnpm dlx shadcn-svelte@latest add <component>` 引入）
- **sv-router** 文件路由：`src/routes/*.svelte` 即页面，路由表由 Vite 插件构建期生成（`sv-router/generated`），无 SvelteKit

## 开发

```bash
pnpm install
pnpm dev      # Vite dev server，/api 与 /ws 代理至 webui daemon
pnpm build    # 产物输出 front/dist，交 webui 静态挂载
pnpm check    # svelte-check + tsc
```

dev 代理目标默认 `http://127.0.0.1:9527`，可用环境变量覆盖（见 `vite.config.ts`）：

```bash
MAAWEB_DEV_SERVER=http://127.0.0.1:9528 pnpm dev
```

需要先在别处启动 daemon：仓库根 `cmake --build build` 后运行 `MaaWeb --no-gui`（无 core 环境加 `--skip-core` 用 Stub）。

## 目录

```
src/
├── main.ts / App.svelte   # SPA 入口，挂载 sv-router
├── app.css                # Tailwind 4 + shadcn 主题变量 + Noto Sans 变量字体
├── routes/                # 页面（文件路由）：/ /copilot /debug /settings/{connection,appearance,advanced} /tools/{layout,recruit,operbox,depot,gacha,peep,minigame}
└── lib/
    ├── api/               # daemon 客户端单例：client（含二进制截图）/token/ws/status/connect/connect-call/tasks/run-log 与 types
    ├── tools/             # 小工具会话：peep.svelte.ts（牛牛监控自动连接与拉帧循环）
    ├── tasks/             # 任务参数校验、草稿错误桥、日志格式化
    ├── components/        # layout、auth-gate、connection-dot、tasks/、tools/、ui/（shadcn-svelte 组件）
    ├── i18n/              # 手写双语字典
    ├── nav.ts             # 应用级导航单一数据源
    └── utils.ts           # cn() 等 shadcn 工具
```

当前页面：长草（`/`）、战斗（`/copilot` 占位）、小工具（`/tools` 文件路由，六 Tab 布局；`/tools/peep` 牛牛监控可用，其余占位）、设置（`/settings`：连接表单已随 M2 落地，外观含亮暗切换，高级占位待 M3）、Debug（事件流）。连接会话单例在 `lib/api/connect.svelte.ts`，WS 连接与重连在 `lib/api/ws.svelte.ts`，监控会话在 `lib/tools/peep.svelte.ts`。

## 约定

- 依赖只走 pnpm；C++ 侧依赖只在根 `vcpkg.json`，互不越界。
- 后端 API 契约以 `docs/plan/001-architecture.md` 为准（M1/M2 已落地状态、配置读写、WS 事件帧与连接端点；M3/M4 端点当前为 501 占位），前端消费方变更先改文档。
- 长列表（日志流等）预留 `@tanstack/svelte-virtual` 虚拟滚动。
- 涉及 shadcn-svelte 组件的新增 / 更新 / 定制 / 组合时，AI 协作者应加载 **`shadcn-svelte` skill**（本目录含 `components.json` 即为其触发条件），获取项目上下文、组件文档与用法示例。
