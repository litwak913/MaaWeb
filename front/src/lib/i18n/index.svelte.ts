import { zhCn, type MessageKey } from './locales/zh-cn.js';
import { enUs } from './locales/en-us.js';

export type { MessageKey };

/** 语言代码与 MaaWpfGui 一致（WPF LocalizationHelper 用小写地区码） */
export type Locale = 'zh-cn' | 'en-us';

/** 语言选择器展示名：语言名用其本名，不随界面语言变化 */
export const LOCALES = [
	{ value: 'zh-cn', label: '简体中文' },
	{ value: 'en-us', label: 'English' }
] as const satisfies readonly { value: Locale; label: string }[];

const STORAGE_KEY = 'maaweb.locale';

const CATALOGS: Record<Locale, Partial<Record<MessageKey, string>>> = {
	'zh-cn': zhCn,
	'en-us': enUs
};

/** 回退链对齐 WPF：目标语言缺键先回退基准语言 zh-cn */
const FALLBACKS: Record<Locale, Locale[]> = {
	'zh-cn': [],
	'en-us': ['zh-cn']
};

const HTML_LANG: Record<Locale, string> = {
	'zh-cn': 'zh-CN',
	'en-us': 'en-US'
};

function isLocale(value: unknown): value is Locale {
	return value === 'zh-cn' || value === 'en-us';
}

function readStoredLocale(): Locale | null {
	try {
		const stored = localStorage.getItem(STORAGE_KEY);
		return isLocale(stored) ? stored : null;
	} catch {
		return null;
	}
}

/** 初始语言：localStorage 优先；否则按浏览器语言命中 zh / en 前缀，未命中沿用 WPF 习惯回落 en-us */
function detectLocale(): Locale {
	const stored = readStoredLocale();
	if (stored) {
		return stored;
	}
	if (typeof navigator !== 'undefined') {
		const tags = navigator.languages?.length ? navigator.languages : [navigator.language];
		for (const tag of tags) {
			const lower = tag.toLowerCase();
			if (lower.startsWith('zh')) {
				return 'zh-cn';
			}
			if (lower.startsWith('en')) {
				return 'en-us';
			}
		}
	}
	return 'en-us';
}

const initialLocale = detectLocale();
let current = $state<Locale>(initialLocale);

if (typeof document !== 'undefined') {
	document.documentElement.lang = HTML_LANG[initialLocale];
}

/** 当前语言；组件模板调用 t() 会读取它，从而在切换时自动重渲染 */
export function getLocale(): Locale {
	return current;
}

export function setLocale(locale: Locale): void {
	if (!isLocale(locale)) {
		return;
	}
	current = locale;
	try {
		localStorage.setItem(STORAGE_KEY, locale);
	} catch {
		// 隐私模式等禁用存储时仅本次会话生效
	}
	if (typeof document !== 'undefined') {
		document.documentElement.lang = HTML_LANG[locale];
	}
}

export type TParams = Record<string, string | number> | readonly (string | number)[];

export interface Message {
	key: MessageKey;
	params?: TParams;
}

/** 便于状态里存“待翻译消息”而不是已渲染文本（运行时切语言才能跟着变） */
export function tm(message: Message | null | undefined): string {
	return message ? t(message.key, message.params) : '';
}

function lookup(locale: Locale, key: MessageKey): string | undefined {
	const direct = CATALOGS[locale][key];
	if (typeof direct === 'string') {
		return direct;
	}
	for (const fallback of FALLBACKS[locale]) {
		const value = CATALOGS[fallback][key];
		if (typeof value === 'string') {
			return value;
		}
	}
	return undefined;
}

function interpolate(template: string, params?: TParams, depth = 0): string {
	// 兼容 WPF 的嵌套引用 {key=...}（抽取的上游文案可能带）
	let out = template;
	if (depth < 8 && template.includes('{key=')) {
		out = template.replace(/\{key=([^}]+)\}/g, (match, ref: string) => {
			const resolved = lookup(current, ref as MessageKey);
			return resolved === undefined ? match : interpolate(resolved, undefined, depth + 1);
		});
	}
	if (!params) {
		return out;
	}
	return out.replace(/\{(\w+)\}/g, (match, name: string) => {
		if (Array.isArray(params)) {
			const value = (params as readonly (string | number)[])[Number(name)];
			return value === undefined ? match : String(value);
		}
		const value = (params as Record<string, string | number>)[name];
		return value === undefined ? match : String(value);
	});
}

/** 翻译：t("Key") / t("Key", { name: value }) / t("Key", [v0, v1]) */
export function t(key: MessageKey, params?: TParams): string {
	const raw = lookup(current, key);
	if (raw === undefined) {
		if (import.meta.env.DEV) {
			console.warn(`[i18n] missing message: ${key}`);
		}
		return key;
	}
	return interpolate(raw, params);
}

function currentDate(): Date {
	return new Date();
}

/** 日志时间戳跟随当前语言与地区格式 */
export function formatClock(date: Date = currentDate()): string {
	return date.toLocaleTimeString(HTML_LANG[current], { hour12: false });
}
