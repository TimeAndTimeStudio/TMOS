#!/usr/bin/env node
'use strict';
const fs = require('node:fs');
const { pathToFileURL } = require('node:url');
const [stylesheetPath, dtdPath, output] = process.argv.slice(2);
if (!stylesheetPath || !dtdPath || !output) { console.error('Usage: write-docbook-catalog.cjs STYLESHEET DTD OUTPUT'); process.exit(2); }
const esc = (value) => value.replaceAll('&', '&amp;').replaceAll('"', '&quot;').replaceAll('<', '&lt;');
const stylesheet = esc(pathToFileURL(stylesheetPath).href);
const dtd = esc(pathToFileURL(dtdPath).href);
const xml = `<?xml version="1.0" encoding="UTF-8"?>\n<catalog xmlns="urn:oasis:names:tc:entity:xmlns:xml:catalog"><uri name="http://docbook.sourceforge.net/release/xsl/current/manpages/docbook.xsl" uri="${stylesheet}"/><uri name="http://www.oasis-open.org/docbook/xml/4.3/docbookx.dtd" uri="${dtd}"/><system systemId="http://www.oasis-open.org/docbook/xml/4.3/docbookx.dtd" uri="${dtd}"/></catalog>\n`;
fs.writeFileSync(output, xml);
