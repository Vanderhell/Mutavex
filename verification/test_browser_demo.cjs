/* Browser-level smoke and frozen-vector check; requires Edge/Chromium CDP. */
const fs = require('node:fs');

const cdpUrl = process.env.MUTAVEX_CDP_URL || 'http://127.0.0.1:9222';
const demoUrl = process.env.MUTAVEX_DEMO_URL || 'http://127.0.0.1:8765/';
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const assert = (condition, message) => {
  if (!condition) throw new Error(message);
};

async function main() {
  let target;
  for (let attempt = 0; attempt < 30 && !target; attempt += 1) {
    try {
      const response = await fetch(`${cdpUrl}/json/new?${encodeURIComponent('about:blank')}`, { method: 'PUT' });
      if (response.ok) target = await response.json();
    } catch { /* Retry while the browser starts. */ }
    if (!target) await sleep(250);
  }
  assert(target, `Browser DevTools endpoint unavailable at ${cdpUrl}`);

  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => { ws.onopen = resolve; ws.onerror = reject; });
  let nextId = 0;
  const pending = new Map();
  const requests = [];
  ws.onmessage = event => {
    const message = JSON.parse(event.data);
    if (message.method === 'Network.requestWillBeSent') requests.push(message.params.request.url);
    if (message.id && pending.has(message.id)) {
      const item = pending.get(message.id);
      pending.delete(message.id);
      if (message.error) item.reject(new Error(message.error.message));
      else item.resolve(message.result);
    }
  };
  const call = (method, params = {}) => new Promise((resolve, reject) => {
    const id = ++nextId;
    pending.set(id, { resolve, reject });
    ws.send(JSON.stringify({ id, method, params }));
  });
  const evaluate = async expression => {
    const result = await call('Runtime.evaluate', {
      expression, returnByValue: true, awaitPromise: true, userGesture: true,
    });
    if (result.exceptionDetails) throw new Error(JSON.stringify(result.exceptionDetails));
    return result.result.value;
  };

  await call('Page.enable');
  await call('Runtime.enable');
  await call('Network.enable');
  await call('Browser.grantPermissions', {
    origin: new URL(demoUrl).origin, permissions: ['clipboardReadWrite', 'clipboardSanitizedWrite'],
  });
  await call('Page.navigate', { url: demoUrl });
  for (let attempt = 0; attempt < 100; attempt += 1) {
    if (await evaluate("document.getElementById('derive').disabled === false")) break;
    await sleep(100);
  }
  assert(await evaluate("document.getElementById('derive').disabled === false"),
    `WASM initialization failed: ${await evaluate("document.getElementById('status').textContent")}`);

  const vectors = JSON.parse(fs.readFileSync('tests/vectors.json', 'utf8')).fixtures;
  for (const vector of vectors) {
    const expression = `(() => {
      const q = selector => document.querySelector(selector);
      q('#profile').value = '${vector.key_bytes}';
      q('#profile').dispatchEvent(new Event('change'));
      q('#key').value = '${vector.key_hex}';
      q('#context-format').value = 'hex';
      q('#context').value = '${vector.context_hex}';
      q('#output-length').value = '136';
      q('#derive').click();
    })()`;
    await evaluate(expression);
    for (let attempt = 0; attempt < 50; attempt += 1) {
      if (await evaluate("document.getElementById('status').textContent") === 'Derivation completed locally.') break;
      await sleep(20);
    }
    const output = await evaluate("document.getElementById('output').value");
    assert(output.toLowerCase() === vector.output_136_hex.toLowerCase(),
      `Frozen vector mismatch for key length ${vector.key_bytes}`);
  }

  await evaluate("document.getElementById('repeat').click()");
  assert((await evaluate("document.getElementById('comparison').textContent")).includes('matches byte-for-byte'),
    'Deterministic repetition control failed');
  await evaluate("document.getElementById('flip').click()");
  assert((await evaluate("document.getElementById('comparison').textContent")).includes('bits changed'),
    'One-bit input comparison failed');

  await evaluate("document.getElementById('example').click()");
  assert((await evaluate("document.getElementById('key').value")).replace(/\s/g, '').length === 512,
    'Example key did not match selected profile');
  await evaluate("document.getElementById('random').click()");
  assert((await evaluate("document.getElementById('key').value")).replace(/\s/g, '').length === 512,
    'Random key did not match selected profile');

  await evaluate("document.getElementById('key').value = '00'; document.getElementById('derive').click()");
  assert((await evaluate("document.getElementById('status').textContent")).includes('requires exactly'),
    'Invalid key was not rejected');
  await evaluate("document.getElementById('key').value = ''.padStart(512, '0'); document.getElementById('context-format').value = 'hex'; document.getElementById('context').value = '0'; document.getElementById('derive').click()");
  assert((await evaluate("document.getElementById('status').textContent")).includes('complete byte pairs'),
    'Invalid hexadecimal context was not rejected');
  await evaluate("document.getElementById('context').value = ''; document.getElementById('context-format').value = 'utf8'; document.getElementById('output-length').value = '0'; document.getElementById('derive').click()");
  assert(await evaluate("document.getElementById('status').textContent") === 'Derivation completed locally.' &&
    await evaluate("document.getElementById('output').value") === '', 'Zero-length output was not accepted');
  await evaluate("document.getElementById('output-length').value = '4097'; document.getElementById('derive').click()");
  assert((await evaluate("document.getElementById('status').textContent")).includes('0 through 4096'),
    'Out-of-range output length was not rejected');
  await evaluate("document.getElementById('output-length').value = '32'; document.getElementById('context').value = 'Mutavex UTF-8 test'; document.getElementById('derive').click()");
  assert((await evaluate("document.getElementById('output').value")).length === 64,
    'UTF-8 context derivation failed');
  const copyRect = await evaluate("(()=>{const e=document.getElementById('copy');e.scrollIntoView({block:'center'});const r=e.getBoundingClientRect();return {x:r.x+r.width/2,y:r.y+r.height/2}})()");
  await call('Input.dispatchMouseEvent', { type: 'mousePressed', x: copyRect.x, y: copyRect.y, button: 'left', clickCount: 1 });
  await call('Input.dispatchMouseEvent', { type: 'mouseReleased', x: copyRect.x, y: copyRect.y, button: 'left', clickCount: 1 });
  await sleep(50);
  assert((await evaluate("document.getElementById('status').textContent")).includes('copied'),
    `Copy control failed: ${await evaluate("document.getElementById('status').textContent")}`);
  assert((await evaluate('navigator.clipboard.readText()')).length === 64,
    'Clipboard did not receive the output');
  await evaluate("document.getElementById('reset').click()");
  assert(await evaluate("document.getElementById('output').value") === '' &&
    await evaluate("document.getElementById('key').value") === '', 'Reset control failed');

  await sleep(100);
  const remoteRequests = requests.filter(url => !url.startsWith(new URL(demoUrl).origin));
  assert(remoteRequests.length === 0, `Unexpected remote requests: ${remoteRequests.join(', ')}`);
  console.log(JSON.stringify({ status: 'PASS', browser: 'Microsoft Edge headless',
    frozen_vector_comparisons: vectors.length, tested_controls: 12,
    local_requests: requests, remote_requests: remoteRequests }, null, 2));
  ws.close();
}

main().catch(error => { console.error(error.stack || error); process.exit(1); });
