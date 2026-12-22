# 前端 i18n

手写轻量方案，无运行时依赖：

- `index.svelte.ts`：`t(key, params)`、`getLocale()` / `setLocale()`、`tm(message)`、`formatClock()`；`locale` 是模块级 `$state`，模板读 `t()` 即自动响应运行时切换。
- `locales/zh-cn.ts` / `locales/en-us.ts`：扁平点分键文案；类型层面用 `satisfies Record<MessageKey, string>` 保证 en-us 键集合与基准 zh-cn 一致。
- 偏好存 `localStorage["maaweb.locale"]`（跟主题一样按浏览器/设备各自保存）；初始值取浏览器语言（`zh*` → `zh-cn`，`en*` → `en-us`，未命中回落 `en-us`）；同时同步 `<html lang>`。

## 键命名规则

1. 概念在 MaaWpfGui 已存在且语义一致 → **复用 WPF 键名与译文**（如 `Connection.AdbPath`、`Settings.Game.ClientType.Official`、`TaskQueue.Farming`），不要改写措辞。上游 xaml 位于 `MaaAssistantArknights/src/MaaWpfGui/Res/Localizations/{zh-cn,en-us}.xaml`，AGPL-3.0，搬运时保留键名即保留出处。
2. MaaWeb 自有文案（Web 专属页面、Stub banner、门页、占位页等）→ `Web.` 前缀，键名自拟。
   - daemon API 错误码文案统一在 `Web.Error.*`（连接专属码沿用 `Web.Connection.Error.*`，任务条目校验 reason 在 `Web.Error.TaskReason.*`）；映射集中在 `lib/api/error-message.ts`，新增错误码时同步映射与两套 locale。
3. 协议字段、事件类型名、日志原文、用户数据不入字典；运行时生成的提示不要存已渲染字符串，存 `Message`（`{ key, params }`），渲染时 `tm()`。
4. 支持 `{name}` / `{0}` 占位符；也兼容 WPF 的嵌套引用 `{key=Other.Key}`。

## 新增/同步文案

```bash
cd front
# 按需从上游抽取指定键（默认读 ~/Repo/MaaAssistantArknights，可用 --repo 或 MAA_WPF_REPO 覆盖）
pnpm i18n:extract Connection.AdbPath Settings.Connection.Title
# 校验键集合一致性、重复键、{key=} 嵌套引用（已并入 pnpm check）
pnpm i18n:check
```

目前启用 `zh-cn`（基准）与 `en-us`；其余 WPF 语言（`zh-tw` / `ja-jp` / `ko-kr`）待需要时再覆盖当前已用键，运行时会经回退链回退到 `zh-cn`。
