#!/usr/bin/env node
// 校验前端文案目录：重复键、语言间键集合一致性、{key=...} 嵌套引用可解析。
// 由 `pnpm check` 调用，也可单独 `pnpm i18n:check`。
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import ts from 'typescript';

const LOCALES = ['zh-cn', 'en-us'];
const dir = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../src/lib/i18n/locales');

const errors = [];
const catalogs = {};

for (const locale of LOCALES) {
	const file = path.join(dir, `${locale}.ts`);
	const entries = new Map();
	// 从 TS 语法树读取字面量，兼容 Prettier 的单双引号，且重复键不会被覆盖。
	const source = ts.createSourceFile(file, readFileSync(file, 'utf8'), ts.ScriptTarget.Latest);
	ts.forEachChild(source, function visit(node) {
		if (ts.isPropertyAssignment(node) && ts.isStringLiteral(node.name)) {
			const key = node.name.text;
			if (entries.has(key)) {
				errors.push(`${locale}: duplicate key "${key}"`);
			} else if (!ts.isStringLiteral(node.initializer)) {
				errors.push(`${locale}: expected a string literal for "${key}"`);
			} else {
				entries.set(key, node.initializer.text);
			}
			return;
		}
		ts.forEachChild(node, visit);
	});
	if (!entries.size) errors.push(`${locale}: no messages found`);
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
