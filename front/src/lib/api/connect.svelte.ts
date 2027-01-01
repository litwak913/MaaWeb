import { apiFetch } from './client.js';
import { appConfig } from './app-config.svelte.js';
import { apiErrorText, apiErrorToMessage } from './error-message.js';
import { ws } from './ws.svelte.js';
import {
	ADVANCED,
	CONFIGS,
	addressHistory,
	normalizeAddress,
	touchModes,
	type ConnectConfig,
	type ConnectionOptions
} from './connection-settings.js';
import { getStatus, refreshStatus } from './status.svelte.js';
import { t, tm, type Message } from '$lib/i18n/index.svelte.js';
import type {
	AsyncCallPayload,
	ConfigDocument,
	ConnectAccepted,
	ConnectRequestBody,
	ConnectionInfoPayload
} from './types.js';

/** 连接会话阶段：定音靠 async_call 帧（details.ret）；unknown = 软超时收口 */
export type ConnectPhase = 'idle' | 'pending' | 'success' | 'failed' | 'unknown';

/** 过程日志行：connection 帧逐条（UuidGot/Connected/ConnectFailed…），失败原因在 why */
export interface ConnectLogLine {
	id: number;
	at: Date;
	what: string;
	why: string;
}

/** 表单值（extras 为文本域原文，提交前再解析校验） */
export interface ConnectFormValues extends ConnectionOptions {
	config: ConnectConfig;
	address_history: string[];
	adb_path: string;
	address: string;
	touch_mode: string;
	extras: string;
}

/** 悬挂兜底：无取消/查询 API，到点转"结果未确认"并自拉快照 */
const SOFT_TIMEOUT_MS = 60_000;

/** 过程日志上限：单次连接远用不到，防真 core 事件洪峰 */
const LOG_LIMIT = 50;

/**
 * 连接会话单例：表单值、提交状态机、过程日志、持久化。
 * 模块级常驻订阅两条 WS 帧——离开页面再回来，pending 会话不丢。
 */
class ConnectSession {
	phase = $state<ConnectPhase>('idle');
	form = $state<ConnectFormValues>({
		adb_path: '',
		address: '',
		touch_mode: 'minitouch',
		config: 'General',
		address_history: [],
		retry_on_disconnected: true,
		allow_adb_restart: true,
		allow_adb_hard_restart: true,
		kill_adb_on_exit: false,
		adb_lite: false,
		extras: ''
	});
	/** GET /api/config 预填完成（只拉一次，不回填用户后续编辑） */
	formLoaded = $state(false);
	/** 结果卡消息（存 key+params，运行时切语言随之刷新） */
	result = $state<Message | null>(null);
	/** 持久化 best-effort 失败提示（连接已成功，仅写盘失败） */
	persistWarning = $state<Message | null>(null);
	log = $state<ConnectLogLine[]>([]);

	/** 结果卡渲染文本（响应 locale 切换） */
	get resultText(): string {
		return tm(this.result);
	}

	#callId: number | null = null;
	#lastWhy = '';
	#timer: ReturnType<typeof setTimeout> | null = null;
	#nextLogId = 0;

	constructor() {
		ws.on('connection', (data) => {
			// 仅在本次连接等待结果期间记录过程日志。
			if (this.phase !== 'pending') {
				return;
			}
			const payload = data as Partial<ConnectionInfoPayload>;
			if (typeof payload?.what !== 'string') {
				return;
			}
			if (typeof payload.why === 'string') {
				this.#lastWhy = payload.why;
			}
			this.log.push({
				id: this.#nextLogId++,
				at: new Date(),
				what: payload.what,
				why: typeof payload.why === 'string' ? payload.why : ''
			});
			if (this.log.length > LOG_LIMIT) {
				this.log.splice(0, this.log.length - LOG_LIMIT);
			}
		});
		ws.on('async_call', (data) => {
			const payload = data as Partial<AsyncCallPayload>;
			// 防串台：只认 pending 中的 call_id（截图等其它异步调用不消费）。
			// 202 响应（loopback RTT 毫秒级）恒先于 core 首个回调帧（Stub ≥150ms 步进、
			// native adb 秒级），callId 已就位；极限乱序由 60s 软超时兜底。
			if (
				this.#callId === null ||
				payload?.what !== 'Connect' ||
				payload.async_call_id !== this.#callId
			) {
				return;
			}
			this.#settle(payload.details?.ret === true);
		});
	}

	/** 进页面拉配置预填（connection 字段 + extras 对象；client_type 全局设置页维护，只成功一次） */
	async loadForm(): Promise<void> {
		if (this.formLoaded) {
			return;
		}
		try {
			const doc = await apiFetch<ConfigDocument>('/api/config');
			appConfig.applyDocument(doc);
			const conn = doc.connection;
			this.form.config = CONFIGS.find((v) => v === conn?.config) ?? 'General';
			if (Array.isArray(conn?.address_history))
				this.form.address_history = addressHistory(conn.address_history);
			for (const [key] of ADVANCED) {
				const value = conn?.[key];
				if (typeof value === 'boolean') this.form[key] = value;
			}
			if (typeof conn?.adb_path === 'string') {
				this.form.adb_path = conn.adb_path;
			}
			if (typeof conn?.address === 'string') {
				this.form.address = normalizeAddress(conn.address);
			}
			if (typeof conn?.touch_mode === 'string' && conn.touch_mode) {
				this.form.touch_mode = conn.touch_mode;
			}
			// extras 回填：非空对象 → 格式化进文本域；空/缺席 → 文本域留空
			if (
				typeof conn?.extras === 'object' &&
				conn.extras !== null &&
				!Array.isArray(conn.extras) &&
				Object.keys(conn.extras).length > 0
			) {
				this.form.extras = JSON.stringify(conn.extras, null, 2);
			}
		} catch {
			// 拉不到就空表单起步，不构成页面错误
		}
		this.formLoaded = true;
	}

	/** extras 文本域解析：空串 = 不携带；非空须为合法 JSON 对象 */
	parseExtras(): { ok: true; value: Record<string, unknown> } | { ok: false; error: Message } {
		const raw = this.form.extras.trim();
		if (!raw) {
			return { ok: true, value: {} };
		}
		try {
			const parsed: unknown = JSON.parse(raw);
			if (typeof parsed !== 'object' || parsed === null || Array.isArray(parsed)) {
				return { ok: false, error: { key: 'Web.Connection.ExtrasMustBeObject' } };
			}
			return { ok: true, value: parsed as Record<string, unknown> };
		} catch (e) {
			return {
				ok: false,
				error: {
					key: 'Web.Connection.ExtrasInvalidJson',
					params: {
						message: e instanceof Error ? e.message : t('Web.Connection.ParseFailed')
					}
				}
			};
		}
	}

	get locked() {
		const status = getStatus();
		return !this.formLoaded || this.phase === 'pending' || !!status?.running || !!status?.starting;
	}

	get modes() {
		const extras = this.parseExtras();
		return touchModes(this.form.config, extras.ok ? extras.value : {}, getStatus()?.platform);
	}

	get selectedMode() {
		return this.modes.find(([mode]) => mode === this.form.touch_mode) ?? this.modes[0];
	}

	/** 提交连接：字段校验 → POST /api/connect → 202+call_id 转 pending */
	async submit(): Promise<void> {
		if (this.locked) {
			return;
		}
		this.form.address = normalizeAddress(this.form.address);
		if (!this.form.adb_path.trim() || !this.form.address.trim()) {
			this.#failNow({ key: 'Web.Connection.Error.MissingField' });
			return;
		}
		const extras = this.parseExtras();
		if (!extras.ok) {
			this.#failNow(extras.error);
			return;
		}
		this.form.touch_mode = this.selectedMode[0];
		const body: ConnectRequestBody = {
			config: this.form.config,
			adb_path: this.form.adb_path.trim(),
			address: this.form.address.trim(),
			touch_mode: this.form.touch_mode,
			...(Object.keys(extras.value).length > 0 ? { extras: extras.value } : {})
		};
		// 新会话：清上次日志与结果
		this.log.splice(0, this.log.length);
		this.#lastWhy = '';
		this.persistWarning = null;
		this.phase = 'pending';
		this.result = { key: 'Connection.Connecting' };
		try {
			const accepted = await apiFetch<ConnectAccepted>('/api/connect', {
				method: 'POST',
				headers: { 'Content-Type': 'application/json' },
				body: JSON.stringify(body)
			});
			this.#callId = accepted.call_id;
			this.#timer = setTimeout(() => {
				this.#timer = null;
				this.#callId = null;
				this.phase = 'unknown';
				this.result = { key: 'Web.Connection.Timeout' };
				void refreshStatus();
			}, SOFT_TIMEOUT_MS);
		} catch (e) {
			this.#failNow(apiErrorToMessage(e));
		}
	}

	/** async_call 定音：ret 即成败；无论真假都拉快照对齐顶栏状态点 */
	#settle(ok: boolean): void {
		if (this.#timer) {
			clearTimeout(this.#timer);
			this.#timer = null;
		}
		this.#callId = null;
		if (ok) {
			this.phase = 'success';
			this.result = { key: 'Web.Connection.Success' };
			this.form.address_history = addressHistory([this.form.address, ...this.form.address_history]);
			void this.#persist();
		} else {
			this.phase = 'failed';
			this.result = this.#lastWhy
				? { key: 'Web.Connection.FailedWithReason', params: { why: this.#lastWhy } }
				: { key: 'Web.Connection.FailedUnknown' };
		}
		void refreshStatus();
	}

	/** 连接成功后 merge-PUT 持久化（best-effort，失败不回滚连接） */
	async #persist(): Promise<void> {
		// 在首次 await 前固定本次成功的参数，避免后续编辑被一同保存。
		const settings = $state.snapshot(this.form);
		const extras = this.parseExtras();
		try {
			const doc = await apiFetch<ConfigDocument>('/api/config');
			const conn: NonNullable<ConfigDocument['connection']> = {
				...doc.connection,
				...settings,
				extras: extras.ok && Object.keys(extras.value).length ? extras.value : undefined,
				adb_path: settings.adb_path.trim()
			};
			// 全局客户端类型已落在 game.client_type 时清理旧 connection.client_type；
			// 旧配置尚无 game 块时保留回退值，避免未迁移用户丢失选择。
			if (typeof doc.game?.client_type === 'string' && doc.game.client_type) {
				delete conn.client_type;
			}
			doc.connection = conn;
			const response = await apiFetch<{ config?: ConfigDocument }>('/api/config', {
				method: 'PUT',
				headers: { 'Content-Type': 'application/json' },
				body: JSON.stringify(doc)
			});
			if (response?.config) appConfig.applyDocument(response.config);
			else appConfig.setConnectionConfig(settings.config);
		} catch (e) {
			this.persistWarning = {
				key: 'Web.Connection.PersistWarning',
				params: { reason: apiErrorText(e) }
			};
		}
	}

	/** 未发出请求就失败（本地校验/网络错误）：留在 failed 相位但不进 pending */
	#failNow(error: Message): void {
		this.phase = 'failed';
		this.result = error;
	}
}

export const connectSession = new ConnectSession();
