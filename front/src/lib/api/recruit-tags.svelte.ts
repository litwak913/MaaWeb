import { apiFetch } from "./client.js";
import type { RecruitTagCatalog } from "./types.js";

/** 两个选择器共享快照和在途请求。重新打开表单时重新检查客户端与资源。 */
class RecruitTags {
	catalog = $state.raw<RecruitTagCatalog | null>(null);
	loading = $state(false);

	async load(): Promise<void> {
		if (this.loading) return;
		this.loading = true;
		try {
			this.catalog = await apiFetch<RecruitTagCatalog>("/api/resources/recruit-tags", {
				cache: "no-store",
			});
		} catch {
			this.catalog = null;
		} finally {
			this.loading = false;
		}
	}
}

export const recruitTags = new RecruitTags();
