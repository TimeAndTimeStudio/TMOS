import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import crypto from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {updateScrcpy} from '../../src/scenes/updater.js';
const release={tag_name:'v5.0.1',assets:[]};
test('scrcpy updater checks the official release and skips the installed version',async()=>{let requested;const result=await updateScrcpy({root:'/unused',currentVersion:'5.0.1',fetchFn:async url=>{requested=url;return Response.json(release);}});assert.equal(requested,'https://api.github.com/repos/Genymobile/scrcpy/releases/latest');assert.deepEqual(result,{version:'5.0.1',updated:false});});
test('scrcpy updater refuses an unverified protocol-series upgrade before downloading assets',async()=>{for(const tag of['v5.1.0','v6.0.0']){let downloaded=false;await assert.rejects(updateScrcpy({root:'/unused',currentVersion:'5.0.1',fetchFn:async url=>url.endsWith('/latest')?Response.json({...release,tag_name:tag}):(downloaded=true,new Response(''))}),/unsupported video protocol series/);assert.equal(downloaded,false);}});
test('scrcpy updater does not downgrade a newer bundled version',async()=>{const result=await updateScrcpy({root:'/unused',currentVersion:'5.0.2',fetchFn:async()=>Response.json(release)});assert.deepEqual(result,{version:'5.0.2',updated:false});});
test('scrcpy updater rejects release assets without a verified digest',async()=>{await assert.rejects(updateScrcpy({root:'/unused',currentVersion:'5.0',fetchFn:async()=>Response.json(release)}),/SHA-256/);});
test('scrcpy updater verifies and installs a bundle with matching runtime version',async()=>{
 const temp=await fs.mkdtemp(path.join(os.tmpdir(),'tms-update-test-')),root=path.join(temp,'scrcpy'),source=path.join(temp,'scrcpy-linux-x86_64-v5.0.1');
 try{await fs.mkdir(root);await fs.writeFile(path.join(root,'old'),'old');await fs.mkdir(source);for(const name of ['adb','scrcpy','scrcpy-server'])await fs.writeFile(path.join(source,name),'fixture');const archive=path.join(temp,'bundle.tar.gz');execFileSync('tar',['-czf',archive,'-C',temp,path.basename(source)]);const bytes=await fs.readFile(archive),url='https://github.com/Genymobile/scrcpy/releases/download/v5.0.1/scrcpy-linux-x86_64-v5.0.1.tar.gz';
 const fetchFn=async request=>request.endsWith('/latest')?Response.json({...release,assets:[{name:path.basename(url),browser_download_url:url,digest:'sha256:'+crypto.createHash('sha256').update(bytes).digest('hex')}]}):new Response(bytes);
 assert.deepEqual(await updateScrcpy({root,currentVersion:'5.0',fetchFn}),{version:'5.0.1',updated:true});assert.equal(JSON.parse(await fs.readFile(path.join(root,'version.json'))).version,'5.0.1');await assert.rejects(fs.access(path.join(root,'old')));assert.equal((await fs.stat(path.join(root,'adb'))).mode&0o777,0o755);
 }finally{await fs.rm(temp,{recursive:true,force:true});}
});
