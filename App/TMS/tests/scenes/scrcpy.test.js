import test from'node:test';import assert from'node:assert/strict';import{EventEmitter}from'node:events';import{PassThrough}from'node:stream';
import fs from'node:fs';import os from'node:os';import path from'node:path';
import{normalizePhone,parseDevices,serverArgs,MAX_SCRCPY_BITRATE,DEFAULT_SCRCPY_BITRATE,SCRCPY_MAX_FPS,createPhoneManager,SCRCPY_ROOT}from'../../src/scenes/scrcpy.js';
test('scrcpy defaults to 30 FPS and accepts the shared 60 FPS mode',()=>{assert.equal(DEFAULT_SCRCPY_BITRATE,50000000);assert.equal(SCRCPY_MAX_FPS,30);assert.equal(normalizePhone({}).bitrate,50000000);assert.equal(normalizePhone({bitrate:2147483647}).bitrate,50000000);const args=serverArgs({serial:'ABC',remote:'/data/local/tmp/test.jar',scid:'01234567',bitrate:MAX_SCRCPY_BITRATE});assert.ok(args.includes('control=false'));assert.ok(args.includes('audio=false'));assert.ok(!args.includes('raw_stream=true'));assert.ok(args.includes('video_bit_rate=50000000'));assert.ok(args.includes('max_fps=30'));assert.ok(serverArgs({serial:'ABC',remote:'/data/local/tmp/test.jar',scid:'01234567',bitrate:MAX_SCRCPY_BITRATE,fps:60}).includes('max_fps=60'));assert.throws(()=>serverArgs({serial:'ABC',remote:'/x',scid:'1',bitrate:1,fps:45}),/30 or 60/);assert.ok(!args.includes('control=true'));});
test('device list distinguishes authorization and validates serial/geometry',()=>{assert.deepEqual(parseDevices('List of devices attached\nABC device product:p model:Pixel_9 device:x\nDEF unauthorized\n'),[{serial:'ABC',state:'device',model:'Pixel 9'},{serial:'DEF',state:'unauthorized',model:'DEF'}]);for(const patch of[{serial:'bad\nserial'},{bitrate:0},{bitrate:1.5},{width:1},{control:true}])assert.throws(()=>normalizePhone(patch));});
test('existing default Android bitrate migrates to 50 Mbps',()=>{const dataDir=fs.mkdtempSync(path.join(os.tmpdir(),'tms-android-settings-'));try{fs.writeFileSync(path.join(dataDir,'android-scene.json'),JSON.stringify({bitrate:12000000}));const m=createPhoneManager({dataDir,systemScrcpyRoot:'/tmp/no-tmos-scrcpy'});assert.equal(m.status().bitrate,50000000);m.stop();}finally{fs.rmSync(dataDir,{recursive:true,force:true});}});
test('Android capture rejects an unverified scrcpy protocol series before spawning',async()=>{const root=fs.mkdtempSync(path.join(os.tmpdir(),'tms-scrcpy-protocol-version-'));try{fs.writeFileSync(path.join(root,'version.json'),JSON.stringify({version:'5.1.0'}));let spawned=false;const m=createPhoneManager({systemScrcpyRoot:root,spawnFn:()=>{spawned=true;throw new Error('must not spawn')}});await assert.rejects(m.start({serial:'ABC'}),/supported protocol series is 5[.]0[.]x/);assert.equal(spawned,false);m.stop();}finally{fs.rmSync(root,{recursive:true,force:true});}});
test('missing system Android capture reports an error instead of falling back to an app copy',async()=>{const m=createPhoneManager({systemScrcpyRoot:'/tmp/no-tmos-scrcpy'});assert.equal(m.status().available,false);await assert.rejects(m.start({}),/System scrcpy tools are missing/);m.stop();});
test('mocked authorized device streams video, publishes frames, and removes only its own forward',async()=>{
 const calls=[],children=[],sockets=[];
 const systemRoot=fs.mkdtempSync(path.join(os.tmpdir(),'tmos-system-scrcpy-'));for(const name of ['adb','scrcpy','scrcpy-server'])fs.writeFileSync(path.join(systemRoot,name),'system '+name);fs.writeFileSync(path.join(systemRoot,'version.json'),JSON.stringify({version:'5.0.1'}));
 const runner=async(file,args)=>{calls.push(args);return{stdout:args[0]==='devices'?'List of devices attached\nABC device model:Pixel\n':args.includes('forward')&&!args.includes('--remove')?'27183\n':''};};
 const spawnFn=(file,args,options)=>{const c=new EventEmitter();c.stdin=new PassThrough();c.stdout=new PassThrough();c.stderr=new PassThrough();c.stdio=[c.stdin,c.stdout,c.stderr,new PassThrough()];c.exitCode=null;c.stdinChunks=[];const write=c.stdin.write.bind(c.stdin);c.stdin.write=chunk=>{c.stdinChunks.push(Buffer.from(chunk));return write(chunk);};c.stdin.once('finish',()=>{c.exitCode=0;queueMicrotask(()=>c.emit('close',0));});c.kill=()=>{c.exitCode=0;queueMicrotask(()=>c.emit('close',0));return true;};children.push({file,args,options,c});return c;};
 const connectFn=()=>{const socket=new PassThrough();socket.destroy=PassThrough.prototype.destroy.bind(socket);sockets.push(socket);return socket;};
 const mediaEngine='/opt/tms/tms-kms-media';
 const m=createPhoneManager({runner,spawnFn,connectFn,mediaEnginePath:mediaEngine,displayProvider:async()=>'000000010000002a',systemScrcpyRoot:systemRoot});
 try{
  await Promise.all([m.start({serial:'ABC'}),m.start({serial:'ABC'})]);
  assert.equal(m.status().state,'connecting');
  assert.equal(children.filter(item=>item.file===mediaEngine).length,1,'concurrent starts create only the newest engine');
  const server=children.find(item=>item.args.some(arg=>String(arg).startsWith('video_bit_rate=')));
  const media=children.find(item=>item.file===mediaEngine);
  const audio=children.find(item=>item.file===path.join(systemRoot,'scrcpy'));
  assert.ok(server);assert.ok(server.args.includes('max_fps=30'));
  assert.ok(media);assert.deepEqual(media.args.slice(0,3),['--android-preview','000000010000002a','30']);
  assert.equal(media.options.env.LD_LIBRARY_PATH,'/usr/lib64:/usr/lib');
  assert.equal(media.options.env.LD_PRELOAD,undefined);
  assert.ok(audio);assert.ok(audio.args.includes('--audio-source=output'));
  assert.ok(!audio.args.includes('--record=/dev/stdout'));assert.ok(!audio.args.includes('--no-audio-playback'));
  const name=Buffer.alloc(64);name.write('Pixel');const codec=Buffer.alloc(4);codec.writeUInt32BE(0x68323634);
  const streamMeta=Buffer.alloc(12);streamMeta.writeUInt32BE(0x80000000);streamMeta.writeUInt32BE(360,4);streamMeta.writeUInt32BE(640,8);
  const packet=(pts,payload)=>{const value=Buffer.alloc(12+payload.length);value.writeBigUInt64BE((1n<<61n)|pts);value.writeUInt32BE(payload.length,8);value.set(payload,12);return value;};
  const wire=Buffer.concat([Buffer.from([0]),name,codec,streamMeta,packet(987654n,[1,2,3]),packet(1020987n,[4,5,6])]);
  sockets[0].write(wire);assert.deepEqual(media.c.stdinChunks,[wire]);
  const update={type:'media',state:'running',captured:1,sourceWidth:360,sourceHeight:640,sourceFps:30,screenSampleFps:29,compositedFps:30,encodedFps:28,previewFps:30,dropped:1};
  media.c.stdio[3].write(`${JSON.stringify(update)}\n`);
  assert.equal(m.status().state,'ready');assert.equal(m.status().videoWidth,360);assert.equal(m.status().sourceFps,30);
  assert.equal(m.status().screenFps,29);assert.equal(m.status().encodedFps,28);assert.equal(m.status().previewFps,30);assert.equal(m.status().droppedFrames,1);
  let updates=0;const off=m.subscribe(value=>{if(value)updates++;});
  media.c.stdio[3].write(`${JSON.stringify({...update,captured:2})}\n`);assert.equal(updates,1);off();
  await m.setFps(60);assert.equal(m.status().requestedFps,60);
  const restarted=children.filter(item=>item.file===mediaEngine).at(-1);assert.ok(restarted.args.includes('60'));
  const destination=new PassThrough();
  const publisherPromise=m.startPublisher({fps:60,destination});
  await new Promise(r=>setImmediate(r));
  const publisher=children.filter(item=>item.file===mediaEngine).at(-1);
  assert.ok(publisher.args.includes('--android-run'));
  publisher.c.stdio[3].write(`${JSON.stringify({...update,captured:1})}\n`);
  const publisherHandle=await publisherPromise;
  assert.equal(publisherHandle.child,publisher.c);
  await assert.rejects(m.setFps(30),/Stop streaming/);
  assert.equal(m.status().requestedFps,60);
  await publisherHandle.stop({resumePreview:false});
  assert.ok(calls.some(args=>args.includes('--remove')&&args.includes('tcp:27183')));
  assert.ok(!calls.some(args=>args.includes('kill-server')));
 }finally{m.stop();fs.rmSync(systemRoot,{recursive:true,force:true});}
});
test('scrcpy audio diagnostics stay inside the logger when its client exits',async()=>{
 const children=[],logs=[],systemRoot=fs.mkdtempSync(path.join(os.tmpdir(),'tmos-audio-scrcpy-'));for(const name of ['adb','scrcpy','scrcpy-server'])fs.writeFileSync(path.join(systemRoot,name),'system '+name);
 const runner=async(_file,args)=>({stdout:args[0]==='devices'?'List of devices attached\nABC device model:Pixel\n':args.includes('forward')&&!args.includes('--remove')?'27183\n':''});
 const spawnFn=(file,args)=>{const c=new EventEmitter();c.stdin=new PassThrough();c.stdout=new PassThrough();c.stderr=new PassThrough();c.exitCode=null;c.kill=()=>{c.exitCode=0;queueMicrotask(()=>c.emit('close',0));return true;};children.push({file,args,c});return c;};
 const logger={debug(){},warn:(message,meta)=>logs.push({message,meta}),info(){},error(){}};
 const m=createPhoneManager({runner,spawnFn,logger,displayProvider:async()=>'000000010000002a',systemScrcpyRoot:systemRoot});
 try{await m.start({serial:'ABC'});const audio=children.find(item=>item.file===path.join(systemRoot,'scrcpy'));assert.ok(audio);audio.c.stderr.write('audio capture unavailable');audio.c.emit('close',1,'exit');assert.ok(logs.some(item=>item.message==='Android audio forwarding stopped'&&item.meta.message.includes('audio capture unavailable')));}
 finally{m.stop();fs.rmSync(systemRoot,{recursive:true,force:true});}
});
