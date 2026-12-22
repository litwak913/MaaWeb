// English (en-US). Keys must match zh-cn.ts exactly.
// Non-`Web.` keys are copied from MaaWpfGui/Res/Localizations/en-us.xaml (AGPL-3.0);
// `Web.` keys are MaaWeb-specific. See README.md in the parent directory.

import type { MessageKey } from "./zh-cn.js";

export const enUs = {
	// ---- WPF shared keys ----
	"Common.Clear": "Clear",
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
	"Web.Connection.Error.InvalidJson":
		"Invalid request body (should not happen; refresh the page and try again)",
	"Web.Connection.Error.InvalidTouchMode":
		"Touch mode was rejected by core; choose another one",
	"Web.Connection.Error.InvalidExtras":
		"extras object validation failed (MaaFw requires the control_unit field)",
	"Web.Connection.Error.TaskRunning":
		"Tasks are running; stop them before connecting",
	"Web.Connection.Error.SubmitFailed":
		"Connection submit failed (rejected internally by core; see daemon logs)",
	"Web.Connection.Error.CoreNotReady":
		"core is not ready (loading or failed to initialize; wait or check startup logs)",
	"Web.Connection.Error.Rejected": "Connection request rejected: {reason}",
	"Web.Connection.Error.Network":
		"Network error (daemon unreachable); check the service status",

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
