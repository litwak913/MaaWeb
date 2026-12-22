<script lang="ts">
	import { mode, toggleMode } from "mode-watcher";
	import * as Card from "$lib/components/ui/card/index.js";
	import * as Field from "$lib/components/ui/field/index.js";
	import * as Select from "$lib/components/ui/select/index.js";
	import { Switch } from "$lib/components/ui/switch/index.js";
	import SunIcon from "@lucide/svelte/icons/sun";
	import MoonIcon from "@lucide/svelte/icons/moon";
	import {
		LOCALES,
		getLocale,
		setLocale,
		t,
		type Locale,
	} from "$lib/i18n/index.svelte.js";

	// 外观分区（Q5 裁决）：亮暗切换走 mode-watcher（自带 localStorage 持久化，
	// 不动 config 的 gui 块，M3 与配置读写一起做）；语言偏好同样存本浏览器。
</script>

<Card.Root>
	<Card.Header>
		<Card.Title>{t("Settings.Theme")}</Card.Title>
		<Card.Description>{t("Web.Settings.Appearance.Description")}</Card.Description>
	</Card.Header>
	<Card.Content>
		<Field.FieldGroup>
			<Field.Field>
				<div class="flex items-center justify-between gap-4">
					<Field.FieldLabel for="dark-mode">{t("Settings.Theme.Dark")}</Field.FieldLabel>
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
				<Field.FieldDescription>
					{t("Web.Settings.Theme.DarkModeDescription")}
				</Field.FieldDescription>
			</Field.Field>

			<Field.Field>
				<Field.FieldLabel for="language">{t("Settings.Language.Title")}</Field.FieldLabel>
				<Select.Root
					type="single"
					value={getLocale()}
					onValueChange={(value) => {
						if (value) setLocale(value as Locale);
					}}
				>
					<Select.Trigger id="language" class="w-full sm:w-56">
						<Select.Value />
					</Select.Trigger>
					<Select.Content>
						{#each LOCALES as locale (locale.value)}
							<Select.Item value={locale.value} label={locale.label} />
						{/each}
					</Select.Content>
				</Select.Root>
				<Field.FieldDescription>
					{t("Web.Settings.Language.Description")}
				</Field.FieldDescription>
			</Field.Field>
		</Field.FieldGroup>
	</Card.Content>
</Card.Root>
