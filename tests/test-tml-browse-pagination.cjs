'use strict';

// The GET/browse panels must page over every result Modrinth exposes instead of
// showing a truncated preview, and must filter by the instance version first.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const root = path.join(__dirname, '..');
const app = fs.readFileSync(path.join(root, 'App/TML/web/js/app.js'), 'utf8');
const css = fs.readFileSync(path.join(root, 'App/TML/web/css/style.css'), 'utf8');
const routes = fs.readFileSync(path.join(root, 'App/TML/src/server/routes.js'), 'utf8');

test('browse search walks every Modrinth page with a 100-hit request size', () => {
  assert.match(app, /const SEARCH_PAGE_SIZE = 20;/);
  assert.match(app, /const SEARCH_FETCH_LIMIT = 100;/);
  assert.match(app, /const SEARCH_MAX_RESULTS = 10000;/);
  assert.match(app, /offset: String\(offset\)/);
  assert.match(app, /offset \+= batch\.length/);
  assert.match(app, /for \(;;\) \{/);
});

test('browse search no longer clips to eight hits or shows a cap notice', () => {
  assert.doesNotMatch(app, /slice\(0, 8\)/);
  assert.doesNotMatch(app, /Showing first 10,000/);
  assert.doesNotMatch(app, /Showing first 10000/);
});

test('the pager renders square numbered page buttons with gap markers', () => {
  assert.match(app, /function searchPageWindow/);
  assert.match(app, /function renderSearchPager/);
  assert.match(app, /search-pager-buttons/);
  assert.match(app, /search-page is-current/);
  assert.match(app, /search-page-gap/);
  assert.match(app, /state\.hits\.slice\(start, start \+ SEARCH_PAGE_SIZE\)/);
  assert.match(css, /\.search-page\.is-current/);
  assert.match(css, /\.search-page-gap/);
  assert.match(css, /min-width: 34px/);
});

test('results are filtered to the instance version before paging', () => {
  assert.match(app, /function filterCompatibleHits/);
  assert.match(app, /hit\.gameVersions\.includes\(version\)/);
  assert.match(app, /state\.hits = filterCompatibleHits\(panel, hits\)/);
});

test('mod and pack panels share the browse implementation', () => {
  assert.match(app, /function runModSearch\(query\) \{\s*return runBrowseSearch\('mods', query\);/);
  assert.match(app, /function runPackSearch\(query, panel\) \{\s*return runBrowseSearch\(panel, query\);/);
});

test('the search route forwards loader and side facets', () => {
  assert.match(routes, /const loaderRaw = query\.get\('loader'\)/);
  assert.match(routes, /const sideRaw = query\.get\('side'\)/);
  assert.match(routes, /categories:\$\{loaderRaw\}/);
  assert.match(routes, /\$\{sideRaw\}_side:required/);
});
