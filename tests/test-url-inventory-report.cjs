'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const root = path.resolve(__dirname, '..');
const reportPath = path.join(root, 'docs/url-inventory.html');
const dataPath = path.join(root, 'docs/url-inventory.json');

test('generated URL inventory is source-only, traceable, filtered and offline', () => {
  const html = fs.readFileSync(reportPath, 'utf8');
  const data = JSON.parse(fs.readFileSync(dataPath, 'utf8'));
  assert.equal(data.sourceOnly, true);
  assert.equal(data.archives.length, 0);
  assert.ok(data.apps.includes('TML'));
  assert.ok(data.catalog.some(entry => entry.app === 'TML'));
  assert.ok(data.catalog.some(entry => entry.app === 'TMS'));
  assert.ok(data.acquisitions.length >= 20);
  for (const app of data.apps) assert.ok(data.acquisitions.some(entry => entry.app === app), `acquisition summary missing ${app}`);
  assert.ok(data.acquisitions.some(entry => entry.category === 'offline RPM installation' && entry.value.includes('file:///run/install/media')));
  assert.ok(data.acquisitions.some(entry => entry.category === 'Fedora RPM repository' && entry.value.includes('dl.fedoraproject.org')));
  assert.ok(data.records.some(record => record.method === 'POST'));
  assert.ok(data.records.some(record => record.type === 'url' && /127\.0\.0\.1|localhost/.test(record.value)));
  for (const file of data.files) assert.doesNotMatch(file.path, /(?:^|\/)(?:docs|tests?|vendor|third_party)(?:\/|$)/i);
  for (const record of data.records) assert.doesNotMatch(record.path, /(?:^|\/)(?:docs|tests?|vendor|third_party)(?:\/|$)/i);
  for (const entry of data.catalog) for (const evidence of entry.evidence) {
    const source = fs.readFileSync(path.join(root, evidence.path), 'utf8').split(/\r?\n/);
    assert.ok(evidence.line > 0 && evidence.line <= source.length, `${evidence.path}:${evidence.line}`);
  }
  for (const entry of data.acquisitions) for (const evidence of entry.evidence) {
    const source = fs.readFileSync(path.join(root, evidence.path), 'utf8').split(/\r?\n/);
    assert.ok(evidence.line > 0 && evidence.line <= source.length, `${evidence.path}:${evidence.line}`);
  }
  assert.match(html, /connect-src 'none'/);
  assert.match(html, /id="search"/);
  assert.match(html, /id="app"/);
  assert.match(html, /id="type"/);
  assert.match(html, /HTTP method/);
  assert.match(html, /แหล่ง Source, Download และ RPM/);
  assert.match(html, /id="acqSearch"/);
  assert.match(html, /id="acqApp"/);
  assert.match(html, /id="acqCategory"/);
  assert.doesNotMatch(html, /<script\s+[^>]*src=/i);
  assert.doesNotMatch(html, /<link\s+[^>]*href="https?:/i);

  const payload = html.match(/<script id="audit-data" type="application\/json">([\s\S]*?)<\/script>/)[1];
  const script = html.match(/<script>\s*'use strict';([\s\S]*?)<\/script>/)[1];
  class Element {
    constructor() { this.children=[]; this.listeners={}; this.value=''; this.checked=false; this.textContent=''; this.innerHTML=''; }
    add(child) { this.children.push(child); }
    addEventListener(name, callback) { this.listeners[name]=callback; }
  }
  const ids=[...script.matchAll(/\$\('([^']+)'\)/g)].map(match=>match[1]);
  const elements=Object.fromEntries([...new Set(['audit-data',...ids])].map(id=>[id,new Element()]));
  elements['audit-data'].textContent=payload;
  const document={getElementById:id=>elements[id],createElement:()=>new Element()};
  class Option { constructor(text,value){this.text=text;this.value=value;} }
  vm.runInNewContext(script,{document,Option,URL,Blob,setTimeout});
  const totalReferences = data.records.length.toLocaleString('en-US');
  assert.match(elements.resultCount.textContent,
    new RegExp(`${totalReferences} / ${totalReferences} หลักฐาน`));
  elements.search.value='api.minecraftservices.com';
  elements.search.listeners.input();
  assert.match(elements.resultCount.textContent, new RegExp(`/ ${totalReferences} หลักฐาน`));
  assert.match(elements.rows.innerHTML,/api\.minecraftservices\.com/);
  elements.search.value='';
  elements.search.listeners.input();
  elements.app.value='TML';
  elements.app.listeners.change();
  assert.match(elements.rows.innerHTML,/minecraftservices/);
  assert.doesNotMatch(elements.rows.innerHTML,/accounts\.spotify\.com/);
  elements.acqApp.value='TMOS';
  elements.acqApp.listeners.change();
  assert.match(elements.acqRows.innerHTML,/dl\.fedoraproject\.org/);
  assert.match(elements.acqRows.innerHTML,/file:\/\/\/run\/install\/media/);
  assert.doesNotMatch(elements.acqRows.innerHTML,/api\.minecraftservices\.com/);
  elements.acqApp.value='';
  elements.acqApp.listeners.change();
  elements.acqSearch.value='dl.fedoraproject.org';
  elements.acqSearch.listeners.input();
  assert.match(elements.acqRows.innerHTML,/dl\.fedoraproject\.org/);
  assert.match(elements.acqRows.innerHTML,/TMOS/);
});
