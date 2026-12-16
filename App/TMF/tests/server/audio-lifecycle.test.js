import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
async function until(fn) {
  for(let i=0;i<200;i++) { const value=await fn(); if(value)return value; await sleep(25); }
  throw Error('timed out waiting for lifecycle state');
}
async function fixture() {
  const root=await fs.mkdtemp(path.join(os.tmpdir(),'tmf-audio-life-'));
  const fake=path.join(root,'ffplay');
  await fs.writeFile(fake,`#!${process.execPath}\nconst fs=require('fs');\nfs.writeFileSync(process.env.AUDIO_TEST_DIR+'/'+process.argv.at(-1).split('/').at(-1)+'.pid',String(process.pid));\nprocess.on('SIGTERM',()=>{fs.writeFileSync(process.env.AUDIO_TEST_DIR+'/'+process.argv.at(-1).split('/').at(-1)+'.stopped','yes');process.exit(0);});\nsetInterval(()=>{},1000);\n`,{mode:0o755});
  const server=spawn(process.execPath,[new URL('../../src/index.js',import.meta.url).pathname],{
    env:{...process.env,PATH:root+':'+process.env.PATH,AUDIO_TEST_DIR:root,TMF_PORT:'0',TMF_DATA_DIR:path.join(root,'data'),TMF_LOG_LEVEL:'silent'},stdio:['ignore','pipe','pipe']});
  let output='';server.stdout.on('data',chunk=>output+=chunk);server.stderr.on('data',chunk=>output+=chunk);
  const exit=once(server,'exit');
  const base=await until(()=>{if(server.exitCode!==null)throw Error(output);return output.match(/http:\/\/127\.0\.0\.1:\d+/)?.[0];});
  const post=async(url,body)=>fetch(base+url,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  const exists=async name=>fs.access(path.join(root,name)).then(()=>true,()=>false);
  return {server,exit,post,exists,root,async cleanup(){
    if(server.exitCode===null){server.kill('SIGTERM');await exit;}
    // Only fixture PIDs recorded by our fake ffplay are cleaned up on failure.
    for(const name of await fs.readdir(root))if(name.endsWith('.pid')&&!await exists(name.replace('.pid','.stopped'))){
      const pid=Number(await fs.readFile(path.join(root,name),'utf8'));try{process.kill(pid,'SIGTERM');}catch{}
    }
    await fs.rm(root,{recursive:true,force:true});
  }};
}

test('closing a main window stops its video audio and child tracks, rejects late play, then closes server',async()=>{
 const f=await fixture();
 try {
  await f.post('/api/window/ping',{id:'main',role:'main'});
  await f.post('/api/window/ping',{id:'viewer',role:'auxiliary',ownerId:'main'});
  await f.post('/api/window/ping',{id:'other',role:'main'});
  for(const id of ['main','viewer','other']) {
   const response=await f.post('/api/fs/audio/play',{id,path:'/fixture/'+id,windowId:id});assert.equal(response.status,200);
   await until(()=>f.exists(id+'.pid'));
  }
  await f.post('/api/window/close',{id:'main',role:'main'});
  await until(()=>f.exists('main.stopped'));await until(()=>f.exists('viewer.stopped'));
  const late=await f.post('/api/fs/audio/play',{id:'late',path:'/fixture/late',windowId:'viewer'});
  assert.equal(late.status,400);
  const ping=await f.post('/api/window/ping',{id:'viewer',role:'auxiliary',ownerId:'main'});
  assert.equal((await ping.json()).parentAlive,false);
  assert.equal(await f.exists('other.stopped'),false,'independent window keeps its audio');
  assert.equal(f.server.exitCode,null,'independent window keeps the server');
  await f.post('/api/window/close',{id:'other',role:'main'});
  await until(()=>f.exists('other.stopped'));
  await until(()=>f.server.exitCode!==null);
  assert.equal(f.server.exitCode,0);
 } finally {await f.cleanup();}
});

test('server SIGTERM stops its ffplay child even when no page close arrives',async()=>{
 const f=await fixture();
 try {
  await f.post('/api/fs/audio/play',{id:'orphan',path:'/fixture/orphan'});
  await until(()=>f.exists('orphan.pid'));
  f.server.kill('SIGTERM');await f.exit;
  await until(()=>f.exists('orphan.stopped'));
  assert.equal(f.server.exitCode,0);
 } finally {await f.cleanup();}
});
