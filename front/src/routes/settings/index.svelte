<script lang="ts">
	// /settings 直达 → 连接分区（Q11：子路由结构的默认落点）
	import { navigate } from "sv-router/generated";

	$effect(() => {
		navigate("/settings/connection");
	});
</script>
