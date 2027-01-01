import { apiFetch } from './client.js';
import { CONFIGS, type ConnectConfig } from './connection-settings.js';
import { CLIENT_TYPES } from '$lib/game-clients.js';
import type { ConfigDocument } from './types.js';

const ACCOUNT_SWITCH_CLIENTS = new Set(['Official', 'Bilibili', 'txwy', 'YoStarKR']);

function validClientType(value: unknown): value is string {
	return typeof value === 'string' && CLIENT_TYPES.some((item) => item.value === value);
}

function validConnectConfig(value: unknown): value is ConnectConfig {
	return typeof value === 'string' && CONFIGS.some((item) => item === value);
}

/**
 * 全局游戏/连接设置的只读快照：任务页按开始唤醒等规则显隐字段时使用。
 * 设置页保存或连接持久化成功后主动 apply，页面聚焦时 refresh 兼容外部修改。
 */
class AppConfig {
	clientType = $state('Official');
	connectionConfig = $state<ConnectConfig>('General');
	loaded = $state(false);

	#promise: Promise<void> | null = null;

	get isPcConnection(): boolean {
		return this.connectionConfig === 'PC';
	}

	/** 非 PC 且客户端属于官服/B服/繁中服/韩服时才允许账号切换。 */
	get accountSwitchSupported(): boolean {
		return !this.isPcConnection && ACCOUNT_SWITCH_CLIENTS.has(this.clientType);
	}

	applyDocument(doc: ConfigDocument | null | undefined): void {
		const gameType = doc?.game?.client_type;
		const legacyType = doc?.connection?.client_type;
		this.clientType = validClientType(gameType)
			? gameType
			: validClientType(legacyType)
				? legacyType
				: 'Official';
		const config = doc?.connection?.config;
		this.connectionConfig = validConnectConfig(config) ? config : 'General';
		this.loaded = true;
	}

	setConnectionConfig(config: ConnectConfig): void {
		this.connectionConfig = config;
		this.loaded = true;
	}

	async refresh(): Promise<void> {
		try {
			const doc = await apiFetch<ConfigDocument>('/api/config');
			this.applyDocument(doc);
		} catch {
			// 读取失败不覆盖已知值；下次聚焦或路由切换时重试
		}
	}

	async ensureLoaded(): Promise<void> {
		if (this.loaded) {
			return;
		}
		if (this.#promise) {
			return this.#promise;
		}
		this.#promise = this.refresh().finally(() => {
			this.#promise = null;
		});
		return this.#promise;
	}
}

export const appConfig = new AppConfig();
