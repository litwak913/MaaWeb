import { apiFetch } from "./client.js";
import { ws } from "./ws.svelte.js";
import type { AsyncCallPayload, ConnectAccepted, ConnectRequestBody } from "./types.js";

export type ConnectCallOutcome = "success" | "failed" | "timeout" | "aborted";

/** 连接结果软超时（与连接设置页一致：无取消/查询 API，到点交还控制权） */
export const CONNECT_CALL_TIMEOUT_MS = 60_000;

/**
 * 提交连接并等待本次 async_call 定音（details.ret）。
 * 先订阅 WS 再 POST，避免极快回调丢帧；POST 失败按 ApiError 抛出，
 * 超时/中止在结果里返回，由调用方决定提示或静默收口。
 */
export async function connectAndWait(
	body: ConnectRequestBody,
	options: { signal?: AbortSignal; timeoutMs?: number } = {},
): Promise<ConnectCallOutcome> {
	const { signal, timeoutMs = CONNECT_CALL_TIMEOUT_MS } = options;
	if (signal?.aborted) {
		return "aborted";
	}

	let callId: number | null = null;
	const earlyResults = new Map<number, boolean>();
	let settled = false;
	let timer: ReturnType<typeof setTimeout> | null = null;
	let resolveResult!: (outcome: ConnectCallOutcome) => void;
	const result = new Promise<ConnectCallOutcome>((resolve) => {
		resolveResult = resolve;
	});

	const onAbort = () => finish("aborted");
	const unsubscribe = ws.on("async_call", (data) => {
		const payload = data as Partial<AsyncCallPayload>;
		if (payload?.what !== "Connect" || typeof payload.async_call_id !== "number") {
			return;
		}
		const ok = payload.details?.ret === true;
		if (callId === null) {
			// 202 响应尚未返回时先缓存，拿到 call_id 后再匹配
			earlyResults.set(payload.async_call_id, ok);
			return;
		}
		if (payload.async_call_id === callId) {
			finish(ok ? "success" : "failed");
		}
	});

	function cleanup(): void {
		unsubscribe();
		if (timer !== null) {
			clearTimeout(timer);
			timer = null;
		}
		signal?.removeEventListener("abort", onAbort);
	}

	function finish(outcome: ConnectCallOutcome): void {
		if (settled) {
			return;
		}
		settled = true;
		cleanup();
		resolveResult(outcome);
	}

	signal?.addEventListener("abort", onAbort, { once: true });

	let accepted: ConnectAccepted;
	try {
		accepted = await apiFetch<ConnectAccepted>("/api/connect", {
			method: "POST",
			headers: { "Content-Type": "application/json" },
			body: JSON.stringify(body),
			signal,
		});
	} catch (error) {
		if (settled || signal?.aborted) {
			finish("aborted");
			return result;
		}
		cleanup();
		throw error;
	}

	if (settled) {
		return result;
	}
	callId = accepted.call_id;
	if (earlyResults.has(callId)) {
		finish(earlyResults.get(callId) ? "success" : "failed");
		return result;
	}
	timer = setTimeout(() => finish("timeout"), timeoutMs);
	return result;
}
