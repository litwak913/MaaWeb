import { getToken } from "./token.js";
import type { ApiErrorBody } from "./types.js";

/** REST 调用失败：code/params 归一自服务端错误体，status 供分支判断 */
export class ApiError extends Error {
	readonly status: number;
	readonly code: string;
	readonly params?: Record<string, unknown>;

	constructor(status: number, code: string, params?: Record<string, unknown>) {
		super(code);
		this.name = "ApiError";
		this.status = status;
		this.code = code;
		this.params = params;
	}
}

/** 当前凭据的请求头；回环场景 token 为空即无头（服务端按来源免验） */
function authHeaders(): Record<string, string> {
	const token = getToken();
	return token ? { Authorization: `Bearer ${token}` } : {};
}

/** 非 2xx 响应 → ApiError（错误体 code/params 优先，非 JSON 走状态码兜底） */
async function toApiError(res: Response): Promise<ApiError> {
	let code = "http_error";
	let params: Record<string, unknown> | undefined;
	try {
		const body = (await res.json()) as Partial<ApiErrorBody>;
		if (typeof body.error === "string" && body.error.length > 0) {
			code = body.error;
		}
		if (body.params && typeof body.params === "object" && !Array.isArray(body.params)) {
			params = body.params;
		}
	} catch {
		// 非 JSON 错误体（如反向代理 502 页），走状态码兜底文案
	}
	return new ApiError(res.status, code, params);
}

/**
 * REST 封装：自动附 Bearer，失败抛 ApiError（错误体优先、状态码兜底）。
 * loopback 免 token、非回环鉴权只认 Bearer 头——同源 fetch 不需要 `?token=`。
 */
export async function apiFetch<T>(path: string, init?: RequestInit): Promise<T> {
	const res = await fetch(path, { ...init, headers: { ...authHeaders(), ...init?.headers } });
	if (!res.ok) {
		throw await toApiError(res);
	}
	return (await res.json()) as T;
}

/**
 * 二进制 REST（截图等）：成功返回 Blob，失败与 apiFetch 同款 ApiError。
 * 默认 no-store——监控帧不允许浏览器/代理缓存旧图。
 */
export async function apiFetchBlob(path: string, init?: RequestInit): Promise<Blob> {
	const res = await fetch(path, {
		cache: "no-store",
		...init,
		headers: { ...authHeaders(), ...init?.headers },
	});
	if (!res.ok) {
		throw await toApiError(res);
	}
	return await res.blob();
}

export type ProbeResult = "ok" | "unauthorized" | "offline";

/**
 * 探针（M1 前端收尾 Q11）：浏览器 WS 拿不到 HTTP 状态码，用当前凭据打一次
 * `/api/status` 归因——401 = 凭据被拒（进门页、停重连），其余失败视为离线
 * （退避继续）。App 冷启动也用它决定初始态。
 */
export async function probeAuth(): Promise<ProbeResult> {
	try {
		const res = await fetch("/api/status", { headers: authHeaders() });
		if (res.ok) {
			return "ok";
		}
		return res.status === 401 ? "unauthorized" : "offline";
	} catch {
		return "offline";
	}
}
