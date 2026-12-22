// 简体中文：基准语言（键集合以此为准）。
// 非 `Web.` 前缀的键取自 MaaWpfGui/Res/Localizations/zh-cn.xaml（AGPL-3.0），
// 按需用 scripts/extract-wpf-i18n.mjs 抽取，保持键名与原文一致；
// `Web.` 前缀为 MaaWeb 自有文案。详见同目录 README.md。

export const zhCn = {
	// ---- WPF 复用键 ----
	"Common.Clear": "清空",
	"Connection.AdbPath": "ADB 路径",
	"Connection.Address": "连接地址",
	"Connection.Config.LDPlayer": "雷电模拟器",
	"Connection.Config.MuMu": "MuMu 模拟器",
	"Connection.ConnectFailed": "连接失败",
	"Connection.Connecting": "正在连接模拟器……",
	"Connection.TouchMode": "触控模式",
	"Connection.TouchMode.AdbInput": "ADB Input（不推荐使用）",
	"Connection.TouchMode.MaaTouch": "MaaTouch（实验功能）",
	"Connection.TouchMode.MiniTouch": "Minitouch（默认）",
	"Connection.TouchMode.ModAvdExtras": "ModAVD 触控（实验功能）",
	"Connection.TouchMode.MumuExtras": "MuMu 触控增强（实验功能）",
	"Copilot.Title": "自动战斗",
	"Settings.Advanced.Title": "高级设置",
	"Settings.Connection.Title": "连接设置",
	"Settings.Game.ClientType": "客户端类型",
	"Settings.Game.ClientType.Bilibili": "Bilibili服",
	"Settings.Game.ClientType.Official": "官服",
	"Settings.Game.ClientType.Txwy": "繁中服 (txwy)",
	"Settings.Game.ClientType.YoStarEN": "国际服 (YostarEN)",
	"Settings.Game.ClientType.YoStarJP": "日服 (YostarJP)",
	"Settings.Game.ClientType.YoStarKR": "韩服 (YostarKR)",
	"Settings.Language.Title": "语言",
	"Settings.Theme": "界面主题",
	"Settings.Theme.Dark": "暗色",
	"Settings.Title": "设置",
	"TaskQueue.Farming": "一键长草",
	"TaskQueue.PostAction.ExitArknights": "退出 明日方舟",
	"TaskQueue.Task.StartUp": "开始唤醒",
	"TaskQueue.Task.Fight": "理智作战",
	"TaskQueue.Task.Award": "领取奖励",
	"TaskQueue.Task.Mall": "信用收支",
	"TaskQueue.Task.Infrast": "基建换班",
	"TaskQueue.Task.Recruit": "自动公招",
	"TaskQueue.Task.Roguelike": "自动肉鸽",
	"TaskQueue.Task.Copilot": "自动战斗",
	"TaskQueue.Task.SSSCopilot": "保全派驻",
	"TaskQueue.Task.ParadoxCopilot": "悖论模拟",
	"TaskQueue.Task.SingleStep": "单步任务",
	"TaskQueue.Task.VideoRecognition": "视频识别",
	"TaskQueue.Task.Depot": "仓库识别",
	"TaskQueue.Task.OperBox": "干员识别",
	"TaskQueue.Task.Reclamation": "生息演算",
	"TaskQueue.Task.StrongholdProtocol": "卫戍协议",
	"TaskQueue.Task.SwitchTheme": "更换主题",
	"TaskQueue.Task.Custom": "自定任务",
	"TaskQueue.Task.OperProgress": "干员培养",
	"Toolbox.Title": "小工具",

	// ---- 导航 / 应用壳 ----
	"Web.Nav.Debug": "Debug",
	"Web.Nav.Open": "打开导航",
	"Web.Nav.SwitchPage": "切换页面",

	// ---- 连接状态点 ----
	"Web.Connection.Status.Online": "已连接",
	"Web.Connection.Status.Reconnecting": "重连中",
	"Web.Connection.Status.Offline": "离线",
	"Web.Connection.Status.Unauthorized": "未授权",
	"Web.Connection.Status.Aria": "连接状态：{status}",

	// ---- 访问令牌门页 ----
	"Web.Auth.Title": "MaaWeb 需要访问令牌",
	"Web.Auth.Description":
		"远程访问须提供令牌，见 daemon 端 maaweb.json 的 listen.token 或启动参数",
	"Web.Auth.TokenPlaceholder": "访问令牌",
	"Web.Auth.Submit": "连接",
	"Web.Auth.Verifying": "验证中…",
	"Web.Auth.Error.InvalidToken": "令牌无效，请检查后重试",
	"Web.Auth.Error.Unreachable": "无法连接服务，请确认 daemon 是否在运行",

	// ---- 设置：外观 ----
	"Web.Settings.Appearance.Description": "主题与语言偏好保存在本浏览器。",
	"Web.Settings.Language.Description": "界面语言，立即生效；保存在本浏览器。",
	"Web.Settings.Theme.DarkModeDescription": "关闭时跟随浅色主题；切换立即生效。",

	// ---- 设置：高级 ----
	"Web.Settings.Advanced.Description": "尚未落地的配置能力。",
	"Web.Settings.Advanced.Body":
		"配置文件读写（监听地址、token 等整份 maaweb.json 编辑）将于 M3 落地。当前可通过 GET/PUT /api/config 直接操作。",

	// ---- 连接页 ----
	"Web.Connection.Description":
		"配置 adb 与模拟器连接参数；重复连接为重连语义（任务运行中会被拒绝）。",
	"Web.Connection.AdbPathPlaceholder": "adb 可执行文件路径，如 /usr/bin/adb",
	"Web.Connection.AddressPlaceholder": "如 127.0.0.1:5555",
	"Web.Connection.Preset.GenericAdb": "Waydroid / 通用 adb",
	"Web.Connection.SelectClientType": "选择客户端",
	"Web.Connection.SelectTouchMode": "选择触控模式",
	"Web.Connection.TouchMode.Description":
		"点击/滑动的注入方式。Linux MaaFramework 控制器选 MaaFw，并在下方高级选项配置 extras。",
	"Web.Connection.TouchMode.MaaFw": "MaaFw（MaaFramework）",
	"Web.Connection.Connected": "已连接",
	"Web.Connection.NotConnected": "未连接",
	"Web.Connection.Connect": "连接",
	"Web.Connection.Reconnect": "重新连接",
	"Web.Connection.AdvancedExtras": "高级：extras（连接附加配置）",
	"Web.Connection.ExtrasLabel": "extras JSON 对象",
	"Web.Connection.ExtrasDescription":
		"连接前透传 AsstSetConnectionExtras（name = 触控模式取值）。MaaFw 必须含 control_unit（MaaLinuxControlUnit / MaaAndroidNativeControlUnit），可配 target_is_pc、screen_resolution 等。",
	"Web.Connection.WaitingEvents": "等待连接事件…",
	"Web.Connection.StubBanner.Title": "演示模式（Stub）",
	"Web.Connection.StubBanner.Description":
		"当前 daemon 以 Stub 假体运行，连接与任务均为回放模拟。以 --core-dir 启动参数指向真实 MaaCore 目录（或设 MAA_CORE_DIR）可切换为 native。",
	"Web.Connection.StubBanner.Dismiss": "关闭演示模式提示",
	"Web.Connection.Success": "连接成功",
	"Web.Connection.FailedWithReason": "连接失败：{why}",
	"Web.Connection.FailedUnknown": "连接失败（原因未知，可在 Debug 页看事件流）",
	"Web.Connection.Timeout":
		"60 秒内未收到连接结果（事件可能在中断期间丢失），已替你刷新状态——可直接重试（重复连接为重连语义）",
	"Web.Connection.PersistWarning":
		"连接参数已提交，但写入配置失败（{reason}）——重启后表单需重填",
	"Web.Connection.ExtrasMustBeObject": "extras 必须是 JSON 对象（{…}）",
	"Web.Connection.ExtrasInvalidJson": "extras 不是合法 JSON：{message}",
	"Web.Connection.ParseFailed": "解析失败",
	"Web.Connection.Error.MissingField": "必填字段缺失（adb 路径 / 地址 / 客户端类型）",
	"Web.Connection.Error.InvalidTouchMode": "触控模式被 core 拒绝，请换一个",
	"Web.Connection.Error.InvalidExtras":
		"extras 对象校验失败（MaaFw 需要 control_unit 字段）",
	"Web.Connection.Error.SubmitFailed": "连接提交失败（core 内部拒绝，详见 daemon 日志）",

	// ---- daemon API 错误（M3 错误体 code 化）----
	"Web.Error.InvalidJson": "请求体不是合法的 JSON",
	"Web.Error.InvalidTaskIndex": "任务下标非法",
	"Web.Error.NotFound": "请求的接口不存在",
	"Web.Error.Unauthorized": "未授权（访问令牌无效或缺失）",
	"Web.Error.NotImplemented": "该功能尚未实现",
	"Web.Error.Internal": "服务内部错误",
	"Web.Error.CoreNotReady": "core 尚未就绪（装载中或装配失败，请稍候或查启动日志）",
	"Web.Error.TaskRunning": "任务正在运行",
	"Web.Error.NotConnected": "尚未连接模拟器",
	"Web.Error.NotRunning": "当前没有正在运行的任务",
	"Web.Error.NoEnabledTasks": "没有已启用的任务",
	"Web.Error.TaskAppendFailed": "添加任务失败（#{index} {type}）",
	"Web.Error.StartFailed": "启动任务失败",
	"Web.Error.StopFailed": "停止任务失败",
	"Web.Error.TaskStructureLocked": "任务运行中不能修改队列结构（仅可修改参数）",
	"Web.Error.InvalidTaskParams": "任务参数格式非法",
	"Web.Error.TaskNotFound": "任务条目不存在（#{index}）",
	"Web.Error.TaskParamsRejected": "任务参数被 core 拒绝（#{index} {type}）",
	"Web.Error.InvalidTaskQueue": "任务队列格式非法",
	"Web.Error.InvalidTaskEntry": "任务条目 #{index} 非法（字段 {field}：{reason}）",
	"Web.Error.ConfigNotObject": "配置必须为 JSON 对象",
	"Web.Error.ConfigVersionInvalid": "配置 version 缺失或非整数（当前支持 {supported}）",
	"Web.Error.ConfigVersionUnsupported": "不支持的配置版本 {version}（当前支持 {supported}）",
	"Web.Error.ConfigListenMissing": "配置缺少 listen 对象（host/port/token）",
	"Web.Error.ConfigListenInvalid": "listen 字段无效（host 需非空字符串，port 需 1-65535 整数）",
	"Web.Error.ConfigTokenInvalid": "listen.token 必须为字符串",
	"Web.Error.ConfigWriteFailed": "配置写入失败，请检查写入权限与磁盘空间",
	"Web.Error.HttpStatus": "请求失败（HTTP {status}）",
	"Web.Error.Network": "网络错误（daemon 不可达），请检查服务状态",
	"Web.Error.Unknown": "未知错误（{code}，HTTP {status}）",
	"Web.Error.TaskReason.Unknown": "未知原因",
	"Web.Error.TaskReason.UnknownType": "未知任务类型",
	"Web.Error.TaskReason.InvalidType": "字段类型不正确",
	"Web.Error.TaskReason.InvalidEnabled": "enabled 必须为布尔值",
	"Web.Error.TaskReason.InvalidParamsType": "params 必须为对象",
	"Web.Error.TaskReason.MissingField": "缺少必填字段",
	"Web.Error.TaskReason.InvalidField": "字段无效或取值不在允许范围内",
	"Web.Error.TaskReason.InvalidRange": "数值超出允许范围",

	// ---- 任务队列 / 运行状态（M3）----
	"Web.Tasks.Status.Idle": "空闲",
	"Web.Tasks.Status.Connected": "已连接",
	"Web.Tasks.Status.Running": "运行中",
	"Web.Tasks.CurrentChain": "当前链：{chain}",
	"Web.Tasks.Start": "开始",
	"Web.Tasks.Stop": "停止",
	"Web.Tasks.Starting": "启动中…",
	"Web.Tasks.Stopping": "停止中…",
	"Web.Tasks.QueueTitle": "任务队列",
	"Web.Tasks.QueueEmpty": "队列为空",
	"Web.Tasks.Loading": "加载中…",
	"Web.Tasks.Enabled": "启用",
	"Web.Tasks.Disabled": "禁用",
	"Web.Tasks.Unsaved": "未保存",
	"Web.Tasks.Toast.LiveUpdated": "已热更新 {count} 项",

	// ---- Debug 页 ----
	"Web.Debug.Title": "事件流",
	"Web.Debug.CoreNotLoaded": "未装载",
	"Web.Debug.RefreshSnapshot": "拉取快照",
	"Web.Debug.Waiting":
		"等待事件…（心跳 1s 一发，默认折叠，点击上方 chip 展开）",

	// ---- 占位页 ----
	"Web.Farming.Placeholder": "任务队列编排与开始/停止将于 M3 落地。",
	"Web.Copilot.Placeholder": "作业粘贴/导入与执行将于 M4 落地。",
	"Web.Tools.Placeholder":
		"工具箱（对齐 WPF Toolbox）列于 backlog，将随后续里程碑落地。",

	// ---- 通用 ----
	"Web.Common.NetworkError": "网络错误",
} as const;

export type MessageKey = keyof typeof zhCn;
