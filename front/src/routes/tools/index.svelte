<script lang="ts">
	// /tools 直达 → 牛牛监控（当前唯一可用工具，对齐默认落点）
	import { navigate } from 'sv-router/generated';

	$effect(() => {
		void navigate('/tools/peep', { replace: true });
	});
</script>
