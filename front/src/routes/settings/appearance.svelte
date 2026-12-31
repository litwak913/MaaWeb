<script lang="ts">
	import { mode, toggleMode } from 'mode-watcher';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Switch } from '$lib/components/ui/switch/index.js';
	import SunIcon from '@lucide/svelte/icons/sun';
	import MoonIcon from '@lucide/svelte/icons/moon';
	import { LOCALES, getLocale, setLocale, t, type Locale } from '$lib/i18n/index.svelte.js';

	// 主题由 mode-watcher 持久化，语言偏好也只保存在本浏览器。
	// bits-ui 的 Select.Value 只从 items 或已挂载的 Item 解析 label；下拉内容未打开时 Item 未挂载，
	// 因此必须把完整选项表传给 items，否则初始值会直接显示为 value。
	const localeItems = LOCALES.map((locale) => ({ value: locale.value, label: locale.label }));
</script>

<Card.Root>
	<Card.Header>
		<Card.Title>{t('Settings.Theme')}</Card.Title>
		<Card.Description>{t('Web.Settings.Appearance.Description')}</Card.Description>
	</Card.Header>
	<Card.Content>
		<Field.FieldGroup>
			<Field.Field>
				<div class="flex items-center justify-between gap-4">
					<Field.FieldLabel for="dark-mode">{t('Settings.Theme.Dark')}</Field.FieldLabel>
					<div class="flex items-center gap-2">
						{#if mode.current === 'dark'}
							<MoonIcon class="size-4 text-muted-foreground" />
						{:else}
							<SunIcon class="size-4 text-muted-foreground" />
						{/if}
						<Switch
							id="dark-mode"
							checked={mode.current === 'dark'}
							onCheckedChange={() => toggleMode()}
						/>
					</div>
				</div>
				<Field.FieldDescription>
					{t('Web.Settings.Theme.DarkModeDescription')}
				</Field.FieldDescription>
			</Field.Field>

			<Field.Field>
				<Field.FieldLabel for="language">{t('Settings.Language.Title')}</Field.FieldLabel>
				<Select.Root
					type="single"
					value={getLocale()}
					items={localeItems}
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
					{t('Web.Settings.Language.Description')}
				</Field.FieldDescription>
			</Field.Field>
		</Field.FieldGroup>
	</Card.Content>
</Card.Root>
