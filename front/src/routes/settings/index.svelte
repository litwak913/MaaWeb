<script lang="ts">
	// /settings 直达 → 连接分区（子路由结构的默认落点）
	import { navigate } from 'sv-router/generated';

	$effect(() => {
		void navigate('/settings/connection');
	});
</script>
