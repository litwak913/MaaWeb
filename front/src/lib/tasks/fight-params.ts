import type { FightGui, TaskEntry } from '$lib/api/types.js';
import { t } from '$lib/i18n/index.svelte.js';

export const week = [1, 2, 3, 4, 5, 6, 7];
export const unlimited = 2147483647;

export function annihilations() {
	return [
		{ value: 'Annihilation', label: t('TaskQueue.Annihilation.Current') },
		{ value: 'Chernobog@Annihilation', label: t('TaskQueue.Annihilation.Chernobog') },
		{ value: 'LungmenOutskirts@Annihilation', label: t('TaskQueue.Annihilation.LungmenOutskirts') },
		{ value: 'LungmenDowntown@Annihilation', label: t('TaskQueue.Annihilation.LungmenDowntown') }
	];
}

export function updateFight(
	entry: TaskEntry,
	preferences: Partial<FightGui>,
	params: Record<string, unknown> = {}
) {
	const fight = { ...entry.gui?.fight, ...preferences };
	for (const key of Object.keys(fight) as (keyof FightGui)[])
		if (fight[key] === undefined) delete fight[key];
	const gui: NonNullable<TaskEntry['gui']> = { ...entry.gui, fight };
	if (!Object.keys(fight).length) delete gui.fight;
	if (Object.keys(gui).length) entry.gui = gui;
	else delete entry.gui;
	for (const [name, value] of Object.entries(params)) {
		if (value === undefined) delete entry.params[name];
		else entry.params[name] = value;
	}
}

export function planFor(entry: TaskEntry) {
	const stage = typeof entry.params.stage === 'string' ? entry.params.stage : '';
	const gui = entry.gui?.fight;
	return gui?.use_optional_stage ? [stage, ...(gui.stage_plan?.slice(1) ?? [])] : [stage];
}

export function setPlan(entry: TaskEntry, plan: string[]) {
	const gui = entry.gui?.fight;
	const next = gui?.use_optional_stage ? plan : [plan[0], ...(gui?.stage_plan?.slice(1) ?? [])];
	updateFight(entry, { stage_plan: next.length > 1 ? next : undefined }, { stage: next[0] });
}
