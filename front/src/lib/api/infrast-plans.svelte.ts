import { apiFetch } from './client.js';
import type { InfrastPlanCatalog, InfrastPlanSummary } from './types.js';

/**
 * 基建方案目录（内置 + 导入）共享快照。
 * 表单按需加载；导入成功后刷新目录，调用方据返回的摘要选中新方案。
 */
class InfrastPlans {
	catalog = $state.raw<InfrastPlanCatalog | null>(null);
	loading = $state(false);
	failed = $state(false);
	importing = $state(false);
	#request = 0;

	async load(): Promise<void> {
		const id = ++this.#request;
		this.loading = true;
		try {
			const catalog = await apiFetch<InfrastPlanCatalog>('/api/resources/infrast-plans', {
				cache: 'no-store'
			});
			if (id !== this.#request) return;
			this.catalog = catalog;
			this.failed = false;
		} catch {
			if (id === this.#request) {
				this.catalog = null;
				this.failed = true;
			}
		} finally {
			if (id === this.#request) this.loading = false;
		}
	}

	/** 按逻辑 ID 查方案摘要；目录不可用或 ID 未知返回 undefined。 */
	plan(id: unknown): InfrastPlanSummary | undefined {
		if (typeof id !== 'string' || !this.catalog) return undefined;
		return this.catalog.plans.find((plan) => plan.id === id);
	}

	/** POST 导入：成功返回新方案摘要并刷新目录；失败抛 ApiError 由调用方提示。 */
	async importPlan(filename: string, content: string): Promise<InfrastPlanSummary> {
		this.importing = true;
		try {
			const summary = await apiFetch<InfrastPlanSummary>('/api/resources/infrast-plans', {
				method: 'POST',
				headers: { 'Content-Type': 'application/json' },
				body: JSON.stringify({ filename, content })
			});
			await this.load();
			return summary;
		} finally {
			this.importing = false;
		}
	}
}

export const infrastPlans = new InfrastPlans();
