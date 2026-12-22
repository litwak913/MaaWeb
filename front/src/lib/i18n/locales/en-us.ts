// English (en-US). Keys must match zh-cn.ts exactly.
// Non-`Web.` keys are copied from MaaWpfGui/Res/Localizations/en-us.xaml (AGPL-3.0);
// `Web.` keys are MaaWeb-specific. See README.md in the parent directory.

import type { MessageKey } from "./zh-cn.js";

export const enUs = {
	// ---- WPF shared keys ----
	"Common.Clear": "Clear",
	"Common.Delete": "Delete",
	"Common.Stop": "Stop",
	"Connection.AdbPath": "ADB path",
	"Connection.Address": "Connection address",
	"Connection.Config.LDPlayer": "LD Player",
	"Connection.Config.MuMu": "MuMu Emulator",
	"Connection.ConnectFailed": "Connection Failed",
	"Connection.Connecting": "Connecting to emulator……",
	"Connection.TouchMode": "Touch Mode",
	"Connection.TouchMode.AdbInput": "ADB Input (Deprecated)",
	"Connection.TouchMode.MaaTouch": "MaaTouch (Experimental)",
	"Connection.TouchMode.MiniTouch": "Minitouch (Default)",
	"Connection.TouchMode.ModAvdExtras": "ModAVD Touch (Experimental)",
	"Connection.TouchMode.MumuExtras": "MuMu Touch (Experimental)",
	"Copilot.Title": "Copilot",
	"Settings.Advanced.Title": "Advanced settings",
	"Settings.Connection.Title": "Connection",
	"Settings.Game.ClientType": "Client Type",
	"Settings.Game.ClientType.Bilibili": "Bilibili",
	"Settings.Game.ClientType.Official": "Official (CN)",
	"Settings.Game.ClientType.Txwy": "txwy",
	"Settings.Game.ClientType.YoStarEN": "YostarEN",
	"Settings.Game.ClientType.YoStarJP": "YostarJP",
	"Settings.Game.ClientType.YoStarKR": "YostarKR",
	"Settings.Language.Title": "Language",
	"Settings.Theme": "UI Theme",
	"Settings.Theme.Dark": "Dark",
	"Settings.Title": "Settings",
	"TaskQueue.Farming": "Farming",
	"TaskQueue.AddTask": "Add New Task",
	"TaskQueue.LinkStart": "Link Start!",
	"TaskQueue.MoveDown": "Move Down",
	"TaskQueue.MoveUp": "Move Up",
	"TaskQueue.PostAction.ExitArknights": "Exit Arknights",
	"TaskQueue.TaskSettings": "Task Settings",
	"TaskQueue.Task.StartUp": "Login",
	"TaskQueue.Task.Fight": "Combat",
	"TaskQueue.Task.Award": "Collect Rewards",
	"TaskQueue.Task.Mall": "Credit Store",
	"TaskQueue.Task.Infrast": "Base",
	"TaskQueue.Task.Recruit": "Auto Recruit",
	"TaskQueue.Task.Roguelike": "Auto I.S.",
	"TaskQueue.Task.Copilot": "Copilot",
	"TaskQueue.Task.SSSCopilot": "SSS",
	"TaskQueue.Task.ParadoxCopilot": "Paradox Simulation",
	"TaskQueue.Task.SingleStep": "Single-Step Task",
	"TaskQueue.Task.VideoRecognition": "Video Recognition",
	"TaskQueue.Task.Depot": "Depot",
	"TaskQueue.Task.OperBox": "Operator",
	"TaskQueue.Task.Reclamation": "Reclamation Algorithm",
	"TaskQueue.Task.StrongholdProtocol": "Stronghold Protocol",
	"TaskQueue.Task.SwitchTheme": "Switch Theme",
	"TaskQueue.Task.Custom": "Custom Task",
	"TaskQueue.Task.OperProgress": "Operator Progression",
	"Toolbox.Title": "Toolbox",

	// ---- Navigation / app shell ----
	"Web.Nav.Debug": "Debug",
	"Web.Nav.Open": "Open navigation",
	"Web.Nav.SwitchPage": "Switch page",

	// ---- Connection status dot ----
	"Web.Connection.Status.Online": "Connected",
	"Web.Connection.Status.Reconnecting": "Reconnecting",
	"Web.Connection.Status.Offline": "Offline",
	"Web.Connection.Status.Unauthorized": "Unauthorized",
	"Web.Connection.Status.Aria": "Connection status: {status}",

	// ---- Auth gate ----
	"Web.Auth.Title": "MaaWeb requires an access token",
	"Web.Auth.Description":
		"Remote access requires a token. See listen.token in the daemon's maaweb.json or the startup options.",
	"Web.Auth.TokenPlaceholder": "Access token",
	"Web.Auth.Submit": "Connect",
	"Web.Auth.Verifying": "Verifying…",
	"Web.Auth.Error.InvalidToken": "Invalid token. Please check and try again.",
	"Web.Auth.Error.Unreachable":
		"Cannot reach the service. Make sure the daemon is running.",

	// ---- Settings: appearance ----
	"Web.Settings.Appearance.Description":
		"Theme and language preferences are saved in this browser.",
	"Web.Settings.Language.Description":
		"Interface language, applied immediately; saved in this browser.",
	"Web.Settings.Theme.DarkModeDescription":
		"When off, uses the light theme; changes take effect immediately.",

	// ---- Settings: advanced ----
	"Web.Settings.Advanced.Description":
		"Configuration capabilities not implemented yet.",
	"Web.Settings.Advanced.Body":
		"Config file editing (listen address, token, etc. of maaweb.json) lands in M3. For now you can use GET/PUT /api/config directly.",

	// ---- Connection page ----
	"Web.Connection.Description":
		"Configure adb and emulator connection parameters. Reconnecting uses reconnect semantics (rejected while tasks are running).",
	"Web.Connection.AdbPathPlaceholder":
		"Path to the adb executable, e.g. /usr/bin/adb",
	"Web.Connection.AddressPlaceholder": "e.g. 127.0.0.1:5555",
	"Web.Connection.Preset.GenericAdb": "Waydroid / Generic ADB",
	"Web.Connection.SelectClientType": "Select client type",
	"Web.Connection.SelectTouchMode": "Select touch mode",
	"Web.Connection.TouchMode.Description":
		"How taps and swipes are injected. For Linux MaaFramework controllers choose MaaFw and configure extras under advanced options below.",
	"Web.Connection.TouchMode.MaaFw": "MaaFw (MaaFramework)",
	"Web.Connection.Connected": "Connected",
	"Web.Connection.NotConnected": "Not connected",
	"Web.Connection.Connect": "Connect",
	"Web.Connection.Reconnect": "Reconnect",
	"Web.Connection.AdvancedExtras": "Advanced: extras (extra connection settings)",
	"Web.Connection.ExtrasLabel": "extras JSON object",
	"Web.Connection.ExtrasDescription":
		"Passed through AsstSetConnectionExtras before connecting (name = touch mode value). MaaFw requires control_unit (MaaLinuxControlUnit / MaaAndroidNativeControlUnit); target_is_pc, screen_resolution etc. are optional.",
	"Web.Connection.WaitingEvents": "Waiting for connection events…",
	"Web.Connection.StubBanner.Title": "Demo mode (Stub)",
	"Web.Connection.StubBanner.Description":
		"The daemon is running with the Stub core; connections and tasks are replayed simulations. Start with --core-dir pointing to a real MaaCore directory (or set MAA_CORE_DIR) to switch to native.",
	"Web.Connection.StubBanner.Dismiss": "Dismiss demo mode notice",
	"Web.Connection.Success": "Connected successfully",
	"Web.Connection.FailedWithReason": "Connection failed: {why}",
	"Web.Connection.FailedUnknown":
		"Connection failed (reason unknown; check the event stream on the Debug page)",
	"Web.Connection.Timeout":
		"No connection result within 60 seconds (events may have been lost during a disconnect). Status was refreshed for you — you can retry directly (reconnecting uses reconnect semantics).",
	"Web.Connection.PersistWarning":
		"Connection parameters were submitted, but saving the config failed ({reason}) — the form will need to be refilled after restart.",
	"Web.Connection.ExtrasMustBeObject":
		"extras must be a JSON object ({…})",
	"Web.Connection.ExtrasInvalidJson": "extras is not valid JSON: {message}",
	"Web.Connection.ParseFailed": "parse failed",
	"Web.Connection.Error.MissingField":
		"Missing required fields (adb path / address / client type)",
	"Web.Connection.Error.InvalidTouchMode":
		"Touch mode was rejected by core; choose another one",
	"Web.Connection.Error.InvalidExtras":
		"extras object validation failed (MaaFw requires the control_unit field)",
	"Web.Connection.Error.SubmitFailed":
		"Connection submit failed (rejected internally by core; see daemon logs)",

	// ---- daemon API errors (M3 error body codes) ----
	"Web.Error.InvalidJson": "Request body is not valid JSON",
	"Web.Error.InvalidTaskIndex": "Invalid task index",
	"Web.Error.NotFound": "API endpoint not found",
	"Web.Error.Unauthorized": "Unauthorized (access token is invalid or missing)",
	"Web.Error.NotImplemented": "This feature is not implemented yet",
	"Web.Error.Internal": "Internal server error",
	"Web.Error.CoreNotReady":
		"core is not ready (loading or failed to initialize; wait or check startup logs)",
	"Web.Error.TaskRunning": "A task is already running",
	"Web.Error.NotConnected": "Not connected to an emulator",
	"Web.Error.NotRunning": "No task is currently running",
	"Web.Error.NoEnabledTasks": "No enabled tasks in the queue",
	"Web.Error.TaskAppendFailed": "Failed to add task (#{index} {type})",
	"Web.Error.StartFailed": "Failed to start tasks",
	"Web.Error.StopFailed": "Failed to stop tasks",
	"Web.Error.TaskStructureLocked":
		"Cannot change the queue structure while tasks are running (only parameters can be edited)",
	"Web.Error.InvalidTaskParams": "Invalid task parameters",
	"Web.Error.TaskNotFound": "Task entry not found (#{index})",
	"Web.Error.TaskParamsRejected":
		"Task parameters were rejected by core (#{index} {type})",
	"Web.Error.InvalidTaskQueue": "Invalid task queue",
	"Web.Error.InvalidTaskEntry": "Invalid task entry #{index} (field {field}: {reason})",
	"Web.Error.ConfigNotObject": "Config must be a JSON object",
	"Web.Error.ConfigVersionInvalid":
		"Config version is missing or not an integer (supported: {supported})",
	"Web.Error.ConfigVersionUnsupported":
		"Unsupported config version {version} (supported: {supported})",
	"Web.Error.ConfigListenMissing": "Config is missing the listen object (host/port/token)",
	"Web.Error.ConfigListenInvalid":
		"Invalid listen field (host must be a non-empty string, port must be an integer 1-65535)",
	"Web.Error.ConfigTokenInvalid": "listen.token must be a string",
	"Web.Error.ConfigWriteFailed":
		"Failed to write config; check write permissions and disk space",
	"Web.Error.HttpStatus": "Request failed (HTTP {status})",
	"Web.Error.Network": "Network error (daemon unreachable); check the service status",
	"Web.Error.Unknown": "Unknown error ({code}, HTTP {status})",
	"Web.Error.TaskReason.Unknown": "unknown reason",
	"Web.Error.TaskReason.UnknownType": "unknown task type",
	"Web.Error.TaskReason.InvalidType": "invalid field type",
	"Web.Error.TaskReason.InvalidEnabled": "enabled must be a boolean",
	"Web.Error.TaskReason.InvalidParamsType": "params must be an object",
	"Web.Error.TaskReason.MissingField": "missing required field",
	"Web.Error.TaskReason.InvalidField": "invalid field or value out of allowed set",
	"Web.Error.TaskReason.InvalidRange": "value out of allowed range",

	// ---- Task queue / run status (M3) ----
	"Web.Tasks.Status.Idle": "Idle",
	"Web.Tasks.Status.Connected": "Connected",
	"Web.Tasks.Status.Running": "Running",
	"Web.Tasks.CurrentChain": "Current chain: {chain}",
	"Web.Tasks.Start": "Start",
	"Web.Tasks.Stop": "Stop",
	"Web.Tasks.Starting": "Starting…",
	"Web.Tasks.Stopping": "Stopping…",
	"Web.Tasks.QueueTitle": "Task queue",
	"Web.Tasks.QueueEmpty": "The queue is empty",
	"Web.Tasks.Loading": "Loading…",
	"Web.Tasks.Enabled": "Enabled",
	"Web.Tasks.Disabled": "Disabled",
	"Web.Tasks.Unsaved": "Unsaved",
	"Web.Tasks.Save": "Save",
	"Web.Tasks.Saving": "Saving…",
	"Web.Tasks.UnsavedLeave": "You have unsaved changes. Leave anyway?",
	"Web.Tasks.Toast.LiveUpdated": "Hot-updated {count} item(s)",
	"Web.Tasks.JsonAdvanced": "JSON advanced",
	"Web.Tasks.QueueLockedHint":
		"Queue structure is locked while running; only parameters can be changed.",
	"Web.Tasks.QueueEmptyHint": "Use \"Add New Task\" below to build your queue.",
	"Web.Tasks.SelectTask": "Select a task on the left to edit its parameters",
	"Web.Tasks.ParamsJsonLabel": "Parameters (JSON)",
	"Web.Tasks.ParamsJsonHint":
		"Raw JSON placeholder editor; structured parameter forms will land in a later step.",
	"Web.Tasks.ParamsJsonInvalid": "Invalid JSON",
	"Web.Tasks.ParamsJsonObject": "Parameters must be a JSON object",
	"Web.Tasks.StructureLockedTitle": "Queue structure locked",
	"Web.Tasks.StructureLockedDescription":
		"Another client changed the queue structure; the server queue has been reloaded. Only task parameters can be edited while running.",
	"Web.Tasks.ConnectionRequiredTitle": "Emulator not connected",
	"Web.Tasks.ConnectionRequiredDescription":
		"Open connection settings and connect before starting tasks.",
	"Web.Tasks.GoToConnection": "Connection settings",
	"Web.Tasks.Dismiss": "Dismiss",
	"Web.Tasks.LogTitle": "Run log",
	"Web.Tasks.LogPlaceholder": "The log stream will land in a later step.",

	// ---- Debug page ----
	"Web.Debug.Title": "Event stream",
	"Web.Debug.CoreNotLoaded": "Not loaded",
	"Web.Debug.RefreshSnapshot": "Refresh snapshot",
	"Web.Debug.Waiting":
		"Waiting for events… (heartbeat every 1s, collapsed by default; click a chip above to expand)",

	// ---- Placeholder pages ----
	"Web.Farming.Placeholder":
		"Task queue editing and start/stop land in M3.",
	"Web.Copilot.Placeholder":
		"Job paste/import and execution land in M4.",
	"Web.Tools.Placeholder":
		"Toolbox (aligned with the WPF Toolbox) is on the backlog and will land in later milestones.",

	// ---- Common ----
	"Web.Common.NetworkError": "Network error",
} satisfies Record<MessageKey, string>;
