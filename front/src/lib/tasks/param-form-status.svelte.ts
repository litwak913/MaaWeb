import type { MessageKey } from "$lib/i18n/index.svelte.js";

// 参数表单本地草稿错误（数字/JSON 输入中的未落盘非法文本）：
// 保存预检据此阻断 PUT，避免静默保存旧值。
let draftError = $state<MessageKey | null>(null);

export function getParamDraftError(): MessageKey | null {
	return draftError;
}

export function setParamDraftError(error: MessageKey | null): void {
	if (draftError !== error) {
		draftError = error;
	}
}
