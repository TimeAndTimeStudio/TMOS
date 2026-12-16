#!/usr/bin/env node
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const crypto = require('node:crypto');
const cp = require('node:child_process');
const cliArgs=process.argv.slice(2);
const rootArg=cliArgs.find(arg=>!arg.startsWith('--'));
for(const arg of cliArgs)if(arg!=='--source-only'&&arg===rootArg&&rootArg!==undefined)continue;else if(arg!=='--source-only')throw new Error('Usage: audit-network-access.cjs [ROOT] [--source-only]');
const ROOT = rootArg ? path.resolve(rootArg) : path.resolve(__dirname, '..');
const OUT = path.join(ROOT, 'docs');
const SOURCE_ONLY = process.argv.includes('--source-only');
const apps = ['TMB', 'TMC', 'TMF', 'TMG', 'TML', 'TMS', 'TMT', 'TMV', 'TMOS'];
const records = [], files = [], excluded = [], archives = [], catalog = [], texts = new Map();
const acquisitions = [];
const hash = value => crypto.createHash('sha256').update(value).digest('hex');
const textExtensions = /\.(?:[cm]?js|jsx|tsx?|html?|css|json|xml|svg|sh|bash|awk|c|cc|cpp|h|hh|hpp|gni?|py|rs|go|conf|ini|repo|txt|md|patch|desktop|service|socket|timer|target|override|rules|policy|pro|toml|yaml|yml|in|1)$/i;
const blockedDirs = new Set(['.git', '.aws', '.codex', '.agents', 'node_modules', 'vendor', 'third_party', 'target', '__pycache__', 'test', 'tests', 'fixtures', 'docs']);
const binaryExtensions = /\.(?:png|jpe?g|webp|gif|ico|ttf|woff2?|otf|mp[34]|webm|wav|ogg|flac|xz|gz|zip|rpm|pak|dat|bin|so(?:\.\d+)*|a|o|rlib|pdf|icns|svgz)$/i;
function appOf(rel) {
  const match = rel.match(/^App\/(TM[A-Z])\//);
  if (!match) return 'TMOS';
  return match[1] === 'TMA' ? 'TMB' : match[1];
}
function phaseOf(rel) {
  if (/^App\/[^/]+\/(?:tma\/)?(?:scripts|assets)\/|^App\/TMA\/(?:build|pack|Makefile)|\/(?:build|pack|update)\.sh$/.test(rel)) return 'build';
  if (/\/(?:install|install-policy)\.sh$/.test(rel)) return 'install';
  if (/^(?:build|config|installer)\/|^runtime\/config\/(?:initrd-overlay|install)\//.test(rel)) return 'install';
  return 'runtime';
}
function classify(url, rel, line) {
  if (/^https?:\/\/(?:www\.w3\.org|www\.freedesktop\.org\/standards)/.test(url)) return 'namespace';
  if (/\/(?:tests?|fixtures?)\/|(?:^|\/)test[^/]*\.|rtmp-test\.js/.test(rel)) return 'test';
  if (/blocklists\/|shields_local_filters/.test(rel)) return 'filter-rule';
  if (/\.(?:md|1)$|SOURCE\.txt$|package(?:-lock)?\.json$/.test(rel)) return 'reference';
  if (/\/scripts\/(?:silence|brand_outbound|brand_source|rename_scheme|verify_|check_)/.test(rel)) return 'patch-reference';
  if (/^[\s]*(?:\/\/|\*|#|<!--)/.test(line)) return 'comment';
  if (/example\.(?:com|org|net)|\.invalid(?:\/|$)|device\.local|rtmp:\/\/(?:host|invalid)/.test(url)) return 'example-or-placeholder';
  if (/^(?:file|data|tmb|chrome|resource):/.test(url)) return 'internal';
  if (/^(?:https?|wss?):\/\/(?:127\.0\.0\.1|localhost|\[::1\])(?=[:/]|$)/.test(url)) return 'local';
  if (/\/(?:spotify-player\.js|spotify-embedded\/)|\/appindicator\//.test(rel)) return 'third-party-reference';
  return 'candidate';
}
function cleanUrl(value) { return value.replace(/[.,;]+$/, ''); }
function urlsIn(line) {
  // Includes JavaScript template placeholders rather than cutting at ${...}.
  const found = [];
  const re = /(?<![a-zA-Z0-9_])(?:(?:https?|wss?|rtmps?|ftp|ssh|git|file|tmb|chrome|resource|appstream|steam):\/\/|(?:mailto|tel|magnet|stun|turn|turns):)/gi;
  for (const m of line.matchAll(re)) {
    let i = m.index, j = i + m[0].length, depth = 0;
    while (j < line.length) {
      const c = line[j];
      if (line[j] === '$' && line[j + 1] === '{') { depth++; j += 2; continue; }
      if (depth) { if (c === '}') depth--; j++; continue; }
      if (/\s/.test(c) || [String.fromCharCode(34), String.fromCharCode(39), String.fromCharCode(96), '<', '>', '\\', ')', ']'].includes(c)) break;
      j++;
    }
    const value = cleanUrl(line.slice(i, j));
    if (value.length > m[0].length) found.push({value, column: i + 1});
  }
  return found;
}
function inferMethod(lines, index) {
  const context=lines.slice(Math.max(0,index-2),Math.min(lines.length,index+3)).join('\n');
  const explicit=context.match(/\bmethod\s*:\s*['"`](GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS)\b/i);
  if(explicit)return explicit[1].toUpperCase();
  const client=context.match(/\b(?:http|https|transport)\.(get|post|put|patch|delete|head)\s*\(/i);
  if(client)return client[1].toUpperCase();
  const curl=context.match(/\bcurl\b[^\n]*\s-X\s*(GET|POST|PUT|PATCH|DELETE|HEAD)/i);
  if(curl)return curl[1].toUpperCase();
  return /\bfetch(?:Fn)?\s*\(/i.test(context)?'GET*':'';
}
function scan(rel, buffer, scope, owner, actualPath) {
  if (buffer.includes(0)) { excluded.push({path: rel, scope, reason: 'binary/NUL'}); return; }
  const text = buffer.toString('utf8');
  const file = {path: rel, app: owner || appOf(rel), scope, phase: phaseOf(rel), bytes: buffer.length, sha256: hash(buffer)};
  files.push(file);
  if (scope === 'source') texts.set(rel, text);
  // Lists of blocked advertising domains are data, not destinations to contact.
  // Keep their hashes in the coverage manifest without labelling rules as access.
  if (/\/blocklists\/|shields_local_filters\.txt$/.test(rel)) {
    file.contentRole = 'blocking rules, not outbound destinations';
    return;
  }
  if (/^build\/(?:audit-network-access\.cjs|network-access\.template\.html)$/.test(rel)) {
    file.contentRole = 'this report generator, not application networking';
    return;
  }
  const lines = text.split(/\r?\n/);
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    for (const {value, column} of urlsIn(line)) records.push({app: file.app, scope, phase: file.phase, type: 'url', role: classify(value, rel, line), value, method:inferMethod(lines,i), path: rel, line: i + 1, column});
    // Hostnames held without a URI scheme, including allowlists and SDK hosts.
    const bare = /(?:[a-zA-Z0-9_-]+\.)+[a-zA-Z]{2,}(?::\d+)?(?:\/[a-zA-Z0-9_./?=&%+~:#{}$-]*)?/g;
    const known = urlsIn(line).map(v => [v.column - 1, v.column - 1 + v.value.length]);
    for (const m of line.matchAll(bare)) {
      if (known.some(([a,b]) => m.index >= a && m.index < b)) continue;
      if (!/\.(?:com|org|net|io|dev|co|tv|edu|gov|app|cloud|google|goog|gstatic|spotify|local|invalid|de|uk|me|xyz|ai)(?=[:/]|$)/i.test(m[0])) continue;
      // A JS property such as window.Spotify or result.LOCAL is not a host.
      // Retain quoted host literals; unquoted hosts inside URL strings are above.
      const quote = line[m.index-1];
      if (![String.fromCharCode(34),String.fromCharCode(39),String.fromCharCode(96)].includes(quote) || line[m.index+m[0].length] !== quote) continue;
      if (m[0] !== m[0].toLowerCase()) continue;
      records.push({app: file.app, scope, phase: file.phase, type: 'host-reference', role: 'host-needs-context', value: m[0], path: rel, line: i + 1, column: m.index + 1});
    }
    const route = /(?:['"\x60])((?:\/(?:api|ws|events))(?:[/?][^'"\x60\s<>]*)?)(?:['"\x60])/g;
    for (const m of line.matchAll(route)) records.push({app: file.app, scope, phase: file.phase, type: 'relative-route', role: 'local-route-reference', value: m[1], path: rel, line: i + 1, column: m.index + 2});
    if (/(?:\bfetch(?:Fn)?\s*\(|\bnew\s+(?:WebSocket|EventSource)\s*\(|\b(?:http|https|transport)\.(?:get|request)\s*\(|\.getJson\s*\(|\bgetJson\s*\(|\.goto\s*\(|Page\.navigate|\b(?:wget|curl|gclient|git clone)\b|\.download\s*\()/i.test(line)) {
      records.push({app: file.app, scope, phase: file.phase, type: 'callsite', role: /^\s*(?:\/\/|#|\*)/.test(line) ? 'comment' : 'call-needs-context', value: redact(line.trim()).slice(0, 700), path: rel, line: i + 1, column: 1});
    }
  }
}
function redact(s) {
  return s.replace(/((?:api[_-]?key|access_token|refresh_token|client_secret|speechKey|password)\s*[=:]\s*['"])([^'"]{6,})(['"])/gi, '$1[redacted]$3');
}
function walk(dir, relBase, scope, owner) {
  for (const entry of fs.readdirSync(dir, {withFileTypes: true}).sort((a,b) => a.name.localeCompare(b.name))) {
    const rel = path.posix.join(relBase, entry.name), full = path.join(dir, entry.name);
    if (entry.isSymbolicLink()) { excluded.push({path: rel, scope, reason: 'symlink not followed'}); continue; }
    if (entry.isDirectory()) {
      const generated = scope === 'source' && (/^App\/[^/]+\/(?:dist|build|browser)(?:\/|$)/.test(rel) || /^App\/(?!TMA\/)[^/]+\/tma\/(?:dist|build|browser)(?:\/|$)/.test(rel));
      if (blockedDirs.has(entry.name) || generated) { excluded.push({path: rel, scope, reason: 'generated/dependency directory; packaged text audited separately where shipped'}); continue; }
      walk(full, rel, scope, owner);
    } else if (entry.isFile()) {
      if (/\.md$/i.test(entry.name)) { excluded.push({path:rel,scope,reason:'documentation excluded from URL inventory'}); continue; }
      if (/(?:^|[-.])test[^/]*\.(?:[cm]?js|ts|sh|c|h|cc|cpp)$/i.test(entry.name)) {
        excluded.push({path: rel, scope, reason: 'test source excluded from URL inventory'});
        continue;
      }
      const stat = fs.statSync(full);
      if (textExtensions.test(entry.name) || ['Makefile','Dockerfile','APP_VERSION','CHROMIUM_VERSION','tt-install-target','tt-installer'].includes(entry.name) || (!path.extname(entry.name) && stat.size < 1024*1024 && !binaryExtensions.test(entry.name))) scan(rel, fs.readFileSync(full), scope, owner, full);
      else excluded.push({path: rel, scope, reason: 'non-text artifact; behavior not inferred from binary strings'});
    }
  }
}
function evidence(rel, needle) {
  const text = texts.get(rel);
  if (text === undefined) throw Error('Evidence file was not scanned: ' + rel);
  const at = needle ? text.indexOf(needle) : 0;
  if (at < 0) throw Error('Evidence not found: ' + rel + ' / ' + needle);
  return {path: rel, line: text.slice(0,at).split('\n').length};
}
function add(app, value, kind, phase, purpose, refs, note = '') {
  catalog.push({app,value,kind,phase,purpose,note,evidence: refs.map(r => evidence(...r))});
}
function acquire(app, category, value, purpose, refs, note = '') {
  acquisitions.push({app,category,value,purpose,note,evidence:refs.map(r=>evidence(...r))});
}
for (const top of ['App','runtime','config','build','installer','Extension']) walk(path.join(ROOT,top), top, 'source');
for (const name of ['build.sh','update.sh']) scan(name, fs.readFileSync(path.join(ROOT,name)), 'source');

const versions = JSON.parse(fs.readFileSync(path.join(ROOT,'config/app-versions.json'),'utf8'));
const scratch = fs.mkdtempSync(path.join(os.tmpdir(),'tmos-url-audit-'));
try {
  for (const app of (SOURCE_ONLY ? [] : apps.filter(a => a !== 'TMOS'))) {
    const id = app.toLowerCase(), version = versions[id];
    const rel = app === 'TMB' ? 'output/apps/TMB/browser/tmb-' + version + '.tar.gz' : 'output/apps/' + app + '/' + id + '-' + version + '.tar.gz';
    const dataRoot = path.resolve(process.env.TMOS_DATA_ROOT || path.join(ROOT, '..', 'TMOS-data'));
    const archive = path.join(dataRoot, rel);
    const listing = cp.execFileSync('tar',['-tzf',archive],{encoding:'utf8',maxBuffer:16*1024*1024}).split('\n').filter(Boolean);
    const selected = listing.filter(p => !p.endsWith('/') && !p.startsWith('/') && !p.split('/').includes('..') && (textExtensions.test(p) || /\/(?:APP_VERSION|CHROMIUM_VERSION)$/.test(p)) && !/\.map$/.test(p));
    const dest = path.join(scratch,id); fs.mkdirSync(dest);
    if (selected.length) cp.execFileSync('tar',['-xzf',archive,'--no-same-owner','--no-same-permissions','-C',dest,'--null','-T','-'],{input:Buffer.from(selected.join('\0')+'\0'),maxBuffer:1024*1024});
    const digest = crypto.createHash('sha256');
    const fd = fs.openSync(archive,'r'); const chunk = Buffer.alloc(1024*1024); let count;
    try { while ((count = fs.readSync(fd,chunk,0,chunk.length,null)) > 0) digest.update(chunk.subarray(0,count)); } finally { fs.closeSync(fd); }
    archives.push({app,path:rel,version,bytes:fs.statSync(archive).size,sha256:digest.digest('hex'),entries:listing.length,selectedTextEntries:selected.length});
    walk(dest, rel+'::', 'package', app);
  }
} finally { fs.rmSync(scratch,{recursive:true,force:true}); }

// Reviewed entries use real code anchors. References/allowlists are not proof of a request.
for (const [app,port,host] of [['TMC',8650,'127.0.0.1'],['TMF',8651,'127.0.0.1'],['TMG',8652,'localhost'],['TML',8653,'127.0.0.1'],['TMS',8654,'127.0.0.1'],['TMT',8655,'127.0.0.1'],['TMV',8656,'127.0.0.1']]) {
  add(app,'http://'+host+':'+port+'/{local path}','local','runtime','หน้าแอปและ API ภายในเครื่อง; รายการเส้นทางและจุดเรียกอยู่ในตารางหลักฐาน', [['App/'+app+'/tma.conf','startup = url:'],['App/'+app+'/run-'+app.toLowerCase()+'.sh','BASE=']], 'เป็นค่าเริ่มต้น; พอร์ต/host อาจเปลี่ยนจาก config หรือ environment');
}
add('TMB','https://{host}/{path} (port 443); host:port ที่ผู้ใช้อนุญาต','dynamic','runtime','เว็บที่ผู้ใช้เปิด รวม resource, iframe, redirect, download และคำขอของเว็บ', [['App/TMA/scripts/port_policy_tmb.sh','tmb.allowed_nonstandard_port_origins']], 'ไม่สามารถระบุโดเมนทุกเว็บล่วงหน้า; กฎ port ไม่ใช่รายการโดเมนที่ติดต่อจริง');
add('TMB','tmb://{internal page}','internal','runtime','หน้าภายในเบราว์เซอร์ ไม่ใช่ปลายทางอินเทอร์เน็ต', [['App/TMA/assets/tmb/settings_pages.html','tmb://']]);
add('TMB','https://dl.google.com/linux/direct/google-chrome-stable_current_amd64.deb','build','build','ดาวน์โหลดแพ็กเกจสำหรับเตรียม Widevine ตอน build', [['App/TMA/scripts/setup_widevine_tmb.sh','https://dl.google.com/']], 'แยกจากการเปิด TMB ตามปกติ');
for (const [value,purpose,ref] of [
  ['https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode','ขอ device code สำหรับ Microsoft login',['App/TML/src/auth/microsoft.js','DEVICE_CODE_URL']],
  ['https://login.microsoftonline.com/consumers/oauth2/v2.0/token','แลก/refresh token',['App/TML/src/auth/microsoft.js','TOKEN_URL']],
  ['https://user.auth.xboxlive.com/user/authenticate','Xbox authentication',['App/TML/src/auth/xbox.js','XBOX_AUTHENTICATE_URL']],
  ['https://xsts.auth.xboxlive.com/xsts/authorize','XSTS authorization',['App/TML/src/auth/xbox.js','XSTS_AUTHORIZE_URL']],
  ['https://api.minecraftservices.com/authentication/login_with_xbox','Minecraft login',['App/TML/src/auth/minecraft.js','MC_LOGIN_URL']],
  ['https://api.minecraftservices.com/minecraft/profile','อ่านโปรไฟล์ Minecraft',['App/TML/src/auth/minecraft.js','MC_PROFILE_URL']],
  ['https://api.minecraftservices.com/minecraft/profile/skins','อัปโหลด skin',['App/TML/src/minecraft/skin.js','SKIN_UPLOAD_URL']],
  ['https://api.minecraftservices.com/minecraft/profile/skins/active','รีเซ็ต skin',['App/TML/src/minecraft/skin.js','SKIN_RESET_URL']],
  ['https://piston-meta.mojang.com/mc/game/version_manifest_v2.json','manifest รายการเวอร์ชันเกม',['App/TML/src/minecraft/api.js','VERSION_MANIFEST_URL']],
  ['https://piston-meta.mojang.com/v1/products/java-runtime/2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json','manifest Java runtime',['App/TML/src/java/runtimes.js','https://piston-meta.mojang.com/']],
  ['https://libraries.minecraft.net/{library path}','ดาวน์โหลด library ตาม metadata',['App/TML/src/minecraft/install.js','LIBRARY_HOST']],
  ['https://resources.download.minecraft.net/{hash prefix}/{hash}','ดาวน์โหลด asset เกม',['App/TML/src/minecraft/install.js','ASSET_HOST']],
  ['https://meta.fabricmc.net/v2/{meta path}','Fabric metadata, game/loader versions และ profile',['App/TML/src/fabric/api.js','FABRIC_META_BASE_URL']],
  ['https://maven.fabricmc.net/{artifact path}','Fabric Maven artifacts',['App/TML/src/fabric/installer.js','FABRIC_MAVEN_BASE_URL']],
  ['https://api.modrinth.com/v2/{API path}','ค้นหา mod, metadata, versions, dependencies',['App/TML/src/modrinth/api.js','MODRINTH_API_BASE_URL']]
]) add('TML',value,'external','runtime',purpose,[ref]);
add('TML','URL ใน manifest/metadata/redirect ภายใต้ OFFICIAL_SOURCES','dynamic','runtime','เกม, Java runtime, libraries, logging config, skin/cape และไฟล์ Modrinth; ตรวจ protocol/host/port ก่อนขอข้อมูล', [['App/TML/src/security/urls.js','export const OFFICIAL_SOURCES'],['App/TML/src/net/http.js','REDIRECT_STATUSES']], 'ดูรายชื่อ host ที่อนุญาตทั้งหมดด้านล่าง; host ที่อนุญาตไม่ได้แปลว่าถูกเรียกทุกครั้ง');
const policy = texts.get('App/TML/src/security/urls.js');
for (const m of policy.matchAll(/'([a-z0-9.-]+\.(?:com|net))'/g)) add('TML','https://'+m[1]+'/{allowed path}','allowlist','runtime','host ที่นโยบาย TML อนุญาต (HTTPS port 443)', [['App/TML/src/security/urls.js',m[0]]]);
add('TML','http://auth.xboxlive.com','identifier','runtime','ค่า RelyingParty ในข้อมูล authentication ไม่ใช่ URL ที่โค้ดนี้ส่ง HTTP ไปโดยตรง', [['App/TML/src/auth/xbox.js','XBOX_RELYING_PARTY']]);
add('TMG','https://accounts.spotify.com/authorize?{OAuth parameters}','external','runtime','เปิดหน้าล็อกอิน Spotify เมื่อผู้ใช้เชื่อมบัญชี', [['App/TMG/public/spotify.js',"openSigninTab('https://accounts.spotify.com/authorize?"]]);
add('TMG','https://accounts.spotify.com/api/token','external','runtime','แลก/refresh Spotify OAuth token', [['App/TMG/public/spotify.js',"fetch('https://accounts.spotify.com/api/token"]]);
add('TMG','https://api.spotify.com/v1/{API path}','external','runtime','ควบคุม playback, player/devices, library และข้อมูลเพลง', [['App/TMG/public/spotify.js',"fetch('https://api.spotify.com/v1/'"]], 'เส้นทางจากตัวแปร path/spec.path ต้องดูจุดเรียกและโค้ดประกอบ; ไม่ได้มีแค่ URL เต็มที่เขียนเป็นสตริง');
add('TMG','http://127.0.0.1:{port}/{callback} → http://localhost:{port}/{callback}','local','runtime','Spotify OAuth callback แล้วเปลี่ยนกลับ origin localhost', [['App/TMG/public/spotify-login.html',"location.replace('http://localhost:"]]);
add('TMG','Spotify SDK: URL/host ที่อยู่ใน spotify-player.js และ spotify-embedded/index.js','dynamic','runtime','SDK ที่ฝังอยู่สามารถเลือกปลายทาง API, WebSocket, media/CDN และ DRM จากข้อมูลตอบกลับ', [['App/TMG/public/spotify-player.js'],['App/TMG/public/spotify-embedded/index.js']], 'ดูหลักฐาน third-party-reference/host-reference; ยังไม่ได้จับ network เพื่อยืนยันทุกปลายทางที่ SDK ใช้จริง');
for (const [value, purpose] of [
  ['https://api-partner.spotify.com/pathfinder/v1/query','Spotify SDK GraphQL/pathfinder'],
  ['https://spclient.wg.spotify.com','Spotify SDK webgate; URL ย่อยและ license/media paths ประกอบขณะใช้งาน'],
  ['https://seektables.scdn.co/seektable','Spotify SDK seek table ของสื่อ'],
  ['https://i.scdn.co/image/','รูปภาพ Spotify เมื่อ UI/SDK แสดงรูปที่ API ส่งมา'],
  ['https://apresolve.spotify.com/','Spotify SDK resolve access point; ผลตอบกลับอาจมี host ใหม่']
]) {
  const sdkFile = texts.get('App/TMG/public/spotify-player.js').includes(value) ? 'App/TMG/public/spotify-player.js' : 'App/TMG/public/spotify-embedded/index.js';
  add('TMG',value,'external','runtime',purpose,[[sdkFile,value]],'พบใน SDK ที่แพ็กมาด้วย; ใช้งานจริงตาม flow ของ SDK ไม่ใช่ทุกครั้งที่เปิด TMG');
}
add('TMG','https://api.spotify.com/v1/{me/player/next,me/player/play,me/player/pause}','external','runtime','ปุ่ม next/play/pause ประกอบ URL จาก spec.path', [['App/TMG/public/spotify.js',"next:  { path: 'me/player/next'"]]);
for (const host of ['dealer.g2.spotify.com','exp.wg.spotify.com','partners.wg.spotify.com']) {
  const sdkFile = texts.get('App/TMG/public/spotify-player.js').includes(host) ? 'App/TMG/public/spotify-player.js' : 'App/TMG/public/spotify-embedded/index.js';
  add('TMG',host+' (SDK host string)','sdk-reference','runtime','host ที่พบใน SDK ที่ฝังมา ไม่อนุมาน protocol/path เพิ่มเอง',[[sdkFile,host]],'การพบ host ใน SDK ไม่ได้พิสูจน์ว่า flow ของ TMG เรียกทุก host นี้; ดูจุดอ้างอิงในหลักฐาน');
}
add('TML','https://microsoft.com/link หรือ verification_uri จาก OAuth response','external','runtime','ให้ผู้ใช้เปิดหน้ากรอก device code; ไม่ใช่การส่ง request อัตโนมัติไปทุก URL ที่แสดง', [['App/TML/src/auth/microsoft.js','https://microsoft.com/link']]);
add('TMS','wss://ws.eulerstream.com?uniqueId={username}&apiKey={key}','external','runtime','TikTok live gateway ผ่าน EulerStream เมื่อเริ่ม TTS', [['App/TMS/TTS/TikTok/config.js','wss://ws.eulerstream.com'],['App/TMS/TTS/TikTok/index.js','function buildUrl()']], 'ไม่ฝังคีย์หรือชื่อบัญชีจริงในรายงาน; URL gateway เปลี่ยนได้จาก config');
add('TMS','https://{speechRegion}.tts.speech.microsoft.com/cognitiveservices/v1','external','runtime','Azure Speech TTS เมื่อมีข้อความให้สร้างเสียง', [['App/TMS/src/tts/engine.js','tts.speech.microsoft.com'],['App/TMS/TTS/TTS Comment/tts.js','tts.speech.microsoft.com']]);
add('TMS','http://127.0.0.1:8654/events (หรือ TMS_TTS_EVENTS_URL)','local','runtime','ส่ง event จาก gateway กลับตัวแอป; environment สามารถเปลี่ยน URL ปลายทาง', [['App/TMS/TTS/TikTok/config.js','TMS_TTS_EVENTS_URL']]);
add('TMS','http://127.0.0.1:{port}/api/*','local','runtime','หน้า UI เรียก Node API ที่ bind เฉพาะ loopback; ใช้ fetch บน origin เดียวกัน', [['App/TMS/web/js/app.js','async function api(path'],['App/TMS/src/server/routes.js','createApiRouter']]);
add('TMS','rtmp://{user server}/{app}/{stream key} หรือ rtmps://…','dynamic','runtime','FFmpeg ส่งสตรีมไป server ที่ผู้ใช้กำหนด', [['App/TMS/src/core/config.js','RTMP_SCHEMES'],['App/TMS/src/stream/session.js','No RTMP URL set']], 'ปลายทางและ port ขึ้นกับ URL ของผู้ใช้; ไม่มี stream key จริงในรายงาน');
add('TMS','http[s]://{overlay host}/{path} และ resource ของหน้า overlay','dynamic','runtime','browser ลูกเปิด overlay เมื่อผู้ใช้เปิดใช้และมี browser ที่รองรับ', [['App/TMS/src/overlay/renderer.js','next.url'],['App/TMS/src/overlay/renderer.js','Enter an http://']]);
add('TMS','https://api.github.com/repos/Genymobile/scrcpy/releases/latest','external','runtime','ตรวจเวอร์ชัน scrcpy เมื่อเรียก updater', [['App/TMS/src/scenes/updater.js','https://api.github.com/']]);
add('TMS','https://github.com/Genymobile/scrcpy/releases/download/v{version}/{name}','external','runtime','ดาวน์โหลด scrcpy release ที่ updater เลือก', [['App/TMS/src/scenes/updater.js','https://github.com/Genymobile/']]);
add('TMOS','https://dl.fedoraproject.org/pub/fedora/linux/releases/$releasever/Everything/$basearch/os/ (failover: https://mirrors.huaweicloud.com/repository/fedora/releases/$releasever/Everything/$basearch/os/ → https://mirror.freedif.org/fedora/fedora/linux/releases/$releasever/Everything/$basearch/os/)','external','install','DNF ใช้ baseurl ทางการของ Fedora ก่อน แล้ว failover ไป mirror ที่ Fedora MirrorManager รับรองตามลำดับ (Huawei Cloud → freedif); ทุก RPM ตรวจ gpg', [['config/repos/fedora-direct.repo','baseurl=https://dl.fedoraproject.org/pub/fedora/linux/releases/'],['config/repos/fedora-direct.repo','baseurl=https://mirrors.huaweicloud.com/'],['config/repos/fedora-direct.repo','baseurl=https://mirror.freedif.org/']], 'releasever=45 (เป้าหมายการสร้าง); $basearch=x86_64; mirror ทั้งคู่อยู่ใน mirrorlist ของ mirrors.fedoraproject.org สำหรับ release/arch นี้; gpgcheck=1 ปฏิเสธไฟล์ที่ GPG ไม่ตรง');
add('TMOS','https://dl.fedoraproject.org/pub/fedora/linux/updates/$releasever/Everything/$basearch/ (failover: https://mirrors.huaweicloud.com/repository/fedora/updates/$releasever/Everything/$basearch/ → https://mirror.freedif.org/fedora/fedora/linux/updates/$releasever/Everything/$basearch/)','external','install','DNF ใช้ Fedora updates ทางการก่อน แล้ว failover ไป mirror ที่ MirrorManager รับรอง (Huawei Cloud → freedif); ทุก RPM ตรวจ gpg', [['config/repos/fedora-direct.repo','baseurl=https://dl.fedoraproject.org/pub/fedora/linux/updates/'],['config/repos/fedora-direct.repo','baseurl=https://mirrors.huaweicloud.com/'],['config/repos/fedora-direct.repo','baseurl=https://mirror.freedif.org/']]);
add('TMOS','https://repo.steampowered.com/steam/archive/stable/ (index + versioned stable tarball; latest alias fallback)','external','install','Build pins the newest numbered stable Steam launcher archive from Valve and embeds it for offline installation', [['build/build-usb.sh','steam/archive/stable/']]);
add('TMOS','ICON/icons.tar.xz','local','install','Install 2 ใช้ไอคอน Steam ที่บรรจุไว้ใน USB image ไม่ดาวน์โหลดจาก GitHub', [['build/build-usb.sh','ICON/icons.tar.xz']]);
add('TMOS','Steam updater: CDN/manifest ที่โปรแกรม Steam เลือกขณะรัน','dynamic','runtime','Steam ดาวน์โหลดหรืออัปเดต client/runtime เมื่อผู้ใช้เปิด Steam หลังติดตั้ง', [['runtime/config/install/gnome.sh','/usr/bin/steam']],'ปลายทางอยู่ใน bootstrap/client ภายนอกและข้อมูลตอบกลับ; ไม่เดารายชื่อ CDN เป็นรายการยืนยัน');
add('TMOS','DNF repositories / package scriptlets / installed desktop services','dynamic','runtime','ระบบติดตั้งแพ็กเกจและบริการที่ติดตั้งมีการทำงานแยกจากซอร์ส TMOS', [['config/packages/installed-system.txt'],['runtime/config/install/desktop.sh','dnf --color=never -y install']], 'ไม่ได้ audit ซอร์สทุก RPM หรือจับ traffic; DNS, DHCP, NTP, SSH และบริการ OS อาจใช้ network โดยไม่อยู่ในรูป URL');
add('TMOS','https://chromium.googlesource.com/chromium/tools/depot_tools.git','build','build','clone depot_tools สำหรับ build แอป; gclient โหลด dependency/hook เพิ่มตาม Chromium DEPS', [['App/TMA/scripts/setup_chromium.sh','git clone https://chromium.googlesource.com/'],['App/TMA/scripts/setup_tmb.sh','gclient sync']], 'เป็น network บนเครื่อง build; ไม่ใช่การติดตั้ง Minimal หรือการเปิดแอปทุกครั้ง');
add('TMC','โปรแกรมที่ผู้ใช้เลือกเปิดจาก TMC','delegated','runtime','TMC เปิดแอปจาก desktop entry; โปรแกรมปลายทางอาจเชื่อมต่อ network ของตัวเอง', [['App/TMC/src/index.js','spawn(']], 'ไม่พบ fixed external request ในซอร์ส backend ของ TMC; ไม่ได้หมายความว่ากระบวนการลูกไม่มี network');
add('TMF','file://{local path}','internal','runtime','เปิดไฟล์/โฟลเดอร์และสื่อภายในเครื่องผ่าน TMF', [['App/TMF/run-tmf.sh','file:']], 'file:// ไม่ใช่ HTTP ไปยังเว็บไซต์');
add('TMT','คำสั่งและโปรแกรมที่ผู้ใช้รันใน terminal','delegated','runtime','shell ลูกอาจเรียก curl, ssh, โปรแกรมดาวน์โหลด หรือ URL ใด ๆ ตามคำสั่งของผู้ใช้', [['App/TMT/src/index.js']], 'ไม่มี finite URL list สำหรับ terminal ที่รันคำสั่งทั่วไป');

// Acquisition view: distinguish code/source checkout, app data and RPMs. These
// are curated from real acquisition callsites; it is not a packet capture.
acquire('TMB','source/tooling','https://chromium.googlesource.com/chromium/tools/depot_tools.git','Clone เครื่องมือ depot_tools; จากนั้น gclient sync ดึง Chromium และ dependency ที่ระบุใน DEPS (ปลายทางย่อยเปลี่ยนตาม revision)',[['App/TMA/scripts/setup_chromium.sh','git clone https://chromium.googlesource.com/'],['App/TMA/scripts/setup_chromium.sh','gclient sync']],'Chromium checkout อยู่นอก workspace และไม่ได้แจกแจงทุก URL ที่ DEPS ของ revision นั้นอ้างถึง');
acquire('TMB','runtime web','https://{site opened by user}/{page and subresources}','โหลดหน้าเว็บและ resource ตามเว็บที่ผู้ใช้เปิด รวม redirect, iframe และ download',[['App/TMA/scripts/port_policy_tmb.sh','tmb.allowed_nonstandard_port_origins']],'ไม่สามารถคาดเดา host ก่อนผู้ใช้เปิดเว็บได้; ดู URL จริงที่พบในซอร์ส/นโยบายในตารางหลักฐาน');
acquire('TMB','build asset','https://dl.google.com/linux/direct/google-chrome-stable_current_amd64.deb','ดาวน์โหลด Chrome .deb เพื่อดึง Widevine CDM มาแพ็กกับ TMB ไม่ใช่ RPM',[['App/TMA/scripts/setup_widevine_tmb.sh','https://dl.google.com/']],'ไฟล์นี้เป็น DEB ของ Google ที่ใช้ระหว่าง build');
for (const app of ['TMC','TMF','TMG','TMV']) acquire(app,'project source','ซอร์สใน workspace: App/'+app+' และ App/TMA','Build จากซอร์สแอปใน checkout นี้/เชลล์ TMA ที่ใช้ร่วมกัน; ไม่พบ URL checkout source เฉพาะแอปใน build entrypoint ที่สแกน',[['App/'+app+'/build.sh','#!/usr/bin/env bash']],'แพ็กเกจระบบที่ต้องใช้ตอน build มาจาก Fedora/DNF; ดูส่วนแหล่ง RPM');
acquire('TML','project source','ซอร์สใน workspace: App/TML','Build จาก checkout ใน workspace; ไม่พบการ clone source code ของตัว launcher จาก URL ภายนอกใน build entrypoint',[['App/TML/build.sh','#!/usr/bin/env bash']],'ข้อมูลเกม/Java/mod ที่ดาวน์โหลดตอนใช้งานแยกอยู่ในรายการถัดไป');
acquire('TML','runtime game/runtime assets','https://piston-meta.mojang.com · https://piston-data.mojang.com · https://libraries.minecraft.net · https://resources.download.minecraft.net','โหลด Minecraft manifests, client, libraries และ assets ตาม metadata ของเวอร์ชันที่เลือก',[['App/TML/src/minecraft/api.js','VERSION_MANIFEST_URL'],['App/TML/src/minecraft/install.js','LIBRARY_HOST'],['App/TML/src/minecraft/install.js','ASSET_HOST'],['App/TML/src/java/runtimes.js','https://piston-meta.mojang.com/']],'รายการไฟล์จริงได้จาก manifests ของ Mojang และเปลี่ยนตามเวอร์ชันเกม');
acquire('TML','runtime mod/runtime assets','https://meta.fabricmc.net · https://maven.fabricmc.net · https://api.modrinth.com · https://cdn.modrinth.com','โหลด Fabric metadata/artifacts และค้นหา/ดาวน์โหลด mods ตามการเลือกของผู้ใช้',[['App/TML/src/fabric/api.js','FABRIC_META_BASE_URL'],['App/TML/src/fabric/installer.js','FABRIC_MAVEN_BASE_URL'],['App/TML/src/modrinth/api.js','MODRINTH_API_BASE_URL']],'CDN/URL ไฟล์ mod อาจมาจาก metadata/redirect ที่ผ่าน URL policy');
acquire('TML','runtime authentication','https://login.microsoftonline.com · https://user.auth.xboxlive.com · https://xsts.auth.xboxlive.com · https://api.minecraftservices.com','ลงชื่อเข้าใช้ Microsoft/Xbox/Minecraft และอ่านข้อมูลโปรไฟล์',[['App/TML/src/auth/microsoft.js','DEVICE_CODE_URL'],['App/TML/src/auth/xbox.js','XBOX_AUTHENTICATE_URL'],['App/TML/src/auth/xbox.js','XSTS_AUTHORIZE_URL'],['App/TML/src/auth/minecraft.js','MC_LOGIN_URL']]);
acquire('TMG','runtime Spotify data/API','https://accounts.spotify.com · https://api.spotify.com/v1/{API path}','OAuth login/token และเรียก Spotify API เพื่ออ่าน/ควบคุม playback, devices และ library',[['App/TMG/public/spotify.js',"fetch('https://accounts.spotify.com/api/token'"],['App/TMG/public/spotify.js',"fetch('https://api.spotify.com/v1/'"]],'Spotify player SDK JavaScript ถูกบรรจุใน TMG; runtime API calls เกิดตามการเชื่อมบัญชี/การใช้งาน');
acquire('TMG','runtime player SDK','SDK ที่ฝังใน App/TMG/public/spotify-player.js; ไม่ได้ fetch source จาก URL ตอน build','ใช้ Spotify Web Playback SDK ที่ถูกคัดลอก/แพ็กอยู่ในซอร์สของ TMG',[['App/TMG/public/spotify.js',"script.src = 'spotify-player.js'"],['App/TMG/public/spotify-player.js','Spotify']],'ซอร์สมี URL sdk.scdn.co เป็น comment อ้างอิง แต่ runtime ใช้ไฟล์ local');
acquire('TMS','source/shared shell','https://github.com/TimeAndTimeStudio/TMA.git','Clone TMA ซึ่งเป็น shell ต้นทางที่ TMS ใช้ build',[['App/TMS/build.sh','https://github.com/TimeAndTimeStudio/TMA.git']]);
acquire('TMS','runtime/update binary','https://api.github.com/repos/Genymobile/scrcpy/releases/latest · https://github.com/Genymobile/scrcpy/releases/download/v{version}/{asset}','ตรวจ release และดาวน์โหลด scrcpy เมื่อใช้ updater; image build ยังอ้าง release tag ที่เลือก',[['App/TMS/src/scenes/updater.js','https://api.github.com/'],['App/TMS/src/scenes/updater.js','https://github.com/Genymobile/'],['App/TMS/scripts/update-scrcpy-for-image.mjs','https://github.com/Genymobile/scrcpy/releases/tag/']]);
acquire('TMS','runtime speech/TTS','https://{speechRegion}.tts.speech.microsoft.com/cognitiveservices/v1','ส่งข้อความไป Azure Speech เพื่อสร้างเสียงเมื่อผู้ใช้เรียก TTS',[['App/TMS/src/tts/engine.js','tts.speech.microsoft.com']],'ขึ้นกับ speech region และการตั้งค่า/การใช้งาน');
acquire('TMS','runtime live gateway/stream','wss://ws.eulerstream.com · rtmp[s]://{server configured by user}/{app}/{key}','เชื่อม TikTok live gateway สำหรับ TTS และส่งสตรีมไปปลายทาง RTMP ที่ผู้ใช้กำหนด',[['App/TMS/TTS/TikTok/config.js','wss://ws.eulerstream.com'],['App/TMS/src/core/config.js','RTMP_SCHEMES']],'stream key และปลายทาง RTMP เป็นค่าผู้ใช้ จึงไม่ใส่ค่าจริงลงรายงาน');
for (const [app, value, purpose, refs, note] of [
  ['TMC','โปรแกรมที่ผู้ใช้เปิดจาก TMC','TMC เรียกแอปที่เลือก; network ของแอปปลายทางอยู่นอก TMC',[['App/TMC/src/index.js','spawn(']],'ไม่พบ fixed source/download URL ของ TMC เองใน backend ที่สแกน'],
  ['TMF','ไฟล์/URL ที่ผู้ใช้เปิดหรือสื่อที่เล่น','จัดการไฟล์ local เป็นหลัก; URL ภายนอกอาจมาจากไฟล์หรือเนื้อหาที่ผู้ใช้เลือก',[['App/TMF/run-tmf.sh','file:']],'ไม่พบ fixed source download endpoint ของ TMF ใน build source'],
  ['TMV','ไฟล์ media ที่ผู้ใช้ import/export','อ่านและเขียน media ในเครื่องผ่าน FFmpeg; ไม่พบ fixed remote source/download URL ในแอป',[['App/TMV/build.sh','#!/usr/bin/env bash']],'การเข้าถึง network ของไฟล์/คำสั่งภายนอกไม่อนุมานจาก build source'],
  ['TMT','URL จากคำสั่งที่ผู้ใช้พิมพ์ใน terminal','terminal สามารถรันคำสั่งดาวน์โหลดหรือเปิด URL ใดก็ได้',[['App/TMT/src/index.js']],'ปลายทางขึ้นกับคำสั่งผู้ใช้ ไม่ใช่ URL คงที่ของ TMT'],
]) acquire(app,'runtime/user-directed',value,purpose,refs,note);
acquire('TMOS','Fedora RPM repository','https://dl.fedoraproject.org/pub/fedora/linux/releases/$releasever/Everything/$basearch/os/ → URL ของ RPM ที่ DNF คืนจาก metadata (failover: https://mirrors.huaweicloud.com/repository/fedora/releases/ → https://mirror.freedif.org/fedora/fedora/linux/releases/)','DNF ขอ repodata แล้ว `download --resolve --url` สร้าง URL จริงของ RPM ที่จะลง snapshot; official ก่อน แล้ว failover ไป mirror ที่ Fedora MirrorManager รับรองตามลำดับ; GPG ตรวจ RPM เสมอ',[['config/repos/fedora-direct.repo','baseurl=https://dl.fedoraproject.org/pub/fedora/linux/releases/'],['config/repos/fedora-direct.repo','baseurl=https://mirrors.huaweicloud.com/'],['config/repos/fedora-direct.repo','baseurl=https://mirror.freedif.org/'],['build/resolve-packages.sh','download --resolve --alldeps --arch=x86_64 --arch=noarch --arch=i686 --url']],'URL ดาวน์โหลด RPM รายไฟล์เปลี่ยนตาม metadata และ dependency set; mirror เป็นรายการของ MirrorManager และ failsafe ให้ผ่านการตรวจ GPG');
acquire('TMOS','Fedora updates RPM repository','https://dl.fedoraproject.org/pub/fedora/linux/updates/$releasever/Everything/$basearch/ → URL ของ RPM บน Fedora updates (failover: https://mirrors.huaweicloud.com/repository/fedora/updates/ → https://mirror.freedif.org/fedora/fedora/linux/updates/)','ดึง metadata และ RPM จาก updates ของ Fedora เป้าหมาย; official ก่อน แล้ว failover ไป mirror ที่ MirrorManager รับรอง; GPG ตรวจ RPM เสมอ',[['config/repos/fedora-direct.repo','baseurl=https://dl.fedoraproject.org/pub/fedora/linux/updates/'],['config/repos/fedora-direct.repo','baseurl=https://mirrors.huaweicloud.com/'],['config/repos/fedora-direct.repo','baseurl=https://mirror.freedif.org/'],['build/resolve-packages.sh','download --resolve --alldeps --arch=x86_64 --arch=noarch --arch=i686 --url']],'URL ดาวน์โหลด RPM รายไฟล์เปลี่ยนตาม metadata และ dependency set; mirror เป็นรายการของ MirrorManager และ failsafe ให้ผ่านการตรวจ GPG');
acquire('TMOS','offline RPM installation','file:///run/install/media/repo/fedora-rpms และ file:///run/install/media/repo/packages','ตอนติดตั้งจริงอ่าน Fedora RPM snapshot และ TMOS RPM ที่ฝังไว้ใน USB; ไม่ดาวน์โหลด RPM จากอินเทอร์เน็ตในขั้น transaction',[['runtime/config/initrd-overlay/usr/libexec/tt-install-target','baseurl=file:///run/install/media/repo/fedora-rpms'],['runtime/config/initrd-overlay/usr/libexec/tt-install-target','baseurl=file:///run/install/media/repo/packages']],'ก่อนติดตั้งตรวจ repodata, SHA-256 และลายเซ็น Fedora; GNOME/RPM อื่น ๆ ก็ถูกบรรจุจาก snapshot ตอน build');
acquire('TMOS','TMOS graphics RPM source','https://gitlab.freedesktop.org/mesa/mesa.git · https://github.com/FFmpeg/FFmpeg.git · https://github.com/intel/libva.git · https://github.com/intel/gmmlib.git · https://github.com/intel/media-driver.git','สร้าง tmos-mesa / tmos-intel-mesa, tmos-ffmpeg, tmos-libva และ tmos-intel-media จาก source; RPM ที่ติดตั้งเป็น local artifacts',[['build/build-amd-mesa.sh','gitlab.freedesktop.org/mesa/mesa.git'],['build/build-amd-media-stack.sh','github.com/FFmpeg/FFmpeg.git'],['build/build-libva.sh','github.com/intel/libva.git'],['build/build-intel-media-stack.sh','https://github.com/intel/gmmlib.git']],'Intel media build เฉพาะ GmmLib/iHD สำหรับ N100 ตาม pairing ของ libva; ไม่มี legacy i965 แล้ว');
acquire('TMOS','Fedora GNOME RPM source build','https://dl.fedoraproject.org/pub/fedora/linux/releases/{fedora}/Everything/source/tree/Packages/g/{source.rpm} · https://dl.fedoraproject.org/pub/fedora/linux/updates/{fedora}/Everything/SRPMS/Packages/g/{source.rpm} · https://download.gnome.org/sources/gnome-keyring/{major}/gnome-keyring-{version}.tar.xz','ดึง Fedora SRPM/spec และ GNOME source เพื่อ build GNOME Keyring/GCR RPM ที่ TMOS ปรับแต่ง',[['build/build-gnome-keyring-rpm.sh','https://dl.fedoraproject.org/pub/fedora/linux/releases/'],['build/patch-gnome-keyring-spec.cjs','https://download.gnome.org/sources/gnome-keyring/']],'ไม่ได้ดาวน์โหลด RPM ไบนารีสำเร็จรูปจาก URL เหล่านี้; เป็น source package/source tarball');
acquire('TMOS','Fedora build VM image','https://download.fedoraproject.org/pub/fedora/linux/releases/ (single user-chosen mirror from config/mirrors.json; no automatic mirror fallback)','ดาวน์โหลด Fedora Cloud image สำหรับ QEMU build VM จาก mirror เดียวที่ผู้ใช้เลือกผ่าน config/mirrors.json; ทุกไฟล์ผ่าน signed CHECKSUM ก่อนบูต',[['config/mirrors.json','https://download.fedoraproject.org/pub/fedora/linux/releases'],['config/mirrors.json','https://dl.fedoraproject.org/pub/fedora/linux/releases'],['config/mirrors.json','https://mirrors.huaweicloud.com/repository/fedora/releases'],['config/mirrors.json','https://mirror.freedif.org/fedora/fedora/linux/releases'],['build/run-qemu-build.sh','https://fedoraproject.org/fedora.gpg']]);
acquire('TMOS','Steam launcher build asset','https://repo.steampowered.com/steam/archive/stable/','Build เลือก Steam stable launcher archive แล้วฝังใน USB เพื่อให้ติดตั้ง offline',[['build/build-usb.sh','steam/archive/stable/']],'เป็น tarball ของ Valve ไม่ใช่ RPM');

for (const entry of catalog) {
  entry.methods=[...new Set(entry.evidence.map(item=>{
    const text=texts.get(item.path); if(text===undefined)return '';
    return inferMethod(text.split(/\r?\n/),item.line-1);
  }).filter(Boolean))].join(', ');
}

const sourceBySuffix = new Map(files.filter(f=>f.scope==='source').map(f=>[f.path,f]));
const mismatches=[];
for (const f of files.filter(f=>f.scope==='package')) {
  const suffix=f.path.split('::/')[1]; if (!suffix) continue;
  const tail=suffix.split('/').slice(1).join('/');
  const source=f.app==='TMB' ? null : sourceBySuffix.get('App/'+f.app+'/'+tail);
  if(source && source.sha256!==f.sha256) mismatches.push({app:f.app,source:source.path,package:f.path,sourceSha256:source.sha256,packageSha256:f.sha256});
}
const data={schemaVersion:1,generatedAt:new Date().toISOString(),root:ROOT,apps,sourceOnly:SOURCE_ONLY,method:SOURCE_ONLY?'Static first-party source scan only; no package/archive scan, network capture, or binary reachability proof.':'Static source and selected archive text inspection; no network capture or binary reachability proof.',scope:{sourceRoots:['App','runtime','config','build','installer','Extension','build.sh','update.sh'],exclusions:['docs and tests','vendor/dependency directories','out/ generated system trees and VM disks','Chromium checkout outside this repository','OS/RPM implementation sources','native executable/pak/so bytecode behavior','network responses, user data, game/mod code and transitive subresources'],note:'Text URL references retain their context category; not all references are requests. Runtime wildcard entries are intentionally not expanded into guessed hosts.'},versions,archives,files,excluded,mismatches,acquisitions,catalog,records};
fs.mkdirSync(OUT,{recursive:true});
fs.writeFileSync(path.join(OUT,'url-inventory.json'),JSON.stringify(data,null,2)+'\n');
const encoded=JSON.stringify(data).replace(/</g,'\\u003c').replace(/\u2028/g,'\\u2028').replace(/\u2029/g,'\\u2029');
const html=fs.readFileSync(path.join(ROOT,'build/network-access.template.html'),'utf8').replace('__AUDIT_DATA__',encoded);
fs.writeFileSync(path.join(OUT,'url-inventory.html'),html);
console.log(JSON.stringify({files:files.length,references:records.length,reviewedEntries:catalog.length,archives:archives.length,sourcePackageDifferences:mismatches.length,html:path.join(OUT,'url-inventory.html')},null,2));
