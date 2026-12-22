#!/usr/bin/env node
// 按需从 MaaWpfGui 本地化 xaml 抽取指定键的 zh-cn / en-us 原文，输出可直接粘贴进
// locale 文件的 TS 行。仓库不依赖 MAA 源码树，脚本只作开发期搬运工具。
//
// 用法：
//   node scripts/extract-wpf-i18n.mjs <Key> [<Key> ...]
//   MAA_WPF_REPO=/path/to/MaaAssistantArknights node scripts/extract-wpf-i18n.mjs <Key>
// 默认仓库路径：~/Repo/MaaAssistantArknights
import { readFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";

const args = process.argv.slice(2);
let repo = process.env.MAA_WPF_REPO ?? path.join(os.homedir(), "Repo/MaaAssistantArknights");
const keys = [];
for (let i = 0; i < args.length; i++) {
	if (args[i] === "--repo" && args[i + 1]) {
		repo = args[++i];
	} else if (args[i].startsWith("--repo=")) {
		repo = args[i].slice("--repo=".length);
	} else {
		keys.push(args[i]);
	}
}

if (keys.length === 0) {
	console.error("usage: node scripts/extract-wpf-i18n.mjs <Key> [<Key> ...] [--repo <path>]");
	process.exit(1);
}

const LOCALES = ["zh-cn", "en-us"];
const ENTRY_RE = /<system:String\s+x:Key="([^"]+)"[^>]*>([\s\S]*?)<\/system:String>/g;

function decodeXml(value) {
	let out = value.replace(/&#(x?[0-9a-fA-F]+);/g, (_, code) => {
		const num = code[0].toLowerCase() === "x" ? parseInt(code.slice(1), 16) : parseInt(code, 10);
		return String.fromCodePoint(num);
	});
	out = out
		.replace(/&quot;/g, '"')
		.replace(/&apos;/g, "'")
		.replace(/&lt;/g, "<")
		.replace(/&gt;/g, ">")
		.replace(/&amp;/g, "&");
	// WPF 文案里用字面量 \n 表示换行
	return out.replace(/\\n/g, "\n");
}

for (const locale of LOCALES) {
	const file = path.join(
		repo,
		"src/MaaWpfGui/Res/Localizations",
		`${locale}.xaml`,
	);
	let xaml;
	try {
		xaml = readFileSync(file, "utf8");
	} catch (error) {
		console.error(`cannot read ${file}: ${error.message}`);
		process.exit(1);
	}
	const map = new Map();
	for (const match of xaml.matchAll(ENTRY_RE)) {
		map.set(match[1], decodeXml(match[2]));
	}
	console.log(`// ---- ${locale} ----`);
	for (const key of keys) {
		const value = map.get(key);
		if (value === undefined) {
			console.log(`// MISSING in ${locale}: ${key}`);
			continue;
		}
		console.log(`"${key}": ${JSON.stringify(value)},`);
	}
}
