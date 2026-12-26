const char* portalPage = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, viewport-fit=cover">
  <title>Matrix WiFi Setup</title>
  <style>
    *, *::before, *::after { box-sizing: border-box; }
    [hidden] { display: none !important; }

    body {
      margin: 0;
      min-height: 100vh;
      display: flex;
      flex-direction: column;
      align-items: center;
      background: #0f0f1a;
      font-family: 'Segoe UI', system-ui, sans-serif;
      color: #e0d7ff;
      padding: 32px 16px;
    }

    h1 {
      font-size: 1.1rem;
      font-weight: 600;
      letter-spacing: 0.18em;
      text-transform: uppercase;
      margin: 0 0 24px;
      opacity: 0.7;
    }

    .card {
      background: #1a1730;
      border: 1px solid rgba(255,255,255,0.06);
      border-radius: 16px;
      padding: 20px;
      width: 100%;
      max-width: 400px;
    }

    .head {
      display: flex;
      justify-content: space-between;
      align-items: center;
      margin-bottom: 12px;
      font-size: 0.82rem;
      font-weight: 600;
      color: rgba(224,215,255,0.75);
    }

    button, input { font: inherit; color: inherit; }
    button { cursor: pointer; -webkit-tap-highlight-color: transparent; }

    .link-btn {
      border: none;
      background: none;
      padding: 8px 0 8px 12px;
      font-size: 0.82rem;
      color: #b39dff;
    }
    .link-btn:disabled { opacity: 0.4; }

    #list { display: flex; flex-direction: column; gap: 6px; }

    .net {
      display: flex;
      align-items: center;
      gap: 10px;
      width: 100%;
      min-height: 46px;
      padding: 0 14px;
      text-align: left;
      border: 1px solid transparent;
      border-radius: 10px;
      background: #2e2a45;
    }
    .net.selected { background: #3d2f6e; border-color: rgba(124,77,255,0.7); }
    .net .name { flex: 1; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }

    .bars { display: flex; align-items: flex-end; gap: 2px; height: 14px; }
    .bars i { width: 3px; border-radius: 1px; background: rgba(224,215,255,0.2); }
    .bars i.on { background: #c8b8ff; }

    .note { padding: 14px 0; font-size: 0.88rem; color: rgba(224,215,255,0.6); }

    form { margin-top: 20px; display: flex; flex-direction: column; gap: 14px; }
    label { font-size: 0.82rem; color: rgba(224,215,255,0.75); }

    input[type=text], input[type=password] {
      display: block;
      width: 100%;
      height: 46px;
      margin-top: 6px;
      padding: 0 14px;
      font-size: 16px; /* anything smaller makes iOS zoom in */
      border-radius: 10px;
      border: 1px solid rgba(255,255,255,0.12);
      background: #0f0f1a;
      color: #fff;
    }
    input:focus { outline: 2px solid #7c4dff; }

    .show { display: flex; align-items: center; gap: 8px; }
    .show input { width: 18px; height: 18px; margin: 0; accent-color: #7c4dff; }

    .main-btn {
      border: none;
      height: 50px;
      border-radius: 12px;
      background: linear-gradient(160deg, #7c4dff, #512da8);
      color: #fff;
      font-weight: 700;
    }
    .main-btn:disabled { opacity: 0.5; }

    #status { margin: 0; font-size: 0.92rem; line-height: 1.5; }
    #status:not(:empty) { margin-bottom: 16px; }
    #status.err { color: #ff8a80; }
    #status.ok  { color: #69f0ae; }
  </style>
</head>
<body>
  <h1>WiFi Setup</h1>

  <div class="card">
    <p id="status" role="status"></p>

    <div id="setup">
      <div class="head">
        <span>Choose a network</span>
        <button type="button" id="rescan" class="link-btn">Scan again</button>
      </div>
      <div id="list"></div>

      <form id="form" hidden>
        <label id="ssid-field">Network name
          <input type="text" id="ssid" maxlength="32" autocapitalize="off" autocorrect="off" autocomplete="off" spellcheck="false">
        </label>
        <div id="pass-field">
          <label>Password
            <input type="password" id="pass" maxlength="64" autocapitalize="off" autocorrect="off" autocomplete="off" spellcheck="false">
          </label>
        </div>
        <label id="show-field" class="show"><input type="checkbox" id="show"> Show password</label>
        <button type="submit" id="connect" class="main-btn">Connect</button>
      </form>
    </div>
  </div>

  <script>
    const $ = id => document.getElementById(id);
    const sleep = ms => new Promise(r => setTimeout(r, ms));

    // The radio leaves our channel while scanning or joining, so requests can hang or
    // fail at any time. Callers keep retrying.
    async function request(url, options = {}) {
      const abort = new AbortController();
      const timer = setTimeout(() => abort.abort(), 4000);
      try {
        return await fetch(url, { cache: 'no-store', signal: abort.signal, ...options });
      } finally {
        clearTimeout(timer);
      }
    }
    const getJson = async url => (await request(url)).json();

    function setStatus(text, cls = '') {
      $('status').textContent = text;
      $('status').className = cls;
    }

    // ---- Scanning ----

    async function scan() {
      $('rescan').disabled = true;
      $('form').hidden = true;
      showNote('Scanning for networks…');
      let url = '/api/wifi/scan?fresh=1';
      let networks = null;
      const deadline = Date.now() + 40000;
      while (!networks && Date.now() < deadline) {
        try {
          const d = await getJson(url);
          if (d.state === 'done') { networks = d.networks; break; }
          if (d.state === 'scanning') url = '/api/wifi/scan';
        } catch (e) { /* retry */ }
        await sleep(1000);
      }
      if (networks) showNetworks(networks);
      else showNote('The scan didn’t finish. Try “Scan again”.');
      $('rescan').disabled = false;
    }

    function showNote(text) {
      const p = document.createElement('div');
      p.className = 'note';
      p.textContent = text;
      $('list').replaceChildren(p);
    }

    function showNetworks(networks) {
      // Mesh and dual-band networks show up once per radio; keep the strongest.
      const best = new Map();
      for (const n of networks) {
        if (!best.has(n.ssid) || best.get(n.ssid).rssi < n.rssi) best.set(n.ssid, n);
      }
      const rows = [...best.values()].sort((a, b) => b.rssi - a.rssi).map(networkRow);
      rows.push(networkRow(null));
      if (rows.length === 1) showNote('No networks found.');
      else $('list').replaceChildren();
      $('list').append(...rows);
    }

    // SSIDs come from strangers' routers, so only ever insert them as text.
    function networkRow(net) {
      const row = document.createElement('button');
      row.type = 'button';
      row.className = 'net';
      const name = document.createElement('span');
      name.className = 'name';
      name.textContent = net ? net.ssid : 'Other network…';
      row.append(name);
      if (net) {
        if (net.secure) row.append('🔒');
        const bars = document.createElement('span');
        bars.className = 'bars';
        [-85, -75, -65, -55].forEach((min, i) => {
          const bar = document.createElement('i');
          bar.style.height = (5 + i * 3) + 'px';
          if (i === 0 || net.rssi >= min) bar.className = 'on';
          bars.append(bar);
        });
        row.append(bars);
      }
      row.addEventListener('click', () => select(row, net));
      return row;
    }

    function select(row, net) {
      document.querySelectorAll('.net.selected').forEach(r => r.classList.remove('selected'));
      row.classList.add('selected');
      setStatus('');
      const needsPass = !net || net.secure;
      $('ssid').value = net ? net.ssid : '';
      $('ssid-field').hidden = !!net;
      $('pass').value = '';
      $('pass-field').hidden = $('show-field').hidden = !needsPass;
      $('form').hidden = false;
      (net ? (needsPass ? $('pass') : $('connect')) : $('ssid')).focus();
      $('form').scrollIntoView({ block: 'nearest' });
    }

    // ---- Connecting ----

    async function connect(event) {
      event.preventDefault();
      $('connect').disabled = true;
      try {
        const r = await request('/api/wifi/connect', {
          method: 'POST',
          body: new URLSearchParams({ ssid: $('ssid').value, password: $('pass').value })
        });
        if (r.status === 400) {
          setStatus(await r.text(), 'err');
          $('connect').disabled = false;
          return;
        }
      } catch (e) { /* it may have arrived anyway; the status will tell */ }
      await watch();
      $('connect').disabled = false;
    }

    async function watch() {
      $('setup').hidden = true;
      setStatus('Connecting… Your phone may briefly drop off MATRIX-SETUP.');
      const deadline = Date.now() + 45000;
      while (Date.now() < deadline) {
        await sleep(1000);
        let s;
        try { s = await getJson('/api/wifi/status'); } catch (e) { continue; }
        if (s.state === 'connected') {
          setStatus(`Connected! Go back to your normal WiFi and open http://${s.ip}/`, 'ok');
          return;
        }
        if (s.state !== 'connecting') {
          setStatus(s.message || 'The request didn’t arrive. Please try again.', 'err');
          $('setup').hidden = false;
          return;
        }
      }
      setStatus('Lost contact with the matrix. If it connected, its address scrolls across the display. ' +
                'If it still shows MATRIX-SETUP, rejoin that network and try again.', 'err');
      $('setup').hidden = false;
    }

    // Phones often reopen this page after dropping off mid-connect, so pick up where it was.
    async function init() {
      let s = {};
      try { s = await getJson('/api/wifi/status'); } catch (e) { /* just scan */ }
      if (s.state === 'connecting' || s.state === 'connected') {
        await watch();
        if ($('setup').hidden) return;
      } else if (s.state === 'failed') {
        setStatus(s.message, 'err');
      }
      scan();
    }

    $('rescan').addEventListener('click', () => { setStatus(''); scan(); });
    $('form').addEventListener('submit', connect);
    $('show').addEventListener('change', e => { $('pass').type = e.target.checked ? 'text' : 'password'; });
    init();
  </script>
</body>
</html>
)rawliteral";
