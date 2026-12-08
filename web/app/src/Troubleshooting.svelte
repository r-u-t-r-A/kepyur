<script>
  // Setting the adapter up and what to do when it will not connect: only the help for this computer's system
  // (lib/platform.js), worded for the desktop app (native: kp_desktop) or the web version. In the start card's
  // Troubleshooting section and in the setup sheet (DriverGuide). The desktop app on Windows sets the driver up
  // itself (DriverSetup: app is the app's state); the web version still uses Zadig.
  import DriverSetup from './DriverSetup.svelte';
  let { os, native = false, app = null } = $props();

  const LINUX_SETUP = [
    "sudo tee /etc/udev/rules.d/70-kepyur.rules >/dev/null <<'EOF'",
    'SUBSYSTEM=="usb", ATTR{idVendor}=="2357", ATTR{idProduct}=="0115|012d|0138", TAG+="uaccess"',
    'SUBSYSTEM=="usb", ATTR{idVendor}=="0bda", ATTR{idProduct}=="b812", TAG+="uaccess"',
    'EOF',
    'echo "blacklist rtw88_8822bu" | sudo tee /etc/modprobe.d/kepyur-rtw88.conf',
    'sudo modprobe -r rtw88_8822bu',
    'sudo udevadm control --reload && sudo udevadm trigger',
  ].join('\n');
  let copied = $state(false);
  async function copy() {
    try {
      await navigator.clipboard.writeText(LINUX_SETUP);
      copied = true;
      setTimeout(() => (copied = false), 1500);
    } catch {}
  }
</script>

<div class="ts">
  {#if os === 'windows' && native && app}
    <DriverSetup {app} />
    <h3>"Could not open the adapter"</h3>
    <p>Another program has it: close other Kepyur windows and Kepyur browser tabs, then replug.</p>
  {:else if os === 'windows'}
    <h3>Set up the driver (once)</h3>
    <p>{native ? 'Kepyur' : 'A browser'} can only use the adapter with Microsoft's generic <b>WinUSB</b> driver.
    Windows gives it its Wi-Fi driver, so swap it once with <b>Zadig</b>:</p>
    <ol>
      <li>Plug in the adapter and download <a href="https://zadig.akeo.ie/" target="_blank" rel="noopener">Zadig</a>.</li>
      <li>Run it and turn on <b>Options → List All Devices</b>.</li>
      <li>Pick the adapter (it shows as <b>802.11ac NIC</b>). Check the USB ID reads <b>2357 0115</b> (T4U v3),
      <b>2357 012D</b> (T3U), <b>2357 0138</b> (T3U Plus) or <b>0BDA B812</b> (Cudy WU1400 and other RTL8812BU
      adapters). Another ID is another device: pick
      again.</li>
      <li>Choose <b>WinUSB</b> and click <b>Replace Driver</b>, wait for "successfully", then replug the adapter.</li>
    </ol>
    <h3>It worked once, now it is not found</h3>
    <p>Windows put its Wi-Fi driver back (the adapter is under <b>Network adapters</b> in Device Manager again):</p>
    <ul>
      <li>Stop Windows fetching drivers: <b>Win + R</b> → <code>sysdm.cpl</code> → Hardware → <b>Device Installation
      Settings</b> → No (this is for every device on the computer). The Kepyur desktop app does better: its <b>Set up
      driver</b> installs a WinUSB driver for the adapter's USB ID only, which Windows ranks above its Wi-Fi
      driver.</li>
      <li>Run Zadig again. Use the <b>same USB port</b> every time: Windows may treat another port as a new device
      with the Wi-Fi driver.</li>
    </ul>
    <h3>"Could not open the adapter"</h3>
    <p>Another program has it: close other Kepyur windows{native ? ' and Kepyur browser tabs' : ', tabs and the desktop app'},
    then replug.</p>
    {#if !native}<p>Use Chrome or Edge: other browsers have no WebUSB.</p>{/if}
    <p class="small dim">To use it as a Wi-Fi adapter again: Device Manager → the adapter → Uninstall device, with
    "Attempt to remove the driver", then replug.</p>
  {:else if os === 'linux'}
    <h3>Set up the adapter (once)</h3>
    <p>Keep the kernel's Wi-Fi driver (<code>rtw88_8822bu</code>) off the adapter and let your user open it without
    root. In a terminal:</p>
    <div class="cmdbar"><span>Terminal</span><button class="copy" onclick={copy}>{copied ? 'Copied' : 'Copy'}</button></div>
    <pre>{LINUX_SETUP}</pre>
    <p class="small dim">Then replug the adapter. The blacklist also stops other RTL8822BU adapters from working as
    Wi-Fi on this computer; delete <code>/etc/modprobe.d/kepyur-rtw88.conf</code> to undo it.</p>
    <h3>Check it</h3>
    <p><code>lsusb -t</code> should show the adapter at <b>5000M</b> with <code>Driver=[none]</code> or
    <code>usbfs</code>. <code>Driver=rtw88_8822bu</code> means the Wi-Fi driver still has it: run
    <code>sudo modprobe -r rtw88_8822bu</code> and replug.</p>
    <h3>"Could not open the adapter"</h3>
    <ul>
      <li>Without the udev rule only root may open it: add the rule above and replug.</li>
      <li>Another program has it: <code>fuser -v /dev/bus/usb/*/*</code> shows which. Close other Kepyur
      windows{native ? ', Kepyur browser tabs' : ', tabs, the desktop app'} and <code>kp_live</code>.</li>
    </ul>
    {#if !native}
      <h3>The picture stutters, "USB link unstable"</h3>
      <p>The browser cannot keep up with the adapter's USB transfers on this computer. The Kepyur desktop app
      (<code>kp_desktop</code>) runs the receiver natively and does not have this problem.</p>
    {/if}
  {:else if os === 'mac'}
    <h3>macOS</h3>
    <p>Nothing to set up: plug the adapter in and click Connect.</p>
  {/if}
  <h3>Any computer</h3>
  <ul>
    <li>Plug the adapter straight into a <b>USB 3</b> port (usually blue or marked SS), without a hub or a long
    extension. On USB 2 there is no video.</li>
    <li>Only the TP-Link Archer T4U v3, T3U and T3U Plus, the Cudy WU1400 (and other RTL8812BU adapters) work; RTL8812AU, CU and EU
    adapters cannot.</li>
    {#if native}
      <li>Still stuck: start Kepyur with <code>--debug</code> (from a terminal: its log is there too) and use
      <b>Copy report</b>.</li>
    {:else}
      <li>Still stuck: open this page with <code>?debug</code> at the end of its address and use <b>Copy report</b>.</li>
    {/if}
  </ul>
</div>

<style>
  .ts { font: 400 14px/1.45 var(--sans); color: var(--text2); text-align: left; }
  .ts :global(b) { color: var(--text); font-weight: 600; }
  .ts :global(a) { color: var(--accent); }
  h3 { font: 600 15px var(--sans); color: var(--text); margin: 18px 0 6px; }
  h3:first-child { margin-top: 4px; }
  p { margin: 6px 0; }
  ol, ul { margin: 6px 0; padding-left: 22px; }
  li { margin: 4px 0; }
  code { font: 400 12.5px var(--mono); color: var(--text); background: var(--raised); padding: 1px 5px; border-radius: 4px; overflow-wrap: anywhere; }
  .cmdbar { display: flex; align-items: center; justify-content: space-between; margin: 8px 0 0; padding: 4px 6px 4px 12px;
    background: var(--raised); border-radius: 8px 8px 0 0; border-bottom: 1px solid var(--line); font: 500 12px var(--sans); color: var(--text3); }
  pre { margin: 0 0 6px; padding: 10px 12px; background: var(--raised); border-radius: 0 0 8px 8px; overflow-x: auto;
    font: 400 11.5px/1.5 var(--mono); color: var(--text); white-space: pre; }
  .copy { font: 500 12px var(--sans); color: var(--text); background: var(--surface);
    border: 1px solid var(--button-line); border-radius: 6px; padding: 3px 10px; cursor: pointer; }
  .small { font-size: 13px; }
  .dim { color: var(--text3); }
</style>
