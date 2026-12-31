import type { MessageKey } from '$lib/i18n/index.svelte.js';
import type { StatusSnapshot } from './types.js';

// MaaWpfGui ConnectConfigList 顺序。MuMu 的显示键与 core 配置名不同。
export const CONFIGS = [
	'General',
	'BlueStacks',
	'MuMuEmulator12',
	'MuMuArm',
	'LDPlayer',
	'Androws',
	'AVD',
	'ModAVD',
	'Nox',
	'XYAZ',
	'PC',
	'WSA',
	'WSAOld',
	'Compatible',
	'SecondResolution',
	'GeneralWithoutScreencapErr',
	'ARPS'
] as const;
export type ConnectConfig = (typeof CONFIGS)[number];

export function configLabel(config: ConnectConfig): MessageKey {
	return `Connection.Config.${config === 'MuMuEmulator12' ? 'MuMu' : config}`;
}

export const ADVANCED = [
	[
		'retry_on_disconnected',
		'Connection.RetryOnDisconnected',
		'Web.Connection.RetryOnDisconnectedHelp'
	],
	['allow_adb_restart', 'Connection.AllowAdbRestart', 'Web.Connection.AllowAdbRestartHelp'],
	[
		'allow_adb_hard_restart',
		'Connection.AllowAdbHardRestart',
		'Web.Connection.AllowAdbHardRestartHelp'
	],
	['kill_adb_on_exit', 'Connection.KillAdbOnExit', 'Web.Connection.KillAdbOnExitHelp'],
	['adb_lite', 'Connection.AdbLiteEnabled', 'Web.Connection.AdbLiteEnabledHelp']
] as const satisfies readonly [string, MessageKey, MessageKey][];
export type ConnectionOptions = Record<(typeof ADVANCED)[number][0], boolean>;

export function normalizeAddress(address: string) {
	return address
		.replace(/\s/g, '')
		.replace(/[：；;]/g, ':')
		.replace(/:+$/, '');
}

export function addressHistory(values: unknown[]): string[] {
	const addresses = values
		.filter((v): v is string => typeof v === 'string')
		.map(normalizeAddress)
		.filter(Boolean);
	return [...new Set(addresses)].slice(0, 5);
}

const MODES = [
	['minitouch', 'Connection.TouchMode.MiniTouch', 'Web.Connection.MiniTouchHelp'],
	['maatouch', 'Connection.TouchMode.MaaTouch', 'Web.Connection.MaaTouchHelp'],
	['adb', 'Connection.TouchMode.AdbInput', 'Web.Connection.AdbHelp'],
	['MumuExtras', 'Connection.TouchMode.MumuExtras', 'Web.Connection.MuMuHelp'],
	['ModAvdExtras', 'Connection.TouchMode.ModAvdExtras', 'Web.Connection.ModAvdHelp'],
	['WsaExtras', 'Connection.TouchMode.WsaExtras', 'Web.Connection.WsaHelp'],
	['MaaFw', 'Web.Connection.TouchMode.MaaFw', 'Web.Connection.MaaFwHelp']
] as const satisfies readonly [string, MessageKey, MessageKey][];
export type TouchMode = (typeof MODES)[number][0];

export function touchModes(
	config: ConnectConfig,
	extras: Record<string, unknown>,
	platform: StatusSnapshot['platform']
) {
	const path = (v: unknown) => typeof v === 'string' && v.trim().length > 0;
	return MODES.filter(([mode]) => {
		switch (mode) {
			case 'MumuExtras':
				return (
					platform === 'windows' &&
					config === 'MuMuEmulator12' &&
					extras.enable !== false &&
					(extras.touch ?? extras.enable_touch ?? extras.enable) === true &&
					path(extras.path ?? extras.emulator_path)
				);
			case 'ModAvdExtras':
				return config === 'ModAVD' && path(extras.root ?? extras.root_path);
			case 'WsaExtras':
				return (
					platform === 'windows' &&
					(config === 'WSA' || config === 'WSAOld') &&
					extras.enable === true &&
					extras.enable_input === true
				);
			case 'MaaFw':
				return platform === 'linux';
			default:
				return true;
		}
	});
}
