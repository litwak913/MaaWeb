import type { Message } from '$lib/i18n/index.svelte.js';
import { ApiError, apiFetch } from './client.js';
import { apiCodeToMessage, apiErrorToMessage } from './error-message.js';
import { tasksSession as tasks } from './tasks.svelte.js';
import type { CopilotTaskType, CopilotUploadRequest, CopilotUploadResult } from './types.js';

const MAX_BYTES = 1024 * 1024;

interface Preview {
	stage: string;
	type: CopilotTaskType;
	title?: string;
	details?: string;
}

function isRecord(value: unknown): value is Record<string, unknown> {
	return !!value && typeof value === 'object' && !Array.isArray(value);
}

function parseDraft(content: string): { preview?: Preview; error?: Message } {
	if (!content) return {};
	if (content.length > MAX_BYTES || new TextEncoder().encode(content).byteLength > MAX_BYTES) {
		return { error: apiCodeToMessage('copilot_too_large') };
	}
	let doc: unknown;
	try {
		doc = JSON.parse(content);
	} catch {
		return { error: { key: 'Web.Copilot.InvalidJson' } };
	}
	if (!isRecord(doc)) {
		return { error: { key: 'Web.Copilot.ExpectedObject' } };
	}
	const stage = doc.stage_name;
	const info = isRecord(doc.doc) ? doc.doc : undefined;
	if (typeof stage !== 'string' || !stage.trim()) {
		return { error: { key: 'Web.Copilot.InvalidField', params: { field: '/stage_name' } } };
	}
	return {
		preview: {
			stage,
			type:
				doc.type === 'SSS' ? 'SSSCopilot' : stage.startsWith('mem_') ? 'ParadoxCopilot' : 'Copilot',
			title: typeof info?.title === 'string' ? info.title : undefined,
			details: typeof info?.details === 'string' ? info.details : undefined
		}
	};
}

/** 当前标签页只保留一份草稿，切换路由可继续，刷新后由 daemon 快照接管运行态。 */
class CopilotSession {
	content = $state('');
	filename = $state('');
	expanded = $state(true);
	reading = $state(false);
	uploading = $state(false);
	submitting = $state(false);
	uploaded = $state<CopilotUploadResult | null>(null);
	/** 导入失败保留原稿，阻止误启动上一份作业，直到重新导入或编辑。 */
	inputError = $state<Message | null>(null);
	error = $state<Message | null>(null);
	draft = $derived(parseDraft(this.content));
	locked = $derived(
		this.reading ||
			this.uploading ||
			this.submitting ||
			tasks.starting ||
			tasks.copilotActive ||
			tasks.stopping
	);
	canStart = $derived(
		!!this.draft.preview &&
			!this.inputError &&
			!this.locked &&
			!tasks.running &&
			!tasks.linking &&
			!tasks.disconnecting
	);

	setDraft(content: string, filename = '', editing = false): void {
		this.content = content.replace(/^\uFEFF/, '');
		this.filename = filename;
		this.uploaded = null;
		this.inputError = null;
		this.error = null;
		this.expanded = editing || !this.draft.preview;
	}

	rejectInput(message: Message): void {
		this.inputError = message;
		this.expanded = true;
		this.error = null;
	}

	async importFiles(files: FileList): Promise<void> {
		if (this.locked || files.length === 0) return;
		const file = files[0];
		if (files.length !== 1) return this.rejectInput({ key: 'Web.Copilot.SingleFile' });
		if (!/\.json$/i.test(file.name))
			return this.rejectInput(apiCodeToMessage('invalid_copilot_filename'));
		if (file.size > MAX_BYTES) return this.rejectInput(apiCodeToMessage('copilot_too_large'));
		if (!file.size) return this.rejectInput({ key: 'Web.Copilot.InvalidJson' });
		this.reading = true;
		try {
			const text = new TextDecoder('utf-8', { fatal: true }).decode(await file.arrayBuffer());
			this.setDraft(text, file.name);
		} catch {
			this.rejectInput({ key: 'Web.Copilot.DecodeFailed' });
		} finally {
			this.reading = false;
		}
	}

	async start(): Promise<void> {
		if (!this.canStart) return;
		this.error = null;
		try {
			if (!this.uploaded) {
				this.uploading = true;
				const request: CopilotUploadRequest = {
					filename: this.filename || 'paste.json',
					content: this.content
				};
				this.uploaded = await apiFetch<CopilotUploadResult>('/api/copilot/upload', {
					method: 'POST',
					headers: { 'Content-Type': 'application/json' },
					body: JSON.stringify(request)
				});
				this.uploading = false;
			}
			this.submitting = true;
			await tasks.startCopilot({ filename: this.uploaded.filename });
		} catch (error) {
			if (error instanceof ApiError && error.code === 'copilot_not_found') this.uploaded = null;
			if (this.uploading && error instanceof ApiError && error.code === 'invalid_copilot_content') {
				return this.rejectInput(apiErrorToMessage(error));
			}
			this.error = apiErrorToMessage(error);
			if (this.uploading) this.expanded = true;
		} finally {
			this.uploading = false;
			this.submitting = false;
		}
	}
}

export const copilotSession = new CopilotSession();
