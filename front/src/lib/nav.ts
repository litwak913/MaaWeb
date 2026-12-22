import type { Component } from "svelte";
import type { Path } from "sv-router";
import type { Routes } from "sv-router/generated";
import SproutIcon from "@lucide/svelte/icons/sprout";
import SwordIcon from "@lucide/svelte/icons/sword";
import ToolboxIcon from "@lucide/svelte/icons/toolbox";
import SettingsIcon from "@lucide/svelte/icons/settings";
import BugIcon from "@lucide/svelte/icons/bug";
import type { MessageKey } from "$lib/i18n/locales/zh-cn.js";

export interface NavItem {
	/** 路由路径，受 sv-router 生成路由表约束 */
	path: Path<Routes>;
	/** 文案键：概念对齐 WPF 的用上游键（TaskQueue.Farming / Copilot.Title / …） */
	labelKey: MessageKey;
	/** lucide 图标组件，桌面 Tabs 与移动 Drawer 共用 */
	icon: Component;
}

/** 应用级导航单一数据源：桌面 Tabs 与移动 Drawer 共用 */
export const navItems: NavItem[] = [
	{ path: "/", labelKey: "TaskQueue.Farming", icon: SproutIcon },
	{ path: "/copilot", labelKey: "Copilot.Title", icon: SwordIcon },
	{ path: "/tools", labelKey: "Toolbox.Title", icon: ToolboxIcon },
	{ path: "/settings", labelKey: "Settings.Title", icon: SettingsIcon },
	{ path: "/debug", labelKey: "Web.Nav.Debug", icon: BugIcon },
];
