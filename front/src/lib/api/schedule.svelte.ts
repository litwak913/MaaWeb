import { getAbortSignal } from 'svelte';
import { apiFetch } from './client.js';
import type { SchedulePreview } from './types.js';

/** 仅在表单展示已保存的自动排班时订阅，切换条目或离开页面即取消。 */
export function createInfrastPreview(getIndex: () => number | null) {
	let preview = $state.raw<SchedulePreview | null>(null);
	let failed = $state(false);

	$effect(() => {
		const index = getIndex();
		preview = null;
		failed = false;
		if (index === null) return;

		const signal = getAbortSignal();
		let timer: ReturnType<typeof setTimeout>;
		const refresh = async () => {
			let delay = 60_000;
			try {
				const result = await apiFetch<SchedulePreview>(
					`/api/schedule/preview?mode=once&index=${index}`,
					{ cache: 'no-store', signal }
				);
				if (signal.aborted) return;
				const entry = result.entries[0];
				const valid =
					entry?.index === index &&
					entry.type === 'Infrast' &&
					(!entry.run || Number.isInteger(entry.overrides.plan_index));
				preview = valid ? result : null;
				failed = !valid;
				// 以服务端整分钟为界刷新，时段结束进入空档时也能及时显示回落。
				delay = 60_000 - (result.now % 60_000);
			} catch {
				if (signal.aborted) return;
				preview = null;
				failed = true;
			}
			timer = setTimeout(refresh, delay);
		};
		void refresh();
		return () => clearTimeout(timer);
	});

	return {
		get result() {
			return preview;
		},
		get failed() {
			return failed;
		}
	};
}

/** 墙钟来自 daemon，不能用浏览器时区格式化。 */
export function formatWall(wall: SchedulePreview['wall']): string {
	const hhmm = (minutes: number) =>
		`${String(Math.floor(minutes / 60)).padStart(2, '0')}:${String(minutes % 60).padStart(2, '0')}`;
	const offset = wall.tz_offset_minutes;
	return `${wall.local_date} ${hhmm(wall.local_minute)} (UTC${offset < 0 ? '-' : '+'}${hhmm(Math.abs(offset))})`;
}
