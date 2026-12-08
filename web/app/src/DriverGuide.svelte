<script>
  // The adapter's setup and troubleshooting as a full sheet (from an error card): this system's only (Troubleshooting)
  import Sheet from './widgets/Sheet.svelte';
  import Troubleshooting from './Troubleshooting.svelte';
  let { onback, os = 'other', native = false, app = null } = $props();
</script>

<Sheet title="Set up the adapter" {onback}>
  <div class="guide"><Troubleshooting {os} {native} {app} /></div>
</Sheet>

<style>
  .guide { overflow-y: auto; padding: 12px 24px 24px; max-width: 760px; }
</style>
