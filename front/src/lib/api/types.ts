/** WS 事件帧外层统一契约：{"type":"<type>","data":<payload>} */

export type WsEventType =
	| 'connection' // AsstMsg::ConnectionInfo 展开
	| 'task_chain' // TaskChain* 开始/完成/出错
	| 'subtask' // SubTask* → 日志卡片
	| 'async_call' // 异步连接/截图结果
	| 'completed' // AllTasksCompleted
	| 'recruit'
	| 'operbox'
	| 'depot'
	| 'start_failed' // 自动连接→启动失败（phase = connect | start）
	| 'heartbeat'; // 联调心跳（1s 一发，兼作 WS 应用层存活探测）

export interface WsFrame {
	type: WsEventType;
	data: unknown;
}

/** 条目级运行状态（配置态 enabled 独立表达；skipped 为运行期跳过） */
export type EntryRunStatus =
	'idle' | 'pending' | 'running' | 'completed' | 'error' | 'stopped' | 'skipped';

/** 当前轮队列条目 ↔ core TaskId 活动映射（运行中改参定位 + 进度展示） */
export interface ActiveTaskStatus {
	stone_once?: boolean;
	/** 本轮一次性启用加急许可（仅 Recruit；不落盘） */
	expedite_once?: boolean;
	/** 配置队列原下标（含 disabled 跳过项） */
	index: number;
	type: string;
	task_id: number;
	status: 'pending' | 'running' | 'completed' | 'error' | 'stopped';
}

/** GET /api/status 响应 */
export interface StatusSnapshot {
	webui_version: string;
	platform?: 'windows' | 'linux' | 'macos';
	/** 前端据此显示演示模式标记 */
	core_mode: 'stub' | 'native' | 'none';
	core_version: string | null;
	core_loaded: boolean;
	connected: boolean;
	running: boolean;
	run_source: 'queue' | 'tool' | null;
	tool_type: string | null;
	/** 自动连接→启动进行中（/api/start 未连接路径的 202 connecting 阶段） */
	starting?: boolean;
	current_chain: string | null;
	/** 运行中改参/进度：仅 running 时非空 */
	active_tasks: ActiveTaskStatus[];
}

/** 任务参数描述符字段类型（对齐后端 describe_task_types） */
export type TaskFieldKind = 'string' | 'int' | 'number' | 'bool' | 'enum' | 'string_array' | 'json';

/** GET /api/tasks/types 字段描述符 */
export interface FieldDescriptor {
	name: string;
	kind: TaskFieldKind;
	default: unknown;
	required?: boolean;
	values?: unknown[];
	min?: number;
	max?: number;
	runtime_editable: boolean;
}

/** GET /api/tasks/types 任务类型描述符 */
export interface TaskTypeDescriptor {
	type: string;
	label_key: string;
	runtime_params_supported: boolean;
	fields: FieldDescriptor[];
}

export interface TaskTypesResponse {
	types: TaskTypeDescriptor[];
}

export interface FightDrop {
	id: string;
	count: number;
	inventory?: boolean;
}
export interface FightGui {
	stage_plan?: string[];
	is_stage_manually?: boolean;
	use_optional_stage?: boolean;
	stage_reset_mode?: 'current' | 'ignore';
	hide_unavailable_stage?: boolean;
	use_weekly_schedule?: boolean;
	weekly_schedule?: number[];
	use_custom_annihilation?: boolean;
	annihilation_stage?: string;
	hide_series?: boolean;
	allow_use_stone_save?: boolean;
	use_expire_medicine_for_activity?: boolean;
	disabled_medicine?: number;
	disabled_stone?: number;
	disabled_times?: number;
	disabled_medicine_expire_days?: number;
	before_stone_medicine?: number;
	disabled_drop?: FightDrop;
	inventory_target?: FightDrop;
}
export interface StageRow {
	value: string;
	display: string;
	label_key: string | null;
	group: 'main' | 'resource' | 'chip' | 'annihilation' | 'side_story';
	status: 'open' | 'closed_today' | 'expired' | 'upcoming';
	hidden: boolean;
	activity_id: string | null;
	open_days: number[];
}
export interface StageActivity {
	status: 'open' | 'expired' | 'upcoming';
	tip: string;
	expire_at: number;
	start_at: number;
}
export interface StageCatalog {
	now: number;
	client_type: string;
	day_of_week: number;
	activity_data: { available: boolean; stale: boolean };
	activities: (StageActivity & { id: string; stage_name: string })[];
	resource_collection: StageActivity | null;
	stages: StageRow[];
}

export interface RecruitGui {
	disabled_first_tags?: string[];
	disabled_preserve_tags?: string[];
	disabled_level3_recruitment_permit_reserve?: number;
}

/** 开始唤醒界面偏好（不发送给 core）：账号切换开关仅控制是否下发 account_name。 */
export interface StartupGui {
	account_switch_enabled?: boolean;
}

/** daemon 按完成事件写回，前端只读取游戏历键和 Unix 毫秒时间戳。 */
export type TaskRecord<K extends 'yj_day' | 'yj_month' | 'iso_week'> = {
	client_type: string;
	at_ms: number;
} & Record<K, string>;

export interface MallGui {
	credit_fight_once_a_day?: boolean;
	visit_friends_once_a_day?: boolean;
	records?: Partial<Record<'credit_fight' | 'visit_friends', TaskRecord<'yj_day'>>>;
}

/** 商店开关与购买偏好。红票商店只有模组数据块，由总开关控制。 */
export interface AwardGui {
	green_ticket_store?: boolean;
	green_ticket_floor1?: boolean;
	green_ticket_floor2_headhunting_permit?: boolean;
	green_ticket_floor2_recruitment_permit?: boolean;
	yellow_ticket_store?: boolean;
	yellow_ticket_headhunting_permit?: boolean;
	yellow_ticket_module_data_block?: boolean;
	red_ticket_store?: boolean;
	records?: Partial<Record<'green' | 'yellow' | 'red', TaskRecord<'yj_month'>>>;
}

/** 基建房间表条目：完整 11 间（含未启用），顺序即自定义/轮换模式的执行顺序。 */
export interface InfrastRoom {
	room: string;
	enabled: boolean;
}

/**
 * 基建界面偏好（不发送给 core）：
 * - rooms：完整房间表，params.facility 由其启用项按序投影；
 * - plan_auto：自定义方案按 period 自动选择（对齐 WPF PlanSelect = -1）；
 * - use_weekly_schedule / weekly_schedule：按游戏日执行，ISO 周一至周日为 1–7，缺省全选。
 */
export interface InfrastGui {
	rooms?: InfrastRoom[];
	plan_auto?: boolean;
	use_weekly_schedule?: boolean;
	weekly_schedule?: number[];
}

/** 方案文件内的单个计划（index 恒为 plans 数组下标） */
export interface InfrastPlanRow {
	index: number;
	name: string | null;
	description: string | null;
	description_post: string | null;
	period: [string, string][];
}

/** GET/POST /api/resources/infrast-plans 的方案摘要 */
export interface InfrastPlanSummary {
	/** 逻辑 ID：builtin/<文件名> 或 imported/<32hex>.json */
	id: string;
	source: 'builtin' | 'imported';
	filename: string;
	label_key: string | null;
	name: string;
	title: string | null;
	description: string | null;
	plan_count: number;
	plans: InfrastPlanRow[];
}

export interface InfrastPlanCatalog {
	available: boolean;
	resource_dir: boolean;
	plans: InfrastPlanSummary[];
}

export interface RecruitTagCatalog {
	available: boolean;
	source: 'base' | 'global' | 'none';
	client_type: string;
	tags: { id: string; client_name: string; labels: Record<string, string> }[];
	prefer_tag_ids: string[];
}

export interface Operator {
	id: string;
	canonical_id: string;
	name: string;
	client_name: string;
	labels: Record<string, string>;
	profession:
		'CASTER' | 'MEDIC' | 'PIONEER' | 'SNIPER' | 'SPECIAL' | 'SUPPORT' | 'TANK' | 'WARRIOR';
	sub_profession: string;
	position: string;
	sort_index: number;
	rarity: number;
	available_in_client: boolean;
	has_avatar: boolean;
}

export interface OperatorCatalog {
	available: boolean;
	source: 'base' | 'none';
	client_type: string;
	operators: Operator[];
}

export interface ResourceItem {
	id: string;
	name: string;
	labels: Record<string, string>;
	client_name: string;
	available_in_client: boolean;
	classify_type: string;
	rarity: number | null;
	sort_id: number;
	formula: Record<string, number>;
	has_icon: boolean;
	drop_candidate: boolean;
}

export interface ItemCatalog {
	available: boolean;
	source: 'base' | 'global' | 'none';
	client_type: string;
	items: ResourceItem[];
}

export interface DepotSnapshot {
	available: boolean;
	source: 'native' | 'stub';
	client_type: string;
	synced_at: string | null;
	items: Record<string, number>;
}

export type RecognitionType = 'Recruit' | 'OperBox' | 'Depot';

interface RecognitionSnapshot {
	available: boolean;
	core_mode: 'stub' | 'native';
	client_type: string;
	synced_at: string | null;
}

export interface RecruitCombination {
	tags: string[];
	level: number;
	opers: { id: string; name: string; level: number }[];
}

export interface RecruitSnapshot extends RecognitionSnapshot {
	tags: string[];
	level: number;
	result: RecruitCombination[];
}

export interface OperBoxSnapshot extends RecognitionSnapshot {
	source: 'local';
	own_opers: {
		id: string;
		name: string;
		own: boolean;
		elite: number;
		level: number;
		potential: number;
		rarity: number;
	}[];
}

export interface RecognitionEvent {
	task_id: number;
	client_type: string;
	state: 'progress' | 'saved' | 'failed' | 'stopped';
	count: number;
	code?: string;
}

/** gui 随条目保存，独立于传给 core 的 params。 */
export interface TaskEntry {
	type: string;
	enabled: boolean;
	params: Record<string, unknown>;
	name?: string;
	gui?: {
		fight?: FightGui;
		recruit?: RecruitGui;
		infrast?: InfrastGui;
		startup?: StartupGui;
		mall?: MallGui;
		award?: AwardGui;
		[key: string]: unknown;
	};
}

/** 未在 daemon 注册表登记的队列条目（按队列下标上报；原样保留、不参与执行） */
export interface UnknownTaskEntry {
	index: number;
	type: string;
}

/** GET /api/tasks 响应 */
export interface TasksResponse {
	queue: TaskEntry[];
	/** 未登记类型（如 WPF 侧的 UserDataUpdate / DepotMaintain）；旧 daemon 可缺席 */
	unknown_entries?: UnknownTaskEntry[];
}

/** PUT /api/tasks 响应（live_indices = 已热更新的活动条目下标） */
export interface PutTasksResponse {
	queue: TaskEntry[];
	live_indices: number[];
	unknown_entries?: UnknownTaskEntry[];
}

export type CopilotTaskType = 'Copilot' | 'SSSCopilot' | 'ParadoxCopilot';

export interface CopilotUploadRequest {
	filename: string;
	content: string;
}

export interface CopilotUploadResult {
	filename: string;
	stage_name: string;
	task_type: CopilotTaskType;
}

export interface CopilotStartRequest {
	filename: string;
	task_type?: CopilotTaskType;
}

/** POST /api/start 响应中的单条决策摘要（日程内核，027） */
export interface StartDecision {
	index: number;
	skip: string;
	level: string;
}

export interface ScheduleEntry extends StartDecision {
	type: string;
	run: boolean;
	overrides: Record<string, unknown>;
	note: string;
	next_due_at: number | null;
	next_change_at: number | null;
}

export interface SchedulePreview {
	now: number;
	client_type: string;
	yj: { day: string; week: string; month: string; day_of_week: number; next_day_at: number };
	wall: { local_date: string; local_minute: number; tz_offset_minutes: number };
	entries: ScheduleEntry[];
	all_skipped: boolean;
}

/** POST /api/start 202 响应：同步启动 started=true；自动连接中 connecting=true */
export interface StartAccepted {
	skipped_indices?: number[];
	decisions?: StartDecision[];
	started: boolean;
	connecting?: boolean;
	call_id?: number;
}

/** POST /api/stop 202 响应：cancelled=true 表示取消了自动连接启动（未运行任务） */
export interface StopAccepted {
	stopping: boolean;
	cancelled?: boolean;
}

/** WS start_failed 帧负载（自动连接→启动失败；可由任意客户端观测） */
export interface StartFailedPayload {
	tool_type?: string;
	run_source?: 'tool';
	phase: 'connect' | 'start';
	code: string;
	params?: Record<string, unknown>;
	why?: string;
}

export type TaskChainAction = 'start' | 'completed' | 'error' | 'stopped' | 'extra';

/** WS subtask 帧 source 诊断字段（来源 core 回调，用于未知事件追溯） */
export interface SubtaskSource {
	msg: string;
	subtask?: string;
	what?: string;
}

/** WS subtask 帧负载：七键 + 未知/未精选 kind 附 details */
export interface SubtaskPayload {
	ts: number;
	task_chain: string;
	task_id: number;
	kind: string;
	level: 'info' | 'success' | 'warning' | 'error';
	params: Record<string, unknown>;
	source: SubtaskSource;
	details?: Record<string, unknown>;
}

/** WS task_chain 帧负载（action 稳定；完成/错误/停止带 duration_ms，extra 展平 what/why/params） */
export interface TaskChainPayload {
	index?: number;
	run_source?: 'tool';
	action: TaskChainAction;
	task_chain: string;
	task_id: number;
	ts: number;
	duration_ms?: number;
	error_kind?: string;
	what?: string;
	why?: string;
	params?: Record<string, unknown>;
}

/** WS completed 帧 chains[] 汇总条目 */
export interface CompletedChainSummary {
	task_id: number;
	task_chain: string;
	status: string;
	duration_ms: number;
	error_kind: string | null;
}

/** WS completed 帧负载（仅在自然完成时发出；Stop 路径不伪造） */
export interface CompletedPayload {
	run_source?: 'tool';
	ts: number;
	task_chain: string;
	task_id: number;
	finished_tasks: number[];
	duration_ms: number;
	chains: CompletedChainSummary[];
}

/** POST /api/connect 请求体（client_type 由 daemon 从全局 game.client_type 注入） */
export interface ConnectRequestBody {
	config?: string;
	adb_path: string;
	address: string;
	touch_mode?: string;
	extras?: Record<string, unknown>;
}

/** POST /api/connect 202 响应；结果走 WS async_call 帧按 call_id 关联 */
export interface ConnectAccepted {
	call_id: number;
}

/**
 * WS async_call 帧负载（Assistant::call_proc 发出的 AsyncCallInfo）：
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
	/** 全局游戏设置（单一客户端类型事实来源） */
	game?: {
		client_type?: string;
		[key: string]: unknown;
	};
	connection?: {
		config?: string;
		address_history?: string[];
		retry_on_disconnected?: boolean;
		allow_adb_restart?: boolean;
		allow_adb_hard_restart?: boolean;
		kill_adb_on_exit?: boolean;
		adb_lite?: boolean;
		adb_path?: string;
		address?: string;
		/** 旧配置兼容字段：仅在 game.client_type 缺失时由 daemon 回退读取，前端不再写入 */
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

/** 服务端统一错误体：{"error":"code","params":{...}}，params 可缺席 */
export interface ApiErrorBody {
	error: string;
	params?: Record<string, unknown>;
}
