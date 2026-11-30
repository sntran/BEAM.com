// The browser check of the static site of beam.com INPUT -o DIR
// --target wasm32 (DIR/page/):
//
//   node tests/page/check.mjs DIR/page [--base /repo/] [--phoenix-demo] [--tabs] [--ports]
//
// It serves DIR/page/ at the path --base (default /), as GitHub Pages does:
// a project site is at /REPO/, a custom domain at /. Then it opens the site
// in headless Chromium and checks that the VM starts and that the frame of
// the app shows the app at BASE/app/.
//
// --phoenix-demo: also the checks of examples/phoenix_demo:
// - the home page shows;
// - a LiveView event (the shared counter) changes the page;
// - a link of the app with the path "/" stays in the frame;
// - the link to the login page stays under BASE/app/;
// - the login form (a POST through the service worker) works: the app
//   answers "Invalid email or password";
// - the URL of the page keeps the path of the frame in its fragment
//   (#/users/log-in): a reload, a LiveView navigation, a link to
//   BASE/app/PATH with the service worker and at the first visit (404.html),
//   and a fragment that is not a path.
//
// --tabs: also the checks of the tabs of a site (examples/phoenix_demo):
// - two tabs show the app, with one VM in a SharedWorker;
// - a click on the shared counter in one tab shows in the other tab;
// - when the first tab closes, the second tab still works;
// - a reload of the only tab keeps the VM and the counter (Chrome 148 or
//   later, with extendedLifetime; an older browser restores the snapshot);
// - 35 s after all the tabs close, the VM stopped: the next visit restores
//   it from the snapshot;
// - a boot in the SharedWorker that fails one time gets one more start, so
//   the site has one VM; a SharedWorker that always fails gives the VM in
//   the tab;
// - with no SharedWorker, the VM runs in one tab, and another tab shows a
//   message.
//
// --ports: the checks of tests/programs/ports_check.erl, with the
// bindings of tests/host/ports/env.js (app-site.mjs ENV): from the
// frame, 4 MiB to a port and back, the sends to a slow port wait, enoent,
// the bytes of a port through the VM, and the result of a port as the
// response (x-beam-port).
//
// --cdn RUNTIME: the site of a native app.com (tests/page/app-site.mjs):
// RUNTIME (runtime/ of the npm package) is on a second origin, as on a CDN
// (with CORS), and @BEAM_COM@ in the HTML and JavaScript files of the site
// is that origin. The site reads app.com with ranges.
//
// Needs playwright-core (npm install --prefix wasm) and a Chromium with
// JSPI (137 or later): CHROMIUM, else the browser of Playwright, else
// Chrome. TIMEOUT (ms, default 180000) bounds the start of the VM.
import { createServer } from 'node:http';
import { readFile, stat } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';

const require = createRequire(new URL('../../wasm/package.json', import.meta.url));
const { chromium } = require('playwright-core');

const args = process.argv.slice(2);
const flag = (name) => args.includes(name);
const option = (name, value) => (args.includes(name) ? args[args.indexOf(name) + 1] : value);
const dir = args.find((a, i) => !a.startsWith('--') && args[i - 1] !== '--base' && args[i - 1] !== '--cdn');
if (!dir) {
  console.error('usage: node tests/page/check.mjs DIR/page [--base /repo/] [--cdn RUNTIME] [--phoenix-demo] [--tabs] [--ports]');
  process.exit(2);
}
const cdnDir = option('--cdn', null);
let cdnOrigin = null;
const base = `/${option('--base', '/').replace(/^\/+|\/+$/g, '')}/`.replace(/^\/\/$/, '/');
const timeout = Number(process.env.TIMEOUT ?? 180000);

const types = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.json': 'application/json', '.wasm': 'application/wasm', '.css': 'text/css',
  '.svg': 'image/svg+xml', '.ico': 'image/x-icon', '.txt': 'text/plain', '.png': 'image/png',
  '.com': 'application/x-msdownload',
};

// GitHub Pages: a directory gives its index.html, a directory without "/"
// is a redirect, a path of the site with no file gives 404.html of the site,
// and another path outside the site is a 404.
// failRelease: the next request of release.bin, or of app.com (a site that
// starts main.js with the option app), fails (the check of a failed boot).
let failRelease = false;
const server = createServer(async (req, res) => {
  const url = new URL(req.url, 'http://localhost');
  if (failRelease && (url.pathname.endsWith('/release.bin') || url.pathname.endsWith('/app.com'))) {
    failRelease = false;
    res.writeHead(503);
    return res.end();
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
      return send(res, path.join(file, 'index.html'));
    }
    return send(res, file, 200, req);
  } catch {
    // GitHub Pages gives the 404.html of the site for a path with no file.
    if (file && existsSync(path.join(dir, '404.html'))) return send(res, path.join(dir, '404.html'), 404);
    res.writeHead(404, { 'content-type': 'text/html' });
    res.end('<h1>404</h1>');
  }
});

// A file, as GitHub Pages gives it: one range of a Range request, and the
// size for HEAD. cors: the headers of a CDN. With --cdn, @BEAM_COM@ in the
// HTML and JavaScript of the site is the origin of the CDN.
async function send(res, file, status = 200, req = null, cors = false) {
  let data = await readFile(file);
  if (cdnOrigin && !cors && ['.html', '.js'].includes(path.extname(file))) {
    data = Buffer.from(data.toString('utf8').replaceAll('@BEAM_COM@', cdnOrigin));
  }
  const headers = { 'content-type': types[path.extname(file)] ?? 'application/octet-stream',
                    'cache-control': 'max-age=600', 'accept-ranges': 'bytes' };
  if (cors) headers['access-control-allow-origin'] = '*';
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

// The CDN of --cdn: RUNTIME at /, with CORS.
const cdn = cdnDir && createServer(async (req, res) => {
  const url = new URL(req.url, 'http://localhost');
  const file = path.join(cdnDir, decodeURIComponent(url.pathname));
  if (req.method === 'OPTIONS') {
    res.writeHead(204, { 'access-control-allow-origin': '*', 'access-control-allow-headers': '*' });
    return res.end();
  }
  try {
    if (!path.resolve(file).startsWith(path.resolve(cdnDir)) || !(await stat(file)).isFile()) throw new Error('no file');
    return send(res, file, 200, req, true);
  } catch {
    res.writeHead(404, { 'access-control-allow-origin': '*' });
    res.end();
  }
});

function executable() {
  if (process.env.CHROMIUM) return { executablePath: process.env.CHROMIUM };
  const pw = '/opt/pw-browsers/chromium';
  if (existsSync(pw)) return { executablePath: pw };
  return { channel: 'chrome' };
}

const log = [];
const step = (text) => console.log(`page: ${text}`);

// Opens the site in page. Gives the frame of the app, or the text of the
// error of the page.
async function open(page, origin) {
  await page.goto(`${origin}${base}`);
  await page.waitForFunction(() => document.body.classList.contains('running')
                             || document.getElementById('status')?.classList.contains('err'), null, { timeout });
  const error = await page.$eval('#status', (s) => (s.classList.contains('err') ? s.textContent : null));
  if (error) return { error };
  const frame = page.frames().find((f) => f.parentFrame() === page.mainFrame());
  const app = `${origin}${base}app/`;
  if (frame.url() !== app) throw new Error(`the frame is at ${frame.url()}, not ${app}`);
  const vm = await page.evaluate(() => ({ where: document.body.dataset.vm, restored: document.body.dataset.restored }));
  return { frame, ...vm };
}

// Waits for the page of the site in page (after a goto or a reload), and
// gives the frame of the app.
async function land(page) {
  await page.waitForFunction(() => document.body?.classList.contains('running')
                             || document.getElementById('status')?.classList.contains('err'), null, { timeout });
  const error = await page.$eval('#status', (s) => (s.classList.contains('err') ? s.textContent : null));
  if (error) throw new Error(`the page says: ${error}`);
  return page.frames().find((f) => f.parentFrame() === page.mainFrame());
}

// Polls the URL of page until it ends with end.
async function urlEnds(page, end) {
  for (let t = 0; t < 300; t++) {
    if (page.url().endsWith(end)) return;
    await new Promise((done) => setTimeout(done, 100));
  }
  throw new Error(`the URL of the page is ${page.url()}, not ...${end}`);
}

// The path of the frame in the fragment of the URL of the page (#67).
async function links(browser, origin) {
  const site = `${origin}${base}`;
  const context = await browser.newContext();
  const page = await context.newPage();
  await page.goto(site);
  let frame = await land(page);
  await live(frame);
  await frame.click('a[href$="/users/log-in"]');
  await urlEnds(page, '#/users/log-in');
  await page.reload();
  frame = await land(page);
  await frame.waitForSelector('#login_form_password', { timeout: 30000 });
  if (frame.url() !== `${site}app/users/log-in`) throw new Error(`after the reload, the frame is at ${frame.url()}`);
  step('the URL of the page ends with #/users/log-in, and a reload shows the login page');

  await frame.click('a[href$="/users/register"]');
  await urlEnds(page, '#/users/register');
  step('after a LiveView navigation in the frame, the fragment has the new path');

  // With the service worker: a top window in the scope goes to the page.
  const tab = await context.newPage();
  await tab.goto(`${site}app/users/log-in`);
  await urlEnds(tab, '#/users/log-in');
  frame = await land(tab);
  await frame.waitForSelector('#login_form_password', { timeout: 30000 });
  step('with the VM on, BASE/app/users/log-in in a new tab shows the login page at BASE#/users/log-in');

  for (const fragment of ['#//example.com', '#https://example.com', '#javascript:x', '#/\\example.com']) {
    const p = await context.newPage();
    await p.goto(`${site}${fragment}`);
    const f = await land(p);
    await f.waitForLoadState('load');
    if (new URL(f.url()).origin !== origin || !f.url().startsWith(`${site}app/`)) {
      throw new Error(`the fragment ${fragment} opened ${f.url()}`);
    }
    await p.close();
  }
  step('a fragment that is not a path keeps the frame in the app');
  await context.close();

  // No service worker yet: GitHub Pages gives 404.html, which goes to the page.
  const fresh = await browser.newContext();
  const first = await fresh.newPage();
  await first.goto(`${site}app/users/log-in?x=1`);
  await urlEnds(first, '#/users/log-in?x=1');
  frame = await land(first);
  await frame.waitForSelector('#login_form_password', { timeout: 30000 });
  if (frame.url() !== `${site}app/users/log-in?x=1`) throw new Error(`at the first visit, the frame is at ${frame.url()}`);
  step('at the first visit, BASE/app/users/log-in goes through 404.html to the login page at BASE#/users/log-in');
  const miss = await fresh.newPage();
  const r = await miss.goto(`${site}no-such-file`);
  await miss.waitForSelector('#missing:not([hidden])', { timeout: 30000 });
  if (r.status() !== 404) throw new Error(`a missing file gave ${r.status()}`);
  step('another missing path shows the 404 text');
  await fresh.close();
}

const clicks = async (frame) => Number(await frame.textContent('#clicks'));
const counted = (frame, n) =>
  frame.waitForFunction((v) => Number(document.getElementById('clicks')?.textContent) === v, n, { timeout: 30000 });
// The LiveView of the frame joined. Before that, LiveView cancels a
// phx-submit and drops it (no connection).
const connected = (frame) => frame.waitForSelector('[data-phx-main].phx-connected', { timeout: 30000 });
const live = async (frame) => {
  await frame.waitForSelector('#click', { timeout: 30000 });
  await connected(frame);
};

async function check(page, origin) {
  const t0 = Date.now();
  const { frame, error } = await open(page, origin);
  if (error) throw new Error(`the page says: ${error}`);
  step(`the app shows in ${Date.now() - t0} ms`);
  const app = `${origin}${base}app/`;
  if (!flag('--phoenix-demo')) return;

  await live(frame);
  step('the home page shows, and its LiveView is connected');

  const before = await clicks(frame);
  await frame.click('#click');
  await counted(frame, before + 1);
  step(`a LiveView event changes the page: the counter goes from ${before} to ${before + 1}`);

  const home = await frame.$('a[href="/"]');
  if (home) {
    await Promise.all([frame.waitForNavigation({ timeout: 30000 }), home.click()]);
    if (frame.url() !== app) throw new Error(`the link "/" went to ${frame.url()}, not ${app}`);
    await frame.waitForSelector('#click', { timeout: 30000 });
    step('a link of the app with the path "/" stays in the frame');
  }

  const login = await frame.getAttribute('a[href$="/users/log-in"]', 'href');
  if (login !== `${base}app/users/log-in`) throw new Error(`the link to the login page is ${login}`);
  await Promise.all([frame.waitForURL(`${app}users/log-in`, { timeout: 30000 }),
                     frame.click('a[href$="/users/log-in"]')]);
  await frame.waitForSelector('#login_form_password', { timeout: 30000 });
  step(`the link to the login page stays under ${base}app/`);

  // The login page is a LiveView with phx-submit: wait until it joins.
  await connected(frame);
  // The email field of the first form (login_form_magic) has
  // phx-mounted={JS.focus()}. LiveView focuses it at the mount, and again
  // two animation frames later. A fill in the password form before that
  // second focus can put its text in the other field: the email field of
  // the password form stays empty, the browser refuses the submit
  // (required), and no POST goes. So wait for three frames, and check
  // the values before the click.
  await frame.evaluate(() => new Promise((resolve) =>
    requestAnimationFrame(() => requestAnimationFrame(() => requestAnimationFrame(resolve)))));

  const email = '#login_form_password input[type=email]';
  const password = '#login_form_password input[type=password]';
  await frame.fill(email, 'nobody@example.com');
  await frame.fill(password, 'not the password');
  const values = [await frame.inputValue(email), await frame.inputValue(password)];
  if (values[0] !== 'nobody@example.com' || values[1] !== 'not the password') {
    throw new Error(`the login form has the values ${JSON.stringify(values)} after the fill`);
  }
  await frame.click('#login_form_password button');
  await frame.waitForSelector('text=Invalid email or password', { timeout: 30000 }).catch(async (e) => {
    // The state of the form and of the LiveView, for the log: after the
    // event submit_password, LiveView sets phx-trigger-action and sends
    // the POST.
    const state = await frame.evaluate(() => {
      const form = document.getElementById('login_form_password');
      const main = document.querySelector('[data-phx-main]');
      return { url: location.href, form: form && [...form.attributes].map((a) => `${a.name}=${a.value}`).join(' '),
               main: main?.className, button: form?.querySelector('button')?.outerHTML.slice(0, 200) };
    }).catch((err) => ({ error: err.message }));
    log.push(`login form: ${JSON.stringify(state)}`);
    throw e;
  });
  if (frame.url() !== `${app}users/log-in`) throw new Error(`after the login form, the frame is at ${frame.url()}`);
  step('the login form (a POST) works: the app answers "Invalid email or password"');
}

// The routes of ports_check.erl, from the frame of the app: each request
// goes through the service worker to the VM of the page.
async function ports(page) {
  const frame = page.frames().find((f) => f.parentFrame() === page.mainFrame());
  const got = await frame.evaluate(async () => {
    const get = async (path) => {
      const r = await fetch(path);
      return { status: r.status, body: new Uint8Array(await r.arrayBuffer()) };
    };
    const hash = async (bytes) => [...new Uint8Array(await crypto.subtle.digest('SHA-256', bytes))]
      .map((b) => b.toString(16).padStart(2, '0')).join('');
    const out = {};
    for (const path of ['echo', 'sink', 'missing']) out[path] = new TextDecoder().decode((await get(path)).body).trim();
    for (const [path, size] of [['through', 4194304], ['splice', 4194304], ['splice-after', 1048576], ['splice-before', 65536]]) {
      const [a, b] = [await get(path), await get(`bytes/${size}`)];
      out[path] = a.body.length === size && b.body.length === size && await hash(a.body) === await hash(b.body);
    }
    out['splice-none'] = (await get('splice-none')).status;
    return out;
  });
  const want = { echo: 'echo 4194304 true', sink: 'sink 4194304 true', missing: 'missing enoent', through: true,
                 splice: true, 'splice-after': true, 'splice-before': true, 'splice-none': 502 };
  for (const [path, value] of Object.entries(want)) {
    if (got[path] !== value) throw new Error(`the port route /${path} gave ${JSON.stringify(got[path])}, not ${JSON.stringify(value)}`);
  }
  step('4 MiB to a port and back, the sends wait for a slow port, and enoent');
  step('the bytes of a port through the VM, and as the response (x-beam-port)');
}

async function tabs(browser, origin) {
  const context = await browser.newContext();
  const [one, two] = [await context.newPage(), await context.newPage()];
  const a = await open(one, origin), b = await open(two, origin);
  for (const t of [a, b]) {
    if (t.error) throw new Error(`a tab says: ${t.error}`);
    if (t.where !== 'shared') throw new Error(`the VM of a tab is in ${t.where}, not in a SharedWorker`);
    await live(t.frame);
  }
  step('two tabs show the app, with one VM in a SharedWorker');
  const n = await clicks(b.frame);
  await a.frame.click('#click');
  await counted(b.frame, n + 1);
  step('a click on the shared counter in one tab shows in the other tab');
  await one.close();
  await b.frame.click('#click');
  await counted(b.frame, n + 2);
  step('the first tab closed, and the second tab still works');

  // A reload of the only tab. The VM stops 30 s after the last tab leaves
  // (vm.js), and extendedLifetime (Chrome 148 or later) keeps the
  // SharedWorker that long: the reload keeps the VM and the counter. An older
  // browser stops the SharedWorker at once: the reload restores the VM from
  // the snapshot.
  const lifetime = Number(browser.version().split('.')[0]) >= 148;
  const r = await open(two, origin);
  if (r.error) throw new Error(`the reload says: ${r.error}`);
  await live(r.frame);
  const after = await clicks(r.frame);
  if (r.restored === 'false' && after === n + 2) {
    step(`a reload of the only tab kept the VM: the counter is still ${after}`);
  } else if (!lifetime && r.restored === 'true' && after === 0) {
    step('a reload of the only tab restored the VM from the snapshot (this browser has no extendedLifetime)');
  } else {
    throw new Error(`after a reload of the only tab: restored ${r.restored}, counter ${after}`);
  }
  await two.close();

  // All the tabs closed: the VM stops after 30 s. A visit after 35 s
  // restores it from the snapshot. No page of the site is open meanwhile,
  // because a new page would keep the VM.
  await new Promise((done) => setTimeout(done, 35000));
  const c = await open(await context.newPage(), origin);
  if (c.error) throw new Error(`the next visit says: ${c.error}`);
  if (c.restored !== 'true') throw new Error('35 s after all the tabs closed, the next visit did not restore the VM from the snapshot');
  await live(c.frame);
  await counted(c.frame, 0);
  step('all the tabs closed; 35 s later, the next visit restored the VM from the snapshot (the counter is 0)');
  await context.close();

  // A boot in the SharedWorker that fails one time (here: release.bin or app.com fails
  // one time). The page starts it one more time on the same port, so the
  // first tab runs in the SharedWorker, and the site has one VM.
  const once = await browser.newContext();
  failRelease = true;
  const f = await open(await once.newPage(), origin);
  if (failRelease) throw new Error('the boot did not request release.bin or app.com: no failed boot to check');
  if (f.error || f.where !== 'shared') throw new Error(`after one failed boot, the first tab: ${f.error ?? f.where}`);
  await live(f.frame);
  const g = await open(await once.newPage(), origin);
  if (g.error || g.where !== 'shared') throw new Error(`after one failed boot, the next tab: ${g.error ?? g.where}`);
  step('a boot that failed one time got one more start: the tabs run in the SharedWorker');
  await once.close();

  // A SharedWorker whose VM fails at each start (a stand-in for a browser
  // that cannot run the VM there): two starts, then the VM runs in the tab,
  // and another tab shows a message.
  const each = await browser.newContext();
  await each.addInitScript(() => {
    globalThis.starts = 0;
    globalThis.SharedWorker = class extends EventTarget {
      constructor() {
        super();
        const { port1, port2 } = new MessageChannel();
        port2.onmessage = (e) => {
          if (e.data.type !== 'start') return;
          globalThis.starts += 1;
          port2.postMessage({ type: 'error', message: 'no VM in this SharedWorker' });
        };
        this.port = port1;
      }
    };
  });
  const p = await each.newPage();
  const x1 = await open(p, origin);
  const tries = await p.evaluate(() => globalThis.starts);
  if (x1.error || x1.where !== 'tab' || tries !== 2) {
    throw new Error(`a SharedWorker that always fails: ${x1.error ?? x1.where}, ${tries} starts`);
  }
  await live(x1.frame);
  const y1 = await open(await each.newPage(), origin);
  if (!/another tab/.test(y1.error ?? '')) throw new Error(`a SharedWorker that always fails, the next tab: ${y1.error ?? 'the app'}`);
  step('a SharedWorker that always fails: two starts, then the VM runs in the tab, and another tab shows a message');
  await each.close();

  // No SharedWorker: one VM in one tab, as before.
  const old = await browser.newContext();
  await old.addInitScript(() => { delete globalThis.SharedWorker; });
  const x = await open(await old.newPage(), origin), y = await open(await old.newPage(), origin);
  if (x.error || x.where !== 'tab') throw new Error(`with no SharedWorker, the first tab: ${x.error ?? x.where}`);
  await live(x.frame);
  if (!/another tab/.test(y.error ?? '')) throw new Error(`with no SharedWorker, the second tab: ${y.error ?? 'the app'}`);
  step('with no SharedWorker, the VM runs in one tab, and another tab shows a message');
  await old.close();
}

if (cdn) await new Promise((r) => cdn.listen(0, '127.0.0.1', r));
// The CDN is another origin: localhost, where the site is on 127.0.0.1.
if (cdn) cdnOrigin = `http://localhost:${cdn.address().port}`;
server.listen(0, '127.0.0.1', async () => {
  const origin = `http://127.0.0.1:${server.address().port}`;
  step(`serve ${dir} at ${origin}${base}${cdn ? `, and ${cdnDir} at ${cdnOrigin}` : ''}`);
  const browser = await chromium.launch({ headless: true, ...executable() });
  let status = 0;
  try {
    const page = await browser.newPage();
    page.on('console', (m) => log.push(`console ${m.type()}: ${m.text()}`));
    page.on('pageerror', (e) => log.push(`page error: ${e.message}`));
    // The requests of the frame: a POST, a redirect or an error, and a
    // request with no answer, for the log of a failure.
    page.on('response', (r) => {
      if (r.status() >= 300 || r.request().method() !== 'GET') log.push(`response ${r.status()} ${r.request().method()} ${r.url()}`);
    });
    page.on('requestfailed', (r) => log.push(`request failed ${r.method()} ${r.url()}: ${r.failure()?.errorText}`));
    await check(page, origin);
    if (flag('--ports')) await ports(page);
    if (flag('--phoenix-demo')) await links(browser, origin);
    if (flag('--tabs')) await tabs(browser, origin);
    step('ok');
  } catch (e) {
    console.error(`page: FAIL ${e.message}`);
    for (const line of log.slice(-40)) console.error(`  ${line}`);
    status = 1;
  } finally {
    await browser.close();
    server.close();
    cdn?.close();
    process.exit(status);
  }
});
