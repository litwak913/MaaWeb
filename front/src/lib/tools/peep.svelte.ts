import { ApiError, apiFetch, apiFetchBlob } from "$lib/api/client.js";
import {
	CONNECT_CALL_TIMEOUT_MS,
	connectAndWait,
} from "$lib/api/connect-call.js";
import { apiErrorToMessage } from "$lib/api/error-message.js";
import { refreshStatus } from "$lib/api/status.svelte.js";
import type { ConfigDocument, ConnectRequestBody } from "$lib/api/types.js";
import type { Message } from "$lib/i18n/index.svelte.js";

export type PeepPhase = "idle" | "connecting" | "running";
export type PeepErrorAction = "connection" | null;

const FPS_STORAGE_KEY = "maaweb.peep.targetFps";
export const PEEP_MIN_FPS = 1;
export const PEEP_MAX_FPS = 60;
const DEFAULT_TARGET_FPS = 20;
const MAX_CONSECUTIVE_FAILURES = 3;
const RETRY_DELAY_MS = 1_000;

function clampFps(value: number): number {
	if (!Number.isFinite(value)) {
		return DEFAULT_TARGET_FPS;
	}
	return Math.min(PEEP_MAX_FPS, Math.max(PEEP_MIN_FPS, Math.round(value)));
}

export { clampFps as clampPeepFps };

function readTargetFps(): number {
	try {
		const raw = localStorage.getItem(FPS_STORAGE_KEY);
		if (raw !== null) {
			return clampFps(Number(raw));
		}
	} catch {
		// 禁用存储时仅本次会话生效
	}
	return DEFAULT_TARGET_FPS;
}

function writeTargetFps(value: number): void {
	try {
		localStorage.setItem(FPS_STORAGE_KEY, String(value));
	} catch {
		// 禁用存储时仅本次会话生效
	}
}

function abortableDelay(ms: number, signal: AbortSignal): Promise<void> {
	return new Promise((resolve) => {
		if (signal.aborted) {
			resolve();
			return;
		}
		const onAbort = () => {
			clearTimeout(timer);
			cleanup();
			resolve();
		};
		const timer = setTimeout(() => {
			cleanup();
			resolve();
		}, ms);
		const cleanup = () => signal.removeEventListener("abort", onAbort);
		signal.addEventListener("abort", onAbort, { once: true });
	});
}

/**
 * 牛牛监控会话：页面驱动的一次连续截图循环。
 * - 未连接时按已保存的 connection 配置自动连接（不改配置）；
 * - 停止/离开页面只中止截图循环，不停止任务、不断开设备；
 * - 帧由当前页面接收并绘制，不共享给其它客户端。
 */
class PeepSession {
	phase = $state<PeepPhase>("idle");
	error = $state<Message | null>(null);
	errorAction = $state<PeepErrorAction>(null);
	actualFps = $state(0);
	hasFrame = $state(false);
	targetFps = $state(readTargetFps());

	/** 最新一帧的绘制回调（组件挂载时注册，bitmap 在回调返回后由会话释放） */
	onFrame: ((bitmap: ImageBitmap) => void) | null = null;

	#runId = 0;
	#controller: AbortController | null = null;
	#fpsWindowStart = 0;
	#frameCount = 0;
	#failures = 0;

	setTargetFps(value: number): void {
		const next = clampFps(value);
		this.targetFps = next;
		writeTargetFps(next);
	}

	async start(): Promise<void> {
		if (this.phase !== "idle") {
			return;
		}
		const runId = ++this.#runId;
		const controller = new AbortController();
		this.#controller = controller;
		this.#resetError();
		this.actualFps = 0;
		this.hasFrame = false;
		this.phase = "connecting";
		try {
			const ready = await this.#ensureConnected(runId, controller.signal);
			if (!ready || runId !== this.#runId || controller.signal.aborted) {
				return;
			}
			this.phase = "running";
			this.#failures = 0;
			this.#frameCount = 0;
			this.#fpsWindowStart = performance.now();
			void this.#loop(runId, controller.signal);
		} catch (error) {
			if (runId !== this.#runId || controller.signal.aborted) {
				return;
			}
			this.#failWithError(apiErrorToMessage(error), null);
		}
	}

	stop(): void {
		this.#cancelRun();
		this.#resetError();
	}

	async #ensureConnected(runId: number, signal: AbortSignal): Promise<boolean> {
		const snapshot = await refreshStatus();
		if (runId !== this.#runId || signal.aborted) {
			return false;
		}
		if (!snapshot) {
			this.#failWithError({ key: "Web.Error.Network" }, null);
			return false;
		}
		if (snapshot.connected) {
			return true;
		}

		let doc: ConfigDocument;
		try {
			doc = await apiFetch<ConfigDocument>("/api/config", { signal });
		} catch (error) {
			if (runId !== this.#runId || signal.aborted) {
				return false;
			}
			this.#failWithError(apiErrorToMessage(error), null);
			return false;
		}
		if (runId !== this.#runId || signal.aborted) {
			return false;
		}

		const conn = doc.connection ?? {};
		const adbPath = typeof conn.adb_path === "string" ? conn.adb_path.trim() : "";
		const address = typeof conn.address === "string" ? conn.address.trim() : "";
		const clientType = typeof conn.client_type === "string" ? conn.client_type.trim() : "";
		if (!adbPath || !address || !clientType) {
			this.#failWithError({ key: "Web.Peep.BadConfig" }, "connection");
			return false;
		}
		const touchMode =
			typeof conn.touch_mode === "string" && conn.touch_mode ? conn.touch_mode : "adb";
		const extras =
			typeof conn.extras === "object" &&
			conn.extras !== null &&
			!Array.isArray(conn.extras) &&
			Object.keys(conn.extras).length > 0
				? conn.extras
				: undefined;
		const body: ConnectRequestBody = {
			adb_path: adbPath,
			address,
			client_type: clientType,
			touch_mode: touchMode,
			...(extras ? { extras } : {}),
		};

		let outcome;
		try {
			outcome = await connectAndWait(body, {
				signal,
				timeoutMs: CONNECT_CALL_TIMEOUT_MS,
			});
		} catch (error) {
			if (runId !== this.#runId || signal.aborted) {
				return false;
			}
			this.#failWithError(apiErrorToMessage(error), "connection");
			return false;
		}
		if (runId !== this.#runId || signal.aborted) {
			return false;
		}
		switch (outcome) {
			case "success":
				await refreshStatus();
				if (runId !== this.#runId || signal.aborted) {
					return false;
				}
				return true;
			case "failed":
				this.#failWithError({ key: "Web.Peep.ConnectFailed" }, "connection");
				return false;
			case "timeout":
				this.#failWithError({ key: "Web.Peep.ConnectTimeout" }, "connection");
				return false;
			default:
				return false;
		}
	}

	async #loop(runId: number, signal: AbortSignal): Promise<void> {
		while (runId === this.#runId && !signal.aborted) {
			const startedAt = performance.now();
			let delay = 1000 / this.targetFps;
			try {
				const blob = await apiFetchBlob("/api/screenshot", { signal });
				if (runId !== this.#runId || signal.aborted) {
					return;
				}
				const bitmap = await createImageBitmap(blob);
				if (runId !== this.#runId || signal.aborted) {
					bitmap.close();
					return;
				}
				try {
					this.onFrame?.(bitmap);
				} finally {
					bitmap.close();
				}
				this.#failures = 0;
				if (this.error) {
					this.#resetError();
				}
				this.hasFrame = true;
				this.#recordFrame();
				delay = 1000 / this.targetFps - (performance.now() - startedAt);
			} catch (error) {
				if (runId !== this.#runId || signal.aborted) {
					return;
				}
				if (
					error instanceof ApiError &&
					(error.code === "not_connected" || error.code === "core_not_ready")
				) {
					this.#failWithError(apiErrorToMessage(error), null);
					return;
				}
				this.#failures += 1;
				const message = apiErrorToMessage(error);
				if (this.#failures >= MAX_CONSECUTIVE_FAILURES) {
					this.#failWithError(message, null);
					return;
				}
				this.error = message;
				this.errorAction = null;
				delay = RETRY_DELAY_MS;
			}
			if (delay > 0) {
				await abortableDelay(delay, signal);
			}
		}
	}

	#recordFrame(): void {
		const now = performance.now();
		this.#frameCount += 1;
		const elapsed = now - this.#fpsWindowStart;
		if (elapsed >= 1000) {
			this.actualFps = (this.#frameCount * 1000) / elapsed;
			this.#frameCount = 0;
			this.#fpsWindowStart = now;
		}
	}

	#cancelRun(): void {
		this.#runId += 1;
		this.#controller?.abort();
		this.#controller = null;
		this.phase = "idle";
		this.actualFps = 0;
		this.hasFrame = false;
		this.#frameCount = 0;
	}

	#resetError(): void {
		this.error = null;
		this.errorAction = null;
	}

	#failWithError(message: Message, action: PeepErrorAction): void {
		this.#cancelRun();
		this.error = message;
		this.errorAction = action;
	}
}

export const peepSession = new PeepSession();
