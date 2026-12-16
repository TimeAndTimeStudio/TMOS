#!/usr/bin/env node
'use strict';
/*
 * resolve-fedora-comps.cjs — print the package list of one comps group.
 *
 * Usage: resolve-fedora-comps.cjs <comps.xml> <group-id>
 *
 * The bundler needs the target release's GNOME group only as repository
 * metadata (TD installs an explicit package list, never the group's default
 * set), so a small streaming-style scan is enough.  Exit 1 when the group is
 * absent so the caller can try the next comps source.
 */
const fs = require('node:fs');

function decodeEntities(value) {
  return value
    .replace(/&lt;/g, '<')
    .replace(/&gt;/g, '>')
    .replace(/&quot;/g, '"')
    .replace(/&apos;/g, "'")
    .replace(/&amp;/g, '&');
}

function main() {
  const [file, groupId] = process.argv.slice(2);
  if (!file || !groupId) {
    process.stderr.write('usage: resolve-fedora-comps.cjs <comps.xml> <group-id>\n');
    process.exit(2);
  }
  let xml;
  try {
    xml = fs.readFileSync(file, 'utf8');
  } catch (err) {
    process.stderr.write(`resolve-fedora-comps: cannot read ${file}: ${err.message}\n`);
    process.exit(2);
  }
  const want = groupId.toLowerCase();
  const groupRe = /<group\b[\s\S]*?<\/group>/g;
  let match;
  while ((match = groupRe.exec(xml)) !== null) {
    const block = match[0];
    const idMatch = /<id>\s*([^<]+?)\s*<\/id>/.exec(block);
    if (!idMatch || idMatch[1].toLowerCase() !== want) continue;
    const packages = [];
    const seen = new Set();
    const pkgRe = /<packagereq\b[^>]*>([^<]+)<\/packagereq>/g;
    let pkg;
    while ((pkg = pkgRe.exec(block)) !== null) {
      const name = decodeEntities(pkg[1]).trim();
      if (!name || seen.has(name)) continue;
      seen.add(name);
      packages.push(name);
    }
    if (packages.length > 0) {
      process.stdout.write(`${packages.join('\n')}\n`);
    }
    return;
  }
  process.exit(1);
}

main();