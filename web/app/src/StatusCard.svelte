<script>
  // StatusCard.kt: start-up and errors. A 64 px disc (an outline, or a turning arc while working), title, words,
  // detail, buttons. What each state says: MainActivity.setState, with laptop wording.
  import Icon from './widgets/Icon.svelte';
  import Button from './widgets/Button.svelte';
  import { AppState, Tone } from './lib/signal.js';
  import { toneVar } from './lib/tone.js';
  import Troubleshooting from './Troubleshooting.svelte';
  // os, native: which help the Troubleshooting section shows (lib/platform.js; the desktop app or the web version)
  let { app, mode = 'run', onguide, os = 'other', native = false } = $props();
  // the first visit's set-up should take seconds; past 20 s the browser will not do it (a private window, blocked storage)
  let slow = $state(false);
  if (mode === 'prepare') setTimeout(() => (slow = true), 20000);
  let copied = $state(false);

  async function copy() {
    try {
      await navigator.clipboard.writeText(app.details());
      copied = true;
      setTimeout(() => (copied = false), 1500);
    } catch {}
  }
  const tryAgain = { label: 'Try again', icon: 'refresh', primary: true, onclick: () => app.retry() };

  const card = $derived.by(() => {
    if (mode === 'no-usb') return { icon: 'warning', tone: Tone.CAUTION, title: 'Use Chrome or Edge',
      body: 'kepyur needs Chrome or Edge on a computer: this browser cannot reach USB devices (WebUSB).', buttons: [] };
    if (mode === 'unsupported' || (mode === 'prepare' && slow)) return { icon: 'warning', tone: Tone.CAUTION, title: 'kepyur could not set itself up',
      body: 'This browser would not let kepyur install its offline copy, which the receiver needs. Use a normal (not private) Chrome or Edge window with site data allowed, then reload.',
      buttons: [{ label: 'Reload', icon: 'refresh', primary: true, onclick: () => location.reload() }] };
    if (mode === 'prepare') return { icon: 'pulse', tone: Tone.ACCENT, ring: true, title: 'Getting kepyur ready…',
      body: 'The first visit saves kepyur on this computer, so it also works offline. This takes a few seconds.', buttons: [] };
    switch (app.state) {
      case AppState.SWITCHING: return { icon: 'usb', tone: Tone.ACCENT, ring: true, title: 'Switching the adapter to USB 3…',
        body: 'The adapter disconnects and reconnects once. Leave it plugged in.', buttons: [] };
      case AppState.OPENING: return { icon: 'pulse', tone: Tone.ACCENT, ring: true, title: 'Starting the radio…',
        body: 'Setting the adapter up as a 5.8 GHz video receiver.', buttons: [] };
      case AppState.USB2: return { icon: 'warning', tone: Tone.CAUTION, title: 'The adapter is running at USB 2',
        body: 'Video needs USB 3. Plug the adapter into a USB 3 port (usually blue), not a hub or a USB 2 port, and replug it.',
        buttons: [tryAgain] };
      case AppState.NEEDS_DRIVER: {
        const need = app.adapters.filter((d) => d.driver && d.driver !== 'winusb').map((d) => d.driver);
        return { icon: 'usb', tone: Tone.CAUTION, title: "Set up the adapter's driver",
          body: need.includes('blocked')
            ? "Windows is kept from installing any driver for this adapter (by an earlier Kepyur version's block, or a policy on this PC). Set up driver removes Kepyur's block and installs WinUSB."
            : need.includes('error')
              ? 'The adapter has WinUSB, but Windows reports a problem with it (it wanted to swap in another driver). Set up driver installs it again, so Windows keeps it.'
              : app.driverLast === 'undo'
                ? 'The adapter is a Wi-Fi adapter again. To watch video with it, set up its driver.'
                : "Windows is using the adapter as a Wi-Fi card. Kepyur needs Microsoft's WinUSB driver on it instead: Set up driver installs it so that Windows keeps it. Windows asks for permission once.",
          buttons: [{ label: 'Set up driver', icon: 'usb', primary: true, onclick: () => app.driver(app.driverAction()) },
            { label: 'More', onclick: onguide }] };
      }
      case AppState.DRIVER_BUSY: return { icon: 'usb', tone: Tone.ACCENT, ring: true,
        title: app.driverBusy === 'undo' ? 'Giving the adapter back to Windows…' : 'Setting up the driver…',
        body: "Allow Windows' permission prompt (if it is not in front, it is blinking on the taskbar). This takes up to a minute; the adapter restarts once.",
        buttons: [] };
      case AppState.ERROR: return { icon: 'warning', tone: Tone.CRITICAL, title: app.errorTitle, body: app.errorBody, detail: app.errorDetail,
        buttons: [tryAgain, { label: copied ? 'Copied' : 'Copy details', onclick: copy },
          ...(app.driverHint ? [{ label: 'Setup and troubleshooting', onclick: onguide }] : [])] };
      default: return { icon: 'usb', tone: Tone.TEXT, title: 'Plug in the adapter',
        body: 'Plug your TP-Link Archer T4U v3, T3U, T3U Plus or Cudy WU1400 into a USB 3 port, then click Connect.',
        buttons: [{ label: 'Connect', icon: 'usb', primary: true, onclick: () => app.connect(true) }], help: true };
    }
  });
</script>

<div class="card" role="alert" aria-live="polite">
  <span class="brand">Kepyur</span>
  <div class="col" style:--c={toneVar(card.tone)}>
    <div class="disc" class:ring={card.ring}><Icon name={card.icon} size={28} /></div>
    <h2>{card.title}</h2>
    <p class="body">{card.body}</p>
    {#if card.detail}<p class="detail">{card.detail}</p>{/if}
    {#if card.buttons.length}
      <div class="row">{#each card.buttons as b}<Button {...b} />{/each}</div>
    {/if}
    {#if card.help}
      <details class="trouble">
        <summary>Troubleshooting</summary>
        <div class="help"><Troubleshooting {os} {native} {app} /></div>
      </details>
    {/if}
  </div>
</div>

<style>
  .card { position: fixed; inset: 0; background: var(--card-ground); display: grid; place-items: center; z-index: 30; padding: 16px; }
  .brand { position: absolute; left: 20px; top: 16px; font: 600 14px var(--sans); color: var(--text3); letter-spacing: 0.02em; }
  .col { width: min(540px, 100%); display: flex; flex-direction: column; align-items: center; text-align: center; }
  .disc { width: 64px; height: 64px; border-radius: 50%; display: grid; place-items: center; color: var(--c);
    box-shadow: inset 0 0 0 1.5px var(--c); position: relative; }
  .disc.ring { box-shadow: none; }
  .disc.ring::before { content: ''; position: absolute; inset: 4px; border-radius: 50%; border: 4px solid var(--line);
    border-top-color: var(--c); animation: spin 1.2s linear infinite; }
  @keyframes spin { to { transform: rotate(360deg); } }
  h2 { margin: 16px 0 0; font: 600 22px var(--sans); color: var(--text); }
  .body { margin: 12px 0 0; font: 400 15px/1.2 var(--sans); color: var(--text2); }
  .detail { margin: 12px 0 0; font: 400 12px var(--mono); color: var(--text3); overflow-wrap: anywhere; }
  .row { margin-top: 20px; display: flex; gap: 10px; flex-wrap: wrap; justify-content: center; }
  .trouble { margin-top: 20px; width: min(740px, calc(100vw - 32px)); }  /* wider than the card's column: the commands fit */
  .trouble summary { text-align: center; }
  .trouble summary { cursor: pointer; font: 500 14px var(--sans); color: var(--text2); list-style-position: inside; }
  .trouble summary:hover { color: var(--text); }
  .trouble summary:focus-visible { outline: 2px solid var(--accent); border-radius: 6px; }
  .help { margin-top: 10px; max-height: 48vh; overflow-y: auto; padding: 4px 14px 12px; border: 1px solid var(--line);
    border-radius: 12px; background: var(--surface); }
</style>
