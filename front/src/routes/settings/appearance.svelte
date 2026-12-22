<script lang="ts">
	import { mode, toggleMode } from "mode-watcher";
	import * as Card from "$lib/components/ui/card/index.js";
	import * as Field from "$lib/components/ui/field/index.js";
	import { Switch } from "$lib/components/ui/switch/index.js";
	import SunIcon from "@lucide/svelte/icons/sun";
	import MoonIcon from "@lucide/svelte/icons/moon";

	// 外观分区（Q5 裁决）：本轮只有亮暗切换；mode-watcher 自带 localStorage 持久化，
	// 不动 config 的 gui 块（M3 与配置读写一起做）。
</script>

<Card.Root>
	<Card.Header>
		<Card.Title>外观</Card.Title>
		<Card.Description>亮暗主题切换，偏好保存在本浏览器。</Card.Description>
	</Card.Header>
	<Card.Content>
		<Field.FieldGroup>
			<Field.Field>
				<div class="flex items-center justify-between gap-4">
					<Field.FieldLabel for="dark-mode">深色模式</Field.FieldLabel>
					<div class="flex items-center gap-2">
						{#if mode.current === "dark"}
							<MoonIcon class="text-muted-foreground size-4" />
						{:else}
							<SunIcon class="text-muted-foreground size-4" />
						{/if}
						<Switch
							id="dark-mode"
							checked={mode.current === "dark"}
							onCheckedChange={() => toggleMode()}
						/>
					</div>
				</div>
				<Field.FieldDescription>关闭时跟随浅色主题；切换立即生效。</Field.FieldDescription>
			</Field.Field>
		</Field.FieldGroup>
	</Card.Content>
</Card.Root>
