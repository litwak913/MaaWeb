/** WS 事件帧外层统一契约（001 事件流）：{"type":"<type>","data":<payload>} */

export type WsEventType =
	| "connection" // AsstMsg::ConnectionInfo 展开
	| "task_chain" // TaskChain* 开始/完成/出错
	| "subtask" // SubTask* → 日志卡片
	| "async_call" // 异步连接/截图结果
	| "completed" // AllTasksCompleted
	| "heartbeat"; // M1 联调心跳（1s 一发，兼作 WS 应用层存活探测）

export interface WsFrame {
	type: WsEventType;
	data: unknown;
}

/** 当前轮队列条目 ↔ core TaskId 活动映射（运行中改参定位 + 进度展示） */
export interface ActiveTaskStatus {
	/** 配置队列原下标（含 disabled 跳过项） */
	index: number;
	type: string;
	task_id: number;
	status: "pending" | "running" | "completed" | "error";
}

/** GET /api/status 响应（001 REST 草案字段全集，未落地能力如实上报 null/false） */
export interface StatusSnapshot {
	webui_version: string;
	/** M2 新增：前端据此显示演示模式标记（001 REST 草案） */
	core_mode: "stub" | "native" | "none";
	core_version: string | null;
	core_loaded: boolean;
	connected: boolean;
	running: boolean;
	current_chain: string | null;
	/** M3 运行中改参/进度：仅 running 时非空 */
	active_tasks: ActiveTaskStatus[];
}

/** POST /api/connect 请求体（001 REST 草案；config 字段前端不暴露、写死 "General"） */
export interface ConnectRequestBody {
	adb_path: string;
	address: string;
	client_type: string;
	touch_mode?: string;
	extras?: Record<string, unknown>;
}

/** POST /api/connect 202 响应；结果走 WS async_call 帧按 call_id 关联 */
export interface ConnectAccepted {
	call_id: number;
}

/**
 * WS async_call 帧负载（Assistant.cpp:854 AsyncCallInfo）：
 * what = 调用类型（连接为 "Connect"），details.ret 判定成功
 */
export interface AsyncCallPayload {
	uuid: string;
	what: string;
	async_call_id: number;
	details: {
		ret: boolean;
		cost: number;
	};
}

/** WS connection 帧负载（ConnectionInfo 展开；失败原因在 why） */
export interface ConnectionInfoPayload {
	uuid: string;
	what: string;
	why: string;
	details: {
		adb: string;
		address: string;
		config: string;
		uuid?: string;
		[key: string]: unknown;
	};
}

/** GET/PUT /api/config 文档；connection 字段（含 extras 对象）外其余原样透传不消费 */
export interface ConfigDocument {
	version: number;
	connection?: {
		adb_path?: string;
		address?: string;
		client_type?: string;
		touch_mode?: string;
		/** MaaFw / MumuExtras 等连接附加配置，透传 AsstSetConnectionExtras；可缺席 */
		extras?: Record<string, unknown>;
		[key: string]: unknown;
	};
	[key: string]: unknown;
}

/** 心跳事件负载 */
export interface HeartbeatPayload {
	ts: number;
}

/** 服务端统一错误体（Q12a / M3 Q10）：{"error":"code","params":{...}}，params 可缺席 */
export interface ApiErrorBody {
	error: string;
	params?: Record<string, unknown>;
}
