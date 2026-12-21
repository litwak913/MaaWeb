import type { Component } from "svelte";
import type { Path } from "sv-router";
import type { Routes } from "sv-router/generated";
import SproutIcon from "@lucide/svelte/icons/sprout";
import SwordIcon from "@lucide/svelte/icons/sword";
import ToolboxIcon from "@lucide/svelte/icons/toolbox";
import SettingsIcon from "@lucide/svelte/icons/settings";
import BugIcon from "@lucide/svelte/icons/bug";

export interface NavItem {
	/** 路由路径，受 sv-router 生成路由表约束 */
	path: Path<Routes>;
	label: string;
	/** lucide 图标组件，桌面 Tabs 与移动 Drawer 共用 */
	icon: Component;
}

/** 应用级导航单一数据源：桌面 Tabs 与移动 Drawer 共用 */
export const navItems: NavItem[] = [
	{ path: "/", label: "长草", icon: SproutIcon },
	{ path: "/copilot", label: "战斗", icon: SwordIcon },
	{ path: "/tools", label: "工具", icon: ToolboxIcon },
	{ path: "/settings", label: "设置", icon: SettingsIcon },
	{ path: "/debug", label: "Debug", icon: BugIcon },
];
