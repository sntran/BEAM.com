// The browser check of a static site of beam.com (DIR/page) in Safari of
// macOS or of the iOS simulator, with no WebDriver:
//
//   node tests/page/safari.mjs DIR/page --browser macos|ios|none [--udid UDID]
//        [--base /repo/] [--phoenix-demo | --shell] [--shot FILE.png]
//
// It serves DIR/page at --base as tests/page/check.mjs does (GitHub Pages:
// 404.html, ranges), and puts a probe script into the index.html of the
// site. Then it opens the site in Safari (open -a Safari, or xcrun simctl
// openurl). The probe checks the page in the browser and sends each step
// to the server (POST /__report):
// - the browser: the user agent, JSPI (WebAssembly.Suspending),
//   SharedWorker and the service worker;
// - the VM starts, and the frame shows the app at BASE/app/;
// - with --phoenix-demo: the LiveView connects, a click changes the
//   counter, the link to the login page stays under BASE/app/, and the
//   login form (a POST through the service worker) gives "Invalid email or
//   password";
// - with --shell (the Erlang shell of examples/worker): the shell connects
//   to the VM (a WebSocket of the page), and an expression gives its
//   result.
// The errors and the console lines of the page and of the frame come with
// a failure. TIMEOUT (ms, default 300000) bounds the whole check. With
// --browser none, it only prints the URL: open it in any browser.
import { createServer } from 'node:http';
import { readFile, stat } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import path from 'node:path';

const args = process.argv.slice(2);
const flag = (name) => args.includes(name);
const option = (name, value) => (args.includes(name) ? args[args.indexOf(name) + 1] : value);
const valued = ['--base', '--browser', '--udid', '--shot'];
const dir = args.find((a, i) => !a.startsWith('--') && !valued.includes(args[i - 1]));
const browser = option('--browser', 'macos');
if (!dir || !['macos', 'ios', 'none'].includes(browser)) {
  console.error('usage: node tests/page/safari.mjs DIR/page --browser macos|ios|none [--udid UDID] [--base /repo/] [--phoenix-demo] [--shot FILE.png]');
  process.exit(2);
}
const base = `/${option('--base', '/').replace(/^\/+|\/+$/g, '')}/`.replace(/^\/\/$/, '/');
const timeout = Number(process.env.TIMEOUT ?? 300000);
const step = (text) => console.log(`safari: ${text}`);

const types = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.json': 'application/json', '.wasm': 'application/wasm', '.css': 'text/css',
  '.svg': 'image/svg+xml', '.ico': 'image/x-icon', '.txt': 'text/plain', '.png': 'image/png',
  '.com': 'application/x-msdownload',
};

// The probe in the page of the site. It never throws into the page.
const probe = `(() => {
  const PHOENIX = ${flag('--phoenix-demo')};
  const SHELL = ${flag('--shell')};
  const BASE = ${JSON.stringify(base)};
  const t0 = performance.now();
  const log = [];
  const ms = () => Math.round(performance.now() - t0);
  const send = (body) => fetch('/__report', { method: 'POST', keepalive: true,
    headers: { 'content-type': 'application/json' }, body: JSON.stringify(body) }).catch(() => {});
  const step = (text) => send({ step: text, ms: ms() });
  const done = (ok, text) => send({ done: true, ok, text, ms: ms(), log: log.slice(-60) });
  const hook = (w, where) => {
    try {
      for (const level of ['log', 'warn', 'error']) {
        const real = w.console[level].bind(w.console);
        w.console[level] = (...a) => { log.push(where + ' ' + level + ': ' + a.map(String).join(' ').slice(0, 400)); real(...a); };
      }
      w.addEventListener('error', (e) => log.push(where + ' error: ' + (e.message || e.type) + (e.filename ? ' at ' + e.filename + ':' + e.lineno : '')));
      w.addEventListener('unhandledrejection', (e) => log.push(where + ' unhandled rejection: ' + (e.reason && (e.reason.stack || e.reason.message) || e.reason)));
    } catch (e) { log.push('no hook of ' + where + ': ' + e.message); }
  };
  hook(window, 'page');
  const sleep = (t) => new Promise((r) => setTimeout(r, t));
  const until = async (what, test, limit = 60000) => {
    const end = performance.now() + limit;
    for (;;) {
      let v;
      try { v = test(); } catch (e) { v = null; }
      if (v) return v;
      if (performance.now() > end) throw new Error('no ' + what + ' after ' + limit + ' ms');
      await sleep(100);
    }
  };
  const frame = () => document.querySelector('iframe');
  const d = () => (frame() && frame().contentDocument) || null;
  const text = (s) => s && s.textContent.trim().slice(0, 200);
  send({ info: {
    ua: navigator.userAgent,
    jspi: typeof WebAssembly.Suspending === 'function',
    promising: typeof WebAssembly.promising === 'function',
    sharedWorker: typeof SharedWorker === 'function',
    serviceWorker: 'serviceWorker' in navigator,
    isolated: self.crossOriginIsolated, cores: navigator.hardwareConcurrency,
  } });
  (async () => {
    try {
      await until('end of the start', () => document.body.classList.contains('running')
        || document.getElementById('status')?.classList.contains('err'), 240000);
      const status = document.getElementById('status');
      if (status.classList.contains('err')) return done(false, 'the page says: ' + status.textContent);
      const f = frame();
      const app = location.origin + BASE + 'app/';
      step('the VM started (' + document.body.dataset.vm + (document.body.dataset.restored === 'true' ? ', from the snapshot' : '') + '), and the frame is at ' + f.contentWindow.location.href);
      if (f.contentWindow.location.href !== app) return done(false, 'the frame is not at ' + app);
      hook(f.contentWindow, 'frame');
      await until('text in the frame', () => d().body && d().body.textContent.trim());
      step('the frame shows: ' + d().body.textContent.trim().replace(/\\s+/g, ' ').slice(0, 160));
      if (SHELL) {
        await until('a connected shell', () => !d().getElementById('run').disabled
          && d().getElementById('facts').textContent.trim() !== 'Connecting…');
        step('the shell is connected: ' + d().getElementById('facts').textContent.trim().slice(0, 120));
        const input = d().getElementById('input');
        input.value = '{erlang:system_info(system_architecture), lists:sum(lists:seq(1, 100))}.';
        d().getElementById('run').click();
        const out = await until('the result of the expression', () => {
          const t = d().getElementById('log').textContent;
          return t.includes('5050') && t.includes('wasm32') && t;
        }, 30000);
        step('the expression gives: ' + out.trim().split(String.fromCharCode(10)).slice(-2).join(' ').slice(0, 160));
        return done(true, 'the shell runs Erlang code');
      }
      if (!PHOENIX) return done(true, 'the app shows');
      await until('#click', () => d().getElementById('click'));
      await until('a connected LiveView', () => d().querySelector('[data-phx-main].phx-connected'));
      step('the home page shows, and its LiveView is connected');
      const clicks = () => Number(d().getElementById('clicks').textContent);
      const before = clicks();
      d().getElementById('click').click();
      await until('the counter ' + (before + 1), () => clicks() === before + 1, 30000);
      step('a LiveView event changes the page: the counter goes from ' + before + ' to ' + (before + 1));
      const link = await until('the link to the login page', () => d().querySelector('a[href$="/users/log-in"]'));
      if (link.getAttribute('href') !== BASE + 'app/users/log-in') return done(false, 'the link to the login page is ' + link.getAttribute('href'));
      link.click();
      await until('the login page', () => f.contentWindow.location.href === app + 'users/log-in' && d().getElementById('login_form_password'), 30000);
      await until('a connected LiveView', () => d().querySelector('[data-phx-main].phx-connected'), 30000);
      step('the link to the login page stays under ' + BASE + 'app/, and its LiveView is connected');
      // As check.mjs: three animation frames after the mount, so the focus
      // of the first form does not take the text of the second one.
      await new Promise((r) => f.contentWindow.requestAnimationFrame(() => f.contentWindow.requestAnimationFrame(() => f.contentWindow.requestAnimationFrame(r))));
      const form = d().getElementById('login_form_password');
      const set = (input, value) => {
        input.focus();
        const setter = Object.getOwnPropertyDescriptor(f.contentWindow.HTMLInputElement.prototype, 'value').set;
        setter.call(input, value);
        input.dispatchEvent(new f.contentWindow.Event('input', { bubbles: true }));
        input.dispatchEvent(new f.contentWindow.Event('change', { bubbles: true }));
      };
      set(form.querySelector('input[type=email]'), 'nobody@example.com');
      set(form.querySelector('input[type=password]'), 'not the password');
      form.querySelector('button').click();
      await until('"Invalid email or password"', () => d().body.textContent.includes('Invalid email or password'), 30000);
      step('the login form (a POST through the service worker) gives "Invalid email or password"');
      done(true, 'all the checks of the Phoenix demo pass');
    } catch (e) {
      const s = document.getElementById('status');
      log.push('status: ' + (s && s.className) + ' ' + text(s));
      try { log.push('frame: ' + frame().contentWindow.location.href + ' ' + (d().body.textContent || '').trim().replace(/\\s+/g, ' ').slice(0, 300)); } catch (x) {}
      done(false, e.message);
    }
  })();
})();
`;

// GitHub Pages, as in tests/page/check.mjs.
const server = createServer(async (req, res) => {
  const url = new URL(req.url, 'http://localhost');
  if (url.pathname === '/__probe.js') {
    res.writeHead(200, { 'content-type': 'text/javascript', 'cache-control': 'no-store' });
    return res.end(probe);
  }
  if (url.pathname === '/__report' && req.method === 'POST') {
    let body = '';
    for await (const chunk of req) body += chunk;
    res.writeHead(204);
    res.end();
    return report(JSON.parse(body));
  }
  const file = url.pathname.startsWith(base) && path.join(dir, decodeURIComponent(url.pathname.slice(base.length)));
  try {
    if (!file || !path.resolve(file).startsWith(path.resolve(dir))) throw new Error('outside');
    const s = await stat(file);
    if (s.isDirectory()) {
      if (!url.pathname.endsWith('/')) {
        res.writeHead(301, { location: `${url.pathname}/` });
        return res.end();
      }
      return send(res, path.join(file, 'index.html'), 200, req, url.pathname === base);
    }
    return send(res, file, 200, req);
  } catch {
    if (file && existsSync(path.join(dir, '404.html'))) return send(res, path.join(dir, '404.html'), 404);
    res.writeHead(404, { 'content-type': 'text/html' });
    res.end('<h1>404</h1>');
  }
});

async function send(res, file, status = 200, req = null, withProbe = false) {
  let data = await readFile(file);
  if (withProbe) data = Buffer.from(data.toString('utf8').replace('</body>', '<script src="/__probe.js"></script></body>'));
  const headers = { 'content-type': types[path.extname(file)] ?? 'application/octet-stream',
                    'cache-control': 'max-age=600', 'accept-ranges': 'bytes' };
  const range = /^bytes=(\d+)-(\d+)$/.exec(req?.headers.range ?? '');
  if (range && status === 200) {
    const from = Number(range[1]), to = Math.min(Number(range[2]), data.length - 1);
    headers['content-range'] = `bytes ${from}-${to}/${data.length}`;
    data = data.subarray(from, to + 1);
    status = 206;
  }
  headers['content-length'] = data.length;
  res.writeHead(status, headers);
  res.end(req?.method === 'HEAD' ? undefined : data);
}

function shot() {
  const file = option('--shot', null);
  if (!file) return;
  if (browser === 'none') return;
  try {
    const shotFile = path.resolve(file);
    if (browser === 'ios') execFileSync('xcrun', ['simctl', 'io', option('--udid', 'booted'), 'screenshot', '--type=png', shotFile], { stdio: 'pipe' });
    else execFileSync('screencapture', ['-x', shotFile], { stdio: 'pipe' });
    step(`screenshot: ${file}`);
  } catch (e) {
    step(`no screenshot (${e.message.split('\n')[0]}: ${String(e.stderr ?? '').trim().slice(0, 300)})`);
  }
}

let finished = false;
function finish(ok, text, log = []) {
  if (finished) return;
  finished = true;
  if (ok) step(`ok: ${text}`);
  else {
    console.error(`safari: FAIL ${text}`);
    for (const line of log) console.error(`  ${line}`);
  }
  shot();
  server.close();
  process.exit(ok ? 0 : 1);
}

function report(r) {
  if (r.info) step(`browser: ${JSON.stringify(r.info)}`);
  if (r.step) step(`${r.step} (${r.ms} ms)`);
  if (r.done) finish(r.ok, `${r.text} (${r.ms} ms)`, r.log ?? []);
}

server.listen(0, '127.0.0.1', () => {
  const url = `http://127.0.0.1:${server.address().port}${base}`;
  step(`serve ${dir} at ${url}${browser === 'none' ? '' : `, open it in Safari of ${browser === 'ios' ? 'the iOS simulator' : 'macOS'}`}`);
  if (browser === 'ios') execFileSync('xcrun', ['simctl', 'openurl', option('--udid', 'booted'), url], { stdio: 'inherit' });
  else if (browser === 'macos') execFileSync('open', ['-a', 'Safari', url], { stdio: 'inherit' });
  setTimeout(() => finish(false, `no end of the check after ${timeout} ms (no report from the page)`), timeout).unref();
});
