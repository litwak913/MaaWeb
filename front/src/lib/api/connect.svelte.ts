import { apiFetch, ApiError } from "./client.js";
import { ws } from "./ws.svelte.js";
import { refreshStatus } from "./status.svelte.js";
import type {
	AsyncCallPayload,
	ConfigDocument,
	ConnectAccepted,
	ConnectRequestBody,
	ConnectionInfoPayload,
} from "./types.js";

/** 连接会话阶段：定音靠 async_call 帧（details.ret）；unknown = 软超时收口 */
export type ConnectPhase = "idle" | "pending" | "success" | "failed" | "unknown";

/** 过程日志行：connection 帧逐条（UuidGot/Connected/ConnectFailed…），失败原因在 why */
export interface ConnectLogLine {
	id: number;
	at: string;
	what: string;
	why: string;
}

/** 表单值（extras 为文本域原文，提交前再解析校验） */
export interface ConnectFormValues {
	adb_path: string;
	address: string;
	client_type: string;
	touch_mode: string;
	extras: string;
}

/** 悬挂兜底（Q9 裁决）：无取消/查询 API，到点转"结果未确认"并自拉快照 */
const SOFT_TIMEOUT_MS = 60_000;

/** 过程日志上限：单次连接远用不到，防真 core 事件洪峰 */
const LOG_LIMIT = 50;

/** 错误码 → 文案（服务端扁平错误体的 code 串；409 单独映射） */
const ERROR_TEXT: Record<string, string> = {
	missing_field: "必填字段缺失（adb 路径 / 地址 / 客户端类型）",
	invalid_json: "请求体非法（不应发生，请刷新页面重试）",
	invalid_touch_mode: "触控模式被 core 拒绝，请换一个",
	invalid_extras: "extras 对象校验失败（MaaFw 需要 control_unit 字段）",
	task_running: "任务运行中，停止后再连接",
	connect_submit_failed: "连接提交失败（core 内部拒绝，详见 daemon 日志）",
	core_not_ready: "core 未就绪（装载中或装配失败，请稍候或查启动日志）",
};

/**
 * 连接会话单例（M2 连接页）：表单值、提交状态机、过程日志、持久化。
 * 模块级常驻订阅两条 WS 帧——离开页面再回来，pending 会话不丢。
 */
class ConnectSession {
	phase = $state<ConnectPhase>("idle");
	form = $state<ConnectFormValues>({
		adb_path: "",
		address: "",
		client_type: "",
		touch_mode: "adb",
		extras: "",
	});
	/** GET /api/config 预填完成（只拉一次，不回填用户后续编辑） */
	formLoaded = $state(false);
	/** 结果卡文案（success/failed/unknown 时非空） */
	resultText = $state("");
	/** 持久化 best-effort 失败提示（连接已成功，仅写盘失败） */
	persistWarning = $state("");
	log = $state<ConnectLogLine[]>([]);

	#callId: number | null = null;
	#lastWhy = "";
	#timer: ReturnType<typeof setTimeout> | null = null;
	#nextLogId = 0;

	constructor() {
		ws.on("connection", (data) => {
			// 只记录本次提交后的过程（Q7：pending 会话日志；其他客户端的连接事件不入列）
			if (this.phase !== "pending") {
				return;
			}
			const payload = data as Partial<ConnectionInfoPayload>;
			if (typeof payload?.what !== "string") {
				return;
			}
			if (typeof payload.why === "string") {
				this.#lastWhy = payload.why;
			}
			this.log.push({
				id: this.#nextLogId++,
				at: new Date().toLocaleTimeString("zh-CN", { hour12: false }),
				what: payload.what,
				why: typeof payload.why === "string" ? payload.why : "",
			});
			if (this.log.length > LOG_LIMIT) {
				this.log.splice(0, this.log.length - LOG_LIMIT);
			}
		});
		ws.on("async_call", (data) => {
			const payload = data as Partial<AsyncCallPayload>;
			// 防串台：只认 pending 中的 call_id（截图等其它异步调用不消费）。
			// 202 响应（loopback RTT 毫秒级）恒先于 core 首个回调帧（Stub ≥150ms 步进、
			// native adb 秒级），callId 已就位；极限乱序由 60s 软超时兜底。
			if (
				this.#callId === null ||
				payload?.what !== "Connect" ||
				payload.async_call_id !== this.#callId
			) {
				return;
			}
			this.#settle(payload.details?.ret === true);
		});
	}

	/** 进页面拉配置预填（Q3 裁决：connection 四字段 + extras 对象，只成功一次） */
	async loadForm(): Promise<void> {
		if (this.formLoaded) {
			return;
		}
		try {
			const doc = await apiFetch<ConfigDocument>("/api/config");
			const conn = doc.connection;
			if (typeof conn?.adb_path === "string") {
				this.form.adb_path = conn.adb_path;
			}
			if (typeof conn?.address === "string") {
				this.form.address = conn.address;
			}
			if (typeof conn?.client_type === "string" && conn.client_type) {
				this.form.client_type = conn.client_type;
			}
			if (typeof conn?.touch_mode === "string" && conn.touch_mode) {
				this.form.touch_mode = conn.touch_mode;
			}
			// extras 回填：非空对象 → 格式化进文本域；空/缺席 → 文本域留空
			if (
				typeof conn?.extras === "object" &&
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
	parseExtras(): { ok: true; value: Record<string, unknown> } | { ok: false; error: string } {
		const raw = this.form.extras.trim();
		if (!raw) {
			return { ok: true, value: {} };
		}
		try {
			const parsed: unknown = JSON.parse(raw);
			if (typeof parsed !== "object" || parsed === null || Array.isArray(parsed)) {
				return { ok: false, error: "extras 必须是 JSON 对象（{…}）" };
			}
			return { ok: true, value: parsed as Record<string, unknown> };
		} catch (e) {
			return { ok: false, error: `extras 不是合法 JSON：${e instanceof Error ? e.message : "解析失败"}` };
		}
	}

	/** 提交连接：字段校验 → POST /api/connect → 202+call_id 转 pending */
	async submit(): Promise<void> {
		if (this.phase === "pending") {
			return;
		}
		if (!this.form.adb_path.trim() || !this.form.address.trim() || !this.form.client_type) {
			this.#failNow("必填字段缺失（adb 路径 / 地址 / 客户端类型）");
			return;
		}
		const extras = this.parseExtras();
		if (!extras.ok) {
			this.#failNow(extras.error);
			return;
		}
		const body: ConnectRequestBody = {
			adb_path: this.form.adb_path.trim(),
			address: this.form.address.trim(),
			client_type: this.form.client_type,
			touch_mode: this.form.touch_mode,
			...(Object.keys(extras.value).length > 0 ? { extras: extras.value } : {}),
		};
		// 新会话：清上次日志与结果
		this.log.splice(0, this.log.length);
		this.#lastWhy = "";
		this.persistWarning = "";
		this.phase = "pending";
		this.resultText = "连接中…";
		try {
			const accepted = await apiFetch<ConnectAccepted>("/api/connect", {
				method: "POST",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(body),
			});
			this.#callId = accepted.call_id;
			this.#timer = setTimeout(() => {
				this.#timer = null;
				this.#callId = null;
				this.phase = "unknown";
				this.resultText =
					"60 秒内未收到连接结果（事件可能在中断期间丢失），已替你刷新状态——可直接重试（重复连接为重连语义）";
				void refreshStatus();
			}, SOFT_TIMEOUT_MS);
		} catch (e) {
			if (e instanceof ApiError) {
				this.#failNow(ERROR_TEXT[e.message] ?? `连接请求被拒绝：${e.message}`);
			} else {
				this.#failNow("网络错误（daemon 不可达），请检查服务状态");
			}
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
			this.phase = "success";
			this.resultText = "连接成功";
			void this.#persist();
		} else {
			this.phase = "failed";
			this.resultText = this.#lastWhy
				? `连接失败：${this.#lastWhy}`
				: "连接失败（原因未知，可在 Debug 页看事件流）";
		}
		void refreshStatus();
	}

	/** 连接成功后 merge-PUT 持久化（Q3：best-effort，失败不回滚连接） */
	async #persist(): Promise<void> {
		try {
			const doc = await apiFetch<ConfigDocument>("/api/config");
			const conn: Record<string, unknown> = {
				...(doc.connection ?? {}),
				adb_path: this.form.adb_path.trim(),
				address: this.form.address.trim(),
				client_type: this.form.client_type,
				touch_mode: this.form.touch_mode,
			};
			// extras 序列化为对象入配置（MaaFw 常客路径免重复粘贴）；
			// 清空即删除键——不留孤儿配置（后端 connection 块整体透传，零改动）
			const extras = this.parseExtras();
			if (extras.ok && Object.keys(extras.value).length > 0) {
				conn.extras = extras.value;
			} else {
				delete conn.extras;
			}
			doc.connection = conn;
			await apiFetch("/api/config", {
				method: "PUT",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(doc),
			});
		} catch (e) {
			this.persistWarning = `连接参数已提交，但写入配置失败（${
				e instanceof ApiError ? e.message : "网络错误"
			}）——重启后表单需重填`;
		}
	}

	/** 未发出请求就失败（本地校验/网络错误）：留在 failed 相位但不进 pending */
	#failNow(text: string): void {
		this.phase = "failed";
		this.resultText = text;
	}
}

export const connectSession = new ConnectSession();
