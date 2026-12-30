// LeakD Env Logger - by Prostone - leakd.fr
'use strict';

const THEMES = {
  evening: ['Evening', 'Warm and dim, rests the eyes'],
  alps: ['Milky Way', 'High Alps, September'],
  ortler: ['Full moon', 'Königspitze, January'],
  smoky: ['Dusk', 'Smoky Mountains, July'],
  iceland: ['Aurora', 'Snæfellsnes, February'],
};

const asset = name => '/' + name + '?p=' + document.querySelector('meta[name="page"]').content;

const Look = {
  read(name) {
    try { return localStorage.getItem('rbxenv.' + name); } catch { return null; }
  },
  keep(name, value) {
    try { localStorage.setItem('rbxenv.' + name, value); } catch {  }
  },
  wear(theme) {
    const root = document.documentElement;
    root.dataset.theme = theme;
    root.style.setProperty('--still', 'url("' + asset(theme + '-still.webp') + '")');
  },
};

{
  const root = document.documentElement;
  const theme = Look.read('theme');
  Look.wear(Object.hasOwn(THEMES, theme) ? theme : 'alps');
  root.dataset.sky = Look.read('sky') === 'still' ? 'still' : 'moving';
  addEventListener('keydown', () => { root.dataset.input = 'keys'; }, true);
  addEventListener('pointerdown', () => { root.dataset.input = 'pointer'; }, true);
}
