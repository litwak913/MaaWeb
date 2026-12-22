<script lang="ts">
	import * as Card from "$lib/components/ui/card/index.js";
</script>

<Card.Root>
	<Card.Header>
		<Card.Title>高级</Card.Title>
		<Card.Description>尚未落地的配置能力。</Card.Description>
	</Card.Header>
	<Card.Content>
		<p class="text-muted-foreground text-sm">
			配置文件读写（监听地址、token 等整份 maaweb.json 编辑）将于 M3 落地。当前可通过
			<code class="bg-muted rounded px-1 py-0.5 font-mono text-xs">GET/PUT /api/config</code>
			直接操作。
		</p>
	</Card.Content>
</Card.Root>
