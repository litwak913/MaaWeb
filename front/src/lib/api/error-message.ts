import { ApiError } from './client.js';
import { t, tm, type Message, type MessageKey } from '$lib/i18n/index.svelte.js';

/**
 * 服务端稳定错误码 → 本地化文案键。
 * 连接专属码沿用既有 Web.Connection.Error.* 键；共享/配置/任务/HTTP 错误走 Web.Error.*。
 */
const ERROR_KEYS: Record<string, MessageKey> = {
	// 连接专属
	missing_field: 'Web.Connection.Error.MissingField',
	invalid_adb_path: 'Web.Connection.Error.InvalidAdbPath',
	config_connection_invalid: 'Web.Connection.Error.InvalidSettings',
	invalid_touch_mode: 'Web.Connection.Error.InvalidTouchMode',
	invalid_config: 'Web.Connection.Error.InvalidConfig',
	invalid_extras: 'Web.Connection.Error.InvalidExtras',
	connect_submit_failed: 'Web.Connection.Error.SubmitFailed',
	// 共享 / HTTP 层
	invalid_json: 'Web.Error.InvalidJson',
	invalid_start_request: 'Web.Error.InvalidStartRequest',
	core_not_ready: 'Web.Error.CoreNotReady',
	task_running: 'Web.Error.TaskRunning',
	client_type_locked: 'Web.Error.ClientTypeLocked',
	not_found: 'Web.Error.NotFound',
	unauthorized: 'Web.Error.Unauthorized',
	not_implemented: 'Web.Error.NotImplemented',
	invalid_task_index: 'Web.Error.InvalidTaskIndex',
	internal: 'Web.Error.Internal',
	// 配置校验 / 写盘
	config_not_object: 'Web.Error.ConfigNotObject',
	config_version_invalid: 'Web.Error.ConfigVersionInvalid',
	config_version_unsupported: 'Web.Error.ConfigVersionUnsupported',
	config_listen_missing: 'Web.Error.ConfigListenMissing',
	config_listen_invalid: 'Web.Error.ConfigListenInvalid',
	config_token_invalid: 'Web.Error.ConfigTokenInvalid',
	config_game_invalid: 'Web.Error.ConfigGameInvalid',
	config_client_type_invalid: 'Web.Error.ConfigClientTypeInvalid',
	config_write_failed: 'Web.Error.ConfigWriteFailed',
	// 任务队列 / 执行状态机
	invalid_task_queue: 'Web.Error.InvalidTaskQueue',
	invalid_task_params: 'Web.Error.InvalidTaskParams',
	task_not_found: 'Web.Error.TaskNotFound',
	task_structure_locked: 'Web.Error.TaskStructureLocked',
	task_params_rejected: 'Web.Error.TaskParamsRejected',
	not_connected: 'Web.Error.NotConnected',
	connection_not_configured: 'Web.Error.ConnectionNotConfigured',
	not_running: 'Web.Error.NotRunning',
	no_runnable_tasks: 'Web.Fight.NoRunnable',
	no_enabled_tasks: 'Web.Error.NoEnabledTasks',
	task_append_failed: 'Web.Error.TaskAppendFailed',
	unknown_task_type: 'Web.Error.UnknownTaskType',
	start_failed: 'Web.Error.StartFailed',
	stop_failed: 'Web.Error.StopFailed',
	disconnect_failed: 'Web.Error.DisconnectFailed',
	screenshot_failed: 'Web.Error.ScreenshotFailed',
	invalid_copilot_request: 'Web.Copilot.InvalidRequest',
	invalid_copilot_filename: 'Web.Copilot.InvalidFilename',
	invalid_copilot_task_type: 'Web.Copilot.InvalidType',
	copilot_not_found: 'Web.Copilot.NotFound',
	copilot_too_large: 'Web.Copilot.TooLarge',
	copilot_read_failed: 'Web.Copilot.ReadFailed',
	copilot_write_failed: 'Web.Copilot.WriteFailed',
	invalid_infrast_request: 'Web.Error.InvalidInfrastRequest',
	invalid_infrast_filename: 'Web.Error.InvalidInfrastFilename',
	invalid_infrast_plan: 'Web.Error.InvalidInfrastPlan',
	infrast_plan_too_large: 'Web.Error.InfrastPlanTooLarge',
	infrast_plan_write_failed: 'Web.Error.InfrastPlanWriteFailed',
	infrast_plan_unavailable: 'Web.Error.InfrastPlanUnavailable',
	recruit_empty: 'Web.Scan.Empty',
	operbox_empty: 'Web.Scan.Empty',
	recruit_failed: 'Web.Scan.Failed',
	operbox_failed: 'Web.Scan.Failed',
	recruit_write_failed: 'Web.Scan.WriteFailed',
	operbox_write_failed: 'Web.Scan.WriteFailed',
	depot_template_error: 'Web.Items.TemplateError',
	depot_empty: 'Web.Items.EmptyScan',
	depot_failed: 'Web.Items.ScanFailed',
	depot_write_failed: 'Web.Items.SaveFailed'
};

/** invalid_task_entry.params.reason → 本地化文案键 */
const TASK_REASON_KEYS: Record<string, MessageKey> = {
	unknown_type: 'Web.Error.TaskReason.UnknownType',
	invalid_type: 'Web.Error.TaskReason.InvalidType',
	invalid_enabled: 'Web.Error.TaskReason.InvalidEnabled',
	invalid_params_type: 'Web.Error.TaskReason.InvalidParamsType',
	missing_field: 'Web.Error.TaskReason.MissingField',
	invalid_field: 'Web.Error.TaskReason.InvalidField',
	invalid_range: 'Web.Error.TaskReason.InvalidRange',
	infrast_plan_not_found: 'Web.Error.TaskReason.InfrastPlanNotFound',
	infrast_plan_out_of_scope: 'Web.Error.TaskReason.InfrastPlanOutOfScope',
	invalid_infrast_plan: 'Web.Error.TaskReason.InvalidInfrastPlan',
	infrast_plan_index_out_of_range: 'Web.Error.TaskReason.InfrastPlanIndexOutOfRange'
};

type TParamMap = Record<string, string | number>;

function toTParam(value: unknown): string | number | undefined {
	if (typeof value === 'string') {
		return value;
	}
	if (typeof value === 'number' && Number.isFinite(value)) {
		return value;
	}
	if (typeof value === 'boolean') {
		return value ? 'true' : 'false';
	}
	return undefined;
}

function normalizeParams(params?: Record<string, unknown>): TParamMap | undefined {
	if (!params) {
		return undefined;
	}
	const out: TParamMap = {};
	for (const [key, value] of Object.entries(params)) {
		const converted = toTParam(value);
		if (converted !== undefined) {
			out[key] = converted;
		}
	}
	return Object.keys(out).length > 0 ? out : undefined;
}

function taskReasonText(params?: Record<string, unknown>): string | undefined {
	if (!params) {
		return undefined;
	}
	const raw = params.reason;
	if (typeof raw !== 'string' || !raw) {
		return t('Web.Error.TaskReason.Unknown');
	}
	const key = TASK_REASON_KEYS[raw];
	return key ? t(key) : raw;
}

/**
 * 任意 REST 失败 → 待翻译 Message（运行时切语言可随 tm() 刷新）。
 * 未知 code / 非 JSON 响应 / 网络异常均有兜底，不向界面裸抛协议串。
 */
export function apiErrorToMessage(error: unknown): Message {
	if (!(error instanceof ApiError)) {
		return { key: 'Web.Error.Network' };
	}
	if (error.code === 'invalid_task_entry') {
		const params = normalizeParams(error.params) ?? {};
		const reason = taskReasonText(error.params) ?? t('Web.Error.TaskReason.Unknown');
		return { key: 'Web.Error.InvalidTaskEntry', params: { ...params, reason } };
	}
	if (error.code === 'http_error') {
		return { key: 'Web.Error.HttpStatus', params: { status: error.status } };
	}
	return apiCodeToMessage(error.code, error.params, error.status);
}

/** 稳定错误码 → 待翻译 Message（WS 失败事件等非 ApiError 通道复用同一映射） */
export function apiCodeToMessage(
	code: string,
	params?: Record<string, unknown>,
	status = 0
): Message {
	if (
		code === 'invalid_infrast_plan' &&
		typeof params?.field === 'string' &&
		/^\/plans\/\d+\/period\/\d+$/.test(params.field)
	) {
		return { key: 'Web.Error.InvalidInfrastPeriod', params: { field: params.field } };
	}
	if (code === 'invalid_copilot_content') {
		const field = typeof params?.field === 'string' ? params.field : '';
		switch (params?.reason) {
			case 'invalid_json':
				return { key: 'Web.Copilot.InvalidJson' };
			case 'expected_object':
				return { key: 'Web.Copilot.ExpectedObject' };
			case 'too_deep':
				return { key: 'Web.Copilot.TooDeep' };
			default:
				return field
					? { key: 'Web.Copilot.InvalidField', params: { field } }
					: { key: 'Web.Copilot.InvalidRoot' };
		}
	}
	const key = ERROR_KEYS[code];
	const normalized = normalizeParams(params);
	if (key) {
		return { key, params: normalized };
	}
	return { key: 'Web.Error.Unknown', params: { code, status } };
}

/** 立即渲染文案（用于只能存字符串的 Message 参数，如连接持久化警告） */
export function apiErrorText(error: unknown): string {
	return tm(apiErrorToMessage(error));
}
