import { itemName } from '$lib/api/items.svelte.js';
import type { DepotSnapshot, ResourceItem } from '$lib/api/types.js';

export type DepotFormat = 'arkplanner' | 'lolicon' | 'md' | 'csv';

export interface DepotRow {
	id: string;
	name: string;
	count: number;
	item?: ResourceItem;
}

// 快照决定清单，目录只补充展示信息。保留目录尚未收录的物品和明确识别出的零库存。
export function depotRows(
	snapshot: DepotSnapshot | null,
	catalog?: ReadonlyMap<string, ResourceItem>
): DepotRow[] {
	if (!snapshot?.available) return [];
	return Object.entries(snapshot.items)
		.map(([id, count]) => {
			const item = catalog?.get(id);
			return { id, count, item, name: item ? itemName(item) : id };
		})
		.sort(
			(a, b) =>
				(a.item?.sort_id ?? Number.MAX_SAFE_INTEGER) -
					(b.item?.sort_id ?? Number.MAX_SAFE_INTEGER) || (a.id < b.id ? -1 : a.id > b.id ? 1 : 0)
		);
}

function csv(value: string) {
	return /[,"\r\n]/.test(value) ? '"' + value.replaceAll('"', '""') + '"' : value;
}

function markdown(value: string) {
	return value.replaceAll('|', '\\|').replace(/\r\n?|\n/g, '<br>');
}

// 对齐 MaaWpfGui ToolboxViewModel 的四种导出，数量始终使用原始整数。
export function exportDepot(rows: DepotRow[], format: DepotFormat) {
	switch (format) {
		case 'arkplanner':
			return JSON.stringify({
				'@type': '@penguin-statistics/depot',
				items: rows.map(({ id, count, name }) => ({ id, have: count, name }))
			});
		case 'lolicon':
			return JSON.stringify(Object.fromEntries(rows.map(({ id, count }) => [id, count])));
		case 'md':
			return [
				'# Arknights Depot Export',
				'',
				'| ID | Name | Count |',
				'| --- | --- | --- |',
				...rows.map(({ id, name, count }) => `| ${markdown(id)} | ${markdown(name)} | ${count} |`)
			].join('\n');
		case 'csv':
			return [
				'ID,Name,Count',
				...rows.map(({ id, name, count }) => `${csv(id)},${csv(name)},${count}`)
			].join('\r\n');
	}
}
