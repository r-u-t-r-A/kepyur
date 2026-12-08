<script>
  // Windows, desktop app: the adapter's driver, set up from here (Kepyur-driver.exe, native/tools/kp_driver.cpp)
  // instead of with Zadig. Each adapter's driver comes with the adapter list (lib/nativeusb.js, lib/driver.js).
  import Button from './widgets/Button.svelte';
  import { needingDriver, driverWords, adapterName } from './lib/driver.js';
  let { app } = $props();
  const need = $derived(needingDriver(app.adapters));
  const busy = $derived(!!app.driverBusy);
  const res = $derived(app.driverResult);
</script>

<h3>The adapter's driver</h3>
<p>Kepyur needs Microsoft's own <b>WinUSB</b> driver on the adapter instead of Windows' Wi-Fi driver. <b>Set up
driver</b> installs it (Windows asks for permission once) as a driver for exactly the adapter's USB ID, one that
Windows ranks above its Wi-Fi driver. So Windows keeps it after a replug, a restart or Windows Update, and puts it
on by itself on another USB port. Every other device, your other Wi-Fi included, is left alone.</p>
{#if app.adapters.length}
  <ul class="list">
    {#each app.adapters as d (d.id)}
      <li><b>{adapterName(d)}</b><span class:ok={d.driver === 'winusb' && d.package !== false} class:warn={d.driver && (d.driver !== 'winusb' || d.package === false)}>{driverWords(d.driver, d.package) || 'Plugged in'}</span></li>
    {/each}
  </ul>
{:else}
  <p class="dim">No adapter is plugged in.</p>
{/if}
<div class="row">
  <Button label={busy && app.driverBusy !== 'undo' ? 'Setting up…' : 'Set up driver'} icon="usb" primary={need.length > 0} small
    disabled={busy || !app.adapters.some((d) => d.driver && (d.driver !== 'winusb' || d.package === false))}
    onclick={() => app.driver(app.driverAction())} />
  <Button label={app.driverBusy === 'undo' ? 'Undoing…' : 'Undo: use as Wi-Fi again'} small disabled={busy}
    onclick={() => app.driver('undo')} />
</div>
{#if res}
  <p class:fail={!res.ok}>{res.ok ? '' : 'Failed: '}{res.msg}</p>
  {#if res.log}<p class="small dim">Log: <code>{res.log}</code></p>{/if}
  {#if res.setupapi}
    <details><summary class="small">What Windows logged</summary><pre>{res.setupapi}</pre></details>
  {/if}
{/if}
<p class="small dim">Like Zadig, Kepyur signs that driver with a certificate it makes on this PC (its private key is
deleted right after, so nothing else can be signed with it). <b>Undo</b> removes the driver and the certificate and
gives the adapter back to Windows' Wi-Fi driver.</p>

<style>
  .list { list-style: none; padding: 0; margin: 8px 0; }
  .list li { display: flex; flex-wrap: wrap; justify-content: space-between; gap: 4px 12px; padding: 6px 0; border-bottom: 1px solid var(--line); }
  .ok { color: var(--accent); }
  .warn { color: var(--caution); }
  .fail { color: var(--critical); }
  .row { display: flex; flex-wrap: wrap; gap: 8px; margin: 10px 0; }
  pre { max-height: 220px; overflow: auto; font: 400 11px/1.4 var(--mono); background: var(--raised); padding: 8px; border-radius: 8px; white-space: pre-wrap; }
  .small { font-size: 13px; }
  .dim { color: var(--text3); }
</style>
