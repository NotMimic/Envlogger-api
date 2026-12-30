// LeakD Env Logger - by Prostone - leakd.fr
'use strict';

const pageId = document.querySelector('meta[name="page"]').content;
const clock = new Intl.DateTimeFormat('en-GB', {hour: '2-digit', minute: '2-digit'});
const dayAndTime = new Intl.DateTimeFormat('en-GB', {day: 'numeric', month: 'short', year: 'numeric', hour: '2-digit', minute: '2-digit'});

let shownVersion = null;

function showVersion(version, engineFound = true) {
  const button = $('version-button');
  shownVersion = version || shownVersion;
  button.classList.toggle('bad', !version || !engineFound);
  if (!version) {
    button.textContent = 'Server not reachable';
    return;
  }
  button.textContent = !engineFound ? 'Engine missing' : version.build ? 'Build ' + version.build : 'Own build';
  $('version-title').textContent = version.build ? 'Build ' + version.build : 'A build started by hand';
  const news = {engine: 'the engine', server: 'the server', page: 'this page'};
  const parts = version.changed.map(part => news[part]).filter(Boolean);
  $('version-text').textContent = dayAndTime.format(version.timeMs) + '. ' +
    (parts.length ? 'New: ' + new Intl.ListFormat('en-GB').format(parts) + '. ' : '') +
    (version.build ? '' : 'It does not follow new builds. ') +
    (version.server === 'moving' ? 'Its server takes over once nothing runs. ' : '') +
    (version.server === 'kept' ? 'Its server did not start: the one before goes on. ' : '') +
    (version.sources.length ? 'Changed files:' : '');
  $('version-sources').replaceChildren(...version.sources.map(name => el('li', '', name)));
}

let leaving = 0;

function dropNotice() {
  clearTimeout(leaving);
  const notice = $('notice-place').firstElementChild;
  if (!notice) return;
  notice.classList.add('leaving');
  setTimeout(() => notice.remove(), 240);
}

function notify(version) {
  const otherPage = version.page !== pageId;
  const notice = el('div', 'notice');
  notice.append(sign('check'), el('p', '', 'Updated to build ' + version.build + ', ' + clock.format(version.timeMs)));
  if (version.server === 'kept') notice.querySelector('p').append('. Its server did not start: the one before goes on');
  if (otherPage) {
    const reload = el('button', 'btn', 'Reload page');
    reload.type = 'button';
    reload.addEventListener('click', reloadPage);
    notice.append(reload);
  }
  const shut = el('button', 'btn shut');
  shut.type = 'button';
  shut.setAttribute('aria-label', 'Dismiss');
  shut.append(sign('close'));
  shut.addEventListener('click', dropNotice);
  notice.append(shut);
  $('notice-place').replaceChildren(notice);
  clearTimeout(leaving);
  if (otherPage) return;
  const wait = () => { clearTimeout(leaving); leaving = setTimeout(dropNotice, 9000); };
  notice.addEventListener('pointerenter', () => clearTimeout(leaving));
  notice.addEventListener('pointerleave', wait);
  wait();
}

// by LeakD - leakd.fr
let told = null, missing = 0, stream = null;

function followServer() {
  if (stream || document.hidden) return;
  stream = new EventSource('/api/live');
  stream.addEventListener('version', event => {
    clearTimeout(missing);
    missing = 0;
    answersAgain();
    const version = JSON.parse(event.data), key = version.build + version.server.replace('moving', 'same');
    const news = told !== null && told !== key;
    showVersion(version);
    if (news || (told === null && version.page !== pageId)) {
      notify(version);
      loadInfo();
    }
    told = key;
  });
  stream.onerror = () => {
    missing ||= setTimeout(() => { missing = 0; showVersion(null); }, 3000);
    if (stream.readyState === EventSource.CLOSED) {
      clearTimeout(missing);
      missing = 0;
      stream = null;
      loadInfo();
      setTimeout(followServer, 5000);
    }
  };
}

document.addEventListener('visibilitychange', () => {
  if (!document.hidden) return followServer();
  stream?.close();
  stream = null;
});

const KEPT = 'rbxenv.draft';

async function reloadPage() {
  const state = {
    mode: modeValue(), context: contextValue(), timeout: $('timeout').value, open: $('options').open,
    fields: Object.fromEntries([...FIELDS, 'key', 'hwid'].map(id => [id, $(id).value])),
    checks: Object.fromEntries(['hookop', 'suppose'].map(id => [id, $(id).checked])),
    note: $('source-note').textContent, file: source.file && scriptBody() === source.file ? source.file.name : null,
    view: result && {id: result.id, tab: tabShown, top: logList.top, hidden: [...view.hidden], query: view.query, span: view.span,
      every: view.every, turned: [...view.turned]},
  };
  try {
    const {id} = await getJson('/api/draft', {
      method: 'POST',
      headers: {'Content-Type': 'application/octet-stream', 'X-Rbxenv': '1'},
      body: new Blob([JSON.stringify(state), '\n', scriptBody() || '']),
    });
    sessionStorage.setItem(KEPT, id);
  } catch (error) {
    if (script.value || source.card) return formError('The page was not reloaded, to keep your script: ' + error.message);
  }
  location.reload();
}

// leakd.fr
let pendingView = null;

async function takeDraft() {
  let id = null;
  try {
    id = sessionStorage.getItem(KEPT);
    sessionStorage.removeItem(KEPT);
  } catch {  }
  if (!id || !/^[0-9a-f]{32}$/.test(id)) return;
  let data;
  try {
    data = new Uint8Array(await (await request('/api/draft/' + id)).arrayBuffer());
  } catch {
    return;
  }
  const line = data.indexOf(10), body = data.subarray(line + 1);
  const state = JSON.parse(new TextDecoder().decode(data.subarray(0, line)));
  if (state.file !== null || body.length > LARGE) await takeFile(new File([body], state.file || 'script'), true);
  else script.value = new TextDecoder('utf-8', {ignoreBOM: true}).decode(body);
  sourceNote(source.card ? '' : state.note);
  document.querySelector('input[name="context"][value="' + (state.context === 'localscript' ? 'localscript' : 'executor') + '"]').checked = true;
  for (const [name, value] of Object.entries(state.fields)) if (value && $(name)) $(name).value = value;
  for (const [name, value] of Object.entries(state.checks)) if ($(name)) $(name).checked = value;
  $('timeout').value = state.timeout;
  $('options').open = state.open;
  setMode(state.mode);
  pendingView = state.view;
}

function restoreView() {
  const kept = pendingView;
  pendingView = null;
  if (!kept || kept.id !== result.id) return;
  view.hidden = new Set(kept.hidden);
  view.query = $('search').value = kept.query;
  view.span = kept.span;
  view.turned = new Set(kept.turned);
  if (kept.every) $('every').click();
  else if (view.hidden.size || view.query || view.span || view.turned.size) refilter();
  selectTab(kept.tab);
  logList.scrollTo(kept.top);
}

nameTheme();
showMode();
Sky.move(document.documentElement.dataset.sky === 'moving');
if (Sky.start($('sky'), document.documentElement.dataset.theme, on => document.documentElement.classList.toggle('sky-on', on))) placeGlass();
addEventListener('focus', loadInfo);
Promise.all([loadInfo(), takeDraft()]).then(() => {
  followServer();
  openFromAddress();
});

// by Prostone
