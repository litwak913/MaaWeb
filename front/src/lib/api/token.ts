const STORAGE_KEY = 'maaweb.token';

/**
 * 启动时捕获 URL 里的 `?token=`（远程访问 / desktop 壳的唯一凭据通道——浏览器
 * 导航带不了 Authorization 头），存入 localStorage 供刷新与 WS 重连使用，并抹除
 * 地址栏防止复制链接/历史记录泄漏。
 */
export function captureTokenFromUrl(): void {
	const params = new URLSearchParams(window.location.search);
	const token = params.get('token');
	if (token) {
		localStorage.setItem(STORAGE_KEY, token);
	}
	if (params.has('token')) {
		params.delete('token');
		const url = new URL(window.location.href);
		url.search = params.toString();
		window.history.replaceState(window.history.state, '', url);
	}
}

/** 当前凭据；回环场景恒为空 */
export function getToken(): string {
	return localStorage.getItem(STORAGE_KEY) ?? '';
}

/** 门页提交 / 清除凭据；空串即移除存储 */
export function setToken(token: string): void {
	if (token) {
		localStorage.setItem(STORAGE_KEY, token);
	} else {
		localStorage.removeItem(STORAGE_KEY);
	}
}
