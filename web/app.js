// LeakD Env Logger - by Prostone - leakd.fr
'use strict';

const $ = id => document.getElementById(id);

function el(tag, cls, text) {
  const node = document.createElement(tag);
  if (cls) node.className = cls;
  if (text !== undefined) node.textContent = text;
  return node;
}

function sign(name, cls) {
  const node = $('sign').content.firstElementChild.cloneNode(true);
  node.firstElementChild.setAttribute('href', '#g-' + name);
  if (cls) node.classList.add(...cls.split(' '));
  return node;
}

const count = new Intl.NumberFormat('en-US');

function bytesText(n) {
  if (n < 1024) return n + ' B';
  if (n < 1024 * 1024) return (n / 1024).toFixed(n < 10240 ? 1 : 0) + ' KB';
  return (n / 1048576).toFixed(1) + ' MB';
}
const plural = (n, word) => count.format(n) + ' ' + word + (n === 1 ? '' : 's');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

const CHUNK = String.fromCodePoint(0x2060, 0x200D, 0x200B, 0x2060, 0x200B, 0x2060, 0x2060, 0x200C, 0x200D, 0x200B, 0x200B, 0x200C, 0x2060, 0x200D, 0x200C, 0x200D);
const readable = text => text.split(CHUNK).join('script');

class Offline extends Error {
  constructor() { super('The server is not answering. Start it again with start-web.bat'); }
}

async function request(path, options) {
  let response;
  for (let tries = 0; ; tries++) {
    try {
      response = await fetch(path, options);
    } catch (error) {
      if (error.name === 'AbortError') throw error;
      throw new Offline();
    }
    if (response.status !== 503 || tries >= 20) break;
    await sleep(300);
  }
  if (!response.ok && response.status !== 206) {
    let message = 'The server answered ' + response.status;
    try { message = (await response.json()).error || message; } catch {  }
    const error = new Error(message);
    error.status = response.status;
    throw error;
  }
  return response;
}
const getJson = async (path, options) => (await request(path, options)).json();

// by LeakD
let info = null;

async function loadInfo() {
  try {
    info = await getJson('/api/info');
  } catch {
    return showVersion(null);
  }
  showVersion(info.version, info.engineFound);
  answersAgain();
  const d = info.defaults;
  $('executorName').placeholder = d.executorName;
  $('executorVersion').placeholder = d.executorVersion;
  $('placeId').placeholder = String(d.placeId);
  $('userName').placeholder = d.userName;
  $('timeout').max = String(info.maxTimeout);
  showAssetKey();
  $('relay-only-field').hidden = info.relayOnly === undefined;
  $('relay-only').checked = info.relayOnly === true;
  showKept();
  optionsSummary();
}

function showKept() {
  const known = !!info && info.kept !== undefined;
  $('keep-downloads-field').hidden = !known || fetching();
  $('empty-downloads').hidden = !known || !info.kept;
  if (known) $('empty-downloads').textContent = 'Empty (' + (info.kept / 1048576).toFixed(1) + ' MB)';
}

$('empty-downloads').addEventListener('click', async () => {
  formError();
  try {
    await request('/api/kept', {method: 'DELETE', headers: {'X-Rbxenv': '1'}});
    info.kept = 0;
    showKept();
    $('keep-downloads').focus();
  } catch (error) {
    formError(error.message);
  }
});

$('relay-only').addEventListener('change', async () => {
  const on = $('relay-only').checked;
  formError();
  try {
    await request('/api/relay-only', {method: 'POST', headers: {'Content-Type': 'application/octet-stream', 'X-Rbxenv': '1'}, body: on ? '1' : '0'});
    info.relayOnly = on;
  } catch (error) {
    $('relay-only').checked = !on;
    formError(error.message);
  }
  showInternet();
});

// Discord: prostone_hel - leakd.fr
function showAssetKey() {
  const known = info && info.assetKey !== undefined;
  $('asset-key-field').hidden = !known;
  $('asset-key-row').hidden = !known || info.assetKey;
  $('asset-key-saved').hidden = !known || !info.assetKey;
}

async function changeAssetKey(method, body) {
  formError();
  try {
    await request('/api/asset-key', {method, headers: {'Content-Type': 'application/octet-stream', 'X-Rbxenv': '1'}, body});
    info.assetKey = method === 'POST';
    $('asset-key').value = '';
    showAssetKey();
    $(info.assetKey ? 'asset-key-remove' : 'asset-key').focus();
  } catch (error) {
    formError(error.message);
  }
}
$('asset-key-save').addEventListener('click', () => {
  const key = $('asset-key').value.trim();
  if (key) changeAssetKey('POST', key);
  else $('asset-key').focus();
});
$('asset-key').addEventListener('keydown', event => { if (event.key === 'Enter' && !event.ctrlKey && !event.metaKey) $('asset-key-save').click(); });
$('asset-key-remove').addEventListener('click', () => changeAssetKey('DELETE'));

const LARGE = 200000;
const script = $('script');
const source = {card: false, file: null, fileText: null};

function formError(message) {
  $('form-error').textContent = message || '';
  $('form-error').hidden = !message;
}
function answersAgain() {
  if ($('form-error').textContent === new Offline().message) formError();
}

function sourceNote(message) {
  $('source-note').textContent = message || '';
  $('source-note').hidden = !message;
}

function showTextBox() {
  source.card = false;
  $('filecard').hidden = true;
  script.hidden = false;
}

// by LeakD - leakd.fr
async function takeFile(file, quiet) {
  formError();
  const limit = info ? info.maxScriptBytes : 16 * 1048576;
  if (file.size > limit) {
    formError(file.name + ' is ' + bytesText(file.size) + '. The limit is ' + bytesText(limit));
    return;
  }
  let data;
  try {
    data = new Uint8Array(await file.arrayBuffer());
  } catch {
    formError(file.name + ' could not be read');
    return;
  }
  let text = null;
  if (data.length <= LARGE) {
    const wide = data[0] === 0xFF && data[1] === 0xFE ? 'utf-16le' : data[0] === 0xFE && data[1] === 0xFF ? 'utf-16be' : null;
    try {
      const decoded = new TextDecoder(wide || 'utf-8', {fatal: true, ignoreBOM: !wide}).decode(data);
      if (!decoded.includes('\0')) text = decoded;
    } catch {  }
  }
  source.file = file;
  if (text !== null) {
    showTextBox();
    script.value = text;
    source.fileText = script.value;
    sourceNote(quiet ? '' : 'Loaded from ' + file.name);
    return;
  }
  source.card = true;
  source.fileText = null;
  script.hidden = true;
  $('filecard').hidden = false;
  $('file-name').textContent = file.name;
  $('file-meta').textContent = bytesText(data.length) + (data.length > LARGE ? ', too large to edit here' : ', not plain text') + '. It is sent exactly as it is';
  $('file-preview').textContent = new TextDecoder().decode(data.subarray(0, 4000)) + (data.length > 4000 ? '\n…' : '');
  sourceNote('');
}

function scriptBody() {
  if (source.card) return source.file;
  if (source.file && script.value === source.fileText) return source.file;
  return new Blob([script.value]);
}

// leakd.fr
$('open').addEventListener('click', () => $('file').click());
$('file').addEventListener('change', () => {
  const file = $('file').files[0];
  $('file').value = '';
  if (file) takeFile(file);
});
$('file-remove').addEventListener('click', () => {
  source.file = null;
  showTextBox();
  script.focus();
});
script.addEventListener('input', () => {
  if (source.file && script.value !== source.fileText) sourceNote('Edited after loading ' + source.file.name);
  if (!script.value) { source.file = null; sourceNote(''); }
});
script.addEventListener('paste', event => {
  const text = event.clipboardData.getData('text/plain');
  if (text.length <= LARGE) return;
  event.preventDefault();
  takeFile(new File([text], 'pasted script'));
});

let dragDepth = 0;
const hasFiles = event => Array.from(event.dataTransfer.types).includes('Files');
window.addEventListener('dragenter', event => {
  if (!hasFiles(event)) return;
  dragDepth++;
  $('editor').classList.add('dragging');
});
window.addEventListener('dragleave', event => {
  if (hasFiles(event) && --dragDepth <= 0) { dragDepth = 0; $('editor').classList.remove('dragging'); }
});
window.addEventListener('dragover', event => { if (hasFiles(event)) event.preventDefault(); });
window.addEventListener('drop', event => {
  if (!hasFiles(event)) return;
  event.preventDefault();
  dragDepth = 0;
  $('editor').classList.remove('dragging');
  if (event.dataTransfer.files.length) takeFile(event.dataTransfer.files[0]);
});

const contextValue = () => document.querySelector('input[name="context"]:checked').value;
const modeValue = () => document.querySelector('input[name="mode"]:checked').value;
const fetching = () => modeValue() === 'fetch';

// by Prostone
function showMode() {
  const on = fetching();
  script.placeholder = on ? 'Paste a loadstring or an address' : 'Paste a script or drop a file';
  $('example').hidden = on;
  $('context-field').hidden = $('suppose-field').hidden = $('hookop-field').hidden = on;
  showKept();
  $('key-group').hidden = !on;
  if (!busy) $('run').textContent = on ? 'Fetch files' : 'Run script';
  if ($('book').hidden) showOnly('empty');
  optionsSummary();
}
for (const radio of document.querySelectorAll('input[name="mode"]')) radio.addEventListener('change', showMode);

const online = () => $('internet').checked && !$('internet').disabled;

function showInternet() {
  const known = !info || info.internet !== undefined;
  const on = fetching(), proxy = !!info && info.proxy === true;
  const kept = !!info && info.relayOnly === true && !proxy;
  const allowed = known && (!info || info.internet) && !kept;
  $('internet-field').hidden = !known;
  $('internet').disabled = !allowed;
  $('internet').checked = allowed && Look.read('internet') !== 'off';
  const real = online(), named = 'the hosts it names and public code hosts';
  const seen = proxy ? ', through the proxy' : ' and see your IP address';
  $('internet-note').textContent = real
    ? (proxy ? 'Everything is really sent, through your proxy' + (info.relay ? '' : '. WebSockets are simulated') + '. A typed key goes to whoever the script sends it to'
      : 'Downloads are real: every site the script asks sees your IP address' + ($('allowPost').value.trim() && on ? '' : '. POST and WebSockets are simulated'))
    : kept ? 'There is no relay, so nothing goes on the internet: sites would see your IP address. Run options has the switch'
    : (allowed || !known ? '' : 'This server is kept off the internet. ') + (on ? 'Only ' + named + ' are contacted' + seen : 'Downloads are simulated and empty');
  $('internet-note').classList.toggle('warns', kept || (!proxy && (real || on)));
  $('fetch-reach').textContent = real && proxy ? 'What the script sends really leaves, through your proxy'
    : (real ? 'Every host it asks for sees your IP address' : 'The hosts it names' + (proxy ? ' are contacted through your proxy' : ' see your IP address')) + ($('allowPost').value.trim() ? '' : '. Nothing is posted');
  $('post-field').hidden = proxy;
  if (proxy) $('allowPost').value = '';
}

$('internet').addEventListener('change', () => {
  Look.keep('internet', $('internet').checked ? 'on' : 'off');
  showInternet();
});

function setMode(mode) {
  document.querySelector('input[name="mode"][value="' + (mode === 'fetch' ? 'fetch' : 'log') + '"]').checked = true;
  showMode();
}

// made by Prostone - leakd.fr
function optionsSummary() {
  const parts = [];
  const on = fetching();
  if (!on && contextValue() === 'localscript') parts.push('LocalScript');
  for (const [id, label] of [['executorName', 'executor'], ['executorVersion', 'version'], ['placeId', 'place'], ['userName', 'user']]) {
    const value = $(id).value.trim();
    if (value) parts.push(label + ' ' + value);
  }
  if (!on && $('hookop').checked) parts.push('operations');
  if (!on && !$('suppose').checked) parts.push('nothing made up');
  if (!on && !$('keep-downloads').checked) parts.push('downloads not kept');
  if (on && $('key').value.trim()) parts.push('a key');
  if (on && $('hwid').value.trim()) parts.push('your hardware id');
  const posts = on && $('allowPost').value.trim();
  if (posts) parts.push('POST to one host');
  $('post-warning').hidden = $('no-key-field').hidden = !posts;
  if (!posts) $('noKey').checked = false;
  $('post-warning').textContent = 'This host gets your key and ' + ($('hwid').value.trim() ? 'your' : 'a made up') + ' hardware id, and can use the key up, tie it or flag it';
  parts.push(($('timeout').value || '30') + ' s limit');
  $('options-summary').textContent = parts.join(', ');
  $('options-summary').classList.toggle('warns', !!posts);
  showInternet();
}
$('options').addEventListener('input', optionsSummary);

const FIELDS = ['executorName', 'executorVersion', 'placeId', 'userName'];

function readOptions() {
  const on = fetching();
  const params = new URLSearchParams(on ? {mode: 'fetch'} : {context: contextValue(), suppose: $('suppose').checked ? '1' : '0'});
  if (!on && info && info.kept !== undefined) params.set('keepDownloads', $('keep-downloads').checked ? '1' : '0');
  for (const id of FIELDS) {
    const value = $(id).value.trim();
    if (value) params.set(id, value);
  }
  if (!$('internet-field').hidden) params.set('internet', online() ? '1' : '0');
  if (!on && $('hookop').checked) params.set('hookop', '1');
  const fail = (id, message) => {
    $('options').open = true;
    $(id).focus();
    throw new Error(message);
  };
  if (on) {
    const key = $('key').value.trim(), hwid = $('hwid').value.trim(), host = $('allowPost').value.trim();
    if (key) params.set('key', key);
    if (hwid && !/^[!-~]{8,256}$/.test(hwid) || /["'\\]/.test(hwid)) fail('hwid', 'A hardware id is 8 to 256 characters without spaces, quotes or backslashes');
    if (hwid) params.set('hwid', hwid);
    if (host) {
      params.set('allowPost', host);
      if ($('noKey').checked) {
        if (key) fail('noKey', 'Either give a key or say that this link needs none');
        params.set('noKey', '1');
      }
    }
  }
  if (params.has('placeId') && !/^\d{1,16}$/.test(params.get('placeId'))) fail('placeId', 'Place ID must be a whole number');
  if (params.has('userName') && !/^\w{1,20}$/.test(params.get('userName'))) fail('userName', 'User name is 1 to 20 letters, digits or underscores');
  const seconds = Number($('timeout').value);
  const most = info ? info.maxTimeout : 120;
  if (!Number.isInteger(seconds) || seconds < 1 || seconds > most) fail('timeout', 'Time limit is a whole number from 1 to ' + most + ' seconds');
  params.set('timeout', String(seconds));
  return params;
}

// LeakD Env Logger
const OUTCOMES = {
  finished: ['Finished', 'ok'],
  script_error: ['Script error', 'bad'],
  endless_loop: ['Endless loop', 'warn'],
  time_limit: ['Time limit reached', 'warn'],
  memory_limit: ['Memory limit reached', 'warn'],
  crashed: ['Engine crashed', 'bad'],
  engine_error: ['Engine error', 'bad'],
  stopped: ['Stopped', 'stop'],
};

let busy = false;
let following = null;
let sent = null;

function setBusy(value) {
  busy = value;
  for (const id of ['run', 'example', 'empty-example']) $(id).disabled = value;
  $('run').textContent = value ? 'Running…' : fetching() ? 'Fetch files' : 'Run script';
}

function showOnly(id) {
  if (id === 'empty' && fetching()) id = 'empty-fetch';
  for (const name of ['empty', 'empty-fetch', 'book']) $(name).hidden = name !== id;
  placeGlass();
}

async function run() {
  if (busy) return;
  formError();
  let params;
  try {
    params = readOptions();
  } catch (error) {
    formError(error.message);
    return;
  }
  const body = scriptBody();
  const limit = info ? info.maxScriptBytes : 16 * 1048576;
  if (!body || body.size === 0) return formError(fetching() ? 'Paste a loadstring or an address first' : 'Paste a script or open a file first');
  if (body.size > limit) return formError('The script is ' + bytesText(body.size) + '. The limit is ' + bytesText(limit));
  start(params, body);
}

async function start(params, body) {
  setBusy(true);
  try {
    const {id} = await getJson('/api/runs?' + params, {
      method: 'POST',
      headers: {'Content-Type': 'application/octet-stream', 'X-Rbxenv': '1'},
      body,
    });
    $('allowPost').value = '';
    $('noKey').checked = false;
    optionsSummary();
    sent = params.get('mode') === 'fetch' ? null : {id, params, body};
    follow(id);
  } catch (error) {
    setBusy(false);
    formError(error.message);
  }
}

// by LeakD
async function follow(id, restoring) {
  following = id;
  history.replaceState(null, '', '#' + id);
  setBusy(true);
  let delay = 0, begun = false;
  while (following === id) {
    let state;
    const asked = performance.now();
    try {
      state = await getJson('/api/runs/' + id + '?wait=' + Math.round(delay) + (begun ? '' : '&begins=1') + (view.every ? '' : '&folded=1'));
    } catch (error) {
      if (following !== id) return;
      if (error instanceof Offline) {
        formError(error.message);
        await sleep(1500);
        continue;
      }
      setBusy(false);
      result = null;
      showOnly('empty');
      history.replaceState(null, '', location.pathname);
      formError(error.message);
      return;
    }
    if (following !== id) return;
    if (restoring) setMode(state.options.mode);
    restoring = false;
    formError();
    if (state.state === 'done') {
      const [made, empty] = await Promise.all([madeUp(state), emptyDownload(state)]);
      if (following !== id) return;
      setBusy(false);
      showResult(state, made);
      offerInternet(empty);
      return;
    }
    showProgress(state);
    const first = !begun && state.lines > 0;
    begun = begun || first;
    if (!first) await sleep(delay - (performance.now() - asked));
    delay = first ? 120 : Math.min(Math.max(delay, 100) * 1.3, 500);
  }
}

function openLog(id) {
  view.id = id;
  view.hidden.clear();
  view.turned.clear();
  view.query = $('search').value = '';
  view.span = null;
  view.lines = view.matched = view.found = 0;
  view.counts = {};
  view.touched = view.gone = false;
  view.seen = -1;
  view.position = -1;
  view.epoch++;
  view.pages.clear();
  view.stale.clear();
  logList.hold(0);
  chips.clear();
  $('chips').replaceChildren();
  bar.setHidden(view.hidden);
  bar.clear();
  closeInspector();
  logList.reset(0, 'Nothing logged so far');
}

// Discord: prostone_hel - leakd.fr
const LEFT = {
  animation: () => 'Only an animation is left',
  frames: by => 'Only ' + by + ' is left, the same at each frame',
  loop: () => 'It only repeats itself',
};
const callbackName = by => by ? '#' + by.callback + ' ' + by.name.split('.').pop() : 'a callback';
const idle = state => !!state.left && state.duration - state.news.at >= 2000;

function showHappened(rows) {
  const box = $('happened'), atEnd = box.scrollTop + box.clientHeight >= box.scrollHeight - 4;
  box.replaceChildren(...rows.map(([, text]) => {
    const {time, kind, message} = parseLine(text), line = el('p', 'k-' + kind);
    line.append(el('span', 'time', time), el('span', 'kind', kind), el('span', '', readable(message)));
    return line;
  }));
  box.hidden = !rows.length;
  if (atEnd && $('book').classList.contains('running')) box.scrollTop = box.scrollHeight;
}

function showFetching(state) {
  if (view.id !== state.id) {
    openLog(state.id);
    result = null;
    showHappened([]);
  }
  showOnly('book');
  $('book').classList.add('fetching', 'running');
  $('stop').hidden = false;
  $('downloads').hidden = $('zip-warning').hidden = $('said').hidden = true;
  for (const id of ['status-note', 'supposed', 'fact-build-box', 'fact-files-box', 'again']) $(id).hidden = true;
  if (tabShown !== 'files') selectTab('files');
  const running = state.state === 'running';
  setOutcome(running ? 'Fetching' : 'Queued', running ? 'running' : 'stop');
  $('fact-time-name').textContent = 'Elapsed';
  $('fact-time').textContent = (running ? state.elapsed : 0).toFixed(1) + ' s';
  $('status-detail').classList.add('ours');
  $('status-detail').textContent = running ? 'At most ' + state.options.timeout + ' s' : state.noMemory ? 'This computer has little memory left: the run waits' : state.queuePosition ? 'Number ' + state.queuePosition + ' in line' : 'Starting';
  if (state.tail) showHappened(state.tail);
}

function showProgress(state) {
  if (state.options.mode === 'fetch') return showFetching(state);
  $('book').classList.remove('fetching', 'running');
  if (view.id !== state.id || state.lines < view.seen) {
    openLog(state.id);
    result = null;
    view.live = logList.tail = true;
  }
  showOnly('book');
  $('stop').hidden = false;
  $('downloads').hidden = $('tab-script').disabled = true;
  $('tab-files').hidden = $('zip-warning').hidden = true;
  if (tabShown !== 'log') selectTab('log');
  for (const id of ['status-note', 'supposed', 'fact-build-box', 'again']) $(id).hidden = true;
  $('fact-files-box').hidden = true;
  $('fact-time-name').textContent = 'Elapsed';
  const limit = state.options.timeout, running = state.state === 'running';
  setOutcome(running ? 'Running' : 'Queued', running ? 'running' : 'stop');
  const share = running ? Math.min(1, state.elapsed / limit) : 0;
  $('meter').hidden = $('meter-line').hidden = false;
  $('meter').value = share;
  $('meter-line').style.transform = 'scaleX(' + share + ')';
  tellLines(state, state.lines || 0);
  $('fact-time').textContent = (running ? state.elapsed : 0).toFixed(1) + ' s';
  $('fact-size').textContent = bytesText(state.logBytes || 0);
  $('status-detail').classList.add('ours');
  tellOutcome(state);
  if (!running) {
    $('status-detail').textContent = state.noMemory ? 'This computer has little memory left: the run waits' : state.queuePosition ? 'Number ' + state.queuePosition + ' in line' : 'Starting';
    return;
  }
  const end = info ? info.simulatedSeconds : 60;
  $('status-detail').textContent = state.further ? 'Run ' + state.further + ', to see if it goes further'
    : state.ended || state.elapsed > limit ? 'Writing the results'
    : !idle(state) ? 'The limit is ' + limit + ' s'
    : LEFT[state.left](callbackName(state.by)) + ' since ' + clockText(state.news.at) + '. Script clock ' + clockText(state.duration) + ' of ' + end + ' s, or ' + limit + ' s of real time';
  if (!state.trace || !info) return;
  view.lines = state.lines;
  view.counts = state.counts;
  buildChips(state.counts);
  drawBar(state, {live: true});
  if (state.lines !== view.seen) {
    view.seen = state.lines;
    freshen();
  }
}

// by LeakD - leakd.fr
function tellLines(state, lines) {
  const shown = view.every || state.rows === undefined ? lines : state.rows, place = $('fact-lines');
  place.textContent = count.format(shown);
  place.title = shown < lines ? count.format(lines) + ' with every repetition' : '';
}

function drawBar(state, more) {
  bar.show({id: state.id, live: false, lines: view.lines, trace: state.trace, times: state.times, waits: state.waits, duration: state.duration,
    starts: state.starts, folds: state.folds, ...more}, info ? info.kinds : []);
}

function setOutcome(title, tone) {
  if ($('status-title').textContent !== title) $('status-title').textContent = title;
  $('status-dot').className = 'dot ' + tone;
}

const clockText = ms => ms < 10000 ? (ms / 1000).toFixed(1) + ' s' : spanText(ms);
const quoted = text => '“' + text + '”';
const SAYS = {window: 'Its window says ', notice: 'It told its user ', kick: 'It kicked the player with ', print: 'It printed ', warning: 'It warned ', error: 'It raised '};

function tellOutcome(state) {
  const done = state.state === 'done', status = done ? state.result.status : '', still = idle(state);
  const over = still || status === 'finished' || status === 'script_error';
  const [main, more] = (done || still || state.elapsed >= 2 ? state.said || [] : []).filter(words => !(status === 'script_error' && words.how === 'error'));
  const lines = [];
  const jump = line => {
    const show = el('button', 'link', 'Show it in the log');
    show.type = 'button';
    show.addEventListener('click', () => jumpTo(line, true));
    return show;
  };
  const by = clockText(state.news ? state.news.at : 0);
  const noted = state.note && (!main || main.explorer);
  if (main && !noted) {
    const head = main.explorer ? 'When its window was used it said '
      : main.asks ? (over ? 'The script is waiting for a key. ' + SAYS[main.how] : 'The script asks for a key. ' + SAYS[main.how])
      : over && status !== 'script_error' ? 'The script stopped by itself after ' + by + ': '
      : SAYS[main.how];
    lines.push([head + quoted(main.text), jump(main.line)]);
  } else if (noted) {
    const [first] = state.note.text.split(/\. (?=[A-Z])/);
    lines.push([first.replace(/^./, c => c.toUpperCase()), ...(state.note.line === null ? [] : [jump(state.note.line)])]);
  }
  const rest = [];
  if (more && !noted) rest.push(SAYS[more.how].replace(/^It /, 'It also ') + quoted(more.text));
  if (still && done && lines.length) rest.push({
    animation: 'Only its window’s animation was still running',
    frames: 'Only ' + callbackName(state.by) + ' was still running, the same at each frame',
    loop: 'After that it only repeated itself',
  }[state.left] + (status === 'stopped' ? ' when you stopped it' : ''));
  if (rest.length) lines.push([rest.join('. ')]);
  const place = $('said'), key = JSON.stringify(lines.map(line => line[0]));
  if (place.dataset.key === key) return;
  place.dataset.key = key;
  place.hidden = !lines.length;
  place.replaceChildren(...lines.map(([text, ...links]) => {
    const line = el('p', '', text);
    for (const link of links) line.append(' ', link);
    return line;
  }));
}

// leakd.fr
$('run').addEventListener('click', run);
$('stop').addEventListener('click', async () => {
  if (!following) return;
  try {
    await request('/api/runs/' + following, {method: 'DELETE', headers: {'X-Rbxenv': '1'}});
  } catch (error) {
    formError(error.message);
  }
});

async function runExample() {
  if (busy) return;
  formError();
  try {
    const text = await (await request('/api/example')).text();
    setMode('log');
    source.file = null;
    showTextBox();
    script.value = text;
    sourceNote('Example script');
    run();
  } catch (error) {
    formError(error.message);
  }
}
$('example').addEventListener('click', runExample);
$('empty-example').addEventListener('click', runExample);

class VirtualList {
  constructor(root, renderRow) {
    this.root = root;
    this.renderRow = renderRow;
    this.count = 0;
    this.top = 0;
    this.expected = null;
    this.tail = false;
    this.stuck = true;
    this.chars = 0;
    this.pool = [];
    this.sizer = el('div', 'vsizer');
    this.window = el('div', 'vwindow');
    this.none = el('p', 'none');
    this.sizer.append(this.window);
    root.append(this.sizer, this.none);
    root.addEventListener('scroll', () => this.scrolled(), {passive: true});
    root.addEventListener('wheel', event => this.wheel(event), {passive: false});
    new ResizeObserver(() => this.layout()).observe(root);
  }
  get rowHeight() { return 20; }
  get visible() { return this.root.clientHeight / this.rowHeight; }
  get maxTop() { return Math.max(0, this.count - this.visible); }
  get height() { return Math.min(this.count * this.rowHeight, 8000000); }
  get scaled() { return this.count * this.rowHeight > 8000000; }

// by Prostone
  reset(rows, emptyText) {
    this.count = rows;
    this.top = 0;
    this.stuck = true;
    this.chars = 0;
    this.sizer.style.minWidth = '';
    this.none.textContent = rows ? '' : emptyText || '';
    this.root.scrollLeft = 0;
    this.layout();
    this.sync();
  }
  setCount(rows, emptyText) {
    this.count = rows;
    this.none.textContent = rows ? '' : emptyText || '';
    this.top = Math.min(this.top, this.maxTop);
    this.layout();
  }
  widen(chars) {
    if (chars <= this.chars) return;
    this.chars = chars;
    this.sizer.style.minWidth = 'calc(' + chars + 'ch + 16px)';
  }
  layout() {
    this.sizer.style.height = this.height + 'px';
    this.window.style.height = this.root.clientHeight + 'px';
    if (this.tail && this.stuck && this.root.clientHeight) {
      this.top = this.maxTop;
      this.sync();
    }
    this.render();
  }
  sync() {
    const range = this.height - this.root.clientHeight;
    this.root.scrollTop = this.maxTop ? (this.top / this.maxTop) * range : 0;
    this.expected = this.root.scrollTop;
  }
  scrolled() {
    const moved = this.expected === null || Math.abs(this.root.scrollTop - this.expected) > 1;
    this.expected = null;
    if (moved) {
      const range = this.height - this.root.clientHeight;
      this.top = range > 0 ? Math.min(1, this.root.scrollTop / range) * this.maxTop : 0;
      this.stuck = this.top >= this.maxTop - .5;
    }
    this.schedule();
  }
  wheel(event) {
    if (!this.scaled || event.ctrlKey || Math.abs(event.deltaX) > Math.abs(event.deltaY)) return;
    event.preventDefault();
    this.scrollTo(this.top + (event.deltaMode === 1 ? event.deltaY * 3 : event.deltaY / this.rowHeight));
  }
  scrollTo(row) {
    this.top = Math.max(0, Math.min(row, this.maxTop));
    this.stuck = this.top >= this.maxTop - .5;
    this.sync();
    this.schedule();
  }
  reveal(row) {
    if (row < this.top) this.scrollTo(row);
    else if (row + 1 > this.top + this.visible) this.scrollTo(row + 1 - this.visible);
    else this.schedule();
  }
  hold(ms, late) {
    clearTimeout(this.holding);
    this.holding = ms ? setTimeout(() => { this.hold(0); late(); }, ms) : 0;
    if (!ms) this.schedule();
  }
  schedule() {
    if (this.frame) return;
    this.frame = requestAnimationFrame(() => {
      this.frame = 0;
      this.render();
    });
  }
  render() {
    if (this.holding || !this.root.clientHeight) return;
    const first = Math.floor(this.top);
    const shift = (this.top - first) * this.rowHeight;
    const rows = Math.max(0, Math.min(this.count - first, Math.ceil(this.visible) + 1));
    while (this.pool.length < rows) {
      const row = el('div');
      this.window.append(row);
      this.pool.push(row);
    }
    this.pool.forEach((row, i) => {
      row.hidden = i >= rows;
      if (i >= rows) return;
      row.style.transform = 'translateY(' + (i * this.rowHeight - shift) + 'px)';
      this.renderRow(row, first + i);
    });
    if (this.afterRender) this.afterRender();
  }
}

// made by Prostone - leakd.fr
const PAGE = 200;
const ORDER = ['ERROR', 'WARN', 'LIMIT', 'HINT', 'USE', 'WINDOW', 'HTTP', 'HOOK', 'LOAD', 'LIB', 'CONNECT', 'DISCONNECT', 'SET', 'CALL', 'RET', 'PRINT', 'STR', 'OP', 'ENTER', 'LEAVE', 'REPEAT', 'GET', 'UNIMPL', 'OTHER'];
const LIBRARIES = new Set(['MATH', 'BIT', 'STRING', 'TABLE', 'BUFFER', 'VECTOR']);
const MADE_UP = ' [supposed]';

let result = null;
const view = {id: null, live: false, lines: 0, counts: {}, epoch: 0, hidden: new Set(), query: '', span: null, every: false, turned: new Set(),
  matched: 0, found: 0, pages: new Map(), stale: new Set(), pending: new Set(), selected: null, position: -1, gone: false, seen: -1, touched: false};
const logList = new VirtualList($('log'), renderLogRow);
logList.afterRender = () => {
  bar.setView(visibleSpan());
  if (!view.id || view.live || view.matched < 0 || view.pending.size) return;
  const first = Math.floor(logList.top / PAGE), last = Math.floor((logList.top + logList.visible) / PAGE);
  const page = [last + 1, first - 1].find(p => p >= 0 && p * PAGE < logList.count && !view.pages.has(p));
  if (page !== undefined && rowAt(Math.floor(logList.top))) fetchPage(page);
};

const LINE = /^\[([^\]]*)\] (?: {2}#(\d+) )?([A-Z]+) ?(.*)$/s;
function parseLine(text) {
  const match = LINE.exec(text);
  if (!match) return {time: '', scope: '', kind: 'OTHER', message: text};
  return {time: match[1], scope: match[2] || '', kind: match[3], message: match[4]};
}

function eventsQuery(extra, plain) {
  const params = new URLSearchParams(extra);
  if (view.live) params.set('live', '1');
  if (!plain) {
    if (view.hidden.size) {
      const shown = Object.keys(view.counts).filter(kind => !view.hidden.has(kind));
      params.set('kinds', shown.join(','));
    }
    if (view.query) params.set('q', view.query);
    if (view.span) {
      params.set('first', view.span[0]);
      params.set('last', view.span[1]);
    }
    if (!view.every) {
      params.set('folded', '1');
      if (view.turned.size) params.set('turned', [...view.turned].join(','));
    }
  }
  return '/api/runs/' + view.id + '/events?' + params;
}

// LeakD Env Logger
function takePage(page, data) {
  if (logList.holding) logList.hold(0);
  for (let i = 0; !i || i < data.rows.length; i += PAGE, page++) {
    view.pages.set(page, data.rows.slice(i, i + PAGE));
    view.stale.delete(page);
  }
  while (view.pages.size > 40) view.pages.delete(view.pages.keys().next().value);
  let widest = 0;
  for (const row of data.rows) if (Array.isArray(row)) widest = Math.max(widest, row[1].length);
  logList.widen(widest + 26);
  view.found = data.lines ?? data.matched;
  if (data.matched !== view.matched) {
    view.matched = data.matched;
    logList.setCount(data.matched, view.live ? 'Nothing logged so far' : 'No line matches');
  } else {
    logList.schedule();
  }
  matchCount();
}

async function fetchPage(page) {
  const key = view.epoch + ':' + page;
  if (view.gone || view.pending.has(key) || view.pending.size >= 4) return;
  view.pending.add(key);
  const epoch = view.epoch;
  try {
    const data = await getJson(eventsQuery({from: page * PAGE, count: PAGE}));
    if (epoch !== view.epoch) return;
    logList.window.classList.remove('filtering');
    takePage(page, data);
  } catch (error) {
    if (epoch === view.epoch) {
      formError(error.message);
      view.gone = error.status === 404;
    }
    await sleep(1000);
  } finally {
    view.pending.delete(key);
    logList.schedule();
  }
}

async function freshen() {
  if (view.freshening) return void (view.again = true);
  view.freshening = true;
  const epoch = view.epoch;
  const from = Math.floor(Math.max(0, view.matched - 1) / PAGE);
  for (const page of view.pages.keys()) if (page >= from) view.stale.add(page);
  try {
    const data = await getJson(eventsQuery({end: 1, count: 2 * PAGE}));
    if (epoch === view.epoch) takePage(Math.floor(data.from / PAGE), data);
  } catch (error) {
    if (epoch === view.epoch) formError(error.message);
  }
  view.freshening = false;
  if (view.again) {
    view.again = false;
    freshen();
  }
}

// by LeakD
async function turnFold(first) {
  if (!view.turned.delete(first)) view.turned.add(first);
  const epoch = ++view.epoch, page = Math.floor(logList.top / PAGE), pages = [page, page + 1].filter(p => p === page || p * PAGE < logList.top + logList.visible + 1);
  try {
    const answers = await Promise.all(pages.map(p => getJson(eventsQuery({from: p * PAGE, count: PAGE}))));
    if (epoch !== view.epoch) return;
    view.pages.clear();
    view.stale.clear();
    pages.forEach((p, i) => takePage(p, answers[i]));
  } catch (error) {
    formError(error.message);
  }
}

const SIGNAL = name => name.split('.').pop();
function foldText(fold) {
  const round = part => fold.parts.length === 1 && (fold.end - fold.first) % part.times === 0 ? (fold.end - fold.first) / part.times : part.period;
  const parts = fold.parts.map(part => part.what === 'run'
    ? (part.callback ? '#' + part.callback + ' ' : '') + (SIGNAL(part.name) || 'The loop') + ' ran ' + plural(part.times, 'more time') + ' like this'
    : part.what === 'block'
      ? (round(part) === 1 ? 'The line above, ' : 'The ' + count.format(round(part)) + ' lines above, ') + plural(part.times, 'more time') +
        ({same: '', values: ', with other values', objects: ', on other objects'}[part.how])
      : part.what === 'asked' ? plural(part.times, 'question') + ' asked of many objects at once'
      : part.what === 'own' ? 'The window’s own work: ' + plural(part.times, 'line') + ' of looks, sizes and tweens'
      : part.what === 'hook' ? 'A hook let the call go on: ' + plural(part.times, 'line')
      : plural(part.times, 'write') + ' of a value that was already there');
  if (fold.more) parts.push('and ' + plural(fold.more, 'other'));
  return parts.join('; ') + (fold.to - fold.from < 50 ? ', at ' + clockText(fold.from) : ', ' + clockText(fold.from) + ' to ' + clockText(fold.to));
}

function fillFoldRow(row, fold) {
  const lines = fold.end - fold.first;
  const whole = el('span', 'line');
  whole.append(el('span', 'ln', String(fold.first + 1)), el('span', 'time', (fold.from / 1000).toFixed(3)), el('span', 'kind', 'REPEAT'),
    sign('chevron', 'turn'), el('span', 'msg', foldText(fold)),
    el('span', 'lines', fold.inside < lines ? count.format(fold.inside) + ' of ' + plural(lines, 'line') : plural(lines, 'line')));
  row.replaceChildren(whole);
  row.kindClass = 'fold' + (fold.open ? ' open' : '');
}

function fillLogRow(row, line, text, supposed) {
  const parsed = parseLine(text), kind = LIBRARIES.has(parsed.kind) ? 'OP' : parsed.kind;
  const message = el('span', 'msg');
  if (parsed.scope) message.append(el('span', 'scope', '  #' + parsed.scope + ' '));
  let said = readable(parsed.message);
  if (supposed && said.endsWith(MADE_UP)) said = said.slice(0, -MADE_UP.length);
  message.append(said);
  const whole = el('span', 'line');
  whole.append(el('span', 'ln', String(line + 1)), el('span', 'time', parsed.time), el('span', 'kind', parsed.kind));
  if (supposed) whole.append(sign('supposed', 'made'));
  whole.append(message);
  row.replaceChildren(whole);
  row.kindClass = 'k-' + kind;
  row.className = 'row ' + row.kindClass;
}

// Discord: prostone_hel - leakd.fr
const rowAt = index => view.pages.get(Math.floor(index / PAGE))?.[index % PAGE];
const nameOf = item => Array.isArray(item) ? item[0] : 'fold ' + item.first;

function renderLogRow(row, index) {
  const page = Math.floor(index / PAGE), item = rowAt(index);
  if (!item || view.stale.has(page)) fetchPage(page);
  if (!item) {
    row.className = 'row loading';
    row.key = '';
    row.textContent = '';
    return;
  }
  const line = Array.isArray(item);
  const key = view.epoch + ':' + (line ? item[0] : nameOf(item) + ':' + item.end + ':' + item.inside + item.open);
  if (row.key !== key) {
    if (line) {
      const [number, text, supposed, inside] = item;
      fillLogRow(row, number, text, supposed);
      if (inside) row.kindClass += ' inner';
      row.title = supposed ? 'Made up for this run' : '';
    } else {
      fillFoldRow(row, item);
      row.title = item.open ? 'Fold' : 'Open';
    }
    row.key = key;
  }
  row.dataset.index = index;
  row.className = 'row ' + row.kindClass + (nameOf(item) === view.selected ? ' selected' : '');
}

function matchCount() {
  const total = view.lines, filtered = view.hidden.size || view.query || view.span;
  $('match-count').textContent = view.matched < 0 || !total ? ''
    : filtered ? count.format(view.found) + ' of ' + count.format(total)
    : view.matched < total ? plural(view.matched, 'line') + ', ' + count.format(total) + ' with every repetition' : '';
}

function refilter() {
  view.epoch++;
  view.gone = false;
  view.touched = true;
  view.pages.clear();
  view.stale.clear();
  view.matched = view.lines;
  view.position = -1;
  logList.hold(120, () => logList.window.classList.add('filtering'));
  logList.reset(view.matched);
  view.matched = -1;
  const answer = fetchPage(0);
  buildChips(view.counts);
  bar.setHidden(view.hidden);
  bar.setSpan(view.span);
  return answer;
}

// by LeakD - leakd.fr
$('every').addEventListener('change', async () => {
  view.every = $('every').checked;
  if (!view.id) return;
  view.turned.clear();
  refilter();
  if (view.live) return;
  const id = view.id;
  try {
    const state = await getJson('/api/runs/' + id + (view.every ? '' : '?folded=1'));
    if (view.id === id && result) drawBar(state, finishedBar(state));
  } catch (error) {
    formError(error.message);
  }
});

const chips = new Map();

function chipFor(kind) {
  const chip = el('button', 'chip k-' + kind);
  chip.type = 'button';
  chip.title = 'Double-click: only ' + kind;
  chip.append(sign(SIGNS[kind]), kind, el('span'));
  chip.addEventListener('click', event => {
    if (!view.id) return;
    if (event.altKey) return only(kind);
    if (event.detail > 1) return;
    if (!view.hidden.delete(kind)) view.hidden.add(kind);
    refilter();
  });
  chip.addEventListener('dblclick', () => { if (view.id) only(kind); });
  chip.addEventListener('pointerenter', () => bar.point(kind));
  chip.addEventListener('pointerleave', () => bar.point(null));
  return chip;
}

const showAll = el('button', 'link', 'Show all');
showAll.type = 'button';
showAll.addEventListener('click', () => {
  view.hidden.clear();
  refilter();
  $('chips').querySelector('.chip').focus();
});

const spanChip = el('button', 'chip span');
spanChip.type = 'button';
spanChip.title = 'Show the whole run';
spanChip.addEventListener('click', () => { selectSpan(null); $('trace').focus(); });

// leakd.fr
function buildChips(counts) {
  const wanted = [];
  for (const kind of ORDER) {
    if (!counts[kind]) continue;
    if (!chips.has(kind)) chips.set(kind, chipFor(kind));
    const chip = chips.get(kind);
    chip.setAttribute('aria-pressed', String(!view.hidden.has(kind)));
    chip.lastElementChild.textContent = count.format(counts[kind]);
    wanted.push(chip);
  }
  if (view.hidden.size) wanted.push(showAll);
  if (view.span) {
    spanChip.replaceChildren('Lines ' + count.format(view.span[0] + 1) + ' to ' + count.format(view.span[1]), sign('close'));
    wanted.push(spanChip);
  }
  const place = $('chips');
  if (wanted.length !== place.childElementCount || wanted.some((chip, i) => place.children[i] !== chip)) {
    const focused = document.activeElement;
    place.replaceChildren(...wanted);
    if (wanted.includes(focused)) focused.focus();
  }
}

function only(kind) {
  view.hidden = new Set(Object.keys(view.counts).filter(k => k !== kind));
  refilter();
}

function selectSpan(span) {
  if (!view.id) return;
  if (span && span[1] - span[0] >= view.lines) span = null;
  view.span = span;
  if (span) selectTab('log');
  refilter();
}

let searching = false;
$('search').addEventListener('input', async () => {
  if (searching) return;
  searching = true;
  try {
    while (view.id && view.query !== $('search').value) {
      view.query = $('search').value;
      view.turned.clear();
      await refilter();
    }
  } finally {
    searching = false;
  }
});

// by Prostone
async function jumpTo(line, open, closed) {
  selectTab('log');
  const epoch = view.epoch;
  try {
    const data = await getJson(eventsQuery({at: line, count: 1, ...(closed ? {} : {reveal: 1})}));
    if (epoch !== view.epoch || !data.rows.length) return;
    if (data.opened !== undefined) {
      if (!view.turned.delete(data.opened)) view.turned.add(data.opened);
      view.epoch++;
      view.pages.clear();
      view.stale.clear();
    }
    view.touched = true;
    view.matched = data.matched;
    logList.setCount(data.matched);
    logList.scrollTo(data.from - Math.floor(logList.visible / 3));
    view.position = data.from;
    view.selected = nameOf(data.rows[0]);
    logList.schedule();
    if (open && Array.isArray(data.rows[0])) inspect(view.selected);
  } catch (error) {
    formError(error.message);
  }
}

function visibleSpan() {
  const first = Math.floor(logList.top);
  const last = Math.min(logList.count, Math.ceil(logList.top + logList.visible)) - 1;
  const from = rowAt(first), to = rowAt(last);
  if (!from || !to) return null;
  return [Array.isArray(from) ? from[0] : from.first, Array.isArray(to) ? to[0] + 1 : to.open ? to.first + 1 : to.end];
}

const bar = new RunBar({
  canvas: $('trace'), tip: $('trace-tip'), cursor: $('cursor'), inView: $('in-view'), before: $('veil-before'), after: $('veil-after'),
}, {
  sign,
  select: selectSpan,
  async jump(first, end, kind) {
    if (!view.id) return;
    if (view.span && (first < view.span[0] || first >= view.span[1])) selectSpan(null);
    let line = first;
    if (kind && end - first > 1) {
      try {
        const data = await getJson(eventsQuery({at: first, count: 1, kinds: kind}, true));
        if (data.rows.length && data.rows[0][0] < end) line = data.rows[0][0];
      } catch (error) {
        formError(error.message);
        return;
      }
    }
    jumpTo(line, false, line === first && !kind);
  },
  async lineText(line) {
    for (const rows of view.pages.values())
      for (const row of rows) if (Array.isArray(row) && row[0] === line) return readable(row[1].replace(/^\[[^\]]*\] +/, ''));
    const ticket = this.asked = {};
    await this.asking;
    if (ticket !== this.asked || !view.id) return '';
    const answer = getJson(eventsQuery({at: line, count: 1}, true)).catch(() => ({rows: []}));
    this.asking = answer;
    const {rows} = await answer;
    return rows.length ? readable(rows[0][1].replace(/^\[[^\]]*\] +/, '')) : '';
  },
});

// made by Prostone - leakd.fr
async function madeUp(state) {
  if (!state.result.supposed || !state.result.counts.HINT) return null;
  const items = [];
  let more = 0;
  try {
    const data = await getJson('/api/runs/' + state.id + '/events?kinds=HINT&count=200');
    for (const [line, text, supposed] of data.rows) {
      if (!supposed) continue;
      const said = readable(parseLine(text).message);
      const object = /^supposed ((?:game|workspace)\..*?) \(([^()]*)\): (.*)$/.exec(said);
      const rest = /^and (\d+) more things supposed$/.exec(said);
      if (object) items.push({line, name: object[1].replace(/^game\./, ''), what: object[2], why: object[3]});
      else if (rest) more = Number(rest[1]);
      else if (said.startsWith('supposed ')) items.push({line, name: said.slice(9), what: '', why: ''});
    }
  } catch {  }
  return items.length ? {items, more} : null;
}

async function emptyDownload(state) {
  if (state.options.internet || state.options.mode === 'fetch' || !info?.internet || !state.result.counts.HINT) return null;
  try {
    const data = await getJson('/api/runs/' + state.id + '/events?' + new URLSearchParams({kinds: 'HINT', count: 1, q: 'a download was answered with nothing'}));
    const said = data.rows.length ? /^a download was answered with nothing.*?: (\S+) \(/.exec(readable(parseLine(data.rows[0][1]).message)) : null;
    return said && said[1];
  } catch {
    return null;
  }
}

function offerInternet(address) {
  $('again').hidden = !address;
  $('again-run').hidden = false;
  if (!address) return;
  $('again-why').textContent = 'It asked for ' + (address.length > 90 ? address.slice(0, 89) + '…' : address) + ' and got nothing: the internet was off';
  $('again-run').textContent = sent && sent.id === result.id ? 'Run again with internet' : 'Turn the internet on';
}

$('again-run').addEventListener('click', () => {
  if (busy) return;
  formError();
  $('internet').checked = true;
  $('internet').dispatchEvent(new Event('change'));
  if (sent && result && sent.id === result.id) {
    const params = new URLSearchParams(sent.params);
    params.set('internet', '1');
    return start(params, sent.body);
  }
  $('again-why').textContent = 'The internet is on: run the script again';
  $('again-run').hidden = true;
});

// LeakD Env Logger
$('supposed-panel').addEventListener('beforetoggle', event => {
  if (event.newState !== 'open') return;
  const from = $('supposed').getBoundingClientRect(), panel = $('supposed-panel');
  const left = Math.max(12, Math.min(from.left, innerWidth - 572));
  panel.style.top = from.bottom + 8 + 'px';
  panel.style.left = left + 'px';
  panel.style.maxHeight = Math.max(200, innerHeight - from.bottom - 24) + 'px';
});

function showMadeUp(made) {
  const button = $('supposed');
  button.hidden = !made;
  if (!made) return;
  const {items, more} = made, others = items.length + more - 1;
  button.replaceChildren(sign('supposed'), items[0].name + (others ? ' and ' + plural(others, 'other') + ' were' : ' was') + ' made up');
  $('supposed-items').replaceChildren(...items.map(item => {
    const entry = el('li'), open = el('button');
    open.type = 'button';
    open.append(el('span', '', item.name), el('span', '', item.what), el('span', '', item.why ? item.why.replace(/^./, c => c.toUpperCase()) : ''));
    open.addEventListener('click', () => {
      $('supposed-panel').hidePopover();
      view.hidden.delete('HINT');
      refilter();
      jumpTo(item.line, true);
    });
    entry.append(open);
    return entry;
  }), ...(more ? [el('li', '', 'And ' + plural(more, 'more thing'))] : []));
}

const finishedBar = state => ({supposed: state.supposed, firstError: state.result.firstError, tone: (OUTCOMES[state.result.status] || ['', 'bad'])[1]});

async function showFetched(state) {
  if (view.id !== state.id) openLog(state.id);
  view.live = false;
  result = state;
  const r = state.result;
  showOnly('book');
  $('book').classList.add('fetching');
  $('book').classList.remove('running');
  for (const id of ['stop', 'said', 'supposed', 'status-note', 'zip-warning']) $(id).hidden = true;
  setOutcome(...(OUTCOMES[r.status] || ['Unknown', 'bad']));
  $('fact-time-name').textContent = 'Time';
  $('fact-time').textContent = r.seconds.toFixed(1) + ' s';
  $('fact-build-box').hidden = !state.build;
  $('fact-build').textContent = state.build || '';
  $('fact-files-box').hidden = false;
  $('fact-files').textContent = count.format(r.files.fetched);
  $('status-detail').classList.toggle('ours', !r.detail || r.status === 'stopped');
  $('status-detail').textContent = readable(r.detail);
  $('dl-zip').href = '/api/runs/' + state.id + '/fetched/zip';
  $('downloads').hidden = $('dl-zip').hidden = !r.files.fetched;
  $('tab-files').hidden = $('tab-files').disabled = false;
  selectTab('files');
  loadFiles();
  try {
    const data = await getJson('/api/runs/' + state.id + '/events?count=500');
    if (result === state) showHappened(data.rows);
  } catch (error) {
    formError(error.message);
  }
}

// by LeakD
function showResult(state, made) {
  if (state.options.mode === 'fetch') return showFetched(state);
  $('book').classList.remove('fetching', 'running');
  const followed = view.id === state.id && view.live;
  if (!followed) openLog(state.id);
  view.live = logList.tail = false;
  result = state;
  const r = state.result;
  view.lines = r.lines;
  view.counts = r.counts;
  showOnly('book');
  $('stop').hidden = $('meter').hidden = $('meter-line').hidden = true;
  $('downloads').hidden = $('tab-script').disabled = $('tab-files').disabled = false;
  const [title, tone] = OUTCOMES[r.status] || ['Unknown', 'bad'];
  setOutcome(title, tone);
  tellOutcome(state);
  $('fact-time-name').textContent = 'Engine time';
  tellLines(state, r.lines);
  $('fact-time').textContent = r.seconds.toFixed(2) + ' s';
  $('fact-size').textContent = bytesText(r.files.log);
  $('fact-build-box').hidden = !state.build;
  $('fact-build').textContent = state.build || '';

  const detail = $('status-detail');
  detail.classList.toggle('ours', !r.detail || r.status === 'stopped');
  detail.textContent = readable(r.detail) || (state.duration < 1 ? 'Done at once' : 'Script clock: ' + spanText(state.duration));
  if (r.firstError !== null) {
    const show = el('button', 'link', 'Show the first error');
    show.type = 'button';
    show.addEventListener('click', () => {
      view.hidden.delete('ERROR');
      if (view.query) { view.query = ''; $('search').value = ''; }
      view.span = null;
      refilter();
      jumpTo(r.firstError, true);
    });
    detail.append(show);
  }

  const notes = [];
  if (r.logTruncated) notes.push('The log is full: later events are missing');
  $('status-note').textContent = notes.join('. ');
  $('status-note').hidden = !notes.length;
  showMadeUp(made);

// Discord: prostone_hel - leakd.fr
  const files = '/api/runs/' + state.id + '/files/';
  for (const [id, name, size] of [['dl-log', 'folded', r.files.log], ['dl-full', 'log', r.files.log], ['dl-jsonl', 'jsonl', r.files.jsonl], ['dl-script', 'script', r.files.script]]) {
    $(id).href = files + name;
    $(id).hidden = !size;
  }
  $('fact-files-box').hidden = $('dl-zip').hidden = $('tab-files').hidden = $('zip-warning').hidden = true;
  $('tab-windows').hidden = !r.counts.WINDOW;

  code.id = null;
  drawBar(state, finishedBar(state));
  buildChips(view.counts);
  if (followed) {
    const top = logList.top;
    for (const page of view.pages.keys()) view.stale.add(page);
    freshen().then(() => logList.scrollTo(view.touched ? top : 0));
  } else {
    fetchPage(0);
  }
  selectTab('log');
  if (!r.lines) logList.reset(0, 'The engine wrote no log');
  restoreView();
  setTimeout(() => { if (result === state) loadCode(); }, 50);
}

let inspected = null;

function closeInspector() {
  $('inspector').hidden = true;
  inspected = null;
  view.selected = null;
  logList.schedule();
}

function decodeText(value, name) {
  if (value[name] !== undefined) return {text: value[name], binary: false};
  if (value[name + '64'] === undefined) return null;
  const raw = atob(value[name + '64']);
  return {text: escaped(raw), binary: raw.length};
}

function escaped(raw) {
  let out = '';
  for (let i = 0; i < raw.length; i++) {
    const c = raw.charCodeAt(i);
    out += c >= 32 && c < 127 ? raw[i] : '\\' + String(c).padStart(3, '0');
  }
  return out;
}

// by LeakD - leakd.fr
async function wholeText(value) {
  const bytes = new Uint8Array(await (await request('/api/runs/' + view.id + '/texts/' + value.wt)).arrayBuffer());
  try {
    return new TextDecoder('utf-8', {fatal: true, ignoreBOM: true}).decode(bytes);
  } catch {
    let raw = '';
    for (let i = 0; i < bytes.length; i += 8192) raw += String.fromCharCode(...bytes.subarray(i, i + 8192));
    return escaped(raw);
  }
}

const longText = text => el('pre', 'long', readable(text.slice(0, 100000)));

function valueNode(value, depth, budget) {
  const node = el('div', 'value');
  const type = value.ty || 'nil';
  const note = (label, extra) => {
    const span = el('span', 'type', label);
    if (extra) span.append(extra);
    node.append(span);
  };
  if (type === 'string' || type === 'buffer') {
    const data = decodeText(value, 's') || {text: '', binary: false};
    const size = value.len || data.text.length;
    let label = type + ', ' + plural(size, 'byte');
    if (data.binary !== false) label += ', not text: other bytes shown as \\ddd';
    if (value.tr) label += value.wt ? ', its beginning: Copy takes all of it' : ', cut in the log';
    const copy = el('button', 'link', 'Copy');
    copy.type = 'button';
    copy.addEventListener('click', async () => copyText(copy, value.wt ? await wholeText(value).catch(() => data.text) : data.text));
    note(label, data.text ? copy : null);
    if (data.text) node.append(longText(data.text));
    return node;
  }
  const text = decodeText(value, 'text');
  if (type === 'table' && value.e && depth < 4) {
    note('table' + (text && text.text ? ' ' + text.text : '') + (value.same ? ', unchanged' : ''));
    const list = el('div', 'parts');
    for (const [key, item] of value.e) {
      if (budget.left-- <= 0) {
        list.append(el('span', 'label', ''), el('span', 'type', 'More entries in the JSON Lines file'));
        break;
      }
      const name = decodeText(key, 's') || decodeText(key, 'text');
      list.append(el('span', 'label', name ? name.text : String(key.n !== undefined ? key.n : 0)), valueNode(item, depth + 1, budget));
    }
    node.append(list);
    return node;
  }
  let shown = text ? text.text : '';
  if (type === 'number' && !shown) shown = String(value.n || 0);
  if (type === 'table' && !shown) shown = value.tr ? '{...}' : '{}';
  if (type === 'Instance') {
    const cls = decodeText(value, 's');
    node.append(el('pre', '', shown));
    note(cls ? cls.text : 'Instance');
    return node;
  }
  node.append(el('pre', '', readable(shown || (type === 'nil' ? 'nil' : type))));
  return node;
}

// leakd.fr
const PARTS = {
  ERROR: [['Error value'], ['Stack']],
  HTTP: [['URL', 'Request headers', 'Request body'], ['Response', 'Mode']],
  LOAD: [['Source'], ['Returned']],
  SET: [['New value'], []],
  STR: [['String'], []],
};

async function inspect(line) {
  view.selected = line;
  logList.schedule();
  const id = view.id;
  let data;
  try {
    data = await getJson('/api/runs/' + id + '/events/' + line + (view.live ? '?live=1' : ''));
  } catch (error) {
    formError(error.message);
    return;
  }
  if (view.selected !== line || view.id !== id) return;
  inspected = data.text;
  $('inspector').hidden = false;
  $('inspector-title').textContent = 'Line ' + count.format(line + 1);
  const body = $('inspector-body');
  body.replaceChildren(el('pre', '', readable(data.text)));
  body.scrollTop = 0;

  let record = null;
  if (data.record && !data.recordTruncated) {
    try { record = JSON.parse(data.record); } catch {  }
  }
  const parts = el('div', 'parts');
  const add = (label, node) => parts.append(el('span', 'label', label), node);
  if (record) {
    const budget = {left: 200};
    const target = decodeText(record, 'target');
    const [argNames, resultNames] = PARTS[record.k] || [[], []];
    if (record.recv && record.recv.ty) add('On', valueNode(record.recv, 0, budget));
    else if (target) add('Target', el('pre', '', target.text));
    (record.args || []).forEach((value, i) => add(argNames[i] || 'Argument ' + (i + 1), valueNode(value, 0, budget)));
    (record.results || []).forEach((value, i) => add(resultNames[i] || 'Result ' + (i + 1), valueNode(value, 0, budget)));
    const message = decodeText(record, 'msg');
    if (message && record.k !== 'PRINT' && record.k !== 'WARN' && !(record.k === 'ERROR' && record.args))
      add(record.k === 'HTTP' ? 'Method' : record.failed ? 'Failed with' : 'Message', el('pre', '', readable(message.text)));
    if (record.supposed) {
      const said = el('span', 'type');
      said.append(sign('supposed'), ' About something made up for this run: this place does not hold it');
      add('Made up', said);
    }
    if (record.synth) add('Origin', el('span', 'type', 'Run by the explorer, which fires callbacks the script registered'));
  } else if (data.record) {
    add('Record', el('span', 'type', 'Too large to show here. It is in the JSON Lines file'));
  }
  if (parts.childNodes.length) body.append(parts);
  logList.schedule();
}

// by Prostone
for (const kind of ['wheel', 'pointerdown', 'keydown']) $('log').addEventListener(kind, () => { view.touched = true; }, {passive: true});

function choose(position) {
  const item = rowAt(position);
  if (!item) return;
  logList.stuck = false;
  view.position = position;
  if (Array.isArray(item)) return inspect(item[0]);
  closeInspector();
  view.selected = nameOf(item);
  logList.schedule();
}

$('log').addEventListener('click', event => {
  const row = event.target.closest('.row');
  if (!row || row.classList.contains('loading') || !window.getSelection().isCollapsed) return;
  const position = Number(row.dataset.index), item = rowAt(position);
  choose(position);
  if (item && !Array.isArray(item)) turnFold(item.first);
});

$('log').addEventListener('keydown', event => {
  if (!view.id) return;
  const here = rowAt(view.position), fold = here && !Array.isArray(here) ? here : null;
  if (fold && (event.key === 'Enter' || event.key === ' ' || (event.key === 'ArrowRight' && !fold.open) || (event.key === 'ArrowLeft' && fold.open)) && !event.ctrlKey) {
    event.preventDefault();
    return turnFold(fold.first);
  }
  if (event.key === 'ArrowLeft' && here && here[3]) {
    let up = view.position;
    while (up > 0 && Array.isArray(rowAt(up))) up--;
    if (rowAt(up)) {
      event.preventDefault();
      logList.reveal(up);
      choose(up);
    }
    return;
  }
  const step = event.key === 'ArrowDown' ? 1 : event.key === 'ArrowUp' ? -1 : 0;
  if (!step) return;
  event.preventDefault();
  let position = view.position < 0 ? Math.floor(logList.top) : view.position + step;
  position = Math.max(0, Math.min(logList.count - 1, position));
  logList.reveal(position);
  choose(position);
});

// made by Prostone - leakd.fr
$('inspector-close').addEventListener('click', closeInspector);
$('inspector-copy').addEventListener('click', event => { if (inspected !== null) copyText(event.currentTarget, inspected); });

async function copyText(button, text) {
  let done = true;
  try {
    await navigator.clipboard.writeText(text);
  } catch {
    done = false;
  }
  button.label ??= button.textContent;
  button.style.minWidth = button.offsetWidth + 'px';
  const said = el('span', 'said');
  if (done) said.append(sign('check'));
  said.append(done ? 'Copied' : 'Copy was blocked');
  button.replaceChildren(said);
  clearTimeout(button.back);
  button.back = setTimeout(() => {
    button.textContent = button.label;
    button.style.minWidth = '';
  }, 1500);
}

const PREVIEW = 4 * 1048576;
const code = {id: null, lines: [], states: []};
const codeList = new VirtualList($('code'), renderCodeRow);

const KEYWORDS = new Set(['and', 'break', 'continue', 'do', 'else', 'elseif', 'end', 'false', 'for', 'function', 'if', 'in', 'local', 'nil', 'not', 'or', 'repeat', 'return', 'then', 'true', 'until', 'while']);
const TOKEN = /(--\[(=*)\[)|(--.*)|(\[(=*)\[)|("(?:[^"\\]|\\.)*"?|'(?:[^'\\]|\\.)*'?|`(?:[^`\\]|\\.)*`?)|(\b(?:0[xX][\da-fA-F_]+|0[bB][01_]+|\d[\d_]*(?:\.\d*)?(?:[eE][+-]?\d+)?)\b)|([A-Za-z_]\w*)/g;

function highlight(line, open, pieces) {
  let at = 0;
  const push = (cls, text) => { if (pieces && text) pieces.push([cls, text]); };
  const close = (from) => {
    const end = line.indexOf(']' + open.level + ']', from);
    const stop = end < 0 ? line.length : end + open.level.length + 2;
    push(open.cls, line.slice(at, stop));
    at = stop;
    if (end >= 0) open = null;
  };
  if (open) close(0);
  while (!open && at < line.length) {
    TOKEN.lastIndex = at;
    const match = TOKEN.exec(line);
    if (!match) break;
    push('', line.slice(at, match.index));
    at = match.index;
    if (match[1] !== undefined || match[4] !== undefined) {
      open = match[1] !== undefined ? {cls: 'tok-comment', level: match[2]} : {cls: 'tok-string', level: match[5]};
      close(match.index + match[0].length);
      continue;
    }
    const cls = match[3] ? 'tok-comment' : match[6] ? 'tok-string' : match[7] ? 'tok-number' : KEYWORDS.has(match[8]) ? 'tok-keyword' : '';
    push(cls, match[0]);
    at = match.index + match[0].length;
  }
  if (at < line.length) push(open ? open.cls : '', line.slice(at));
  return open;
}

// LeakD Env Logger
function renderCodeRow(row, index) {
  renderSource(row, index, code);
}

function renderSource(row, index, text) {
  const key = text.id + ':' + index;
  if (row.key === key) return;
  row.key = key;
  row.className = 'row' + (index + 1 === text.marked ? ' selected' : '');
  const line = text.lines[index];
  const src = el('span', 'src');
  const pieces = [];
  highlight(line.length > 4000 ? line.slice(0, 4000) : line, text.states[index], pieces);
  for (const [cls, text] of pieces) src.append(cls ? el('span', cls, text) : text);
  if (line.length > 4000) src.append(el('span', 'tok-comment', ' … ' + count.format(line.length - 4000) + ' more characters in the file'));
  const whole = el('span', 'line');
  whole.append(el('span', 'ln', String(index + 1)), src);
  row.replaceChildren(whole);
}

function takeSource(text, source) {
  text.lines = source.split('\n');
  if (text.lines.length > 1 && text.lines[text.lines.length - 1] === '') text.lines.pop();
  text.states = [];
  let open = null, widest = 0;
  for (const line of text.lines) {
    text.states.push(open);
    if (open || line.includes('[[') || line.includes('[=')) open = highlight(line, open, null);
    widest = Math.max(widest, Math.min(line.length, 4000));
  }
  return widest;
}

async function loadCode() {
  if (!result || code.id === result.id) return;
  const id = result.id;
  const size = result.result.files.script;
  code.id = id;
  code.lines = [];
  code.states = [];
  codeList.reset(0);
  $('code-copy').disabled = !size;
  if (!size) {
    $('code-note').textContent = '';
    codeList.reset(0, 'No script was rebuilt: the engine stopped before writing it');
    return;
  }
  $('code-note').textContent = 'Loading…';
  try {
    const options = size > PREVIEW ? {headers: {Range: 'bytes=0-' + (PREVIEW - 1)}} : {};
    const text = await (await request('/api/runs/' + id + '/files/script?view=1', options)).text();
    if (code.id !== id) return;
    const widest = takeSource(code, text);
    $('code-note').textContent = size > PREVIEW ? 'Showing the first ' + bytesText(PREVIEW) + ' of ' + bytesText(size) : plural(code.lines.length, 'line');
    codeList.reset(code.lines.length);
    codeList.widen(widest + 12);
  } catch (error) {
    code.id = null;
    $('code-note').textContent = error.message;
  }
}

// by LeakD
$('code-copy').addEventListener('click', async event => {
  const button = event.currentTarget;
  try {
    const text = await (await request('/api/runs/' + result.id + '/files/script?view=1')).text();
    await copyText(button, text);
  } catch (error) {
    formError(error.message);
  }
});

const kept = {id: null, index: null, file: null, wanted: 0};
const fileText = {id: null, lines: [], states: [], marked: 0};
const fileList = new VirtualList($('file-code'), (row, index) => renderSource(row, index, fileText));

const fileUrl = id => '/api/runs/' + kept.id + '/fetched/' + id;

function shortName(file) {
  const number = String(file.number).padStart(3, '0');
  if (file.origin === 'input') return number + ' what you gave';
  if (!file.url) return number + ' ' + (file.label || (file.file || 'not kept').replace(/^(data\/)?\d+_/, ''));
  const parts = file.url.replace(/^\w+:\/\//, '').replace(/[?#].*$/, '').split('/').filter(Boolean);
  return number + ' ' + (parts.length > 3 ? parts.slice(-2).join('/') : parts.join('/'));
}

function outcomeOf(file) {
  const times = n => n > 1 ? ' ' + count.format(n) + ' times' : '';
  if (!file.code) return ['idle', file.origin === 'queue' ? 'queued for a teleport, not run' : 'downloaded, not run'];
  if (!file.compiled) return ['failed', file.note || 'does not compile'];
  if (!file.executed) return ['idle', 'loaded, not run'];
  return [file.error ? 'failed' : 'ran', 'ran' + times(file.runs) + (file.error ? ', raised an error' : '')];
}

const askedBy = by => by && by.file !== null ? 'line ' + count.format(by.line) + ' of ' + shortName(kept.index.files[by.file]) : 'a place not known';

function fileButton(file) {
  let [tone, how] = outcomeOf(file);
  if (kept.index.main === file.id) how = 'main script, ' + how;
  const by = file.code ? file.loadedBy : file.requestedBy;
  const button = el('button', 'file ' + tone);
  button.type = 'button';
  button.dataset.id = file.id;
  button.disabled = !file.file;
  button.title = file.url || file.file || '';
  button.append(el('span', 'tick'), el('span', 'name', shortName(file)), el('span', 'size', bytesText(file.size)),
    el('span', 'how', how + (by && by.file !== null && by.line ? (file.code ? ', loaded' : ', asked for') + ' at line ' + count.format(by.line) : '')));
  button.addEventListener('click', () => openFile(file.id));
  return button;
}

// Discord: prostone_hel - leakd.fr
function fileTree(files) {
  const below = new Map();
  for (const file of files) {
    const by = file.loadedBy ? file.loadedBy.file : null;
    const parent = by !== file.id && files.some(f => f.id === by) ? by : -1;
    if (!below.has(parent)) below.set(parent, []);
    below.get(parent).push(file);
  }
  const placed = new Set();
  const list = (parent, depth) => {
    const items = (below.get(parent) || []).filter(file => !placed.has(file.id));
    if (!items.length) return null;
    const node = el('ul');
    for (const file of items) {
      placed.add(file.id);
      const item = el('li');
      item.append(fileButton(file));
      const inner = depth < 40 ? list(file.id, depth + 1) : null;
      if (inner) item.append(inner);
      node.append(item);
    }
    return node;
  };
  const roots = [list(-1, 0)].filter(Boolean);
  for (const file of files)
    if (!placed.has(file.id)) { placed.add(file.id); const node = el('ul'), item = el('li'); item.append(fileButton(file)); node.append(item); roots.push(node); }
  return roots;
}

function exchange(item) {
  const box = el('details'), all = el('pre', 'url');
  const parts = [];
  const part = (title, text, size) => {
    if (text) parts.push(title + (size > text.length ? ', the first ' + count.format(text.length) + ' of ' + count.format(size) + ' bytes' : '') + '\n' + text);
  };
  const headers = item.headers || {};
  part('Headers', (Array.isArray(headers) ? headers : Object.entries(headers)).map(pair => Array.isArray(pair) ? pair.join(': ') : pair.name + ': ' + pair.value).join('\n'), 0);
  part('Sent', item.body, item.bodySize);
  part('Answer', item.answer, item.answerSize);
  if (!parts.length) return null;
  all.textContent = parts.join('\n\n');
  box.append(el('summary', 'link', 'Show the whole exchange'), all);
  return box;
}

// by LeakD - leakd.fr
function askedList(items, describe) {
  return items.map(item => {
    const node = el('div', 'asked');
    describe(node, item);
    return node;
  });
}

async function loadFiles() {
  const id = result.id;
  kept.id = id;
  kept.index = null;
  kept.file = null;
  $('files').replaceChildren();
  showFile(null);
  let index;
  try {
    index = await getJson('/api/runs/' + id + '/fetched');
  } catch (error) {
    if (kept.id === id) $('files').replaceChildren(el('p', 'asked', error.message));
    return;
  }
  if (kept.id !== id) return;
  kept.index = index;
  const nodes = [];
  const section = (title, items) => { if (items.length) nodes.push(el('h3', '', title), ...items); };
  const code = index.files.filter(file => file.code), main = index.files[index.main];
  if (result.result.status === 'finished' && index.ending) setOutcome(index.ending.replace(/^./, c => c.toUpperCase()), index.ending === 'all fetched' ? 'ok' : 'warn');
  if (main) section('Main script', [fileButton(main)]);
  const others = fileTree(code);
  if (main && others.length) nodes.push(el('h3', '', 'Who loaded whom'));
  nodes.push(...others);
  section('Downloaded or read, not run', index.files.filter(file => !file.code).map(fileButton));
  section('Not fetched', askedList(index.notFetched, (node, item) => {
    node.append(el('p', 'url', item.host), el('span', 'why', plural(item.count, 'request') + ' not sent. '));
    if (result.options.internet || !info?.internet) return;
    const allow = el('button', 'link', 'Turn the internet on');
    allow.type = 'button';
    allow.addEventListener('click', () => {
      setMode('fetch');
      if (!$('internet').checked) $('internet').click();
      $('run').focus();
    });
    node.append(allow);
  }));
  if (index.waitsFor) nodes.push(el('p', 'asked strong', 'The main script was not reached: ' + shortName(index.files[index.waitsFor.file]) + ' asks its server with ' +
    index.waitsFor.method + ' first, which was not sent' + (index.waitsFor.needsKey ? ': this link needs a key' : '')));
  if (index.posting) nodes.push(el('p', 'asked', index.posting.notice.replace(/^./, c => c.toUpperCase())));
  section('Sent by POST', askedList(index.posted || [], (node, item) => {
    node.append(el('p', 'url', item.method + ' ' + item.url), el('p', 'why', (item.status ? 'Answered ' + item.status : item.error || 'No answer') + ', asked by ' + askedBy(item.requestedBy)));
    const whole = exchange(item);
    if (whole) node.append(whole);
  }));
  section('Your key', askedList(index.keys || [], (node, key) => {
    const went = (index.carriedKey || []).filter(c => c.key === key.name);
    node.append(el('p', 'url', key.name), el('span', 'why', ({argument: 'given to the chunk', address: 'written in the address'}[key.given] || 'set as a global') + '. ' +
      (went.length ? went.map(c => (c.sent ? 'Went' : 'Would have gone') + ' to ' + c.method + ' ' + c.url + ', ' + c.where + (c.as === 'as it is' ? '' : ' (' + c.as + ')')).join('. ')
        : 'Not seen in any request, as it is, encoded or hashed. A loader can send it scrambled')));
  }));
  section('What the servers said', askedList(index.answers || [], (node, item) =>
    node.append(el('p', 'url', item.message || String(item.status)), el('span', 'why', item.url + (item.accepted ? ', accepted' : item.refusal ? ', refused' + (item.refusal === 'refused' ? '' : ': ' + item.refusal) : '')))));
  section('Warnings', askedList(index.warnings || [], (node, item) =>
    node.append(el('p', 'url', item.message), el('span', 'why', 'by ' + shortName(index.files[item.file])))));
  const holders = index.files.filter(file => file.holdsKey);
  section('These files hold your key: do not share them', holders.map(fileButton));
  $('zip-warning').hidden = !holders.length;
  section('The player was kicked', askedList(index.kicks || [], (node, item) =>
    node.append(el('p', 'url', item.message || 'without a reason'), el('span', 'why', 'by ' + (item.file === null ? 'the script' : shortName(index.files[item.file]))))));
  section('Failed', askedList(index.failed, (node, item) =>
    node.append(el('p', 'url', item.url), el('span', 'why', (item.status ? item.status + ' ' : '') + item.error + ', asked by ' + askedBy(item.requestedBy)))));
  section('Not sent', askedList(index.notSent, (node, item) =>
    node.append(el('p', 'url', item.method + ' ' + item.url), el('span', 'why', plural(item.count, 'time') + ', asked by ' + askedBy(item.requestedBy) +
      (item.body ? '. It would have sent: ' + item.body.slice(0, 600) : '')))));
  section('Written in this code, not requested', askedList(index.notRequested, (node, url) => node.append(el('p', 'url', url))));
  section(result.options.proxy ? 'Contacted, through the proxy' : 'Contacted: they saw your IP address', askedList(index.contacted, (node, host) => node.append(el('p', 'url', host))));
  if (!index.finished) nodes.unshift(el('p', 'asked', 'The run was cut short'));
  $('files').replaceChildren(...nodes);
  const first = code.find(file => file.id === index.main && file.file) || code.find(file => file.origin !== 'input' && file.file) || code[0];
  if (first && first.file) openFile(first.id);
}

// leakd.fr
function showFile(file) {
  $('file-title').textContent = file ? file.file : 'No file chosen';
  $('file-copy').disabled = !file;
  $('file-download').hidden = !file;
  $('file-key').hidden = !(file && file.holdsKey);
  const from = $('file-origin'), facts = $('file-facts'), error = $('file-error');
  from.textContent = facts.textContent = '';
  error.hidden = !(file && file.error);
  error.textContent = file && file.error || '';
  if (!file) return;
  $('file-download').href = fileUrl(file.id);
  const by = file.code ? file.loadedBy : file.requestedBy;
  from.textContent = file.url || {input: 'What you gave', built: 'Put together by the script', file: 'A file of the script, ' + file.label,
    queue: 'Queued for after a teleport', asset: file.label, module: 'Module ' + file.label}[file.origin] || '';
  if (by && by.file !== null) {
    const show = el('button', 'link', 'Loaded by ' + askedBy(by));
    show.type = 'button';
    show.addEventListener('click', () => openFile(by.file, by.line));
    from.append(' ', show);
  }
  facts.textContent = [outcomeOf(file)[1], bytesText(file.size), file.url ? 'HTTP ' + file.status : '', 'SHA-256 ' + file.sha256].filter(Boolean).join(', ');
}

async function openFile(id, line) {
  const file = kept.index.files[id];
  if (!file || !file.file) return;
  kept.file = id;
  const ticket = ++kept.wanted;
  for (const button of $('files').querySelectorAll('.file')) button.setAttribute('aria-current', String(Number(button.dataset.id) === id));
  showFile(file);
  fileText.id = null;
  fileText.lines = [];
  fileList.reset(0, 'Loading…');
  let text;
  try {
    const options = file.size > PREVIEW ? {headers: {Range: 'bytes=0-' + (PREVIEW - 1)}} : {};
    text = await (await request(fileUrl(id) + '?view=1', options)).text();
  } catch (error) {
    if (ticket === kept.wanted) fileList.reset(0, error.message);
    return;
  }
  if (ticket !== kept.wanted) return;
  fileText.id = kept.id + '/' + id + '/' + (line || 0);
  fileText.marked = line || 0;
  const widest = takeSource(fileText, text);
  if (file.size > PREVIEW) $('file-facts').append(', showing the first ' + bytesText(PREVIEW));
  fileList.reset(fileText.lines.length);
  fileList.widen(widest + 12);
  if (line) fileList.scrollTo(line - 1 - Math.floor(fileList.visible / 3));
}

// by Prostone
$('file-copy').addEventListener('click', async event => {
  const button = event.currentTarget;
  if (kept.file === null) return;
  try {
    await copyText(button, await (await request(fileUrl(kept.file) + '?view=1')).text());
  } catch (error) {
    formError(error.message);
  }
});

$('files').addEventListener('keydown', event => {
  if (event.key !== 'ArrowDown' && event.key !== 'ArrowUp') return;
  const buttons = [...$('files').querySelectorAll('.file:not(:disabled)')];
  const next = buttons[buttons.indexOf(document.activeElement) + (event.key === 'ArrowDown' ? 1 : -1)];
  if (!next) return;
  event.preventDefault();
  next.focus();
  openFile(Number(next.dataset.id));
});

const shownWindows = {id: null};
const WINDOW_ROWS = 2000, WINDOW_WIDE = 380, WINDOW_HIGH = 460;

async function loadWindows() {
  if (!result || shownWindows.id === result.id) return;
  const id = shownWindows.id = result.id, place = $('windows');
  place.replaceChildren(el('p', 'windows-note', 'Loading…'));
  try {
    const rows = [];
    while (rows.length < WINDOW_ROWS) {
      const data = await getJson('/api/runs/' + id + '/events?' + new URLSearchParams({kinds: 'WINDOW', from: rows.length, count: 200}));
      rows.push(...data.rows);
      if (!data.rows.length || rows.length >= data.matched) break;
    }
    if (shownWindows.id !== id) return;
    const windows = [];
    for (const [line, text] of rows) {
      const said = text.slice(text.indexOf(' WINDOW ') + 8), depth = (said.length - said.trimStart().length) / 2;
      if (!depth || !windows.length) windows.push({line, title: readable(said), lines: []});
      else windows[windows.length - 1].lines.push({line, depth, text: readable(said.trim())});
    }
    place.replaceChildren(...windows.map(window => windowView(id, window)));
  } catch (error) {
    if (shownWindows.id !== id) return;
    shownWindows.id = null;
    place.replaceChildren(el('p', 'windows-note', error.message));
  }
}

// made by Prostone - leakd.fr
const CONTROL = /^(button|toggle|slider|dropdown|list|tab|key|text box)\b(.*)$/;

function windowView(id, window) {
  const view = el('section', 'window'), tree = el('ul', 'window-tree'), board = el('div', 'board');
  view.append(el('h3', '', window.title));
  const lines = window.lines.map(({line, depth, text}, n) => {
    const item = el('li', ''), kind = CONTROL.exec(text), show = el('button', 'link', String(line + 1));
    item.style.setProperty('--depth', Math.min(depth, 12));
    if (kind) item.append(el('span', 'window-kind', kind[1]), kind[2]);
    else item.append(text);
    show.type = 'button';
    show.title = 'Show in the log';
    show.addEventListener('click', () => { selectTab('log'); jumpTo(line, true); });
    item.addEventListener('pointerenter', () => light(n));
    item.addEventListener('pointerleave', () => light(-1));
    item.append(show);
    return item;
  });
  tree.append(...lines);
  let boxes = [];
  const light = n => { for (const box of boxes) box.classList.toggle('lit', box.line === n); };
  const body = el('div', 'window-body');
  body.append(tree, board);
  view.append(body);
  getJson('/api/runs/' + id + '/events/' + window.line).then(data => {
    if (data.recordTruncated) return board.remove();
    boxes = drawWindow(board, JSON.parse(data.record), light, lines);
    if (!boxes.length) board.remove();
  }).catch(() => board.remove());
  return view;
}

function drawWindow(board, record, light, lines) {
  const entry = value => Object.fromEntries((value.e || []).map(([key, item]) => [key.s, item]));
  const list = (record.args?.[0]?.e || []).slice(0, 400).map(([, item]) => {
    const {x, y, w, h, c, t, n} = entry(item), number = value => Math.max(-1e5, Math.min(1e5, Number(value?.n) || 0));
    return {x: number(x), y: number(y), w: number(w), h: number(h), line: number(n), color: /^#[0-9a-f]{6}$/.test(c?.s) ? c.s : '', text: t ? decodeText(t, 's')?.text || '' : ''};
  }).filter(box => box.w > 1 && box.h > 1);
  if (!list.length) return [];
  const whole = list.filter(box => box.color).reduce((most, box) => box.w * box.h > most.w * most.h ? box : most, list[0]);
  const scale = Math.min(WINDOW_WIDE / whole.w, WINDOW_HIGH / whole.h, 1);
  board.style.width = whole.w * scale + 'px';
  board.style.height = whole.h * scale + 'px';
  return list.filter(box => box.x < whole.x + whole.w && box.y < whole.y + whole.h && box.x + box.w > whole.x && box.y + box.h > whole.y).map(box => {
    const node = el('div', 'box');
    node.line = box.line;
    node.style.left = (box.x - whole.x) * scale + 'px';
    node.style.top = (box.y - whole.y) * scale + 'px';
    node.style.width = box.w * scale + 'px';
    node.style.height = box.h * scale + 'px';
    if (box.color) node.style.backgroundColor = box.color;
    if (box.text) {
      node.append(el('span', '', readable(box.text)));
      node.style.fontSize = Math.max(6, Math.min(12, box.h * scale * .62)) + 'px';
    }
    node.addEventListener('pointerenter', () => { light(box.line); lines[box.line]?.classList.add('lit'); });
    node.addEventListener('pointerleave', () => { light(-1); lines[box.line]?.classList.remove('lit'); });
    board.append(node);
    return node;
  });
}

// LeakD Env Logger
const TABS = ['files', 'log', 'windows', 'script'];
let tabShown = 'log';

function selectTab(name) {
  tabShown = name;
  for (const tab of TABS) {
    const chosen = tab === name;
    $('tab-' + tab).setAttribute('aria-selected', String(chosen));
    $('tab-' + tab).tabIndex = chosen ? 0 : -1;
    $('panel-' + tab).hidden = !chosen;
  }
  $('every-field').hidden = name !== 'log';
  underline();
  if (name === 'script') loadCode().then(() => codeList.layout());
  else if (name === 'files') fileList.layout();
  else if (name === 'windows') loadWindows();
  else logList.layout();
}

function underline() {
  const tab = $('tab-' + tabShown);
  if (tab.offsetWidth) $('tab-line').style.transform = 'translateX(' + tab.offsetLeft + 'px) scaleX(' + tab.offsetWidth / 100 + ')';
}

for (const tab of TABS) {
  $('tab-' + tab).addEventListener('click', () => selectTab(tab));
  $('tab-' + tab).addEventListener('keydown', event => {
    if (event.key !== 'ArrowLeft' && event.key !== 'ArrowRight') return;
    const shown = TABS.filter(name => !$('tab-' + name).hidden);
    const other = shown[(shown.indexOf(tab) + (event.key === 'ArrowRight' ? 1 : shown.length - 1)) % shown.length];
    selectTab(other);
    $('tab-' + other).focus();
  });
}

window.addEventListener('keydown', event => {
  if (event.key === 'Enter' && (event.ctrlKey || event.metaKey)) {
    event.preventDefault();
    run();
  } else if (event.key === 'Escape' && !document.querySelector(':popover-open')) {
    if (!$('inspector').hidden) closeInspector();
    else if (view.span) selectSpan(null);
  } else if (event.key === '/' && view.id && !$('tab-log').hidden && !$('book').classList.contains('fetching') && !/^(INPUT|TEXTAREA)$/.test(document.activeElement.tagName)) {
    event.preventDefault();
    selectTab('log');
    $('search').focus();
  }
});

// by LeakD
function openFromAddress() {
  const id = location.hash.slice(1);
  if (/^[0-9a-f]{32}$/.test(id) && !busy && !(result && result.id === id && !$('book').hidden)) follow(id, true);
}
window.addEventListener('hashchange', openFromAddress);

let glassFrame = 0;
const FADE = 64;

function placeGlass() {
  cancelAnimationFrame(glassFrame);
  glassFrame = requestAnimationFrame(() => {
    const lines = source.card ? Infinity : script.value.split('\n').length;
    const tall = Math.min(lines * 20 + 24 - script.scrollTop, script.clientHeight || Infinity);
    if (Number.isFinite(tall)) script.style.setProperty('--tall', tall + 'px');
    const box = node => node.getBoundingClientRect(), left = box($('source')), editor = box($('editor')), foot = box($('foot'));
    const end = Number.isFinite(tall) && tall + FADE < editor.height ? editor.top + tall + FADE : foot.top;
    const right = box($('book').hidden ? $(fetching() ? 'empty-fetch' : 'empty') : $('output'));
    const boxes = [[0, scrollY > 0 ? box($('top')).top : 0, innerWidth, left.top], [left.left, left.top, left.right, end, end < foot.top ? FADE : 0],
      [left.left, foot.top, left.right, left.bottom], [right.left, right.top, right.right, right.bottom]];
    const seen = boxes.reduce((sum, [l, t, r, b]) => sum + Math.max(0, Math.min(r, innerWidth) - Math.max(l, 0)) * Math.max(0, Math.min(b, innerHeight) - Math.max(t, 0)), 0);
    Sky.glass(boxes, $('book').hidden ? seen / (innerWidth * innerHeight) : 1);
  });
}
for (const kind of ['input', 'scroll']) script.addEventListener(kind, placeGlass, {passive: true});
new ResizeObserver(placeGlass).observe($('source'));
new ResizeObserver(placeGlass).observe($('output'));
for (const id of ['empty', 'empty-fetch']) new ResizeObserver(placeGlass).observe($(id));
addEventListener('scroll', placeGlass, {passive: true});

function nameTheme() {
  const root = document.documentElement;
  $('theme-name').textContent = THEMES[root.dataset.theme][0];
  const style = getComputedStyle(root), read = name => style.getPropertyValue('--' + name).trim();
  document.querySelector('meta[name="theme-color"]').content = read('bg');
  Sky.veil(Number(read('cap')), Number(read('soft')));
}

function applyTheme(theme) {
  const root = document.documentElement;
  const change = () => {
    Look.wear(theme);
    nameTheme();
    bar.restyle();
    return Sky.set(theme);
  };
  const plain = !document.startViewTransition || matchMedia('(prefers-reduced-motion: reduce)').matches;
  if (plain || root.dataset.theme === theme) change();
  else document.startViewTransition(change).ready.catch(() => {});
}

// Discord: prostone_hel - leakd.fr
for (const [theme, [name, place]] of Object.entries(THEMES)) {
  const swatch = el('label', 'swatch'), input = el('input'), view = el('img');
  input.type = 'radio';
  input.name = 'theme';
  input.value = theme;
  input.checked = theme === document.documentElement.dataset.theme;
  input.autocomplete = 'off';
  input.addEventListener('change', () => { applyTheme(theme); Look.keep('theme', theme); });
  view.alt = '';
  view.loading = 'lazy';
  view.src = asset(theme + '-still.webp');
  swatch.append(input, view, el('b', '', name), el('span', '', place));
  $('swatches').append(swatch);
}
$('theme-panel').addEventListener('toggle', event => {
  if (event.newState === 'open') $('swatches').querySelector('input:checked').focus();
});
$('sky-moves').checked = document.documentElement.dataset.sky === 'moving';
$('sky-moves').addEventListener('change', () => {
  const value = $('sky-moves').checked ? 'moving' : 'still';
  document.documentElement.dataset.sky = value;
  Look.keep('sky', value);
  Sky.move(value === 'moving');
});

new ResizeObserver(underline).observe(document.querySelector('.tab-list'));
