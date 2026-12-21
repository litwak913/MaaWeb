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

/** GET /api/status 响应（001 REST 草案字段全集，未落地能力如实上报 null/false） */
export interface StatusSnapshot {
	webui_version: string;
	core_version: string | null;
	core_loaded: boolean;
	connected: boolean;
	running: boolean;
	current_chain: string | null;
}

/** 心跳事件负载 */
export interface HeartbeatPayload {
	ts: number;
}

/** 服务端统一错误体（Q12a）：扁平 {"error":"..."}，前端一行判断 */
export interface ApiErrorBody {
	error: string;
}
