'use strict';

const http = require('node:http');
const fs = require('node:fs');
const fsp = fs.promises;
const path = require('node:path');
const os = require('node:os');
const crypto = require('node:crypto');
const { spawn: spawnProcess, execFile: execFileProcess } = require('node:child_process');
const { pathToFileURL } = require('node:url');
const model = require('./public/model.js');

const OUTPUT_FPS = 60;

const DATA_ROOT = path.resolve(process.env.TMV_DATA_DIR || __dirname);
const PROJECTS_ROOT = path.join(DATA_ROOT, 'projects');
const MAX_UPLOAD = 500 * 1024 * 1024;
const VAAPI_DEVICE = process.env.TMV_VAAPI_DEVICE?.trim() || process.env.TMS_VAAPI_DEVICE?.trim() || '/dev/dri/renderD128';
const FFMPEG_THREADS = Math.max(1, typeof os.availableParallelism === 'function' ? os.availableParallelism() : os.cpus().length);
const VOICE_RATE=48000,VOICE_FRAME_SAMPLES=960,VOICE_FRAME_BYTES=VOICE_FRAME_SAMPLES*2,MAX_VOICEOVER_BYTES=512*1024*1024;
const projects = new Map();
const jobs = new Map();
const activeChildren = new Set();
let initialization=null;
let micProcessorModule=null;
let shuttingDown=false;
function trackChild(child) {
  activeChildren.add(child);
  const forget=()=>activeChildren.delete(child);
  child.once('close',forget);
  child.once('error',forget);
  return child;
}
function spawn(...args) {
  return trackChild(spawnProcess(...args));
}
function execFile(...args) { return trackChild(execFileProcess(...args)); }
function exec(...args) {
  return new Promise((resolve, reject) => {
    execFile(...args, (error, stdout, stderr) => {
      if (error) {
        error.stdout = stdout;
        error.stderr = stderr;
        reject(error);
      } else resolve({stdout, stderr});
    });
  });
}
const supported = new Set(['.mp4','.mov','.webm','.mkv','.mp3','.m4a','.wav','.ogg','.flac','.aac','.opus','.mka','.png','.jpg','.jpeg','.webp']);
const mime = {
  '.html':'text/html; charset=utf-8','.css':'text/css','.js':'text/javascript',
  '.svg':'image/svg+xml','.ttf':'font/ttf','.png':'image/png','.jpg':'image/jpeg',
  '.jpeg':'image/jpeg','.webp':'image/webp','.mp4':'video/mp4','.mov':'video/quicktime',
  '.webm':'video/webm','.mkv':'video/x-matroska','.mp3':'audio/mpeg','.m4a':'audio/mp4',
  '.mka':'audio/x-matroska','.wav':'audio/wav','.ogg':'audio/ogg','.flac':'audio/flac','.aac':'audio/aac','.opus':'audio/ogg'
};
const json = (res, status, value) => {
  res.writeHead(status, { 'Content-Type':'application/json; charset=utf-8', 'Cache-Control':'no-store' });
  res.end(JSON.stringify(value));
};
const uid = () => crypto.randomUUID();
const safeId = value => typeof value === 'string' && /^[a-zA-Z0-9_-]{1,80}$/.test(value);

function projectPaths(id) {
  if (!safeId(id)) throw Object.assign(new Error('Invalid project ID.'), { status:400 });
  const root = path.join(PROJECTS_ROOT, id);
  return { root, media:path.join(root,'media'), exports:path.join(root,'exports'), cache:path.join(root,'cache'), manifest:path.join(root,'project.json') };
}
function publicMedia(media) {
  const { file, audioFile, ...safe } = media;
  return safe;
}
function projectSummary(project) {
  return { id:project.id, name:project.name, updatedAt:project.updatedAt, mediaCount:project.media.size };
}
async function saveProject(project) {
  project.updatedAt = new Date().toISOString();
  await fsp.mkdir(project.paths.root, { recursive:true });
  await fsp.writeFile(project.paths.manifest, JSON.stringify({
    id:project.id, name:project.name, updatedAt:project.updatedAt, document:project.document
  }, null, 2));
}
async function newProject(name, id = uid()) {
  const paths = projectPaths(id);
  await Promise.all([paths.media, paths.exports, paths.cache].map(dir => fsp.mkdir(dir, { recursive:true })));
  const document = model.project();
  document.name = String(name || 'Untitled project').trim().slice(0,80) || 'Untitled project';
  const project = { id, name:document.name, updatedAt:new Date().toISOString(), document, media:new Map(), paths };
  projects.set(id, project);
  await saveProject(project);
  return project;
}
function getProject(id) {
  const project = projects.get(id);
  if (!project) throw Object.assign(new Error('Project not found.'), { status:404 });
  return project;
}
async function probe(file) {
  const { stdout } = await exec('ffprobe', ['-v','error','-show_format','-show_streams','-of','json',file], { timeout:15000, maxBuffer:2*1024*1024 });
  const data = JSON.parse(stdout);
  const video = (data.streams || []).find(stream => stream.codec_type === 'video'&&!stream.disposition?.attached_pic);
  const audio = (data.streams || []).find(stream => stream.codec_type === 'audio');
  const [num, den] = String(video && video.avg_frame_rate || '0/1').split('/').map(Number);
  return { duration:Number(data.format && data.format.duration) || 5, width:video && video.width || 0, height:video && video.height || 0, hasVideo:!!video, hasAudio:!!audio, videoCodec:video?.codec_name||null, videoPixelFormat:video?.pix_fmt||null, videoStreamIndex:video?.index??0, audioCodec:audio?.codec_name||null, audioStreams:(data.streams||[]).filter(stream=>stream.codec_type==='audio').map(stream=>({codec:stream.codec_name,sampleFormat:stream.sample_fmt,sampleRate:Number(stream.sample_rate),channels:stream.channels})), fps:den ? num/den : 0 };
}
async function registerMedia(project, filename, originalName, onProgress=()=>{}) {
  const ext=path.extname(filename).toLowerCase(),id=path.basename(filename,ext);
  let file=path.join(project.paths.media,filename),info=await probe(file),meta={};
  try{meta=JSON.parse(await fsp.readFile(path.join(project.paths.media,id+'.json'),'utf8'))}catch{}
  const image=['.png','.jpg','.jpeg','.webp'].includes(ext);
  if(image){
    info.hasVideo=true;info.hasAudio=false;
    // Still images default to five seconds on the timeline. Freeze-frame
    // stills persist a longer source duration so their clip can be longer and
    // keep a short default length when dragged from the media library.
    info.duration=Number(meta.duration)>0?Number(meta.duration):5;
    info.defaultDuration=Number(meta.defaultDuration)>0?Math.min(Number(meta.defaultDuration),info.duration):Math.min(info.duration,5);
    if(meta.freezeSource&&typeof meta.freezeSource==='object')info.freezeSource=meta.freezeSource;
  } else if(meta.encodingProfile!==ENCODING_PROFILE){
    const converted=await normalizeImportedMedia(project,file,id,info,onProgress);
    file=converted.file;filename=converted.filename;info=converted.info;
  }
  const entry={...info,id,filename,originalName:originalName||meta.originalName||filename,contentType:mime[path.extname(filename)]||'application/octet-stream',encodingProfile:image?null:ENCODING_PROFILE,file};
  project.media.set(id,entry);
  const written={
    ...meta,originalName:entry.originalName,encodingProfile:image?null:ENCODING_PROFILE,
    ...(image&&Number.isFinite(entry.duration)?{duration:entry.duration,defaultDuration:entry.defaultDuration}:{})
  };
  await fsp.writeFile(path.join(project.paths.media,id+'.json'),JSON.stringify(written));
  if(entry.hasAudio)prepareAudio(project,entry).catch(()=>{});
  return entry;
}
const FREEZE_MIN_DURATION=0.1;
// A freeze still can outlive the default three-second insert. Keep a one-minute
// source duration so the Inspector can extend it without re-encoding; the media
// entry also remembers the short default length used when it is dragged in.
const FREEZE_SOURCE_HOLD=60;
const FREEZE_MAX_DURATION=600;
function freezeMediaDuration(duration){
  const value=Number(duration);
  return Math.max(FREEZE_SOURCE_HOLD,Math.min(FREEZE_MAX_DURATION,Number.isFinite(value)&&value>0?value:FREEZE_SOURCE_HOLD));
}
function clampFreezeTime(time,duration){
  const value=Number(time);
  return Math.max(0,Math.min(Math.max(0,Number(duration)||0),Number.isFinite(value)?value:0));
}
function freezeFrameArgs({input,output,time,duration,width,height}){
  const outWidth=Math.max(2,Math.round(Number(width)||1920)),outHeight=Math.max(2,Math.round(Number(height)||1080));
  const at=clampFreezeTime(time,duration);
  return ['-hide_banner','-loglevel','error','-ss',at.toFixed(3),'-i',input,'-frames:v','1','-an',
    '-vf',`scale=${outWidth}:${outHeight}:force_original_aspect_ratio=decrease,pad=${outWidth}:${outHeight}:(ow-iw)/2:(oh-ih)/2:color=black,setsar=1`,
    '-f','image2','-vcodec','png','-y',output];
}
async function createFreezeFrame(project,media,sourceTime,duration){
  if(!media?.file)throw Object.assign(new Error('Media not found.'),{status:404});
  if(!media.hasVideo||media.contentType?.startsWith('audio/'))throw Object.assign(new Error('Freeze needs a video or image clip.'),{status:400});
  const timeline=project.document?.timeline||{},id=uid(),filename=id+'.png';
  const output=path.join(project.paths.media,filename),sidecar=path.join(project.paths.media,id+'.json');
  // A still image has one frame; seeking into its timeline length would make
  // FFmpeg look for a frame that does not exist.
  const isImage=String(media.contentType||'').startsWith('image/');
  const at=isImage?0:clampFreezeTime(sourceTime,media.duration),seconds=Math.max(FREEZE_MIN_DURATION,Math.min(FREEZE_MAX_DURATION,Number(duration)||3));
  // Extract at the source frame size (not the project canvas) so the still
  // keeps the same geometry as the clip it came from, including portrait video.
  const frameWidth=Math.max(2,Math.round(Number(media.width)||Number(timeline.outputWidth)||1920));
  const frameHeight=Math.max(2,Math.round(Number(media.height)||Number(timeline.outputHeight)||1080));
  const label='Freeze · '+String(media.originalName||media.filename||'clip').slice(0,60)+' · '+at.toFixed(2)+'s';
  try{
    await exec('ffmpeg',freezeFrameArgs({input:media.file,output,time:at,duration:media.duration,width:frameWidth,height:frameHeight}),{timeout:120000,maxBuffer:1024*1024});
  }catch(error){
    await fsp.rm(output,{force:true});
    throw Object.assign(new Error('Could not create the freeze frame. '+String(error.stderr||error.message).trim().slice(-400)),{status:422});
  }
  await fsp.writeFile(sidecar,JSON.stringify({
    originalName:label,encodingProfile:null,duration:freezeMediaDuration(seconds),
    defaultDuration:seconds,freezeSource:{mediaId:media.id,sourceTime:at}
  }));
  try{
    return await registerMedia(project,filename,label);
  }catch(error){
    await Promise.all([fsp.rm(output,{force:true}),fsp.rm(sidecar,{force:true})]);
    throw error;
  }
}
function wavHeader(dataBytes=0){
  const header=Buffer.alloc(44);header.write('RIFF',0);header.writeUInt32LE(36+dataBytes,4);header.write('WAVE',8);header.write('fmt ',12);header.writeUInt32LE(16,16);header.writeUInt16LE(1,20);header.writeUInt16LE(1,22);header.writeUInt32LE(VOICE_RATE,24);header.writeUInt32LE(VOICE_RATE*2,28);header.writeUInt16LE(2,32);header.writeUInt16LE(16,34);header.write('data',36);header.writeUInt32LE(dataBytes,40);return header;
}
async function listMicrophones(){
  let sourceText='',defaultText='';
  try{[{stdout:sourceText},{stdout:defaultText}]=await Promise.all([
    exec('pactl',['-f','json','list','sources'],{timeout:5000,maxBuffer:2*1024*1024}),
    exec('pactl',['get-default-source'],{timeout:5000}).catch(()=>({stdout:''}))
  ])}catch(error){return {defaultSource:'',sources:[]}}
  const all=JSON.parse(sourceText),defaultSource=defaultText.trim();
  const sources=all
    .filter(item=>item?.name&&item.properties?.['device.class']!=='monitor'&&!String(item.name).endsWith('.monitor'))
    .map(item=>({name:item.name,label:item.description||item.properties?.['node.description']||item.name}));
  return {defaultSource,sources};
}
async function startVoiceover(project,requestedSource){
  if(project.voiceover)throw Object.assign(new Error('A voiceover is already recording.'),{status:409});
  let sourceText='',defaultText='';
  try{[{stdout:sourceText},{stdout:defaultText}]=await Promise.all([
    exec('pactl',['-f','json','list','sources'],{timeout:5000,maxBuffer:2*1024*1024}),
    exec('pactl',['get-default-source'],{timeout:5000}).catch(()=>({stdout:''}))
  ])}catch(error){throw Object.assign(new Error('The system microphone service is unavailable: '+error.message),{status:503})}
  const sources=JSON.parse(sourceText),defaultSource=defaultText.trim();
  const wanted=typeof requestedSource==='string'?requestedSource.trim():'';
  const isMic=item=>item&&item.properties?.['device.class']!=='monitor'&&!String(item.name).endsWith('.monitor');
  const source=(wanted&&sources.find(item=>item.name===wanted&&isMic(item)))||sources.find(item=>item.name===defaultSource&&isMic(item))||sources.find(isMic);
  if(!source)throw Object.assign(new Error('No microphone input is available.'),{status:503});
  if(!micProcessorModule)micProcessorModule=import(pathToFileURL(path.join(__dirname,'public/mic-processor.js')).href);
  const {MicProcessor}=await micProcessorModule,id=uid(),filename=id+'.wav',file=path.join(project.paths.media,filename);
  await fsp.writeFile(file,wavHeader());
  const writer=fs.createWriteStream(file,{flags:'a'}),processor=new MicProcessor(VOICE_RATE,{noiseSuppression:true,gain:1,nearVoice:40});
  const child=spawn('parec',['--raw','--format=s16le',`--rate=${VOICE_RATE}`,'--channels=1','--latency-msec=20',`--device=${source.name}`],{stdio:['ignore','pipe','pipe']});
  let firstPcmResolve,firstPcmReject;
  const firstPcm=new Promise((resolve,reject)=>{firstPcmResolve=resolve;firstPcmReject=reject});
  void firstPcm.catch(()=>{});
  const session={file,filename,child,writer,processor,bytes:0,carry:Buffer.alloc(0),stderr:'',error:null,stopping:false,firstPcm};
  project.voiceover=session;
  const encode=data=>{
    if(session.error)return;
    const samples=new Float32Array(data.length/2),out=Buffer.allocUnsafe(data.length);
    for(let i=0;i<samples.length;i++)samples[i]=data.readInt16LE(i*2)/32768;
    processor.process(samples);
    for(let i=0;i<samples.length;i++){const value=Math.max(-.95,Math.min(.95,samples[i]));out.writeInt16LE(Math.round(value*(value<0?32768:32767)),i*2)}
    session.bytes+=out.length;if(session.bytes>MAX_VOICEOVER_BYTES){session.error=new Error('Voiceover reached the 512 MB recording limit.');child.kill('SIGTERM');return}
    if(!writer.write(out)){child.stdout.pause();writer.once('drain',()=>child.stdout.resume())}
  };
  child.stdout.on('data',chunk=>{
    if(session.error)return;
    if(chunk.length>=VOICE_FRAME_BYTES)firstPcmResolve();
    const data=session.carry.length?Buffer.concat([session.carry,chunk]):chunk;
    const usable=data.length-data.length%VOICE_FRAME_BYTES;
    for(let offset=0;offset<usable;offset+=VOICE_FRAME_BYTES)encode(data.subarray(offset,offset+VOICE_FRAME_BYTES));
    session.carry=Buffer.from(data.subarray(usable));
  });
  child.stderr.on('data',chunk=>{session.stderr=(session.stderr+chunk.toString()).slice(-1200)});
  child.on('error',error=>{session.error=error;firstPcmReject(error)});
  writer.on('error',error=>{session.error=error;try{child.kill('SIGTERM')}catch{};firstPcmReject(error)});
  session.finished=new Promise(resolve=>child.once('close',(code,signal)=>{
    if(!session.stopping&&!session.error)session.error=new Error(session.stderr.trim()||`Microphone capture stopped (${code??signal??'unknown'}).`);
    if(!session.bytes)firstPcmReject(session.error||new Error('Microphone capture exited without audio samples.'));
    if(session.carry.length>=2&&!session.error){const samples=session.carry.subarray(0,session.carry.length-session.carry.length%2);if(samples.length){const padded=Buffer.alloc(VOICE_FRAME_BYTES);samples.copy(padded);encode(padded.subarray(0,samples.length))}}
    processor.destroy();writer.end(()=>resolve());
  }));
  try {
    await new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>finish(new Error('Microphone capture did not start within 5 seconds.')),5000);
      const finish=error=>{clearTimeout(timer);error?reject(error):resolve()};
      child.once('spawn',()=>finish());
      child.once('error',finish);
    });
    await new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>finish(new Error('No microphone audio arrived within 5 seconds. Check microphone access and the selected input device.')),5000);
      const finish=error=>{clearTimeout(timer);error?reject(error):resolve()};
      firstPcm.then(()=>finish(),finish);
      session.finished.then(()=>finish(session.error||new Error('Microphone capture stopped before audio arrived.')));
    });
  } catch(error) {
    session.stopping=true;
    try{child.kill('SIGTERM')}catch{}
    await session.finished;
    project.voiceover=null;
    await fsp.rm(file,{force:true});
    throw Object.assign(new Error('Could not start microphone capture: '+(session.stderr.trim()||error.message)),{status:503});
  }
  return {recording:true,noiseReduction:true,source:source.description||source.name};
}
async function stopVoiceover(project){
  const session=project.voiceover;if(!session)throw Object.assign(new Error('No voiceover is recording.'),{status:409});
  if(session.stopping)throw Object.assign(new Error('Voiceover stop is already in progress.'),{status:409});
  session.stopping=true;try{session.child.kill('SIGTERM')}catch{}
  await session.finished;
  project.voiceover=null;
  if(session.error||session.bytes<VOICE_FRAME_BYTES){await fsp.rm(session.file,{force:true});throw Object.assign(new Error(session.error?.message||'The recording was too short.'),{status:422})}
  const handle=await fsp.open(session.file,'r+');try{await handle.write(wavHeader(session.bytes),0,44,0);await handle.sync()}finally{await handle.close()}
  await fsp.writeFile(path.join(project.paths.media,path.basename(session.file,'.wav')+'.json'),JSON.stringify({originalName:`Voiceover ${new Date().toLocaleString()}`,encodingProfile:ENCODING_PROFILE}));
  const media=await registerMedia(project,session.filename,`Voiceover ${new Date().toLocaleString()}`);
  await saveProject(project);return publicMedia(media);
}
async function loadProject(id) {
  const paths = projectPaths(id);
  const saved = JSON.parse(await fsp.readFile(paths.manifest,'utf8'));
  const document = model.migrate(saved.document);
  const project = {
    id, name:String(saved.name || document.name || 'Untitled project').slice(0,80),
    updatedAt:saved.updatedAt || new Date(0).toISOString(), document, media:new Map(), paths, importErrors:[]
  };
  await Promise.all([paths.media, paths.exports, paths.cache].map(dir => fsp.mkdir(dir, { recursive:true })));
  await fsp.rm(path.join(paths.cache,'preview-stream'),{recursive:true,force:true});
  for (const entry of await fsp.readdir(paths.media, { withFileTypes:true })) {
    if (!entry.isFile() || entry.name.startsWith('.') || !supported.has(path.extname(entry.name).toLowerCase())) continue;
    try { await registerMedia(project, entry.name); } catch(error) {project.importErrors.push({filename:entry.name,error:String(error.stderr||error.message).slice(-1200)})}
  }
  projects.set(id, project);
  return project;
}
async function moveLegacyFile(source, target) {
  try { await fsp.rename(source,target); }
  catch { await fsp.copyFile(source,target); await fsp.rm(source,{force:true}); }
}
async function loadAllProjects() {
  await fsp.mkdir(PROJECTS_ROOT,{recursive:true});
  const dirs = await fsp.readdir(PROJECTS_ROOT,{withFileTypes:true});
  for (const entry of dirs) {
    if (!entry.isDirectory() || !safeId(entry.name)) continue;
    try { await loadProject(entry.name); } catch {}
  }
  if (projects.size) return;
  const legacyUpload = path.join(DATA_ROOT,'uploads');
  const legacyFiles = await fsp.readdir(legacyUpload).catch(() => []);
  const project = await newProject(legacyFiles.some(name => supported.has(path.extname(name).toLowerCase())) ? 'Recovered project' : 'Untitled project');
  for (const filename of legacyFiles) {
    if (!supported.has(path.extname(filename).toLowerCase())) continue;
    try {
      await moveLegacyFile(path.join(legacyUpload,filename),path.join(project.paths.media,filename));
      const oldMeta=path.join(legacyUpload,filename+'.json');
      const oldMetaShort=path.join(legacyUpload,path.basename(filename,path.extname(filename))+'.json');
      let originalName=null;
      for(const sidecar of [oldMeta,oldMetaShort]) {
        try { const meta=JSON.parse(await fsp.readFile(sidecar,'utf8')); originalName=originalName||meta.originalName; } catch {}
        if(fs.existsSync(sidecar))await fsp.rm(sidecar,{force:true});
      }
      await registerMedia(project,filename,originalName);
    } catch(error) {if(!project.importErrors)project.importErrors=[];project.importErrors.push({filename,error:String(error.stderr||error.message).slice(-1200)})}
  }
  await saveProject(project);
}

const ENCODING_PROFILE='tmv-lossless-ffv1-pcm-v2';
function pcmEncoder(format){
  const codecs={u8:'pcm_u8',u8p:'pcm_u8',s16:'pcm_s16le',s16p:'pcm_s16le',s32:'pcm_s32le',s32p:'pcm_s32le',s64:'pcm_s64le',s64p:'pcm_s64le',flt:'pcm_f32le',fltp:'pcm_f32le',dbl:'pcm_f64le',dblp:'pcm_f64le'};
  if(!codecs[format])throw new Error('This audio sample format cannot be converted without loss: '+format);
  return codecs[format];
}
function ffmpegProgress(args,duration,onProgress=()=>{}){
  return new Promise((resolve,reject)=>{
    const child=spawn('ffmpeg',['-progress','pipe:3','-nostats','-stats_period','0.15',...args],{stdio:['ignore','pipe','pipe','pipe']});
    let stdout='',stderr='',pending='';
    const timer=setTimeout(()=>{child.kill('SIGTERM');reject(new Error('Media processing timed out.'))},2*60*60*1000);
    child.stdout.on('data',chunk=>{stdout=(stdout+chunk).slice(-1024*1024)});
    child.stderr.on('data',chunk=>{stderr=(stderr+chunk).slice(-8000)});
    child.stdio[3].on('data',chunk=>{
      pending+=chunk.toString();const lines=pending.split('\n');pending=lines.pop();
      for(const line of lines){const match=/^out_time_us=(\d+)/.exec(line);if(match)onProgress(Math.max(0,Math.min(99,Number(match[1])/1e6/Math.max(.001,duration)*100)))}
    });
    child.on('error',error=>{clearTimeout(timer);reject(error)});
    child.on('close',code=>{clearTimeout(timer);if(code===0){onProgress(100);resolve({stdout,stderr})}else reject(new Error(stderr||'FFmpeg stopped with status '+code))});
  });
}
async function decodedDigest(file,map,encoder,pixelFormat,duration,onProgress){
  const args=['-hide_banner','-loglevel','error','-noautorotate','-i',file,'-map',map];
  if(encoder==='rawvideo')args.push('-c:v','rawvideo','-fps_mode','passthrough','-threads:v','1','-pix_fmt','+'+pixelFormat);
  else args.push('-c:a',encoder);
  args.push('-f','hash','-hash','sha256','pipe:1');
  const result=await ffmpegProgress(args,duration,onProgress);
  return result.stdout.trim();
}
async function verifyLossless(source,converted,info,onProgress=()=>{}){
  const streams=[];
  if(info.hasVideo)streams.push(['0:'+info.videoStreamIndex,'0:v:0','rawvideo',info.videoPixelFormat]);
  for(let i=0;i<info.audioStreams.length;i++)streams.push(['0:a:'+i,'0:a:'+i,pcmEncoder(info.audioStreams[i].sampleFormat),null]);
  for(let index=0;index<streams.length;index++){
    const [sourceMap,targetMap,encoder,pixelFormat]=streams[index],progress=[0,0];
    const report=(part,value)=>{progress[part]=value;onProgress((index+(progress[0]+progress[1])/200)/streams.length*100)};
    const [before,after]=await Promise.all([decodedDigest(source,sourceMap,encoder,pixelFormat,info.duration,value=>report(0,value)),decodedDigest(converted,targetMap,encoder,pixelFormat,info.duration,value=>report(1,value))]);
    if(!before||before!==after)throw new Error('Lossless verification failed: decoded video/audio samples changed. The original was kept.');
  }
}
async function normalizeImportedMedia(project,file,id,info,onProgress=()=>{}){
  const video=info.hasVideo,extension=video?'.mkv':'.mka';
  const output=path.join(project.paths.media,id+extension),temporary=path.join(project.paths.media,'.converting-'+id+extension);
  await new Promise((resolve,reject)=>{
    assetQueue.push({run:async()=>{
      try{
        const args=['-hide_banner','-loglevel','error','-noautorotate','-i',file];
        if(video){
          args.push('-map','0:'+info.videoStreamIndex,'-c:v','ffv1','-level','3','-g','1','-slicecrc','1','-fps_mode','passthrough');
          if(!info.videoPixelFormat)throw new Error('Cannot determine the source pixel format for lossless conversion.');
          args.push('-pix_fmt','+'+info.videoPixelFormat);
        }
        args.push('-map','0:a?');
        for(let i=0;i<info.audioStreams.length;i++)args.push('-c:a:'+i,pcmEncoder(info.audioStreams[i].sampleFormat));
        args.push('-map_metadata','0','-map_chapters','0','-sn','-dn','-f','matroska','-y',temporary);
        onProgress({phase:'converting',percent:0});
        await ffmpegProgress(args,info.duration,percent=>onProgress({phase:'converting',percent}));
        const checked=await probe(temporary);
        if(video&&(!checked.hasVideo||checked.videoCodec!=='ffv1'||checked.width!==info.width||checked.height!==info.height||checked.videoPixelFormat!==info.videoPixelFormat))throw new Error('Lossless video validation failed.');
        if(checked.audioStreams.length!==info.audioStreams.length||checked.audioStreams.some((stream,i)=>stream.codec!==pcmEncoder(info.audioStreams[i].sampleFormat)||stream.sampleRate!==info.audioStreams[i].sampleRate||stream.channels!==info.audioStreams[i].channels))throw new Error('Lossless audio validation failed.');
        onProgress({phase:'verifying',percent:0});
        await verifyLossless(file,temporary,info,percent=>onProgress({phase:'verifying',percent}));
        await fsp.rename(temporary,output);
        if(file!==output)await fsp.rm(file);
      }catch(error){await fsp.rm(temporary,{force:true});throw error}
    },resolve,reject});pumpAssets();
  });
  return {file:output,filename:id+extension,info:await probe(output)};
}
// Project-local derived media. Limit background decoding to two jobs at a time.
const assetTasks=new Map(),assetQueue=[];
let assetWorkers=0;
function pumpAssets(){
  while(assetWorkers<2&&assetQueue.length){
    const task=assetQueue.shift();assetWorkers++;
    Promise.resolve().then(task.run).then(task.resolve,task.reject).finally(()=>{assetWorkers--;pumpAssets()});
  }
}
async function cachedAsset(project,key,extension,produce){
  const digest=crypto.createHash('sha256').update(key).digest('hex');
  const isPreviewFrame=key.startsWith('preview-frame-v8-');
  const output=isPreviewFrame?path.join(project.paths.cache,'frames',digest.slice(0,2),digest+extension):path.join(project.paths.cache,digest+extension);
  if(fs.existsSync(output))return output;
  if(assetTasks.has(output))return assetTasks.get(output);
  const pending=new Promise((resolve,reject)=>{assetQueue.push({run:async()=>{
    const temporary=output+'.part';
    try{await fsp.mkdir(path.dirname(output),{recursive:true});await produce(temporary);await fsp.rename(temporary,output);return output}
    catch(error){await fsp.rm(temporary,{force:true});throw error}
  },resolve,reject});pumpAssets()});
  assetTasks.set(output,pending);
  try{return await pending}finally{assetTasks.delete(output)}
}
function previewStateAt(document,time,mediaMap){
  const timeline=document.timeline,fps=Number(timeline.fps)||OUTPUT_FPS,frame=Math.max(0,Math.round(Number(time)*fps)),at=frame/fps,visual=[];
  for(const [trackIndex,track] of (timeline.tracks||[]).entries()){
    if(track.muted)continue;
    for(const clip of track.clips||[]){
      if(clip.type==='audio'||at<clip.timelineStart||at>=model.end(clip))continue;
      const media=clip.type==='text'?null:mediaMap.get(clip.sourceId);
      if(clip.type!=='text'&&!media?.hasVideo)continue;
      const rect=model.rect(clip,media,timeline,at);
      visual.push({trackIndex,type:clip.type,sourceId:clip.sourceId||null,sourceFrame:clip.type==='image'?0:Math.round((clip.sourceIn+at-clip.timelineStart)*fps),rect,opacity:clip.opacity??1,text:clip.type==='text'?clip.text:null,color:clip.type==='text'?clip.color:null,fontSize:clip.type==='text'?clip.fontSize:null});
    }
  }
  return {frame,width:timeline.outputWidth,height:timeline.outputHeight,fps,visual};
}
function previewFrameCacheKey(document,time,mediaMap){return 'preview-frame-v6-size-'+JSON.stringify(previewStateAt(document,time,mediaMap))}
function previewFrameCachePath(project,document,time){
  const key=previewFrameCacheKey(document,time,project.media),digest=crypto.createHash('sha256').update(key).digest('hex');
  return path.join(project.paths.cache,'frames',digest.slice(0,2),digest+'.jpg');
}
async function previewFrameCache(project,document,time,providedFrame=null){
  const timeline=document.timeline,fps=Number(timeline.fps)||OUTPUT_FPS,frame=Math.max(0,Math.round(Number(time)*fps)),at=frame/fps;
  const key=previewFrameCacheKey(document,at,project.media);
  return cachedAsset(project,key,'.jpg',async temporary=>{
    if(providedFrame){await fsp.writeFile(temporary,providedFrame);return}
    const render=await makeRender({...project,document},at,true,false);
    await exec('ffmpeg',[...render.args,'-filter_complex',render.graph,'-map','[outv]','-an','-frames:v','1','-threads:v',String(FFMPEG_THREADS),'-q:v','4','-f','image2','-vcodec','mjpeg','-y',temporary],{timeout:120000,maxBuffer:1024*1024});
  });
}
async function renderPreviewSegment(project,document,start,count,generation){
  const render=await makeRender({...project,document},start,true,false,{animatedFrames:true});
  const args=[...render.args,'-filter_complex',render.graph,'-map','[outv]','-an','-c:v','mjpeg','-threads:v',String(FFMPEG_THREADS),'-q:v','4','-r','60','-frames:v',String(count),'-f','image2pipe','pipe:1'];
  return new Promise((resolve,reject)=>{
    const child=spawn('ffmpeg',args,{stdio:['ignore','pipe','pipe']});
    project.previewCacheProcess=child;
    if(!project.previewProcesses)project.previewProcesses=new Set();project.previewProcesses.add(child);
    try{os.setPriority(child.pid,os.constants.priority.PRIORITY_BELOW_NORMAL)}catch{}
    let buffer=Buffer.alloc(0),index=0,pendingWrites=0,error='',writeError=null,closed=false;const writes=[],startMarker=Buffer.from([0xff,0xd8]),endMarker=Buffer.from([0xff,0xd9]);
    const fail=cause=>{if(closed)return;closed=true;reject(cause)};
    const processBuffer=()=>{
      while(true){
        if(pendingWrites>=8){child.stdout.pause();break}
        const begin=buffer.indexOf(startMarker);if(begin<0){buffer=buffer.length&&buffer[buffer.length-1]===0xff?buffer.subarray(buffer.length-1):Buffer.alloc(0);break}
        const end=buffer.indexOf(endMarker,begin+2);if(end<0){if(begin)buffer=buffer.subarray(begin);break}
        const frame=Buffer.from(buffer.subarray(begin,end+2));buffer=buffer.subarray(end+2);
        const at=start+index/60;index++;
        if(project.previewCacheGeneration===generation){
          pendingWrites++;
          const write=previewFrameCache(project,document,at,frame).catch(cause=>{writeError=writeError||cause}).finally(()=>{pendingWrites--;if(!closed){processBuffer();if(pendingWrites<8)child.stdout.resume()}});
          write.catch(()=>{});writes.push(write);
        }
      }
    };
    child.stdout.on('data',chunk=>{buffer=buffer.length?Buffer.concat([buffer,chunk]):chunk;processBuffer()});
    child.stderr.on('data',chunk=>{error=(error+chunk.toString()).slice(-2500)});
    child.on('error',fail);
    child.on('close',async code=>{
      project.previewProcesses?.delete(child);if(project.previewCacheProcess===child)project.previewCacheProcess=null;
      if(closed)return;closed=true;
      try{await Promise.all(writes)}catch(cause){reject(cause);return}
      if(writeError){reject(writeError);return}
      if(code===0)resolve(index);else reject(new Error(error||'Preview cache render failed with status '+code));
    });
  });
}
async function warmPreviewCache(project,document,generation,priorityTime=0){
  const fps=Number(document.timeline.fps)||OUTPUT_FPS,total=model.duration(document.timeline),frameCount=Math.ceil(total*fps);
  const chunkSize=fps*10;
  const chunkCount=Math.ceil(frameCount/chunkSize),priority=Math.max(0,Math.min(chunkCount-1,Math.floor(Math.max(0,priorityTime)*fps/chunkSize))),order=[];
  if(chunkCount){order.push(priority);for(let distance=1;order.length<chunkCount;distance++){if(priority+distance<chunkCount)order.push(priority+distance);if(priority-distance>=0)order.push(priority-distance)}}
  for(const chunkIndex of order){
    if(project.previewCacheGeneration!==generation)return;
    const first=chunkIndex*chunkSize;
    const count=Math.min(chunkSize,frameCount-first),missing=[];
    for(let index=0;index<count;index++){
      const at=(first+index)/fps,state=previewStateAt(document,at,project.media);
      missing.push(Boolean(state.visual.length&&!fs.existsSync(previewFrameCachePath(project,document,at))));
    }
    for(let index=0;index<count;){
      if(!missing[index]){index++;continue}
      const runStart=index;
      while(index<count&&missing[index])index++;
      if(project.previewCacheGeneration!==generation)return;
      try{await renderPreviewSegment(project,document,(first+runStart)/fps,index-runStart,generation)}catch(error){if(project.previewCacheGeneration===generation)project.previewCacheError=error.message;return}
    }
  }
  if(project.previewCacheGeneration===generation)project.previewCacheError=null;
}
async function prepareAudio(_project,media){
  if(!media.hasAudio)return null;
  // Imported audio is already lossless PCM. Decode/mix it at playback time.
  media.audioFile=media.file;media.audioStatus='ready';media.audioError=null;
  return media.file;
}
async function waveform(project,media){
  if(!media.hasAudio)return {duration:media.duration,peaks:[],rms:[]};
  const audioFile=await prepareAudio(project,media);
  const output=await cachedAsset(project,'waveform-v1-'+media.id,'.json',temporary=>new Promise((resolve,reject)=>{
    const sampleRate=8000,bins=Math.min(30000,Math.max(64,Math.ceil(media.duration*100)));
    const peaks=new Float32Array(bins),squares=new Float64Array(bins),counts=new Uint32Array(bins);
    let sample=0,remainder=Buffer.alloc(0),error='';
    const child=spawn('ffmpeg',['-hide_banner','-loglevel','error','-i',audioFile,'-vn','-ac','1','-ar',String(sampleRate),'-c:a','pcm_s16le','-f','s16le','pipe:1'],{stdio:['ignore','pipe','pipe']});
    const timer=setTimeout(()=>{child.kill('SIGTERM');reject(new Error('Waveform processing timed out.'))},30*60*1000);
    child.stdout.on('data',chunk=>{
      const data=remainder.length?Buffer.concat([remainder,chunk]):chunk;
      const size=data.length-data.length%2;
      for(let i=0;i<size;i+=2){
        const value=data.readInt16LE(i)/32768,index=Math.min(bins-1,Math.floor(sample++*bins/(sampleRate*media.duration)));
        peaks[index]=Math.max(peaks[index],Math.abs(value));squares[index]+=value*value;counts[index]++;
      }
      remainder=data.subarray(size);
    });
    child.stderr.on('data',chunk=>{error=(error+chunk).slice(-1000)});
    child.on('error',err=>{clearTimeout(timer);reject(err)});
    child.on('close',code=>{
      clearTimeout(timer);
      if(code!==0)return reject(new Error(error||'Waveform processing failed.'));
      const result={duration:media.duration,peaks:Array.from(peaks,value=>+value.toFixed(4)),rms:Array.from(squares,(value,i)=>+Math.sqrt(value/Math.max(1,counts[i])).toFixed(4))};
      fsp.writeFile(temporary,JSON.stringify(result)).then(resolve,reject);
    });
  }));
  return JSON.parse(await fsp.readFile(output,'utf8'));
}
async function storyboard(project,media,start,finish,count){
  const length=Math.max(.05,finish-start);
  return cachedAsset(project,'storyboard-v2-'+media.id+'-'+start.toFixed(3)+'-'+finish.toFixed(3)+'-'+count,'.jpg',async temporary=>{
    const image=media.contentType.startsWith('image/');
    const args=['-hide_banner','-loglevel','error'];
    if(image)args.push('-loop','1','-framerate','1');else args.push('-ss',String(start));
    args.push('-i',media.file,'-an','-vf',
      (image?'':"fps="+(count/length)+":start_time=0:round=near,tpad=stop_mode=clone:stop_duration=1,")+
      'scale=96:54:force_original_aspect_ratio=decrease,pad=96:54:(ow-iw)/2:(oh-ih)/2:color=black,tile='+count+'x1',
      '-frames:v','1','-q:v','5','-f','image2','-y',temporary);
    await exec('ffmpeg',args,{timeout:90000,maxBuffer:1024*1024});
  });
}

function streamFile(req,res,file,type) {
  const size = fs.statSync(file).size;
  let start = 0, end = size - 1, status = 200;
  const headers = { 'Content-Type':type, 'Accept-Ranges':'bytes', 'Cache-Control':'no-cache' };
  if (req.headers.range) {
    const match = /^bytes=(\d*)-(\d*)$/.exec(req.headers.range);
    if (!match || (!match[1] && !match[2])) { res.writeHead(416,{'Content-Range':'bytes */'+size}); return res.end(); }
    if (!match[1]) start = Math.max(0,size-Number(match[2]));
    else { start=Number(match[1]); if (match[2]) end=Math.min(end,Number(match[2])); }
    if (start >= size || start > end) { res.writeHead(416,{'Content-Range':'bytes */'+size}); return res.end(); }
    status=206; headers['Content-Range']='bytes '+start+'-'+end+'/'+size;
  }
  headers['Content-Length']=end-start+1;
  res.writeHead(status,headers);
  const input=fs.createReadStream(file,{start,end});
  input.on('error',()=>res.destroy());
  res.on('close',()=>input.destroy());
  input.pipe(res);
}
function parseUpload(req,data) {
  const boundaryMatch = /boundary=(?:"([^"]+)"|([^;]+))/.exec(req.headers['content-type'] || '');
  if (!boundaryMatch) throw Object.assign(new Error('Missing multipart boundary.'),{status:400});
  const boundary=Buffer.from('--'+(boundaryMatch[1]||boundaryMatch[2]));
  const headerEnd=data.indexOf('\r\n\r\n');
  if (headerEnd<0) throw Object.assign(new Error('Malformed upload.'),{status:400});
  const header=data.subarray(0,headerEnd).toString();
  const name=/filename="([^"]*)"/.exec(header);
  const end=data.indexOf(Buffer.concat([Buffer.from('\r\n'),boundary]),headerEnd+4);
  if (!name || end<0) throw Object.assign(new Error('Upload one media file.'),{status:400});
  return { name:path.basename(name[1]), data:data.subarray(headerEnd+4,end) };
}
async function receiveBody(req,limit=2*1024*1024,onProgress=()=>{}) {
  const chunks=[]; let length=0;
  for await (const chunk of req) { length+=chunk.length; if(length>limit) throw Object.assign(new Error('Request body is too large.'),{status:413}); chunks.push(chunk);onProgress(length); }
  return Buffer.concat(chunks);
}
function filterPath(value) {
  return String(value).replace(/\\/g,'\\\\').replace(/:/g,'\\:').replace(/'/g,"\\'");
}
function num(value, fallback=0) {
  const result=Number(value);
  return Number.isFinite(result) ? result : fallback;
}
function clipBounds(clip) {
  return { start:num(clip.timelineStart), sourceIn:num(clip.sourceIn), sourceOut:num(clip.sourceOut) };
}
async function blurCommands(project,clip,begin,relative,length){
  const fps=OUTPUT_FPS,hasAnimatedBlur=(clip.keyframes||[]).some(frame=>Number.isFinite(Number(frame.blur)));
  if(!hasAnimatedBlur)return null;
  const digest=crypto.createHash('sha256').update(JSON.stringify(['hold-first-keyframe-v1',clip.id,clip.blur||0,clip.keyframes,begin,relative,length])).digest('hex').slice(0,24);
  const file=path.join(project.paths.cache,'blur-'+digest+'.cmd');
  if(!fs.existsSync(file)){
    const first=Math.max(0,Math.ceil(relative*fps-.00001)),last=Math.max(first,Math.floor((relative+length)*fps+.00001));
    const lines=[];let previous=null;
    for(let frame=first;frame<=last;frame++){
      const at=begin+frame/fps,values=model.visualValues(clip,at),sigma=Math.max(0,Math.min(100,values.blur||0));
      if(previous===null||Math.abs(sigma-previous)>.0005){lines.push((frame/fps).toFixed(6)+' gblur@gb'+digest+' sigma '+sigma.toFixed(4)+';');previous=sigma}
    }
    await fsp.writeFile(file,lines.join('\n')+'\n');
  }
  return {file,id:'gb'+digest};
}
function quotedExpression(value){return "'"+String(value)+"'"}
async function addVisualTransform(project,filters,base,sourcePad,clip,item,rect,begin,preview,realtime,transparent,visualIndex,animatedFrames=false){
  const staticFrame=preview&&!realtime&&!animatedFrames,offset=num(clip.timelineStart)-begin;
  const pose=model.visualValues(clip,begin,{x:rect.x,y:rect.y});
  const prop=(name,fallback)=>staticFrame?String(pose[name]??fallback):model.keyframeExpression(clip,name,fallback,offset);
  const x=prop('x',rect.x),y=prop('y',rect.y),rotation=prop('rotation',rect.rotation||0),blur=staticFrame?num(model.visualValues(clip,begin).blur):num(clip.blur);
  const brightness=prop('brightness',num(clip.brightness)),contrast=prop('contrast',num(clip.contrast,1)),saturation=prop('saturation',num(clip.saturation,1));
  const frames=clip.keyframes||[],rotates=Math.abs(num(clip.rotation))>.0001||frames.some(frame=>Math.abs(num(frame.rotation))>.0001);
  const inputScale=rect.scale||1;
  const dynamicSize=clip.type==='text'
    ? Math.abs(num(clip.scale,1)-1)>.000001||frames.some(frame=>Number.isFinite(frame.scale))
    : !staticFrame&&frames.some(frame=>Number.isFinite(frame.scale));
  const size=dynamicSize?'('+prop('scale',inputScale)+')/'+inputScale:'1';
  const width='('+rect.width+'*('+size+'))',height='('+rect.height+'*('+size+'))';
  const maxScale=dynamicSize?Math.max(inputScale,num(clip.scale,1),...frames.filter(frame=>Number.isFinite(frame.scale)).map(frame=>frame.scale)):inputScale;
  const diagonal=Math.ceil(Math.hypot(rect.width,rect.height)*maxScale/inputScale),rotated='rot'+visualIndex,blurred='fx'+visualIndex;
  let finalPad=sourcePad;
  const colorAdjusted='color'+visualIndex;
  filters.push('['+finalPad+']eq=brightness='+quotedExpression(brightness)+':contrast='+quotedExpression(contrast)+':saturation='+quotedExpression(saturation)+':eval=frame['+colorAdjusted+']');
  finalPad=colorAdjusted;
  if(dynamicSize){
    const sized='sized'+visualIndex;
    filters.push('['+finalPad+']scale=w='+quotedExpression('max(2,round(iw*('+size+')/2)*2)')+':h='+quotedExpression('max(2,round(ih*('+size+')/2)*2)')+':eval=frame['+sized+']');
    finalPad=sized;
  }
  if(rotates){filters.push('['+finalPad+']rotate=angle='+quotedExpression('('+rotation+')*PI/180')+':ow='+diagonal+':oh='+diagonal+':c=black@0.0['+rotated+']');finalPad=rotated}
  const blurs=Math.abs(num(clip.blur))>.0001||frames.some(frame=>num(frame.blur)>.0001);
  const dynamicBlur=!staticFrame&&(realtime||!preview||animatedFrames)&&frames.length>0&&blurs;
  if(dynamicBlur){
    const command=await blurCommands(project,clip,begin,item.relative,item.length);
    if(command){
      const controlled='cmd'+visualIndex;
      filters.push('['+finalPad+']sendcmd=f='+filterPath(command.file)+'['+controlled+']');
      filters.push('['+controlled+']gblur@'+command.id+'=sigma='+Math.max(0,num(clip.blur))+'['+blurred+']');
      finalPad=blurred;
    }else if(blur>0){filters.push('['+finalPad+']gblur=sigma='+blur+'['+blurred+']');finalPad=blurred}
  }else if(blur>0){
    filters.push('['+finalPad+']gblur=sigma='+blur+'['+blurred+']');finalPad=blurred;
  }
  const opacityFrames=frames.some(frame=>Number.isFinite(frame.opacity)),opacity=prop('opacity',num(clip.opacity,1));
  const alphaPad='alpha'+visualIndex;
  if(opacityFrames&&!staticFrame){
    const alphaExpression=model.keyframeExpression(clip,'opacity',num(clip.opacity,1),offset).replace(/\bt\b/g,'T');
    filters.push('['+finalPad+']geq=r='+quotedExpression('r(X,Y)')+':g='+quotedExpression('g(X,Y)')+':b='+quotedExpression('b(X,Y)')+':a='+quotedExpression('alpha(X,Y)*('+alphaExpression+')')+'['+alphaPad+']');
  }else{
    filters.push('['+finalPad+']colorchannelmixer=aa='+Math.max(0,Math.min(1,Number(opacity)||0))+'['+alphaPad+']');
  }
  finalPad=alphaPad;
  const xOffset=rotates?'('+x+'+('+width+'-'+diagonal+')/2)':x,yOffset=rotates?'('+y+'+('+height+'-'+diagonal+')/2)':y;
  const next='v'+visualIndex;
  filters.push('['+base+']['+finalPad+']overlay=x='+quotedExpression(xOffset)+':y='+quotedExpression(yOffset)+':eval=frame:eof_action=pass'+(transparent?':format=auto':'')+':enable='+String.fromCharCode(39)+'between(t,'+item.relative+','+(item.relative+item.length)+')'+String.fromCharCode(39)+'['+next+']');
  return next;
}
async function textFile(project,clip) {
  const id=safeId(clip.id) ? clip.id : uid();
  const text=String(clip.text || '');
  const digest=crypto.createHash('sha256').update(text).digest('hex').slice(0,16);
  const file=path.join(project.paths.cache,'title-'+id+'-'+digest+'.txt');
  await fsp.writeFile(file,text);
  return filterPath(file);
}
async function makeRender(project,start,preview,realtime,options={}) {
  const timeline=project.document.timeline;
  const transparent=Boolean(options.transparent);
  const total=model.duration(timeline);
  const begin=Math.max(0,Math.min(total,num(start)));
  const remain=Math.max(0.1,total-begin);
  const outWidth=Number(timeline.outputWidth)||1920;
  const outHeight=Number(timeline.outputHeight)||1080;
  const fps=OUTPUT_FPS;
  // Preview frames stay at project resolution; the UI canvas scales only for display.
  const scale=1;
  const width=Math.max(2,Math.floor(outWidth*scale/2)*2);
  const height=Math.max(2,Math.floor(outHeight*scale/2)*2);
  const args=['-hide_banner','-loglevel','error','-filter_complex_threads',String(FFMPEG_THREADS)];
  if(realtime)args.push('-re');
  args.push('-f','lavfi','-i','color=c='+(transparent?'black@0.0':'black')+':s='+width+'x'+height+':r='+fps+':d='+remain+(transparent?',format=rgba':''));
  const filters=['[0:v]'+(transparent?'format=rgba,':'')+'setpts=PTS-STARTPTS[base0]'];
  let nextInput=1;
  const activeClips=[];
  for (const track of timeline.tracks || []) {
    if (track.muted) continue;
    for (const clip of track.clips || []) {
      const b=clipBounds(clip), end=b.start+b.sourceOut-b.sourceIn;
      if (end<=begin || b.start>=total) continue;
      const media=clip.type==='text' ? null : project.media.get(clip.sourceId);
      if (clip.type!=='text' && !media) continue;
      const offset=Math.max(0,begin-b.start);
      const length=Math.max(0.01,end-Math.max(begin,b.start));
      const relative=Math.max(0,b.start-begin);
      if (clip.type==='text') {
        const rect=model.rect({...clip,scale:1},null,timeline),w=Math.max(2,Math.round(rect.width)),h=Math.max(2,Math.round(rect.height)),input=nextInput++;
        args.push('-f','lavfi','-i','color=c=black@0.0:s='+w+'x'+h+':r='+fps+':d='+length+',format=rgba');
        activeClips.push({track,clip,media:null,input,offset,length,relative,useVideo:true,useAudio:false});continue;
      }
      const useVideo=clip.type!=='audio' && media.hasVideo;
      const useAudio=media.hasAudio&&(!preview||realtime);
      if (!useVideo && !useAudio) continue;
      const sourceAt=b.sourceIn+offset;
      let input=null,audioInput=null;
      if(useVideo){
        input=nextInput++;
        if(clip.type==='image')args.push('-loop','1','-framerate',String(fps),'-t',String(length));
        else args.push('-ss',String(sourceAt));
        args.push('-i',media.file);
      }
      if(useAudio){
        const audioFile=await prepareAudio(project,media);
        audioInput=nextInput++;
        args.push('-ss',String(sourceAt),'-i',audioFile);
      }
      activeClips.push({track,clip,media,input,audioInput,offset,length,relative,useVideo,useAudio});
    }
  }
  let last='base0', visual=0, audio=0;
  const audioPads=[];
  for (const item of activeClips) {
    const c=item.clip, t=item.track;
    if (c.type==='text') {
      const textPath=await textFile(project,c);
      const rawColor=/^(#[0-9a-fA-F]{6}|white|black|yellow|red|orange)$/.test(c.color||'') ? c.color : 'white';
      const color=rawColor.startsWith('#')?'0x'+rawColor.slice(1):rawColor;
      const rect=model.rect({...c,scale:1},null,timeline),w=Math.max(2,Math.round(rect.width)),h=Math.max(2,Math.round(rect.height));
      const fontSize=Math.max(8,Math.min(512,num(c.fontSize,72)));
      const enabled='between(t,'+item.relative+','+(item.relative+item.length)+')';
      const textPad='txt'+(visual++);
      const textOpacity=preview&&!realtime&&!options.animatedFrames?model.visualValues(c,begin).opacity:model.keyframeExpression(c,'opacity',num(c.opacity,1),num(c.timelineStart)-begin);
      filters.push('['+item.input+':v:0]setpts=PTS-STARTPTS+'+item.relative+'/TB,drawtext=fontfile='+filterPath(path.join(__dirname,'public/fonts/kanit/Kanit-Regular.ttf'))+':textfile='+textPath+':fontsize='+fontSize+':fontcolor='+color+':alpha='+quotedExpression(textOpacity)+':x=0:y=0:enable='+String.fromCharCode(39)+enabled+String.fromCharCode(39)+',format=rgba['+textPad+']');
      last=await addVisualTransform(project,filters,last,textPad,c,item,rect,begin,preview,realtime,transparent,visual++,Boolean(options.animatedFrames));
      continue;
    }
    const input=item.input;
    if (item.useVideo) {
      const rect=model.rect(c,item.media,timeline,preview&&!realtime?begin:undefined);
      const w=Math.max(2,Math.round(rect.width*scale/2)*2), h=Math.max(2,Math.round(rect.height*scale/2)*2);
      const pad='srcv'+visual;
      filters.push('['+input+':v:0]trim=duration='+item.length+',setpts=PTS-STARTPTS+'+item.relative+'/TB,scale='+w+':'+h+':force_original_aspect_ratio=decrease,setsar=1,fps='+fps+',format=rgba,pad='+w+':'+h+':(ow-iw)/2:(oh-ih)/2:color=black@0.0['+pad+']');
      last=await addVisualTransform(project,filters,last,pad,c,item,rect,begin,preview,realtime,transparent,visual++,Boolean(options.animatedFrames));
    }
    if (item.useAudio && !t.muted) {
      const pad='a'+(audio++);
      const delay=Math.round(item.relative*1000);
      filters.push('['+item.audioInput+':a:0]atrim=duration='+item.length+',asetpts=PTS-STARTPTS,volume='+Math.max(0,Math.min(1.5,num(c.volume,1)))+',adelay='+delay+':all=1['+pad+']');
      audioPads.push('['+pad+']');
    }
  }
  filters.push('['+last+']fps='+fps+',format='+(transparent?'rgba':'yuv420p')+'[outv]');
  if (!preview || realtime) {
    if (audioPads.length) filters.push(audioPads.join('')+'amix=inputs='+audioPads.length+':normalize=0:duration=longest,apad,atrim=duration='+remain+',aresample=48000[aout]');
    else filters.push('anullsrc=r=48000:cl=stereo,atrim=duration='+remain+'[aout]');
  }
  return { args, graph:filters.join(';'), width,height,fps,total,begin,remain,hasAudio:audioPads.length>0,preview };
}
function exportArgs(render,output) {
  const hardwareGraph=render.graph+';[outv]format=nv12,hwupload[outv_hw]';
  return ['-vaapi_device',VAAPI_DEVICE,...render.args,'-filter_complex',hardwareGraph,'-map','[outv_hw]','-map','[aout]','-c:v','h264_vaapi','-rc_mode','CQP','-qp','22','-r',String(render.fps||OUTPUT_FPS),'-c:a','aac','-b:a','128k','-movflags','+faststart','-t',String(render.remain),'-progress','pipe:1','-y',output];
}
async function makeExport(project,job) {
  const render=await makeRender(project,0,false,false);
  const output=path.join(project.paths.exports,job.id+'.mp4');
  const args=exportArgs(render,output);
  const child=spawn('ffmpeg',args,{stdio:['ignore','pipe','pipe']});
  job.child=child;
  let error='',progress='';
  child.stderr.on('data',chunk=>{error=(error+chunk.toString()).slice(-3000)});
  child.stdout.on('data',chunk=>{
    progress+=chunk.toString();
    const lines=progress.split('\n'); progress=lines.pop();
    for(const line of lines) {
      const match=/^out_time_us=(\d+)/.exec(line);
      if(match) job.progress=Math.min(0.99,Number(match[1])/1e6/Math.max(0.1,render.total));
    }
  });
  child.on('error',err=>{job.status='failed';job.error=err.message;});
  child.on('close',code=>{
    job.child=null;
    if(job.status==='failed') return;
    job.status=code===0?'done':'failed';
    job.progress=code===0?1:job.progress;
    job.error=code===0?null:error||'FFmpeg export failed.';
    job.output=output;
    fsp.writeFile(path.join(project.paths.exports,job.id+'.json'),JSON.stringify(job)).catch(()=>{});
  });
}
function sendJpegFrames(child,res,req,audioPlayer=null,single=false,status=null,onFrame=null) {
  let buffer=Buffer.alloc(0),closed=false;
  let frameIndex=0;
  const markerStart=Buffer.from([0xff,0xd8]), markerEnd=Buffer.from([0xff,0xd9]);
  const stop=()=>{
    if(closed)return;
    closed=true;
    try{child.kill('SIGTERM')}catch{}
    if(audioPlayer){try{audioPlayer.stdin.end()}catch{};try{audioPlayer.kill('SIGTERM')}catch{}}
  };
  res.on('close',stop);
  child.stdout.on('data',chunk=>{
    if(closed)return;
    buffer=buffer.length?Buffer.concat([buffer,chunk]):chunk;
    while(true) {
      let begin=buffer.indexOf(markerStart);
      if(begin<0){buffer=buffer.length&&buffer[buffer.length-1]===0xff?buffer.subarray(-1):Buffer.alloc(0);return}
      const end=buffer.indexOf(markerEnd,begin+2);
      if(end<0){if(begin)buffer=buffer.subarray(begin);return}
      const frame=buffer.subarray(begin,end+2);
      buffer=buffer.subarray(end+2);
      const currentFrame=frameIndex++;
      if(onFrame)Promise.resolve(onFrame(frame,currentFrame)).catch(()=>{});
      if(single) {
        if(!res.headersSent)res.writeHead(200,{'Content-Type':'image/jpeg','Cache-Control':'no-store'});
        res.end(frame); stop(); return;
      }
      if(!res.headersSent)res.writeHead(200,{'Content-Type':'multipart/x-mixed-replace; boundary=tmvframe','Cache-Control':'no-store'});
      const head=Buffer.from('--tmvframe\r\nContent-Type: image/jpeg\r\nContent-Length: '+frame.length+'\r\n\r\n');
      const headReady=res.write(head),frameReady=res.write(frame),tailReady=res.write('\r\n');
      if(!headReady||!frameReady||!tailReady)child.stdout.pause();
    }
  });
  res.on('drain',()=>child.stdout.resume());
  child.stderr.on('data',chunk=>{if(status)status.ffmpegError=((status.ffmpegError||'')+chunk).slice(-1500)});
  child.on('close',code=>{
    if(status){status.playing=false;if(code&&status.ffmpegError)status.error=status.ffmpegError}
    if(!closed){closed=true;if(!res.headersSent)res.writeHead(500,{'Content-Type':'text/plain'});if(!res.writableEnded)res.end();}
    if(audioPlayer){try{audioPlayer.stdin.end()}catch{}}
  });
  child.on('error',()=>{
    if(!res.headersSent)res.writeHead(500,{'Content-Type':'text/plain'});
    if(!res.writableEnded)res.end('FFmpeg preview could not start.');
  });
}
async function preview(project,req,res,start,realtime,document) {
  const fps=Number((document||project.document).timeline.fps)||OUTPUT_FPS;
  if(realtime)start=Math.round(start*fps)/fps;
  const renderProject=document?{...project,document}:project;
  const render=await makeRender(renderProject,start,true,realtime);
  const args=[...render.args,'-filter_complex',render.graph,'-map','[outv]','-an','-c:v','mjpeg','-threads:v',String(FFMPEG_THREADS),'-q:v','4','-r',String(fps)];
  res.setHeader('X-TMV-Fps',String(fps));
  if(!realtime)args.push('-frames:v','1');
  args.push('-f','image2pipe','pipe:1');
  if(realtime)args.push('-map','[aout]','-vn','-ac','2','-ar','48000','-c:a','pcm_s16le','-f','s16le','pipe:3');
  const status=realtime?{id:uid(),playing:true,hasAudio:render.hasAudio,error:null}:null;
  if(status){project.playbackStatus=status;res.setHeader('X-TMV-Playback',status.id)}
  const child=spawn('ffmpeg',args,{stdio:realtime?['ignore','pipe','pipe','pipe']:['ignore','pipe','pipe']});
  let player=null;
  if(realtime&&render.hasAudio) {
    player=spawn('ffplay',['-nodisp','-autoexit','-loglevel','error','-probesize','32','-analyzeduration','0','-f','s16le','-sample_rate','48000','-ch_layout','stereo','-i','pipe:0'],{stdio:['pipe','ignore','pipe']});
    let audioError='';
    player.stderr.on('data',chunk=>{audioError=(audioError+chunk).slice(-1500)});
    player.on('error',error=>{status.error='Audio output could not start: '+error.message});
    player.on('close',(code,signal)=>{if(code&&!signal)status.error='Audio output failed: '+(audioError||'ffplay exited '+code)});
    player.stdin.on('error',()=>{});
  }
  if(realtime&&child.stdio[3]){
    if(player){child.stdio[3].pipe(player.stdin);player.on('close',()=>{child.stdio[3].unpipe(player.stdin);child.stdio[3].resume()})}
    else child.stdio[3].resume();
  }
  if(!project.previewProcesses)project.previewProcesses=new Set();
  for(const process of [child,player].filter(Boolean)){project.previewProcesses.add(process);process.on('close',()=>project.previewProcesses.delete(process))}
  const cacheFrame=realtime?(frame,index)=>previewFrameCache(project,renderProject.document,render.begin+index/fps,frame):null;
  sendJpegFrames(child,res,req,player,!realtime,status,cacheFrame);
}

async function previewLayerFrame(project,req,res,start,document,clipId) {
  let target=null,targetTrack=null;
  for(const track of document.timeline.tracks||[]) {
    const clip=(track.clips||[]).find(item=>item.id===clipId);
    if(clip){target=clip;targetTrack=track;break}
  }
  if(!target||target.type==='text'||target.type==='audio'||targetTrack.muted)return json(res,404,{error:'Visible video layer not found.'});
  const media=project.media.get(target.sourceId);
  if(!media?.hasVideo)return json(res,400,{error:'The selected layer has no video frames.'});
  const timeline=document.timeline;
  if(start<target.timelineStart||start>=model.end(target))return json(res,400,{error:'The selected layer is not visible at this time.'});
  const rect=model.rect(target,media,timeline);
  const width=Math.max(2,Math.round(rect.width/2)*2);
  const height=Math.max(2,Math.round(rect.height/2)*2);
  const sourceTime=Math.max(0,target.sourceIn+start-target.timelineStart);
  const isImage=media.contentType?.startsWith('image/')||target.type==='image';
  const args=['-hide_banner','-loglevel','error','-filter_threads',String(FFMPEG_THREADS)];
  if(!isImage)args.push('-ss',String(sourceTime));
  args.push('-i',media.file,'-frames:v','1','-an','-vf',`scale=${width}:${height}:force_original_aspect_ratio=decrease:flags=fast_bilinear,setsar=1,format=rgba,pad=${width}:${height}:(ow-iw)/2:(oh-ih)/2:color=black@0`,'-f','image2pipe','-vcodec','png','pipe:1');
  const child=spawn('ffmpeg',args,{stdio:['ignore','pipe','pipe']});
  const chunks=[];let bytes=0,error='';let finished=false;
  if(!project.previewProcesses)project.previewProcesses=new Set();
  project.previewProcesses.add(child);child.on('close',()=>project.previewProcesses.delete(child));
  const stop=()=>{if(!finished)try{child.kill('SIGTERM')}catch{}};
  res.on('close',()=>{if(!res.writableEnded)stop()});
  child.stdout.on('data',chunk=>{bytes+=chunk.length;if(bytes>32*1024*1024){error='Decoded preview frame is too large.';stop();return}chunks.push(chunk)});
  child.stderr.on('data',chunk=>{error=(error+chunk.toString()).slice(-1500)});
  child.on('error',cause=>{
    if(finished)return;finished=true;
    if(!res.headersSent)json(res,500,{error:'FFmpeg could not decode the selected layer: '+cause.message});
  });
  child.on('close',code=>{
    if(finished)return;finished=true;
    if(code!==0||!bytes){if(!res.headersSent)json(res,500,{error:'FFmpeg could not decode the selected layer. '+error.trim()});else res.end();return}
    res.writeHead(200,{'Content-Type':'image/png','Cache-Control':'no-store'});
    res.end(Buffer.concat(chunks,bytes));
  });
}
async function previewTransparentFrame(project,req,res,start,document) {
  const render=await makeRender({...project,document},start,true,false,{transparent:true});
  const args=[...render.args,'-filter_complex',render.graph,'-map','[outv]','-an','-frames:v','1','-threads:v',String(FFMPEG_THREADS),'-f','image2pipe','-vcodec','png','pipe:1'];
  const child=spawn('ffmpeg',args,{stdio:['ignore','pipe','pipe']});
  const chunks=[];let bytes=0,error='';let finished=false;
  if(!project.previewProcesses)project.previewProcesses=new Set();
  project.previewProcesses.add(child);child.on('close',()=>project.previewProcesses.delete(child));
  const stop=()=>{if(!finished)try{child.kill('SIGTERM')}catch{}};
  res.on('close',()=>{if(!res.writableEnded)stop()});
  child.stdout.on('data',chunk=>{bytes+=chunk.length;if(bytes>32*1024*1024){error='Decoded overlay frame is too large.';stop();return}chunks.push(chunk)});
  child.stderr.on('data',chunk=>{error=(error+chunk.toString()).slice(-1500)});
  child.on('error',cause=>{
    if(finished)return;finished=true;
    if(!res.headersSent)json(res,500,{error:'FFmpeg could not decode the foreground layers: '+cause.message});
  });
  child.on('close',code=>{
    if(finished)return;finished=true;
    if(code!==0||!bytes){if(!res.headersSent)json(res,500,{error:'FFmpeg could not decode the foreground layers. '+error.trim()});else res.end();return}
    res.writeHead(200,{'Content-Type':'image/png','Cache-Control':'no-store'});
    res.end(Buffer.concat(chunks,bytes));
  });
}
function validProjectDocument(document, media, transient=false) {
  if (!document || typeof document !== 'object' || !document.timeline) return false;
  const timeline=document.timeline;
  if(![[1920,1080],[1080,1920]].some(pair=>timeline.outputWidth===pair[0]&&timeline.outputHeight===pair[1])||timeline.fps!==OUTPUT_FPS||!Array.isArray(timeline.tracks))return false;
  return model.validate(timeline,media).every(error=>error==='Add at least one clip.'||(transient&&error==='Clips on the same track cannot overlap.'));
}
function createServer() {
  return http.createServer(async(req,res)=>{
    try {
      const url=new URL(req.url,'http://127.0.0.1');
      const pathname=decodeURIComponent(url.pathname);
      if(req.method==='GET'&&!pathname.startsWith('/api/')) {
        const publicRoot=path.join(__dirname,'public');
        const file=path.resolve(publicRoot,'.'+(pathname==='/'?'/index.html':pathname));
        if(!file.startsWith(publicRoot+path.sep)||!fs.existsSync(file)||!fs.statSync(file).isFile()) return json(res,404,{error:'Not found.'});
        return streamFile(req,res,file,mime[path.extname(file)]||'application/octet-stream');
      }
      if(pathname==='/api/health'&&req.method==='GET') return json(res,200,{ok:true,app:'tmv',version:'1.0.0',preview:'ffmpeg'});
      if(initialization)await initialization;
      if(pathname==='/api/microphones'&&req.method==='GET') return json(res,200,await listMicrophones());
      if(pathname==='/api/projects'&&req.method==='GET') return json(res,200,[...projects.values()].map(projectSummary));
      if(pathname==='/api/projects'&&req.method==='POST') {
        const body=JSON.parse((await receiveBody(req)).toString()||'{}');
        const project=await newProject(body.name);
        return json(res,201,projectSummary(project));
      }
      const match=/^\/api\/projects\/([^/]+)(?:\/(.*))?$/.exec(pathname);
      if(!match) return json(res,404,{error:'Not found.'});
      const project=getProject(match[1]), rest=match[2]||'';
      if(!rest&&req.method==='GET') return json(res,200,{...projectSummary(project),document:project.document,importErrors:project.importErrors||[],media:[...project.media.values()].map(publicMedia)});
      if(!rest&&req.method==='DELETE'){
        if(project.voiceover)return json(res,409,{error:'Stop the voiceover recording before deleting this project.'});
        if([...jobs.values()].some(job=>job.projectId===project.id&&job.status==='running')||[...(project.importJobs||new Map()).values()].some(job=>!['done','failed'].includes(job.phase)))return json(res,409,{error:'Wait for the import or export to finish before deleting this project.'});
        for(const process of project.previewProcesses||[])try{process.kill('SIGTERM')}catch{}
        await fsp.rm(projectPaths(project.id).root,{recursive:true,force:true});
        projects.delete(project.id);
        return json(res,200,{deleted:true,id:project.id});
      }
      if(!rest&&req.method==='PUT') {
        const body=JSON.parse((await receiveBody(req)).toString()||'{}');
        if(typeof body.name==='string')project.name=body.name.trim().slice(0,80)||'Untitled project';
        if(body.document&&typeof body.document==='object') {
          if(!validProjectDocument(body.document,project.media))return json(res,400,{error:'Project format, tracks, or clips are invalid. Use 1920×1080 or 1080×1920 at 60 FPS.'});
          project.document=body.document;
        }
        project.document.name=project.name;
        await saveProject(project);
        return json(res,200,{saved:true,updatedAt:project.updatedAt});
      }
      if(rest==='voiceover/start'&&req.method==='POST'){
        const body=JSON.parse((await receiveBody(req,16*1024)).toString()||'{}');
        return json(res,201,await startVoiceover(project,body.source));
      }
      if(rest==='voiceover/stop'&&req.method==='POST')return json(res,200,{media:await stopVoiceover(project)});
      if(rest==='freeze-frame'&&req.method==='POST'){
        const body=JSON.parse((await receiveBody(req,16*1024)).toString()||'{}');
        const media=project.media.get(String(body.mediaId||''));
        if(!media)return json(res,404,{error:'Media not found.'});
        const created=await createFreezeFrame(project,media,body.sourceTime,body.duration);
        project.previewCacheGeneration=(project.previewCacheGeneration||0)+1;
        await saveProject(project);
        return json(res,201,publicMedia(created));
      }
      if(rest==='preview/cache'&&req.method==='POST'){
        const body=JSON.parse((await receiveBody(req,8*1024*1024)).toString()||'{}'),document=body.document||project.document;
        if(!validProjectDocument(document,project.media,true))return json(res,400,{error:'Preview cache requires a valid project at 60 FPS.'});
        project.previewCacheGeneration=(project.previewCacheGeneration||0)+1;
        const generation=project.previewCacheGeneration;
        const priorityTime=Number.isFinite(Number(body.priorityTime))?Math.max(0,Number(body.priorityTime)):Math.max(0,Number(document.playhead)||0);
        if(project.previewCacheProcess)try{project.previewCacheProcess.kill('SIGTERM')}catch{}
        project.previewCacheError=null;
        setImmediate(()=>warmPreviewCache(project,model.clone(document),generation,priorityTime).catch(error=>{if(project.previewCacheGeneration===generation)project.previewCacheError=error.message}));
        return json(res,202,{warming:true,projectId:project.id});
      }
      if(rest==='media'&&req.method==='GET') return json(res,200,[...project.media.values()].map(publicMedia));
      if(rest==='imports'&&req.method==='GET')return json(res,200,[...(project.importJobs||new Map()).values()]);
      const importMatch=/^imports\/([^/]+)$/.exec(rest);
      if(importMatch&&req.method==='GET'){
        const job=project.importJobs?.get(importMatch[1]);
        return job?json(res,200,job):json(res,404,{error:'Import not found.'});
      }
      if(rest==='media'&&req.method==='POST') {
        if(!project.importJobs)project.importJobs=new Map();
        const requested=req.headers['x-tmv-import-id'],importId=safeId(requested)?requested:uid();
        if(project.importJobs.has(importId))return json(res,409,{error:'Import ID is already in use.'});
        const job={id:importId,name:'Media',phase:'uploading',uploadPercent:0,conversionPercent:0,verificationPercent:0,error:null};
        project.importJobs.set(importId,job);
        const id=uid();
        try{
          const length=Number(req.headers['content-length'])||0;
          const data=await receiveBody(req,MAX_UPLOAD+16384,bytes=>{if(length)job.uploadPercent=Math.min(100,bytes/length*100)});
          const upload=parseUpload(req,data),ext=path.extname(upload.name).toLowerCase();
          job.name=upload.name;job.uploadPercent=100;job.phase='queued';
          if(!supported.has(ext))throw Object.assign(new Error('Unsupported media format.'),{status:400});
          const filename=id+ext,file=path.join(project.paths.media,filename);
          await fsp.writeFile(file,upload.data);
          const media=await registerMedia(project,filename,upload.name,progress=>{
            job.phase=progress.phase;
            if(progress.phase==='converting')job.conversionPercent=progress.percent;
            if(progress.phase==='verifying'){job.conversionPercent=100;job.verificationPercent=progress.percent}
          });
          if(media.hasAudio)await prepareAudio(project,media);
          await saveProject(project);
          job.phase='done';job.conversionPercent=100;job.verificationPercent=100;job.mediaId=media.id;
          return json(res,201,{...publicMedia(media),importId});
        }catch(error){
          project.media.delete(id);job.phase='failed';job.error=String(error.stderr||error.message).slice(-1200);
          throw Object.assign(new Error('Import failed; your media has been kept for recovery. '+job.error),{status:error.status||422});
        }
      }
      const mediaMatch=/^media\/([^/]+)(?:\/(thumb|asset|storyboard|waveform))?$/.exec(rest);
      if(mediaMatch) {
        const media=project.media.get(mediaMatch[1]);
        if(!media)return json(res,404,{error:'Media not found.'});
        if(req.method==='DELETE'&&!mediaMatch[2]) {
          project.media.delete(media.id);
          await Promise.all([fsp.rm(media.file,{force:true}),fsp.rm(path.join(project.paths.media,media.id+'.json'),{force:true})]);
          await saveProject(project);
          return json(res,200,{deleted:true});
        }
        if(req.method==='GET'&&mediaMatch[2]==='waveform')return json(res,200,await waveform(project,media));
        if(req.method==='GET'&&mediaMatch[2]==='storyboard'){
          if(!media.hasVideo)return json(res,400,{error:'This media has no video frames.'});
          const begin=Math.max(0,Math.min(media.duration-.01,num(url.searchParams.get('start'))));
          const finish=Math.max(begin+.01,Math.min(media.duration,num(url.searchParams.get('end'),media.duration)));
          const count=Math.max(1,Math.min(24,Math.round(num(url.searchParams.get('count'),8))));
          return streamFile(req,res,await storyboard(project,media,begin,finish,count),'image/jpeg');
        }
        if(req.method==='GET'&&mediaMatch[2]==='asset')return streamFile(req,res,media.file,media.contentType);
        if(req.method==='GET'&&mediaMatch[2]==='thumb') {
          if(!media.hasVideo||media.contentType.startsWith('image/'))return streamFile(req,res,media.file,media.contentType);
          res.writeHead(200,{'Content-Type':'image/jpeg','Cache-Control':'no-store'});
          const child=spawn('ffmpeg',['-hide_banner','-loglevel','error','-ss','0.3','-i',media.file,'-frames:v','1','-vf','scale=320:-2','-f','image2pipe','-vcodec','mjpeg','pipe:1'],{stdio:['ignore','pipe','ignore']});
          child.stdout.pipe(res);child.on('error',()=>{if(!res.writableEnded)res.end()});child.on('close',()=>{if(!res.writableEnded)res.end()});
          return;
        }
      }
      if(rest==='preview/status'&&req.method==='GET')return json(res,200,project.playbackStatus||{playing:false,error:null});
      if((rest==='preview/drag-base'||rest==='preview/drag-layer'||rest==='preview/drag-front')&&req.method==='POST') {
        const body=JSON.parse((await receiveBody(req,8*1024*1024)).toString()||'{}');
        const document=body.document,start=num(body.time),clipId=String(body.clipId||'');
        if(!validProjectDocument(document,project.media,true))return json(res,400,{error:'Drag preview requires a valid project at 60 FPS.'});
        const selectedTrack=(document.timeline.tracks||[]).findIndex(track=>(track.clips||[]).some(clip=>clip.id===clipId));
        if(selectedTrack<0)return json(res,404,{error:'Selected layer not found.'});
        if(rest==='preview/drag-base') {const baseDocument=model.clone(document);baseDocument.timeline.tracks=baseDocument.timeline.tracks.slice(0,selectedTrack);return preview(project,req,res,start,false,baseDocument)}
        if(rest==='preview/drag-front') {const frontDocument=model.clone(document);frontDocument.timeline.tracks=frontDocument.timeline.tracks.slice(selectedTrack+1);return previewTransparentFrame(project,req,res,start,frontDocument)}
        return previewLayerFrame(project,req,res,start,document,clipId);
      }
      if((rest==='preview/frame'||rest==='preview/stream')&&(req.method==='GET'||req.method==='POST')) {
        let start=num(url.searchParams.get(rest.endsWith('stream')?'start':'time')),document=null;
        if(req.method==='POST') {
          const body=JSON.parse((await receiveBody(req,8*1024*1024)).toString()||'{}');
          if(body.document&&typeof body.document==='object') {
            if(!validProjectDocument(body.document,project.media,true))return json(res,400,{error:'Preview requires a valid 1920×1080 or 1080×1920 project at 60 FPS.'});
            document=body.document;
          }
          if(Number.isFinite(Number(body.start)))start=Number(body.start);
          if(Number.isFinite(Number(body.time))&&rest.endsWith('frame'))start=Number(body.time);
        }
        if(rest==='preview/frame'){
          const renderDocument=document||project.document;
          const frameFile=await previewFrameCache(project,renderDocument,start);
          if(!res.destroyed)streamFile(req,res,frameFile,'image/jpeg');
          return;
        }
        return preview(project,req,res,start,rest.endsWith('stream'),document);
      }
      if(rest==='export'&&req.method==='POST') {
        const errors=model.validate(project.document.timeline,project.media);
        if(errors.length)return json(res,400,{errors});
        if([...jobs.values()].some(job=>job.projectId===project.id&&job.status==='running'))return json(res,429,{error:'An export is already running for this project.'});
        const job={id:'job_'+uid(),projectId:project.id,status:'running',progress:0,error:null};
        jobs.set(job.id,job);
        makeExport(project,job).catch(error=>{job.status='failed';job.error=error.message;});
        return json(res,202,{jobId:job.id});
      }
      const exportMatch=/^export\/([^/]+)\/(status|download)$/.exec(rest);
      if(exportMatch&&req.method==='GET') {
        const job=jobs.get(exportMatch[1]);
        if(!job||job.projectId!==project.id)return json(res,404,{error:'Export not found.'});
        if(exportMatch[2]==='status')return json(res,200,job);
        if(job.status!=='done')return json(res,409,{error:'Export is not ready.'});
        return streamFile(req,res,job.output,'video/mp4');
      }
      return json(res,404,{error:'Not found.'});
    } catch(error) {
      if (typeof rest === 'string' && /^voiceover\//.test(rest))
        process.stderr.write(`[TMV] ${req.method} /api/projects/${project.id}/${rest} failed: ${String(error.stderr||error.message).trim()}\n`);
      if(!res.headersSent)json(res,error.status||500,{error:error.message});
      else res.destroy();
    }
  });
}
const server=createServer();
async function start() {
  initialization=loadAllProjects();
  server.listen(Number(process.env.PORT)||8656,'127.0.0.1',()=>process.stdout.write('Time Mini Video — http://127.0.0.1:'+server.address().port+'\n'));
  await initialization;
  initialization=null;
}
async function shutdown(signal='SIGTERM') {
  if(shuttingDown)return;
  shuttingDown=true;
  process.stderr.write(`TMV shutting down (${signal}); stopping owned media processes.\n`);
  for(const job of jobs.values()) {
    if(job.status==='running') {job.status='failed';job.error='TMV closed before export completed.'}
  }
  const voiceovers=[];
  for(const project of projects.values()) {
    project.playbackStatus={playing:false,error:null};
    const session=project.voiceover;
    if(session) {
      session.stopping=true;
      try{session.child.kill('SIGTERM')}catch{}
      if(session.finished)voiceovers.push(session.finished.catch(()=>{}).then(()=>fsp.rm(session.file,{force:true}).catch(()=>{})));
      project.voiceover=null;
    }
    for(const child of project.previewProcesses||[])try{child.kill('SIGTERM')}catch{}
    if(project.previewCacheProcess)try{project.previewCacheProcess.kill('SIGTERM')}catch{}
  }
  server.close();
  if(typeof server.closeIdleConnections==='function')server.closeIdleConnections();
  if(typeof server.closeAllConnections==='function')server.closeAllConnections();

  const children=[...activeChildren];
  for(const child of children)try{child.kill('SIGTERM')}catch{}
  const waitForClose=child=>child.exitCode!==null||child.signalCode!==null?Promise.resolve():new Promise(resolve=>child.once('close',resolve));
  let shutdownTimer;
  await Promise.race([
    Promise.all([...children.map(waitForClose),...voiceovers]),
    new Promise(resolve=>{shutdownTimer=setTimeout(resolve,7000)})
  ]);
  clearTimeout(shutdownTimer);
  for(const child of children) {
    if(child.exitCode!==null||child.signalCode!==null)continue;
    try{child.kill('SIGKILL')}catch{}
  }
  await Promise.all(voiceovers);
}
if(require.main===module) {
  start().catch(error=>{process.stderr.write(error.message+'\n');process.exitCode=1});
  process.on('SIGINT',()=>{void shutdown('SIGINT').then(()=>process.exit(0))});
  process.on('SIGTERM',()=>{void shutdown('SIGTERM').then(()=>process.exit(0))});
}
module.exports={server,start,shutdown,createServer,makeRender,exportArgs,projects,wavHeader,exec,freezeFrameArgs,freezeMediaDuration,clampFreezeTime,createFreezeFrame};
