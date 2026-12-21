import { getToken } from "./token.js";
import type { ApiErrorBody } from "./types.js";

/** REST 调用失败：message 归一自服务端扁平错误体，status 供分支判断 */
export class ApiError extends Error {
	readonly status: number;

	constructor(message: string, status: number) {
		super(message);
		this.name = "ApiError";
		this.status = status;
	}
}

/** 当前凭据的请求头；回环场景 token 为空即无头（服务端按来源免验） */
function authHeaders(): Record<string, string> {
	const token = getToken();
	return token ? { Authorization: `Bearer ${token}` } : {};
}

/**
 * REST 封装：自动附 Bearer，失败抛 ApiError（错误体优先、状态码兜底）。
 * loopback 免 token、非回环鉴权只认 Bearer 头——同源 fetch 不需要 `?token=`。
 */
export async function apiFetch<T>(path: string, init?: RequestInit): Promise<T> {
	const res = await fetch(path, { ...init, headers: { ...authHeaders(), ...init?.headers } });
	if (!res.ok) {
		let message = `HTTP ${res.status}`;
		try {
			const body = (await res.json()) as Partial<ApiErrorBody>;
			if (typeof body.error === "string") {
				message = body.error;
			}
		} catch {
			// 非 JSON 错误体（如反向代理 502 页），保留状态码文案
		}
		throw new ApiError(message, res.status);
	}
	return (await res.json()) as T;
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
