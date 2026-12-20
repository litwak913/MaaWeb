<script lang="ts">
  import './app.css';
  import { Button } from "$lib/components/ui/button/index.js";
  import { Router } from 'sv-router';
  import 'sv-router/generated';
</script>
<main>
    <h1>MaaWeb</h1>
    <p>应用壳（路由、布局、WS 客户端）将在 M1 落地。</p>
    <a href="/">Home</a>
    <a href="/copilot">Copilot</a>
    <Button>Click me</Button>
</main>
<Router />