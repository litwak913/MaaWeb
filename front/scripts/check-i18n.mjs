#!/usr/bin/env node
// 校验前端文案目录：重复键、语言间键集合一致性、{key=...} 嵌套引用可解析。
// 由 `pnpm check` 调用，也可单独 `pnpm i18n:check`。
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const LOCALES = ['zh-cn', 'en-us'];
const dir = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../src/lib/i18n/locales');
// 键值均为双引号字符串字面量，允许值跨行书写
const ENTRY_RE = /"((?:[^"\\]|\\.)+)"\s*:\s*"((?:[^"\\]|\\.)*)"/gs;

const errors = [];
const catalogs = {};

for (const locale of LOCALES) {
	const file = path.join(dir, `${locale}.ts`);
	const entries = new Map();
	const source = readFileSync(file, 'utf8').replace(/^\s*\/\/.*$/gm, '');
	for (const match of source.matchAll(ENTRY_RE)) {
		const key = JSON.parse(`"${match[1]}"`);
		if (entries.has(key)) {
			errors.push(`${locale}: duplicate key "${key}"`);
			continue;
		}
		entries.set(key, JSON.parse(`"${match[2]}"`));
	}
	catalogs[locale] = entries;
}

const baseLocale = LOCALES[0];
const baseKeys = new Set(catalogs[baseLocale].keys());
for (const locale of LOCALES.slice(1)) {
	for (const key of baseKeys) {
		if (!catalogs[locale].has(key)) {
			errors.push(`${locale}: missing key "${key}"`);
		}
	}
	for (const key of catalogs[locale].keys()) {
		if (!baseKeys.has(key)) {
			errors.push(`${locale}: extra key "${key}" not in ${baseLocale}`);
		}
	}
}

// {key=X} 引用：本语言缺失时可回退基准语言（与运行时回退链一致）
const KEY_REF_RE = /\{key=([^}]+)\}/g;
for (const [locale, entries] of Object.entries(catalogs)) {
	for (const [key, value] of entries) {
		for (const match of value.matchAll(KEY_REF_RE)) {
			const ref = match[1];
			if (!entries.has(ref) && !catalogs[baseLocale].has(ref)) {
				errors.push(`${locale}: "${key}" references missing key "${ref}"`);
			}
		}
	}
}

if (errors.length > 0) {
	console.error(`i18n check failed (${errors.length}):`);
	for (const error of errors) {
		console.error(`  - ${error}`);
	}
	process.exit(1);
}

console.log(`i18n check ok: ${baseKeys.size} keys × ${LOCALES.length} locales`);
