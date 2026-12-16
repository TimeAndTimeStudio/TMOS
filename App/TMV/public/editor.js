(() => {
  'use strict';

  const $ = selector => document.querySelector(selector);
  const api = window.TMV;
  const uid = api.uid;
  const S = {
    projectId:null, project:api.project(), media:[], imports:[], selected:null, view:'edit',
    playhead:0, playing:false, zoom:80, total:0, seekToken:0,
    undo:[], redo:[], filter:'', clipboard:null, keyframeGroup:'position', keyframeSelection:null
  };
  const canvas=$('#preview-canvas');
  const ctx=canvas.getContext('2d',{alpha:false,desynchronized:true});
  const timelinePanel=$('#timeline-panel');
  let workspaceHomes=null;
  const workspacePositions={edit:null,animation:null};
  let previewPending=null,previewRun=null,pendingProjectDelete=null,previewRaf=0,previewLatestTime=0,previewLastDispatch=0,timelineScrubbing=false,timelinePreviewFrozen=false,previewWarmTimelineSignature='';
  let playbackPoll=0,saveTimer=0, saveChain=Promise.resolve(), previewAbort=null, playbackAbort=null, layerDrag=null, timelineDrag=null;
  let voiceoverRecording=false,voiceoverProjectId=null,voiceoverStartTime=0;
  let dragFrameCache=null,dragFrameTimer=0,dragFrameController=null,dragFrameLoadKey='',layerDrawRaf=0;
  const previewFrameMemory=new Map();
  let previewFrameMemoryBytes=0;
  const SCRUB_LAYER_MEMORY_LIMIT=128*1024*1024;
  const PREVIEW_FRAME_MEMORY_LIMIT=2*1024*1024*1024-SCRUB_LAYER_MEMORY_LIMIT;
  const scrubLayerFrames=new Map(),scrubLayerPending=new Map(),scrubLayerBusy=new Map(),scrubLayerControllers=new Set();
  let scrubLayerBytes=0,scrubLayerRunning=0,scrubLayerEpoch=0,scrubDrawRaf=0,scrubExactToken=-1;

  const iconPaths={
    play:'<path d="m6 3 11 7-11 7Z" fill="currentColor" stroke="none"/>',
    pause:'<path d="M6 4v12M14 4v12" stroke-width="3"/>',
    plus:'<path d="M10 4v12M4 10h12"/>',minus:'<path d="M4 10h12"/>',
    left:'<path d="m12.5 4-6 6 6 6"/>',right:'<path d="m7.5 4 6 6-6 6"/>',
    search:'<circle cx="8.5" cy="8.5" r="5.5"/><path d="m13 13 4 4"/>',
    audio:'<path d="M3 10v4M7 7v10M11 4v16M15 7v10M19 10v4"/>',
    undo:'<path d="M7 5 3 9l4 4M3 9h8a5 5 0 0 1 5 5v2"/>',
    redo:'<path d="m13 5 4 4-4 4m4-4H9a5 5 0 0 0-5 5v2"/>',
    split:'<circle cx="5" cy="5" r="2.5"/><circle cx="5" cy="15" r="2.5"/><path d="m7 7 10 10M7 13 17 3"/>',
    freeze:'<path d="M10 3v14M3.8 6.5l12.4 7M16.2 6.5l-12.4 7"/>',
    lock:'<rect x="4" y="9" width="12" height="8" rx="1"/><path d="M6 9V6a4 4 0 0 1 8 0v3"/>',
    unlock:'<rect x="4" y="9" width="12" height="8" rx="1"/><path d="M6 9V6a4 4 0 0 1 7-2"/>',
    up:'<path d="m5 12 5-5 5 5"/>',down:'<path d="m5 8 5 5 5-5"/>',
    copy:'<rect x="7" y="7" width="10" height="10"/><path d="M13 7V3H3v10h4"/>',
    paste:'<path d="M7 4H4v13h12V4h-3"/><rect x="7" y="2" width="6" height="4"/>',
    diamond:'<path d="m10 2 8 8-8 8-8-8Z"/>',
    close:'<path d="m5 5 10 10M15 5 5 15"/>',
    volume:'<path d="M3 8h3l4-4v12l-4-4H3ZM14 6a6 6 0 0 1 0 8"/>',
    mute:'<path d="M3 8h3l4-4v12l-4-4H3Zm11-1 4 6m0-6-4 6"/>'
  };
  const icon=name=>'<svg class="ui-icon" viewBox="0 0 20 20" aria-hidden="true" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round">'+(iconPaths[name]||iconPaths.close)+'</svg>';
  const svgIcon=icon;
  const waveCache=new Map();
  async function waveData(projectId,mediaId){
    const key=projectId+'/'+mediaId;
    if(!waveCache.has(key)){
      const pending=request('/api/projects/'+encodeURIComponent(projectId)+'/media/'+encodeURIComponent(mediaId)+'/waveform').catch(error=>{waveCache.delete(key);throw error});
      waveCache.set(key,pending);
    }
    return waveCache.get(key);
  }
  function drawWaveform(canvas,data,clip){
    if(!canvas.isConnected)return;
    const ratio=Math.min(2,devicePixelRatio||1),width=Math.min(4096,Math.max(1,Math.round(canvas.clientWidth*ratio))),height=Math.max(2,Math.round(canvas.clientHeight*ratio));
    canvas.width=width;canvas.height=height;
    const context=canvas.getContext('2d'),peaks=data.peaks||[],rms=data.rms||[];
    context.clearRect(0,0,width,height);
    if(!peaks.length)return;
    const duration=Math.max(.001,data.duration),span=clip.sourceOut-clip.sourceIn;
    const values=(bins)=>Array.from({length:width},(_,x)=>{
      const a=Math.max(0,Math.floor((clip.sourceIn+x/width*span)/duration*bins.length));
      const b=Math.min(bins.length,Math.max(a+1,Math.ceil((clip.sourceIn+(x+1)/width*span)/duration*bins.length)));
      let peak=0;for(let i=a;i<b;i++)peak=Math.max(peak,bins[i]||0);return peak;
    });
    const fill=(bins,color)=>{
      const heights=values(bins);context.beginPath();
      for(let x=0;x<width;x++){const y=height/2-Math.max(heights[x]*height*.47,.35);if(x)context.lineTo(x,y);else context.moveTo(x,y)}
      for(let x=width-1;x>=0;x--)context.lineTo(x,height/2+Math.max(heights[x]*height*.47,.35));
      context.closePath();context.fillStyle=color;context.fill();
    };
    fill(peaks,'#ffb56b');fill(rms,'#fff1df');
  }
  function decorateClip(element,clip){
    const media=mediaById(clip.sourceId);if(!media)return;
    const hasPicture=clip.type!=='audio'&&media.hasVideo;
    element.classList.toggle('has-picture',hasPicture);
    element.classList.toggle('has-sound',media.hasAudio);
    if(hasPicture){
      const strip=document.createElement('img');strip.className='clip-storyboard';strip.alt='';strip.draggable=false;strip.loading='lazy';
      const count=Math.max(1,Math.min(24,Math.ceil((clip.sourceOut-clip.sourceIn)*S.zoom/96)));
      strip.src=mediaUrl(media,'storyboard')+'?start='+clip.sourceIn+'&end='+clip.sourceOut+'&count='+count;
      element.append(strip);
    }
    if(media.hasAudio){
      const wave=document.createElement('canvas');wave.className='clip-waveform';wave.setAttribute('aria-label','Audio waveform');
      element.append(wave);
      const projectId=S.projectId;
      waveData(projectId,media.id).then(data=>{if(projectId===S.projectId)drawWaveform(wave,data,clip)}).catch(error=>{wave.title=error.message;wave.classList.add('waveform-error')});
    }
  }
  function initIcons(){
    document.querySelectorAll('[data-icon]').forEach(element=>element.innerHTML=icon(element.dataset.icon));
    for(const [id,name]of Object.entries({'undo-btn':'undo','redo-btn':'redo','frame-back':'left','frame-forward':'right','play-btn':'play','zoom-in':'plus','zoom-out':'minus','delete-clip-btn':'close'}))$('#'+id).innerHTML=icon(name);
  }

  const tracks=()=>S.project.timeline.tracks;
  const mediaById=id=>S.media.find(media=>media.id===id);
  const end=api.end;
  const escapeHtml=value=>String(value??'').replace(/[&<>"']/g,char=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[char]));
  const formatTime=value=>{
    const time=Math.max(0,Number(value)||0);
    return String(Math.floor(time/60)).padStart(2,'0')+':'+(time%60).toFixed(2).padStart(5,'0');
  };
  const projectUrl=path=>'/api/projects/'+encodeURIComponent(S.projectId)+(path||'');
  function previewFrameKey(document,time,projectId=S.projectId){
    const timeline=document.timeline,fps=Number(timeline.fps)||60,frame=Math.max(0,Math.round(Number(time)*fps)),at=frame/fps,visual=[];
    for(const [trackIndex,track] of (timeline.tracks||[]).entries()){
      if(track.muted)continue;
      for(const clip of track.clips||[]){
        if(clip.type==='audio'||at<clip.timelineStart||at>=end(clip))continue;
        const media=clip.type==='text'?null:(S.media.find(item=>item.id===clip.sourceId)||null);
        if(clip.type!=='text'&&!media?.hasVideo)continue;
        const rect=api.rect(clip,media,timeline,at);
        visual.push({trackIndex,type:clip.type,sourceId:clip.sourceId||null,sourceFrame:clip.type==='image'?0:Math.round((clip.sourceIn+at-clip.timelineStart)*fps),rect,opacity:clip.opacity??1,text:clip.type==='text'?clip.text:null,color:clip.type==='text'?clip.color:null,fontSize:clip.type==='text'?clip.fontSize:null});
      }
    }
    return projectId+':'+JSON.stringify({frame,width:timeline.outputWidth,height:timeline.outputHeight,fps,visual});
  }
  function getPreviewFrame(key){
    const entry=previewFrameMemory.get(key);
    if(!entry)return null;
    previewFrameMemory.delete(key);previewFrameMemory.set(key,entry);
    return entry.bytes;
  }
  function rememberPreviewFrame(key,bytes){
    const data=bytes instanceof ArrayBuffer?bytes.slice(0):bytes.buffer.slice(bytes.byteOffset,bytes.byteOffset+bytes.byteLength),size=data.byteLength;
    if(!size||size>PREVIEW_FRAME_MEMORY_LIMIT)return;
    const old=previewFrameMemory.get(key);
    if(old){previewFrameMemoryBytes-=old.size;previewFrameMemory.delete(key)}
    while(previewFrameMemoryBytes+size>PREVIEW_FRAME_MEMORY_LIMIT){
      const oldest=previewFrameMemory.keys().next();
      if(oldest.done)break;
      const entry=previewFrameMemory.get(oldest.value);previewFrameMemoryBytes-=entry.size;previewFrameMemory.delete(oldest.value);
    }
    previewFrameMemory.set(key,{bytes:data,size});previewFrameMemoryBytes+=size;
  }
  const documentHasClips=document=>(document?.timeline?.tracks||[]).some(track=>(track.clips||[]).length);
  const activeClip=(time,track)=>track.clips.find(clip=>time>=clip.timelineStart&&time<end(clip));
  const selectedClip=()=>{
    if(!S.selected)return null;
    const track=tracks().find(item=>item.id===S.selected.trackId);
    const clip=track?.clips.find(item=>item.id===S.selected.id);
    return clip?{track,clip}:null;
  };
  function dragFrameDescriptor(projectId,document,time,clipId){
    let selected=null,selectedTrack=null,selectedIndex=-1;
    for(let index=0;index<(document.timeline.tracks||[]).length;index++){const track=document.timeline.tracks[index],clip=track.clips.find(item=>item.id===clipId);if(clip){selected=clip;selectedTrack=track;selectedIndex=index;break}}
    if(!selected||selectedTrack.muted||selected.type==='audio'||time<selected.timelineStart||time>=end(selected))return null;
    const media=selected.type==='text'?null:mediaById(selected.sourceId);
    if(selected.type!=='text'&&!media?.hasVideo)return null;
    const bounds=api.rect(selected,media,document.timeline);
    const baseDocument=api.clone(document),frontDocument=api.clone(document);
    // Lower rows are composited in front: rows above the selected track form
    // its background, and rows below it are drawn over the selected clip.
    baseDocument.timeline.tracks=baseDocument.timeline.tracks.slice(0,selectedIndex);
    frontDocument.timeline.tracks=frontDocument.timeline.tracks.slice(selectedIndex+1);
    const sourceTime=selected.type==='image'?0:Math.max(0,selected.sourceIn+time-selected.timelineStart);
    const frame=Math.round(sourceTime*(Number(document.timeline.fps)||60));
    const hasFront=frontDocument.timeline.tracks.some(track=>!track.muted&&track.clips.some(clip=>time>=clip.timelineStart&&time<end(clip)&&(clip.type==='text'||(clip.type!=='audio'&&mediaById(clip.sourceId)?.hasVideo))));
    return {key:JSON.stringify([projectId,clipId,selected.sourceId||'',frame,Math.round(bounds.width),Math.round(bounds.height),baseDocument.timeline,frontDocument.timeline]),projectId,clipId,time,document,baseDocument,frontDocument,hasFront,selected,media,frame};
  }
  function closeDragFrameCache(){
    if(!dragFrameCache)return;
    dragFrameCache.baseBitmap?.close();dragFrameCache.layerBitmap?.close();dragFrameCache.frontBitmap?.close();dragFrameCache=null;
  }
  function cancelDragFrameLoad(){
    clearTimeout(dragFrameTimer);dragFrameTimer=0;
    if(dragFrameController)dragFrameController.abort();
    dragFrameController=null;dragFrameLoadKey='';
  }
  async function loadDragFrames(descriptor){
    if(!descriptor||dragFrameCache?.key===descriptor.key)return;
    if(dragFrameLoadKey===descriptor.key)return;
    cancelDragFrameLoad();
    const controller=new AbortController();dragFrameController=controller;dragFrameLoadKey=descriptor.key;
    const baseUrl='/api/projects/'+encodeURIComponent(descriptor.projectId)+'/preview/drag-base';
    const layerUrl='/api/projects/'+encodeURIComponent(descriptor.projectId)+'/preview/drag-layer';
    const frontUrl='/api/projects/'+encodeURIComponent(descriptor.projectId)+'/preview/drag-front';
    const payload=JSON.stringify({time:descriptor.time,clipId:descriptor.clipId,document:descriptor.document});
    let baseBitmap=null,layerBitmap=null,frontBitmap=null;
    try{
      const basePromise=fetch(baseUrl,{method:'POST',signal:controller.signal,headers:{'Content-Type':'application/json'},body:payload});
      const wantsLayer=descriptor.selected.type!=='text'&&descriptor.media?.hasVideo;
      const layerPromise=wantsLayer?fetch(layerUrl,{method:'POST',signal:controller.signal,headers:{'Content-Type':'application/json'},body:payload}):Promise.resolve(null);
      const frontPromise=descriptor.hasFront?fetch(frontUrl,{method:'POST',signal:controller.signal,headers:{'Content-Type':'application/json'},body:payload}):Promise.resolve(null);
      const [baseResponse,layerResponse,frontResponse]=await Promise.all([basePromise,layerPromise,frontPromise]);
      if(!baseResponse.ok)throw new Error('Background frame unavailable.');
      if(layerResponse&&!layerResponse.ok)throw new Error('Layer frame unavailable.');
      if(frontResponse&&!frontResponse.ok)throw new Error('Foreground frame unavailable.');
      baseBitmap=await createImageBitmap(await baseResponse.blob());
      layerBitmap=layerResponse?await createImageBitmap(await layerResponse.blob()):null;
      frontBitmap=frontResponse?await createImageBitmap(await frontResponse.blob()):null;
      if(controller.signal.aborted||dragFrameController!==controller){baseBitmap.close();layerBitmap?.close();frontBitmap?.close();return}
      const cache={key:descriptor.key,baseBitmap,layerBitmap,frontBitmap};
      closeDragFrameCache();dragFrameCache=cache;
      baseBitmap=null;layerBitmap=null;frontBitmap=null;
      if(layerDrag?.key===descriptor.key){layerDrag.baseBitmap=cache.baseBitmap;layerDrag.layerBitmap=cache.layerBitmap;layerDrag.frontBitmap=cache.frontBitmap;queueLayerDragDraw()}
    }catch(error){baseBitmap?.close();layerBitmap?.close();frontBitmap?.close();}
    finally{if(dragFrameController===controller){dragFrameController=null;dragFrameLoadKey=''}}
  }
  function scheduleDragFrames(time=S.playhead){
    const selected=selectedClip();
    if(!selected){cancelDragFrameLoad();return}
    if(S.playing||layerDrag)return;
    const descriptor=dragFrameDescriptor(S.projectId,S.project,time,selected.clip.id);
    if(!descriptor){cancelDragFrameLoad();return}
    if(dragFrameCache?.key===descriptor.key||dragFrameLoadKey===descriptor.key)return;
    cancelDragFrameLoad();
    dragFrameTimer=setTimeout(()=>{dragFrameTimer=0;loadDragFrames(descriptor)},120);
  }
  const mediaName=clip=>clip.type==='text'?'Text · '+(clip.text||'Untitled'):mediaById(clip.sourceId)?.originalName||'Missing media';
  const isVisualClip=clip=>clip&&clip.type!=='audio';
  function keyframeTime(clip){
    const fps=Number(S.project.timeline.fps)||60;
    return Math.max(0,Math.min(clip.sourceOut-clip.sourceIn,Math.round((S.playhead-clip.timelineStart)*fps)/fps));
  }
  const keyframeNames={position:'Position',size:'Size',rotation:'Rotation',blur:'Blur',opacity:'Opacity',color:'Color'};
  const groupForProperty=property=>property==='x'||property==='y'?'position':property==='scale'?'size':property==='rotation'?'rotation':property==='blur'?'blur':property==='opacity'?'opacity':['brightness','contrast','saturation'].includes(property)?'color':null;
  const groupFields=group=>api.keyframeGroups[group||'position']||api.keyframeGroups.position;
  const hasGroup=(frame,group)=>groupFields(group).every(property=>Number.isFinite(frame[property]));
  function keyframeAtPlayhead(clip,time=S.playhead,group=S.keyframeGroup){
    if(!isVisualClip(clip)||time<clip.timelineStart||time>=end(clip))return null;
    const fps=Number(S.project.timeline.fps)||60,local=Math.round((time-clip.timelineStart)*fps)/fps;
    return (clip.keyframes||[]).find(frame=>Math.abs(frame.time-local)<.5/fps&&hasGroup(frame,group))||null;
  }
  function putKeyframe(clip,time,group,values){
    const fps=Number(S.project.timeline.fps)||60,local=Math.round((time-clip.timelineStart)*fps)/fps;
    clip.keyframes??=[];
    let frame=clip.keyframes.find(frame=>Math.abs(frame.time-local)<.5/fps);
    if(!frame){frame={time:local};clip.keyframes.push(frame)}
    for(const property of groupFields(group))frame[property]=Number(values[property])||0;
    clip.keyframes.sort((a,b)=>a.time-b.time);
    return frame;
  }
  function keyframeForEdit(clip,time=S.playhead,group=S.keyframeGroup){
    if(!isVisualClip(clip)||time<clip.timelineStart||time>=end(clip))return null;
    const exact=keyframeAtPlayhead(clip,time,group);if(exact)return exact;
    if(!(clip.keyframes||[]).some(frame=>hasGroup(frame,group)))return null;
    const media=clip.type==='text'?null:mediaById(clip.sourceId),pose=api.rect(clip,media,S.project.timeline,time);
    return putKeyframe(clip,time,group,pose);
  }
  function removeKeyframeGroup(clip,frame,group){
    for(const property of groupFields(group))delete frame[property];
    clip.keyframes=clip.keyframes.filter(frame=>Object.values(api.keyframeGroups).flat().some(property=>Number.isFinite(frame[property])));
  }
  function toggleKeyframe(clip,group=S.keyframeGroup){
    const selected=selectedClip();
    if(!isVisualClip(clip)||selected?.track.locked||S.playing||S.playhead<clip.timelineStart||S.playhead>=end(clip))return;
    S.keyframeGroup=group||'position';
    const current=keyframeAtPlayhead(clip,S.playhead,group);
    remember();
    if(current){removeKeyframeGroup(clip,current,group);S.keyframeSelection=null}
    else{
      const media=clip.type==='text'?null:mediaById(clip.sourceId),values=api.rect(clip,media,S.project.timeline,S.playhead);
      const frame=putKeyframe(clip,S.playhead,group,values);
      S.keyframeSelection={clipId:clip.id,time:frame.time,group:S.keyframeGroup};
    }
    renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
  }
  function chosenKeyframe(){
    const selected=selectedClip();if(!selected||!isVisualClip(selected.clip))return null;
    const pick=S.keyframeSelection;
    const group=pick?.clipId===selected.clip.id?pick.group:S.keyframeGroup;
    const fps=Number(S.project.timeline.fps)||60;
    const frame=pick?.clipId===selected.clip.id?(selected.clip.keyframes||[]).find(frame=>Math.abs(frame.time-pick.time)<.5/fps&&hasGroup(frame,group)):keyframeAtPlayhead(selected.clip,S.playhead,group);
    return frame?{...selected,frame,group}:null;
  }
  function copyKeyframe(){
    const chosen=chosenKeyframe();if(!chosen)return;
    S.clipboard={kind:'keyframe',group:chosen.group,values:Object.fromEntries(groupFields(chosen.group).map(property=>[property,chosen.frame[property]]))};
    $('#export-status').textContent=keyframeNames[chosen.group]+' keyframe copied';syncKeyframeControls();
  }
  function pasteKeyframe(){
    const copied=S.clipboard,selected=selectedClip();
    if(copied?.kind!=='keyframe'||!selected||!isVisualClip(selected.clip)||selected.track.locked||S.playing||S.playhead<selected.clip.timelineStart||S.playhead>=end(selected.clip))return;
    remember();
    const frame=putKeyframe(selected.clip,S.playhead,copied.group,copied.values);
    S.keyframeGroup=copied.group;S.keyframeSelection={clipId:selected.clip.id,time:frame.time,group:copied.group};
    renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
    $('#export-status').textContent=keyframeNames[copied.group]+' keyframe pasted';
  }
  function deleteKeyframe(){
    const chosen=chosenKeyframe();if(!chosen||chosen.track.locked||S.playing)return;
    remember();removeKeyframeGroup(chosen.clip,chosen.frame,chosen.group);S.keyframeSelection=null;
    renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
  }
  function jumpToKeyframe(clip,frame,group=S.keyframeGroup){
    if(S.playing)pause(false);
    S.keyframeGroup=group;S.keyframeSelection={clipId:clip.id,time:frame.time,group};
    S.playhead=Math.max(clip.timelineStart,Math.min(end(clip),clip.timelineStart+frame.time));
    renderKeyframeLanes();updatePlayhead();renderInspector();renderAt(S.playhead);scheduleSave();
  }

  async function request(url,options) {
    const response=await fetch(url,options);
    let data={};
    try{data=await response.json()}catch{}
    if(!response.ok)throw new Error(data.error||data.errors?.join(' ')||'Request failed ('+response.status+').');
    return data;
  }
  function snapshot(){return JSON.stringify(S.project.timeline)}
  function remember(){
    S.undo.push(snapshot());
    if(S.undo.length>80)S.undo.shift();
    S.redo=[];
    updateHistoryButtons();
  }
  function updateHistoryButtons(){
    $('#undo-btn').disabled=!S.undo.length;
    $('#redo-btn').disabled=!S.redo.length;
  }
  function applyTimeline(value){
    const selectedId=S.selected?.id;
    S.project.timeline=value;
    const selected=S.view==='animation'?tracks().flatMap(track=>track.clips.map(clip=>({track,clip}))).find(item=>item.clip.id===selectedId):null;
    S.selected=selected?{trackId:selected.track.id,id:selected.clip.id}:null;S.keyframeSelection=null;
    updateFormatControl();
    updateDuration();
    renderTracks();
    renderInspector();
    resizeCanvas();
    renderAt(S.playhead);
    scheduleSave();
  }
  function undo(){
    if(!S.undo.length)return;
    S.redo.push(snapshot());
    applyTimeline(JSON.parse(S.undo.pop()));
  }
  function redo(){
    if(!S.redo.length)return;
    S.undo.push(snapshot());
    applyTimeline(JSON.parse(S.redo.pop()));
  }
  async function saveNow(){
    if(!S.projectId)return;
    clearTimeout(saveTimer);
    const projectId=S.projectId,documentSnapshot=api.clone(S.project),timelineSignature=projectId+':'+JSON.stringify(S.project.timeline);
    S.project.name=$('#project-name').value.trim()||'Untitled project';
    S.project.playhead=S.playhead;
    S.project.zoom=S.zoom;
    documentSnapshot.name=S.project.name;documentSnapshot.playhead=S.playhead;documentSnapshot.zoom=S.zoom;
    const body=JSON.stringify({name:S.project.name,document:documentSnapshot}),url='/api/projects/'+encodeURIComponent(projectId);
    saveChain=saveChain.catch(()=>{}).then(()=>request(url,{method:'PUT',headers:{'Content-Type':'application/json'},body}));
    await saveChain;
    if(projectId===S.projectId&&timelineSignature!==previewWarmTimelineSignature){
      previewFrameMemory.clear();previewFrameMemoryBytes=0;
      try{
        await request('/api/projects/'+encodeURIComponent(projectId)+'/preview/cache',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({document:documentSnapshot,priorityTime:S.playhead})});
        if(projectId===S.projectId&&timelineSignature===projectId+':'+JSON.stringify(S.project.timeline))previewWarmTimelineSignature=timelineSignature;
      }catch(error){if(projectId===S.projectId)$('#export-status').textContent='Preview cache: '+error.message;}
    }
  }
  function scheduleSave(){
    clearTimeout(saveTimer);
    saveTimer=setTimeout(()=>{saveNow().catch(error=>{$('#export-status').textContent='Project save failed: '+error.message})},250);
  }
  function updateDuration(){
    S.total=api.duration(S.project.timeline);
    S.playhead=Math.min(S.playhead,S.total);
    updateTimecode();
  }
  function updateTimecode(){
    const scope=timelineScope();
    $('#timecode').textContent=formatTime(Math.max(0,S.playhead-scope.start))+' / '+formatTime(scope.end-scope.start);
  }
  function updateFormatControl(){
    const portrait=S.project.timeline.outputHeight>S.project.timeline.outputWidth;
    document.querySelectorAll('#format-dropdown .dropdown-item').forEach(button=>{
      const selected=button.dataset.value===(portrait?'portrait':'landscape');
      button.classList.toggle('is-active',selected);
      button.setAttribute('aria-selected',String(selected));
    });
    $('#format-dropdown .dropdown-value').textContent=portrait?'Portrait · 1080 × 1920':'Landscape · 1920 × 1080';
  }
  function fitPreviewCanvas(){
    const panel=$('#preview-panel'),style=getComputedStyle(panel);
    const availableWidth=Math.max(1,panel.clientWidth-parseFloat(style.paddingLeft)-parseFloat(style.paddingRight));
    const availableHeight=Math.max(1,panel.clientHeight-parseFloat(style.paddingTop)-parseFloat(style.paddingBottom));
    const timeline=S.project.timeline,scale=Math.min(availableWidth/timeline.outputWidth,availableHeight/timeline.outputHeight);
    canvas.style.width=Math.max(1,Math.floor(timeline.outputWidth*scale))+'px';
    canvas.style.height=Math.max(1,Math.floor(timeline.outputHeight*scale))+'px';
    syncPreviewSelection();
  }
  function resizeCanvas(){
    canvas.width=S.project.timeline.outputWidth;
    canvas.height=S.project.timeline.outputHeight;
    canvas.style.aspectRatio=canvas.width+' / '+canvas.height;
    $('#preview-size').textContent=canvas.width+' × '+canvas.height;
    fitPreviewCanvas();
    renderAt(S.playhead);
  }
  function setFormat(value){
    const timeline=S.project.timeline;
    const width=value==='portrait'?1080:1920, height=value==='portrait'?1920:1080;
    if(timeline.outputWidth===width&&timeline.outputHeight===height)return;
    remember();
    const oldWidth=timeline.outputWidth,oldHeight=timeline.outputHeight;
    for(const track of timeline.tracks)for(const clip of track.clips)if(clip.type!=='audio'){
      const media=clip.type==='text'?null:mediaById(clip.sourceId);
      const rect=api.rect(clip,media,timeline);
      clip.x=rect.x*width/oldWidth;
      clip.y=rect.y*height/oldHeight;
      clip.width=rect.width/(rect.scale||1)*width/oldWidth;
      clip.height=rect.height/(rect.scale||1)*height/oldHeight;
      if(clip.type==='text')clip.fontSize=Math.max(8,clip.fontSize*width/oldWidth);
      for(const frame of clip.keyframes||[])if(Number.isFinite(frame.x)&&Number.isFinite(frame.y)){frame.x*=width/oldWidth;frame.y*=height/oldHeight}
    }
    timeline.outputWidth=width;
    timeline.outputHeight=height;
    updateFormatControl();
    resizeCanvas();
    renderTracks();
    scheduleSave();
  }
  function initDropdown(){
    document.querySelectorAll('.dropdown-toggle').forEach(button=>button.addEventListener('click',()=>{
      const menu=button.nextElementSibling,open=menu.hidden;
      document.querySelectorAll('.dropdown-menu').forEach(item=>item.hidden=true);
      document.querySelectorAll('.dropdown-toggle').forEach(item=>item.setAttribute('aria-expanded','false'));
      menu.hidden=!open;
      button.setAttribute('aria-expanded',String(open));
    }));
    document.querySelectorAll('.dropdown-item').forEach(button=>button.addEventListener('click',()=>{
      setFormat(button.dataset.value);
      button.closest('.dropdown-menu').hidden=true;
      button.closest('.dropdown').querySelector('.dropdown-toggle').setAttribute('aria-expanded','false');
    }));
    document.addEventListener('click',event=>{
      if(event.target.closest('.dropdown'))return;
      document.querySelectorAll('.dropdown-menu').forEach(menu=>{
        menu.hidden=true;
        menu.previousElementSibling.setAttribute('aria-expanded','false');
      });
    });
  }
  function timelineScope(){
    const selected=selectedClip();
    if(S.view==='animation'&&selected&&isVisualClip(selected.clip))return {start:selected.clip.timelineStart,end:end(selected.clip)};
    return {start:0,end:S.total};
  }
  function animationMinimumZoom(){
    const scope=timelineScope(),duration=scope.end-scope.start;
    return duration>0?Math.max(1,timelinePanel.clientWidth-145)/duration:24;
  }
  function syncAnimationButton(){
    const selected=selectedClip(),enabled=Boolean(selected&&isVisualClip(selected.clip));
    $('#animation-page-btn').disabled=!enabled;
    $('#animation-page-btn').title=enabled?'Animate the selected clip':'Select a video, image, or text clip first';
    return enabled;
  }
  function ensureAnimationSelection(){
    if(S.view!=='animation')return;
    const selected=selectedClip();
    if(!selected||!isVisualClip(selected.clip)){
      S.keyframeSelection=null;return;
    }
    if(selected&&(S.playhead<selected.clip.timelineStart||S.playhead>=end(selected.clip)))S.playhead=selected.clip.timelineStart;
  }
  function renderAnimationClipList(){
    const host=$('#animation-clip-list');if(!host)return;
    host.replaceChildren();let count=0;
    for(const track of tracks()){
      const clips=track.clips.filter(isVisualClip);if(!clips.length)continue;
      const heading=document.createElement('small');heading.className='animation-track-heading';heading.textContent=track.name;host.append(heading);
      for(const clip of clips){
        const item=document.createElement('button');item.type='button';item.className='animation-clip-item';item.setAttribute('aria-pressed',String(S.selected?.id===clip.id));
        const name=document.createElement('strong');name.textContent=mediaName(clip);
        const detail=document.createElement('small');detail.textContent=clip.type.toUpperCase()+' · '+formatTime(clip.sourceOut-clip.sourceIn)+(track.locked?' · LOCKED':'');
        item.append(name,detail);item.onclick=()=>{if(S.playing)pause(false);selectClip(track,clip)};host.append(item);++count;
      }
    }
    if(!count){const empty=document.createElement('p');empty.className='empty';empty.textContent='Add a video, image, or text clip in Edit to start animating.';host.append(empty)}
    const selected=selectedClip();$('#animation-clip-title').textContent=selected&&isVisualClip(selected.clip)?mediaName(selected.clip):'Select a clip';
  }
  function initWorkspaceNavigation(){
    const preview=$('.preview-dock'),inspector=$('.inspector'),timeline=$('#timeline-dock');
    workspaceHomes={};
    for(const [key,node] of Object.entries({preview,inspector,timeline})){
      const home=document.createComment(key+' workspace home');node.before(home);workspaceHomes[key]={node,home};
    }
    $('#edit-page-btn').onclick=()=>setWorkspaceView('edit');
    $('#back-to-edit').onclick=()=>setWorkspaceView('edit');
    $('#animation-page-btn').onclick=()=>setWorkspaceView('animation');
    window.addEventListener('hashchange',()=>setWorkspaceView(location.hash==='#animation'?'animation':'edit',false));
  }
  function setWorkspaceView(view,updateRoute=true){
    view=view==='animation'?'animation':'edit';
    if(!workspaceHomes)return;
    if(view==='animation'&&!syncAnimationButton()){
      if(location.hash==='#animation')history.replaceState(null,'','#edit');
      return;
    }
    if(S.playing)pause(false);
    document.activeElement?.blur?.();
    const changed=S.view!==view;
    if(changed)workspacePositions[S.view]={zoom:S.zoom,left:timelinePanel.scrollLeft,top:timelinePanel.scrollTop};
    S.view=view;S.keyframeSelection=null;
    const animation=view==='animation';
    $('#app').dataset.view=view;
    $('#editor-workspace').hidden=animation;$('#animation-page').hidden=!animation;
    for(const key of ['preview','inspector','timeline']){
      const {node,home}=workspaceHomes[key];
      if(animation)$('#animation-'+key+'-slot').append(node);else home.after(node);
    }
    $('#edit-timeline-tools').hidden=animation;
    $('#edit-page-btn').setAttribute('aria-pressed',String(!animation));$('#animation-page-btn').setAttribute('aria-pressed',String(animation));
    $('#timeline-kicker').textContent=animation?'ANIMATION':'EDIT';$('#timeline-title').textContent=animation?'Keyframes':'Timeline';
    $('.inspector .panel-title h2').textContent=animation?'Animation':'Inspector';$('.inspector .panel-title small').textContent=animation?'KEYFRAME VALUES':'CLIP CONTROLS';
    ensureAnimationSelection();
    const saved=workspacePositions[view];
    if(changed&&saved)S.zoom=saved.zoom;
    else if(changed&&animation)S.zoom=animationMinimumZoom();
    $('#zoom-label').textContent=Math.round(S.zoom)+' px/s';
    renderTracks({left:saved?.left||0,top:saved?.top||0});renderInspector();renderAnimationClipList();fitPreviewCanvas();renderAt(S.playhead);
    requestAnimationFrame(fitPreviewCanvas);
    const hash=animation?'#animation':'#edit';if(updateRoute&&location.hash!==hash)history.pushState(null,'',hash);
  }
  function setLayout(left,right,bottom){
    const l=Math.max(175,Math.min(380,left)),r=Math.max(205,Math.min(390,right));
    const maxBottom=Math.max(273,innerHeight-360),b=Math.max(273,Math.min(maxBottom,bottom));
    $('#editor-workspace').style.gridTemplateColumns=l+'px minmax(300px,1fr) '+r+'px';
    $('#animation-workspace').style.gridTemplateColumns=l+'px minmax(300px,1fr) '+r+'px';
    $('#app').style.gridTemplateRows='58px minmax(240px,1fr) '+b+'px';
    localStorage.setItem('tmv.layout.v1',JSON.stringify({left:l,right:r,bottom:b}));
  }
  function initLayout(){
    let size={left:235,right:270,bottom:330};
    try{size={...size,...JSON.parse(localStorage.getItem('tmv.layout.v1')||'{}')}}catch{}
    setLayout(size.left,size.right,size.bottom);
    const workspace=$('#editor-workspace'),dock=$('#timeline-dock');
    for(const targetWorkspace of [workspace,$('#animation-workspace')])targetWorkspace.addEventListener('pointerdown',event=>{
      const rect=targetWorkspace.getBoundingClientRect();
      const left=(event.target.closest('.media-dock')||event.target.closest('.animation-clips'))&&event.clientX>rect.left+size.left-7;
      const right=event.target.closest('.inspector')&&event.clientX<rect.right-size.right+7;
      if(!left&&!right)return;
      event.preventDefault();
      const start=event.clientX,initial=left?size.left:size.right;
      const move=pointer=>{
        if(left)size.left=Math.max(175,Math.min(380,initial+pointer.clientX-start));
        else size.right=Math.max(205,Math.min(390,initial+start-pointer.clientX));
        setLayout(size.left,size.right,size.bottom);
      };
      const up=()=>{document.removeEventListener('pointermove',move);document.removeEventListener('pointerup',up)};
      document.addEventListener('pointermove',move);
      document.addEventListener('pointerup',up);
    });
    dock.addEventListener('pointerdown',event=>{
      if(S.view==='animation'||event.clientY>dock.getBoundingClientRect().top+7)return;
      event.preventDefault();
      const start=event.clientY,initial=size.bottom;
      const move=pointer=>{size.bottom=Math.max(273,Math.min(Math.max(273,innerHeight-360),initial+start-pointer.clientY));setLayout(size.left,size.right,size.bottom)};
      const up=()=>{document.removeEventListener('pointermove',move);document.removeEventListener('pointerup',up)};
      document.addEventListener('pointermove',move);
      document.addEventListener('pointerup',up);
    });
  }

  async function listProjects(){
    return request('/api/projects');
  }
  async function loadProject(id){
    if(S.playing)pause(false);
    if(S.projectId)await saveNow().catch(()=>{});
    const data=await request('/api/projects/'+encodeURIComponent(id));
    cancelDragFrameLoad();closeDragFrameCache();clearScrubLayers();
    S.projectId=id;
    S.clipboard=null;
    S.project=api.migrate(data.document);
    S.project.name=data.name||S.project.name;
    // Populate the project cache lazily on first scrub or edit, never just on open.
    previewWarmTimelineSignature='';
    if(!Array.isArray(S.project.timeline?.tracks))S.project=api.project();
    S.media=data.media||[];
    try{const jobs=await request('/api/projects/'+encodeURIComponent(id)+'/imports');for(const job of jobs)if(job.phase!=='done'&&!S.imports.some(local=>local.id===job.id))S.imports.push({...job,projectId:id})}catch{}
    $('#export-status').textContent=(data.importErrors||[]).map(item=>item.filename+': '+item.error).join(' · ');
    S.selected=null;S.keyframeSelection=null;S.undo=[];S.redo=[];
    S.playhead=Number(S.project.playhead)||0;
    S.zoom=Number(S.project.zoom)||80;
    $('#project-name').value=S.project.name;
    $('#zoom-label').textContent=S.zoom+' px/s';
    localStorage.setItem('tmv.activeProjectId',id);
    updateDuration();
    updateFormatControl();
    resizeCanvas();
    renderMedia();
    renderTracks();
    renderInspector();
    updateHistoryButtons();
    await renderAt(S.playhead);
  }
  async function refreshProjectList(){
    const items=await listProjects(),host=$('#project-list');
    host.replaceChildren();
    for(const item of items){
      const row=document.createElement('div');
      row.className='project-list-row';
      const open=document.createElement('button');
      open.type='button';
      open.className='project-open';
      open.textContent=item.name+' · '+item.mediaCount+' media';
      open.onclick=async()=>{await loadProject(item.id);$('#projects-dialog').close()};
      const remove=document.createElement('button');remove.type='button';remove.className='icon-btn danger project-delete';remove.innerHTML=icon('close');remove.title='Delete project';remove.setAttribute('aria-label','Delete '+item.name);
      remove.onclick=()=>{pendingProjectDelete=item;$('#delete-project-name').textContent=item.name;$('#delete-project-error').textContent='';$('#project-delete-dialog').showModal()};
      row.append(open,remove);
      host.append(row);
    }
  }
  async function deleteProject(){
    if(!pendingProjectDelete)return;
    const id=pendingProjectDelete.id,active=id===S.projectId;
    $('#confirm-delete-project').disabled=true;
    try{
      if(active){if(S.playing)pause(false);clearTimeout(saveTimer);previewPending=null;if(previewAbort)previewAbort.abort();S.seekToken++;await saveChain.catch(()=>{})}
      await request('/api/projects/'+encodeURIComponent(id),{method:'DELETE'});
      if(active){S.projectId=null;localStorage.removeItem('tmv.activeProjectId');let items=await listProjects();if(!items.length)items=[await request('/api/projects',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({name:'Untitled project'})})];await loadProject(items[0].id)}
      S.imports=S.imports.filter(job=>job.projectId!==id);pendingProjectDelete=null;$('#project-delete-dialog').close();await refreshProjectList();
    }catch(error){$('#delete-project-error').textContent=error.message}
    finally{$('#confirm-delete-project').disabled=false}
  }
  async function createProject(){
    const name=$('#new-project-name').value.trim()||'Untitled project';
    const created=await request('/api/projects',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({name})});
    await loadProject(created.id);
    $('#new-project-name').value='';
    await refreshProjectList();
    $('#projects-dialog').close();
  }
  async function initProjects(){
    let items=await listProjects();
    if(!items.length)items=[await request('/api/projects',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({name:'Untitled project'})})];
    const savedId=localStorage.getItem('tmv.activeProjectId');
    const selected=items.find(item=>item.id===savedId)||items[0];
    await loadProject(selected.id);

    if(localStorage.getItem('tmv.project.migration.v1')!=='done'){
      const legacy=localStorage.getItem('tmv.project.v3')||localStorage.getItem('minicut.project.v2');
      if(legacy&&!documentHasClips(S.project)){
        try{
          const migrated=api.migrate(JSON.parse(legacy));
          migrated.name=S.project.name;
          const ids=new Set(S.media.map(media=>media.id));
          for(const track of migrated.timeline.tracks)track.clips=track.clips.filter(clip=>clip.type==='text'||ids.has(clip.sourceId));
          S.project=migrated;
          S.playhead=migrated.playhead||0;
          S.zoom=migrated.zoom||80;
          await saveNow();
          await loadProject(S.projectId);
        }catch{}
      }
      localStorage.setItem('tmv.project.migration.v1','done');
    }
    $('#projects-btn').onclick=async()=>{await refreshProjectList();$('#projects-dialog').showModal()};
    $('#create-project-btn').onclick=()=>createProject().catch(error=>{$('#export-status').textContent=error.message});
    $('#new-project-name').addEventListener('keydown',event=>{if(event.key==='Enter'){event.preventDefault();createProject().catch(error=>{$('#export-status').textContent=error.message})}});
  }

  function mediaUrl(media,action){
    return projectUrl('/media/'+encodeURIComponent(media.id)+'/'+(action||'asset'));
  }
  async function loadMedia(){
    S.media=await request(projectUrl('/media'));
    renderMedia();
  }
  function renderMedia(){
    const host=$('#media-library'),query=$('#media-search').value.trim().toLowerCase();
    host.replaceChildren();
    const entries=S.media.filter(media=>!query||media.originalName.toLowerCase().includes(query));
    const pending=S.imports.filter(job=>job.projectId===S.projectId&&job.phase!=='done'&&(!query||job.name.toLowerCase().includes(query)));
    for(const job of pending)host.append(importCard(job));
    $('#media-count').textContent=String(entries.length+pending.length);
    $('#media-empty').hidden=entries.length+pending.length>0;
    for(const media of entries){
      const card=document.createElement('div');
      card.className='media-card';
      card.draggable=true;
      card.dataset.mediaId=media.id;
      if(media.hasVideo){
        const image=document.createElement('img');
        image.className='media-thumb';
        image.src=mediaUrl(media,'thumb');
        image.alt='';
        image.draggable=false;
        card.append(image);
      }else{
        const icon=document.createElement('div');
        icon.className='media-audio';
        icon.innerHTML=svgIcon('audio');
        card.append(icon);
      }
      const name=document.createElement('strong');
      name.textContent=media.originalName;
      name.title=media.originalName;
      const meta=document.createElement('small');
      meta.textContent=media.hasVideo?media.width+' × '+media.height+' · '+formatTime(media.duration):'Audio · '+formatTime(media.duration);
      const del=document.createElement('button');
      del.type='button';
      del.className='media-delete-btn';
      del.title='Delete media';
      del.setAttribute('aria-label','Delete '+media.originalName);
      del.textContent='×';
      del.addEventListener('click',async event=>{
        event.stopPropagation();
        event.preventDefault();
        del.disabled=true;
        try{
          await request(projectUrl('/media/'+encodeURIComponent(media.id)),{method:'DELETE'});
          S.media=S.media.filter(item=>item.id!==media.id);
          let removedClip=false;
          for(const track of tracks()){
            const before=track.clips.length;
            track.clips=track.clips.filter(clip=>clip.sourceId!==media.id);
            if(track.clips.length!==before)removedClip=true;
          }
          if(S.selected&&!selectedClip())S.selected=null;
          renderMedia();
          if(removedClip){updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave()}
        }catch(error){
          del.disabled=false;
          $('#export-status').textContent=error.message;
        }
      });
      card.append(del,name,meta);
      card.addEventListener('dragstart',event=>{
        event.dataTransfer.setData('application/tmv-media',media.id);
        event.dataTransfer.effectAllowed='copy';
      });
      card.addEventListener('dblclick',()=>addMediaClip(media));
      host.append(card);
    }
  }
  function importCard(job){
    const card=document.createElement('div');card.className='media-card import-card';card.dataset.importId=job.id;
    const picture=document.createElement('div');picture.className='import-placeholder';picture.innerHTML=icon(job.audio?'volume':'play');
    const name=document.createElement('strong');name.textContent=job.name;name.title=job.name;
    const state=document.createElement('small');state.className='import-state';
    const percentages=document.createElement('small');percentages.className='import-percentages';
    const bar=document.createElement('div');bar.className='import-progress';bar.innerHTML='<span></span>';
    card.append(picture,name,state,percentages,bar);updateImportCard(job,card);return card;
  }
  function updateImportCard(job,card=document.querySelector('[data-import-id="'+job.id+'"]')){
    if(!card)return;
    const labels={queued:'Queued',uploading:'Uploading',converting:'Converting losslessly',verifying:'Checking lossless data',done:'Ready',failed:'Import failed'};
    card.querySelector('.import-state').textContent=labels[job.phase]||job.phase;
    card.querySelector('.import-percentages').textContent='Upload '+Math.round(job.uploadPercent||0)+'% · Convert '+Math.round(job.conversionPercent||0)+'%'+(job.phase==='verifying'?' · Check '+Math.round(job.verificationPercent||0)+'%':'');
    card.querySelector('.import-progress span').style.width=(job.phase==='uploading'?job.uploadPercent:job.phase==='queued'?0:job.phase==='verifying'?job.verificationPercent:job.conversionPercent||0)+'%';
    card.classList.toggle('import-failed',job.phase==='failed');card.title=job.error||job.name;
  }
  function uploadFile(file,job){
    const base='/api/projects/'+encodeURIComponent(job.projectId);
    return new Promise((resolve,reject)=>{
      const xhr=new XMLHttpRequest();let polling=false;
      const timer=setInterval(async()=>{
        if(polling)return;polling=true;
        try{const progress=await request(base+'/imports/'+job.id);const uploaded=job.uploadPercent;Object.assign(job,progress);job.uploadPercent=Math.max(uploaded,job.uploadPercent||0);updateImportCard(job)}catch{}finally{polling=false}
      },250);
      const fail=error=>{clearInterval(timer);reject(error)};
      xhr.open('POST',base+'/media');xhr.setRequestHeader('X-TMV-Import-ID',job.id);
      xhr.upload.onprogress=event=>{if(event.lengthComputable)job.uploadPercent=event.loaded/event.total*100;job.phase='uploading';updateImportCard(job)};
      xhr.upload.onload=()=>{job.uploadPercent=100;job.phase='queued';updateImportCard(job)};
      xhr.onerror=()=>fail(new Error('Upload connection failed.'));xhr.onabort=()=>fail(new Error('Upload cancelled.'));
      xhr.onload=()=>{clearInterval(timer);let result;try{result=JSON.parse(xhr.responseText)}catch{return reject(new Error('Invalid import response.'))}if(xhr.status>=200&&xhr.status<300)resolve(result);else reject(new Error(result.error||'Import failed.'))};
      const data=new FormData();data.append('file',file);xhr.send(data);
    });
  }
  async function importFiles(files){
    const projectId=S.projectId;
    const entries=files.map(file=>({file,job:{id:uid(),projectId,name:file.name,audio:file.type.startsWith('audio/'),phase:'queued',uploadPercent:0,conversionPercent:0,verificationPercent:0}}));
    S.imports.push(...entries.map(entry=>entry.job));renderMedia();
    for(const {file,job}of entries){
      job.phase='uploading';updateImportCard(job);
      try{
        const result=await uploadFile(file,job);job.phase='done';job.uploadPercent=100;job.conversionPercent=100;
        if(S.projectId===projectId){S.media.push(result);renderMedia()}
      }catch(error){job.phase='failed';job.error=error.message;updateImportCard(job);if(S.projectId===projectId)$('#export-status').textContent=file.name+': '+error.message}
    }
  }
  $('#import-btn').onclick=()=>$('#file-input').click();
  $('#file-input').onchange=event=>{importFiles([...event.target.files]);event.target.value=''};
  $('#media-search').oninput=renderMedia;
  $('#preview-panel').addEventListener('dragover',event=>{if([...event.dataTransfer.types].includes('Files'))event.preventDefault()});
  $('#preview-panel').addEventListener('drop',event=>{if(event.dataTransfer.files.length){event.preventDefault();importFiles([...event.dataTransfer.files])}});
  $('#media-library').addEventListener('dragover',event=>{if([...event.dataTransfer.types].includes('Files'))event.preventDefault()});
  $('#media-library').addEventListener('drop',event=>{if(event.dataTransfer.files.length){event.preventDefault();importFiles([...event.dataTransfer.files])}});

  function firstTrack(){
    return tracks().find(track=>!track.locked);
  }
  function canPlace(track,start,duration,except){
    return start>=0&&track.clips.every(clip=>clip===except||start+duration<=clip.timelineStart+.001||start>=end(clip)-.001);
  }
  function snapClipStart(track,time,duration,except){
    const tolerance=12/Math.max(24,S.zoom),candidates=[0];
    for(const clip of track.clips){
      if(clip===except)continue;
      candidates.push(end(clip),clip.timelineStart-duration,clip.timelineStart,end(clip)-duration);
    }
    let best=Math.max(0,time),distance=tolerance+.001;
    for(const candidate of candidates){
      const next=Math.max(0,candidate),delta=Math.abs(next-time);
      if(delta<distance&&canPlace(track,next,duration,except)){best=next;distance=delta}
    }
    return best;
  }
  function snapPlayhead(time){
    const tolerance=10/Math.max(24,S.zoom),points=[];
    for(const track of tracks())for(const clip of track.clips)points.push(clip.timelineStart,end(clip));
    let best=time,distance=tolerance+.001;
    for(const point of points){const delta=Math.abs(point-time);if(delta<distance){best=point;distance=delta}}
    return best;
  }
  function findFree(track,requested,duration,except){
    const clips=track.clips.filter(clip=>clip!==except).sort((a,b)=>a.timelineStart-b.timelineStart);
    let at=Math.max(0,requested);
    for(const clip of clips){
      if(at+duration<=clip.timelineStart+.001)break;
      if(at<end(clip)-.001)at=end(clip);
    }
    return at;
  }
  function addMediaClip(media,targetTrack,clientX,trackElement,requestedStart=null){
    const type=media.contentType.startsWith('image/')?'image':(!media.hasVideo?'audio':'video');
    const destination=targetTrack||firstTrack();
    if(!destination||destination.locked)return;
    remember();
    const duration=Math.max(.1,Number(media.defaultDuration??media.duration)||5);
    let start=Number.isFinite(requestedStart)?Math.max(0,requestedStart):S.playhead;
    if(Number.isFinite(clientX)&&trackElement){
      const rect=trackElement.getBoundingClientRect();
      start=Math.max(0,(clientX-rect.left)/S.zoom);
    }
    start=findFree(destination,start,duration);
    const clip={id:uid(),sourceId:media.id,type,sourceIn:0,sourceOut:duration,timelineStart:start,opacity:1,volume:1,rotation:0,blur:0,keyframes:[]};
    destination.clips.push(clip);
    S.selected={trackId:destination.id,id:clip.id};
    updateDuration();
    renderTracks();
    renderInspector();
    renderAt(S.playhead);
    scheduleSave();
  }
  async function loadMicrophones(){
    const select=$('#mic-select');
    if(!select)return;
    try{
      const data=await request('/api/microphones');
      const saved=localStorage.getItem('tmv.micSource')||select.value||'';
      select.replaceChildren();
      const def=document.createElement('option');
      def.value='';def.textContent='Default mic';
      select.append(def);
      for(const mic of data.sources||[]){
        const opt=document.createElement('option');
        opt.value=mic.name;opt.textContent=mic.label;
        select.append(opt);
      }
      if(saved&&[...select.options].some(opt=>opt.value===saved))select.value=saved;
    }catch(_error){}
  }
  $('#mic-select')?.addEventListener('change',e=>{localStorage.setItem('tmv.micSource',e.target.value)});
  $('#mic-select')?.addEventListener('focus',()=>{void loadMicrophones()});
  void loadMicrophones();
  $('#voiceover-btn').addEventListener('click',async()=>{
    const button=$('#voiceover-btn'),wasRecording=voiceoverRecording;button.disabled=true;
    try{
      if(!voiceoverRecording){
        const insertAt=S.playhead;
        const micSource=$('#mic-select')?.value||'';
        await request(projectUrl('/voiceover/start'),{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({source:micSource})});
        voiceoverRecording=true;voiceoverProjectId=S.projectId;voiceoverStartTime=insertAt;button.textContent='Stop recording';button.setAttribute('aria-pressed','true');
        $('#projects-btn').disabled=true;$('#export-status').textContent='Recording voiceover · Noise reduction is on';
        return;
      }
      const projectId=voiceoverProjectId;
      const result=await request('/api/projects/'+encodeURIComponent(projectId)+'/voiceover/stop',{method:'POST'});
      voiceoverRecording=false;voiceoverProjectId=null;button.textContent='Record voiceover';button.setAttribute('aria-pressed','false');$('#projects-btn').disabled=false;
      if(S.projectId===projectId){
        const media=result.media;S.media.push(media);renderMedia();
        const duration=Math.max(.1,Number(media.duration)||.1);
        let destination=tracks().find(track=>!track.locked&&canPlace(track,voiceoverStartTime,duration));
        if(!destination){destination=api.newTrack('media','Voiceover');tracks().push(destination)}
        addMediaClip(media,destination,undefined,undefined,voiceoverStartTime);
        $('#export-status').textContent='Voiceover added to the Timeline.';
      }
    }catch(error){
      voiceoverRecording=wasRecording;button.textContent=wasRecording?'Stop recording':'Record voiceover';button.setAttribute('aria-pressed',String(wasRecording));$('#projects-btn').disabled=wasRecording;$('#export-status').textContent=error.message;
    }finally{button.disabled=false}
  });
  document.addEventListener('dragover',event=>{if(event.dataTransfer.types.includes('application/tmv-media'))event.preventDefault()});
  function attachDrop(lane,track){
    lane.addEventListener('dragover',event=>{
      if(event.dataTransfer.types.includes('application/tmv-media')){event.preventDefault();lane.classList.add('drag-over')}
    });
    lane.addEventListener('dragleave',()=>lane.classList.remove('drag-over'));
    lane.addEventListener('drop',event=>{
      const id=event.dataTransfer.getData('application/tmv-media');
      if(!id)return;
      event.preventDefault();
      lane.classList.remove('drag-over');
      const media=mediaById(id);
      if(media)addMediaClip(media,track,event.clientX,lane);
    });
  }
  function addTextClip(){
    const track=firstTrack();
    if(!track)return;
    remember();
    const clip={id:uid(),type:'text',text:'Your text',fontSize:72,color:'#ffffff',x:120,y:120,width:640,height:120,sourceIn:0,sourceOut:5,timelineStart:S.playhead,opacity:1,volume:1,rotation:0,blur:0,keyframes:[]};
    clip.timelineStart=findFree(track,clip.timelineStart,5);
    track.clips.push(clip);
    S.selected={trackId:track.id,id:clip.id};
    updateDuration();
    renderTracks();
    renderInspector();
    renderAt(S.playhead);
    scheduleSave();
  }
  $('#add-text-btn').onclick=addTextClip;
  function addTrack(){
    remember();
    tracks().push(api.newTrack('media','Track '+(tracks().length+1)));
    renderTracks();
    scheduleSave();
  }
  function moveTrack(id,delta){
    const index=tracks().findIndex(track=>track.id===id);
    const next=Math.max(0,Math.min(tracks().length-1,index+delta));
    if(index<0||next===index)return;
    remember();
    const [track]=tracks().splice(index,1);
    tracks().splice(next,0,track);
    renderTracks();
    renderAt(S.playhead);
    scheduleSave();
  }
  function deleteTrack(id){
    const track=tracks().find(item=>item.id===id);
    if(!track||tracks().length<=1)return;
    remember();
    tracks().splice(tracks().indexOf(track),1);
    if(S.selected?.trackId===id)S.selected=null;S.keyframeSelection=null;
    updateDuration();
    renderTracks();
    renderInspector();
    renderAt(S.playhead);
    scheduleSave();
  }
  document.querySelectorAll('[data-add-track]').forEach(button=>button.onclick=()=>addTrack(button.dataset.addTrack));

  function renderTracks(scrollPosition={}){
    updateDuration();ensureAnimationSelection();syncAnimationButton();
    const host=$('#track-list');
    const scrollLeft=Number.isFinite(scrollPosition.left)?scrollPosition.left:timelinePanel.scrollLeft;
    const scrollTop=Number.isFinite(scrollPosition.top)?scrollPosition.top:timelinePanel.scrollTop;
    host.replaceChildren();
    const scope=timelineScope(),duration=Math.max(0,scope.end-scope.start);
    if(S.view==='animation'){
      const minimum=animationMinimumZoom();
      S.zoom=Math.max(minimum,Math.min(Math.max(240,minimum),S.zoom));
      $('#zoom-label').textContent=Math.round(S.zoom)+' px/s';
    }
    const width=S.view==='animation'?Math.max(timelinePanel.clientWidth-145,Math.ceil(duration*S.zoom-.000001))
      :Math.max(timelinePanel.clientWidth-150,Math.ceil((duration+6)*S.zoom));
    $('#timeline-content').style.width=(width+145)+'px';
    const ruler=$('#timeline-ruler');
    ruler.style.width=width+'px';
    ruler.style.backgroundSize=S.zoom+'px 100%';
    const step=duration>300?30:duration>120?10:duration>45?5:S.view==='animation'?(duration>10?1:.5):2;
    ruler.replaceChildren();
    for(let time=0;time<=(S.view==='animation'?duration:Math.max(step,duration+step))+.000001;time+=step){
      const marker=document.createElement('span');
      marker.className='ruler-mark';
      marker.style.left=(time*S.zoom)+'px';
      marker.textContent=formatTime(time);
      ruler.append(marker);
    }
    if(S.view!=='animation')for(const track of tracks()){
      const row=document.createElement('div');
      row.className='track-row'+(track.locked?' is-locked':'')+(track.muted?' is-muted':'');
      row.dataset.trackId=track.id;
      const label=document.createElement('div');
      label.className='track-label';
      const name=document.createElement('span');
      name.className='track-name';
      name.textContent=track.name;
      const button=(text,title,active,action)=>{
        const item=document.createElement('button');
        item.type='button';item.innerHTML=icon(text);item.title=title;item.setAttribute('aria-label',title);item.setAttribute('aria-pressed',String(!!active));item.classList.toggle('active',!!active);
        item.onclick=action;return item;
      };
      const actions=document.createElement('div');actions.className='track-actions';
      actions.append(
        button(track.muted?'mute':'volume','Mute track',track.muted,()=>{remember();track.muted=!track.muted;renderTracks();renderAt(S.playhead);scheduleSave()}),
        button(track.locked?'lock':'unlock',track.locked?'Unlock track':'Lock track',track.locked,()=>{remember();track.locked=!track.locked;renderTracks();scheduleSave()}),
        button('up','Move track up',false,()=>moveTrack(track.id,-1)),
        button('down','Move track down',false,()=>moveTrack(track.id,1)),
        button('close','Delete track',false,()=>deleteTrack(track.id)));
      label.append(name,actions);
      const lane=document.createElement('div');
      lane.className='track';lane.dataset.trackId=track.id;lane.style.width=width+'px';lane.style.backgroundSize=S.zoom+'px 100%';
      attachDrop(lane,track);
      for(const clip of track.clips){
        const element=document.createElement('div');
        const isSelected=S.selected?.trackId===track.id&&S.selected?.id===clip.id;
        element.className='clip'+(clip.type==='audio'?' audio':'')+(clip.freeze?' freeze':'')+(isSelected?' selected':'');
        element.dataset.clipId=clip.id;
        element.setAttribute('aria-selected',String(isSelected));
        element.style.left=(clip.timelineStart*S.zoom)+'px';
        element.style.width=Math.max(14,(clip.sourceOut-clip.sourceIn)*S.zoom)+'px';
        const title=document.createElement('span');
        title.className='clip-name';title.textContent=mediaName(clip);
        const left=document.createElement('span'),right=document.createElement('span');
        left.className='clip-handle left';right.className='clip-handle right';
        left.dataset.edge='left';right.dataset.edge='right';
        element.append(title,left,right);
        if(clip.freeze){const badge=document.createElement('span');badge.className='clip-freeze-badge';badge.textContent='FREEZE';element.append(badge)}
        decorateClip(element,clip);
        element.addEventListener('pointerdown',event=>{
          if(event.button!==0)return;
          selectClip(track,clip);
          if(event.target.dataset.edge)return;
          startMove(event,clip,track,element);
        });
        left.addEventListener('pointerdown',event=>{event.stopPropagation();startTrim(event,clip,track,'left')});
        right.addEventListener('pointerdown',event=>{event.stopPropagation();startTrim(event,clip,track,'right')});
        element.addEventListener('click',event=>{
          if(timelineDrag||event.target.dataset.edge)return;
          selectClip(track,clip);
        });
        element.addEventListener('dblclick',()=>{S.playhead=clip.timelineStart;updatePlayhead();renderAt(S.playhead)});
        lane.append(element);
      }
      row.append(label,lane);
      host.append(row);
    }
    renderKeyframeLanes();renderAnimationClipList();
    updateHistoryButtons();
    $('#split-btn').disabled=!findClipAtPlayhead();
    $('#freeze-btn').disabled=S.playing||freezing||!findFreezeTarget();
    $('#export-btn').disabled=!tracks().some(track=>track.clips.length);
    timelinePanel.scrollLeft=scrollLeft;
    timelinePanel.scrollTop=scrollTop;
    requestAnimationFrame(()=>{
      timelinePanel.scrollLeft=scrollLeft;
      timelinePanel.scrollTop=scrollTop;
    });
    syncPreviewSelection();
    updatePlayhead();
  }
  function renderKeyframeLanes(){
    const left=timelinePanel.scrollLeft,top=timelinePanel.scrollTop;
    document.querySelectorAll('.keyframe-track').forEach(row=>row.remove());
    if(S.view!=='animation')return;
    const host=$('#track-list');host.replaceChildren();
    const selected=selectedClip();
    if(!selected||!isVisualClip(selected.clip)){const empty=document.createElement('p');empty.className='empty animation-timeline-empty';empty.textContent='Select a clip on the left to edit its animation.';host.append(empty);return}
    const {track,clip}=selected;
    let anchor=null;
    const width=$('#timeline-ruler').style.width;
    for(const group of Object.keys(api.keyframeGroups)){
      const row=document.createElement('div');row.className='keyframe-track'+(track.locked?' is-locked':'');row.dataset.keyframeGroup=group;
      const label=document.createElement('div');label.className='track-label keyframe-label';
      const name=document.createElement('button');name.type='button';name.className='keyframe-group-select';name.textContent=keyframeNames[group];name.setAttribute('aria-pressed',String(S.keyframeGroup===group));
      name.onclick=()=>{S.keyframeGroup=group;S.keyframeSelection=null;renderKeyframeLanes();syncKeyframeControls()};
      const add=document.createElement('button');add.type='button';add.className='keyframe-group-toggle';add.innerHTML=icon('diamond');add.title='Add / remove '+keyframeNames[group]+' keyframe';add.setAttribute('aria-label',add.title);add.dataset.keyframeToggle=group;
      add.onclick=()=>toggleKeyframe(clip,group);label.append(name,add);
      const lane=document.createElement('div');lane.className='keyframe-lane';lane.style.width=width;lane.style.backgroundSize=S.zoom+'px 100%';
      const range=document.createElement('div');range.className='keyframe-clip-range';range.style.left='0px';range.style.width=(clip.sourceOut-clip.sourceIn)*S.zoom+'px';lane.append(range);
      for(const frame of clip.keyframes||[]){
        if(!hasGroup(frame,group))continue;
        const marker=document.createElement('button');marker.type='button';marker.className='keyframe-marker';marker.dataset.keyframeTime=String(frame.time);marker.dataset.keyframeGroup=group;
        const pick=S.keyframeSelection;marker.classList.toggle('is-selected',pick?.clipId===clip.id&&pick.group===group&&Math.abs(pick.time-frame.time)<.5/60);
        marker.style.left=frame.time*S.zoom+'px';marker.title=keyframeNames[group]+' · '+formatTime(frame.time);marker.setAttribute('aria-label',marker.title);
        marker.addEventListener('pointerdown',event=>event.stopPropagation());marker.addEventListener('click',event=>{event.stopPropagation();jumpToKeyframe(clip,frame,group)});lane.append(marker);
      }
      lane.addEventListener('pointerdown',event=>{if(event.target.closest('.keyframe-marker'))return;S.keyframeGroup=group;S.keyframeSelection=null;beginScrub(event)});
      row.append(label,lane);if(anchor)anchor.after(row);else host.append(row);anchor=row;
    }
    timelinePanel.scrollLeft=left;timelinePanel.scrollTop=top;
  }
  function selectClip(track,clip){
    const changed=S.selected?.id!==clip.id;
    if(changed)S.keyframeGroup='position';
    S.keyframeSelection=null;
    S.selected={trackId:track.id,id:clip.id};
    if(S.view==='animation'){
      ensureAnimationSelection();
      if(changed){S.zoom=animationMinimumZoom();$('#zoom-label').textContent=Math.round(S.zoom)+' px/s'}
      renderTracks({left:changed?0:timelinePanel.scrollLeft,top:changed?0:timelinePanel.scrollTop});renderInspector();renderAnimationClipList();renderAt(S.playhead);scheduleDragFrames(S.playhead);return;
    }
    document.querySelectorAll('.clip.selected').forEach(element=>{element.classList.remove('selected');element.setAttribute('aria-selected','false')});
    const element=[...document.querySelectorAll('[data-clip-id]')].find(item=>item.dataset.clipId===clip.id&&item.closest('[data-track-id]')?.dataset.trackId===track.id);
    if(element){element.classList.add('selected');element.setAttribute('aria-selected','true')}
    renderKeyframeLanes();renderInspector();
    syncPreviewSelection();
    scheduleDragFrames(S.playhead);
  }
  function updatePlayhead(){
    const marker=$('#timeline-playhead');
    const local=S.playhead-timelineScope().start;
    marker.style.left=(145+local*S.zoom)+'px';
    marker.hidden=local*S.zoom<timelinePanel.scrollLeft;
    syncPreviewSelection();
    updateTimecode();
    $('#split-btn').disabled=!findClipAtPlayhead();
    $('#freeze-btn').disabled=S.playing||freezing||!findFreezeTarget();
    syncAnimatedInspector();
  }
  function syncKeyframeControls(){
    const selected=selectedClip(),clip=selected?.clip;
    const active=isVisualClip(clip)&&S.playhead>=clip.timelineStart&&S.playhead<end(clip);
    const disabled=!active||Boolean(selected?.track.locked)||S.playing;
    document.querySelectorAll('[data-keyframe-toggle]').forEach(toggle=>{
      const group=toggle.dataset.keyframeToggle,current=Boolean(keyframeAtPlayhead(clip,S.playhead,group));
      toggle.disabled=disabled;toggle.setAttribute('aria-pressed',String(current));
      toggle.title=(current?'Remove ':'Add ')+keyframeNames[group]+' keyframe at the playhead';
      toggle.setAttribute('aria-label',toggle.title);
    });
  }
  function syncAnimatedInspector(){
    syncKeyframeControls();
    const selected=selectedClip();if(!selected||!isVisualClip(selected.clip))return;
    const {clip}=selected,media=clip.type==='text'?null:mediaById(clip.sourceId),values=api.rect(clip,media,S.project.timeline,S.playhead);
    for(const property of ['x','y','scale','rotation','blur','opacity','brightness','contrast','saturation']){
      const input=$('[data-field="'+property+'"]');if(input&&document.activeElement!==input)input.value=String(['scale','opacity','brightness','contrast','saturation'].includes(property)?Math.round((values[property]??(property==='brightness'?0:1))*100):values[property]??0);
    }
  }
  function findClipAtPlayhead(){
    return tracks().some(track=>track.clips.some(clip=>S.playhead>clip.timelineStart+.001&&S.playhead<end(clip)-.001));
  }
  function scrubFrom(clientX,element){
    if(S.playing)pause(false);
    const rect=element.getBoundingClientRect();
    const fps=Number(S.project.timeline.fps)||60;
    const scope=timelineScope();
    const time=snapPlayhead(Math.max(scope.start,Math.min(scope.end,scope.start+(clientX-rect.left)/S.zoom)));
    S.playhead=Math.max(scope.start,Math.min(scope.end,Math.round(time*fps)/fps));
    updatePlayhead();
    renderAt(S.playhead);
    scheduleSave();
  }
  function beginScrub(event){
    if(event.button!==0)return;
    event.preventDefault();
    const move=pointer=>scrubFrom(pointer.clientX,$('#timeline-ruler'));
    timelineScrubbing=true;
    const up=pointer=>{
      if(pointer.type!=='pointercancel')move(pointer);
      timelineScrubbing=false;
      document.removeEventListener('pointermove',move);document.removeEventListener('pointerup',up);document.removeEventListener('pointercancel',up);
      renderAt(S.playhead);
    };
    event.currentTarget.setPointerCapture?.(event.pointerId);
    move(event);document.addEventListener('pointermove',move);document.addEventListener('pointerup',up);document.addEventListener('pointercancel',up);
  }
  $('#timeline-ruler').addEventListener('pointerdown',beginScrub);
  $('#timeline-playhead .playhead-grip').addEventListener('pointerdown',beginScrub);
  timelinePanel.addEventListener('scroll',updatePlayhead,{passive:true});
  function zoomTimeline(value,clientX){
    const minimum=S.view==='animation'?animationMinimumZoom():24;
    const next=Math.max(minimum,Math.min(Math.max(240,minimum),value));if(Math.abs(next-S.zoom)<.000001)return;
    const rect=timelinePanel.getBoundingClientRect(),x=Math.max(145,clientX-rect.left),time=Math.max(0,(timelinePanel.scrollLeft+x-145)/S.zoom);
    const top=timelinePanel.scrollTop;
    S.zoom=Math.max(minimum,Math.round(next*100)/100);$('#zoom-label').textContent=Math.round(S.zoom)+' px/s';
    renderTracks({left:Math.max(0,145+time*S.zoom-x),top});scheduleSave();
  }
  timelinePanel.addEventListener('wheel',event=>{
    event.preventDefault();event.stopPropagation();const unit=event.deltaMode===1?16:event.deltaMode===2?timelinePanel.clientHeight:1,delta=(event.deltaY||event.deltaX)*unit;
    if(event.ctrlKey)zoomTimeline(S.zoom*Math.exp(-delta*.002),event.clientX);
    else if(event.shiftKey)timelinePanel.scrollTop+=delta;
    else timelinePanel.scrollLeft+=delta;
  },{passive:false});
  function startMove(event,clip,source,element){
    if(source.locked)return;
    event.preventDefault();
    const x=event.clientX,old=clip.timelineStart;
    let target=source,moved=false,remembered=false,hoveredLane=null;
    timelineDrag=false;
    const move=pointer=>{
      if(Math.abs(pointer.clientX-x)<3&&!moved)return;
      if(!remembered){remember();remembered=true}
      moved=true;timelineDrag=true;freezeTimelinePreview();
      const under=document.elementFromPoint(pointer.clientX,pointer.clientY)?.closest('.track');
      const candidate=under&&tracks().find(track=>track.id===under.dataset.trackId);
      if(candidate&&!candidate.locked&&candidate!==target){
        target.clips=target.clips.filter(item=>item!==clip);
        candidate.clips.push(clip);
        target=candidate;
        S.selected={trackId:target.id,id:clip.id};
        const lane=document.querySelector('.track[data-track-id="'+CSS.escape(target.id)+'"]');
        if(lane)lane.append(element);
      }
      if(hoveredLane&&hoveredLane!==under)hoveredLane.classList.remove('drag-over');
      hoveredLane=candidate&&!candidate.locked?under:null;
      if(hoveredLane)hoveredLane.classList.add('drag-over');
      const duration=clip.sourceOut-clip.sourceIn;
      let start=snapClipStart(target,Math.max(0,old+(pointer.clientX-x)/S.zoom),duration,clip);
      if(!canPlace(target,start,duration,clip))start=findFree(target,start,duration,clip);
      clip.timelineStart=start;
      element.style.left=(clip.timelineStart*S.zoom)+'px';
    };
    const up=pointer=>{
      if(pointer)move(pointer);
      document.removeEventListener('pointermove',move);document.removeEventListener('pointerup',up);document.removeEventListener('pointercancel',up);
      if(hoveredLane)hoveredLane.classList.remove('drag-over');
      if(moved){
        clip.timelineStart=findFree(target,clip.timelineStart,clip.sourceOut-clip.sourceIn,clip);
        S.selected={trackId:target.id,id:clip.id};
        renderTracks();renderInspector();timelinePreviewFrozen=false;renderAt(S.playhead);scheduleSave();
      }
      setTimeout(()=>{timelineDrag=false},0);
    };
    document.addEventListener('pointermove',move);
    document.addEventListener('pointerup',up);
    document.addEventListener('pointercancel',up);
  }
  function startTrim(event,clip,track,side){
    if(track.locked)return;
    event.preventDefault();
    const x=event.clientX,old={in:clip.sourceIn,out:clip.sourceOut,start:clip.timelineStart,keyframes:api.clone(clip.keyframes||[])};
    let changed=false;
    const media=clip.type==='text'?null:mediaById(clip.sourceId);
    const move=pointer=>{
      const delta=(pointer.clientX-x)/S.zoom;
      if(!changed){remember();changed=true;timelineDrag=true;freezeTimelinePreview()}
      if(side==='left'){
        const lower=Math.max(0,old.in+delta);
        const next=Math.min(old.out-.1,lower);
        clip.sourceIn=next;
        clip.timelineStart=Math.max(0,old.start+next-old.in);
        if(old.keyframes.length&&isVisualClip(clip)){
          const original={...clip,timelineStart:old.start,keyframes:old.keyframes},state=api.rect(original,media,S.project.timeline,clip.timelineStart),shift=clip.timelineStart-old.start,duration=clip.sourceOut-clip.sourceIn;
          Object.assign(clip,{x:state.x,y:state.y,rotation:state.rotation||0,blur:state.blur||0});
          clip.keyframes=[{time:0,...api.animatedValues(original,state)},...old.keyframes.filter(frame=>frame.time>shift+.0001).map(frame=>({...frame,time:frame.time-shift})).filter(frame=>frame.time<=duration+.0001)];
        }
      }else{
        const maximum=media?.duration??Infinity;
        clip.sourceOut=Math.max(old.in+.1,Math.min(maximum,old.out+delta));
        if(old.keyframes.length){
          const duration=clip.sourceOut-clip.sourceIn,original={...clip,keyframes:old.keyframes},state=api.rect(original,media,S.project.timeline,clip.timelineStart+duration);
          clip.keyframes=[...old.keyframes.filter(frame=>frame.time<duration-.0001),{time:duration,...api.animatedValues(original,state)}];
        }
      }
      const element=document.querySelector('[data-clip-id="'+CSS.escape(clip.id)+'"]');
      if(element){element.style.left=(clip.timelineStart*S.zoom)+'px';element.style.width=Math.max(14,(clip.sourceOut-clip.sourceIn)*S.zoom)+'px'}
    };
    const up=()=>{
      document.removeEventListener('pointermove',move);document.removeEventListener('pointerup',up);
      if(changed){updateDuration();renderTracks();timelinePreviewFrozen=false;renderAt(S.playhead);scheduleSave();setTimeout(()=>{timelineDrag=false},0)}
    };
    document.addEventListener('pointermove',move);
    document.addEventListener('pointerup',up);
  }
  function splitClipAt(found){
    const clip=found.clip,source=clip.sourceIn+S.playhead-clip.timelineStart,splitLocal=S.playhead-clip.timelineStart,oldOut=clip.sourceOut;
    const media=clip.type==='text'?null:mediaById(clip.sourceId),state=isVisualClip(clip)?api.rect(clip,media,S.project.timeline,S.playhead):null,oldFrames=api.clone(clip.keyframes||[]);
    const copy={...clip,id:uid(),sourceIn:source,sourceOut:oldOut,timelineStart:S.playhead};
    if(state){
      Object.assign(copy,{x:state.x,y:state.y,rotation:state.rotation||0,blur:state.blur||0});
      copy.keyframes=oldFrames.length?[{time:0,...api.animatedValues(clip,state)},...oldFrames.filter(frame=>frame.time>splitLocal+.0001).map(frame=>({...frame,time:frame.time-splitLocal}))]:[];
      clip.keyframes=oldFrames.length?[...oldFrames.filter(frame=>frame.time<splitLocal-.0001),{time:splitLocal,...api.animatedValues({keyframes:oldFrames},state)}]:[];
    }
    clip.sourceOut=source;
    found.track.clips.push(copy);
    return {copy,state};
  }
  function split(){
    const found=tracks().flatMap(track=>track.clips.map(clip=>({track,clip}))).find(item=>S.playhead>item.clip.timelineStart+.001&&S.playhead<end(item.clip)-.001);
    if(!found||found.track.locked)return;
    remember();
    const {copy}=splitClipAt(found);
    S.selected={trackId:found.track.id,id:copy.id};
    updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
  }
  $('#split-btn').onclick=split;
  function findFreezeTarget(){
    return tracks().flatMap(track=>track.clips.map(clip=>({track,clip}))).find(({track,clip})=>
      !track.locked&&clip.type!=='text'&&clip.type!=='audio'&&S.playhead>clip.timelineStart+.001&&S.playhead<end(clip)-.001)||null;
  }
  const FREEZE_DEFAULT_SECONDS=3;
  let freezing=false;
  async function freezeFrame(){
    const found=findFreezeTarget();
    if(freezing||S.playing||!found)return;
    const projectId=S.projectId,track=found.track,clip=found.clip;
    const sourceTime=Math.max(0,clip.sourceIn+S.playhead-clip.timelineStart);
    const button=$('#freeze-btn');
    freezing=true;if(button)button.disabled=true;
    $('#export-status').textContent='Creating freeze frame…';
    try{
      const media=await request(projectUrl('/freeze-frame'),{
        method:'POST',headers:{'Content-Type':'application/json'},
        body:JSON.stringify({mediaId:clip.sourceId,sourceTime,duration:FREEZE_DEFAULT_SECONDS})
      });
      if(S.projectId!==projectId)return;
      S.media.push(media);renderMedia();
      remember();
      const {copy,state}=splitClipAt(found);
      const scale=state?.scale??1;
      const freeze={
        id:uid(),sourceId:media.id,type:'image',sourceIn:0,sourceOut:Math.max(.1,FREEZE_DEFAULT_SECONDS),
        timelineStart:S.playhead,
        x:state?.x??0,y:state?.y??0,
        width:Math.max(1,(state?.width??S.project.timeline.outputWidth)/scale),
        height:Math.max(1,(state?.height??S.project.timeline.outputHeight)/scale),
        scale,rotation:state?.rotation??0,blur:state?.blur??0,
        opacity:state?.opacity??1,brightness:state?.brightness??0,contrast:state?.contrast??1,saturation:state?.saturation??1,
        volume:1,keyframes:[],freeze:true
      };
      copy.timelineStart=S.playhead+FREEZE_DEFAULT_SECONDS;
      for(const other of track.clips){
        if(other===clip||other===copy||other===freeze)continue;
        if(other.timelineStart>=S.playhead-.0001)other.timelineStart+=FREEZE_DEFAULT_SECONDS;
      }
      track.clips.push(freeze);
      S.selected={trackId:track.id,id:freeze.id};
      updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
      $('#export-status').textContent='Freeze frame added · '+FREEZE_DEFAULT_SECONDS+'s';
    }catch(error){
      $('#export-status').textContent=error.message;
    }finally{
      freezing=false;
      if(button&&S.projectId===projectId)button.disabled=!findFreezeTarget();
    }
  }
  $('#freeze-btn')?.addEventListener('click',freezeFrame);
  function duplicateSelected(){
    const selected=selectedClip();
    if(!selected||selected.track.locked)return;
    remember();
    const clip={...api.clone(selected.clip),id:uid()};
    clip.timelineStart=findFree(selected.track,end(selected.clip)+.1,clip.sourceOut-clip.sourceIn);
    selected.track.clips.push(clip);
    S.selected={trackId:selected.track.id,id:clip.id};
    updateDuration();renderTracks();renderInspector();scheduleSave();
  }
  function copySelected(){
    const selected=selectedClip();
    if(!selected)return;
    S.clipboard={kind:'clip',projectId:S.projectId,sourceTrackId:selected.track.id,clip:api.clone(selected.clip)};
    $('#export-status').textContent='Clip copied';
  }
  function pasteAtPlayhead(){
    const copied=S.clipboard;
    if(!copied?.clip||copied.kind==='keyframe'||copied.projectId!==S.projectId)return;
    const selected=selectedClip();
    const source=selected?.track||tracks().find(track=>track.id===copied.sourceTrackId)||firstTrack();
    if(!source)return;
    const clip={...api.clone(copied.clip),id:uid()};
    const duration=clip.sourceOut-clip.sourceIn;
    const candidates=[source,tracks().find(track=>track.id===copied.sourceTrackId),...tracks()].filter((track,index,list)=>track&&!track.locked&&list.indexOf(track)===index);
    let target=null,start=0;
    for(const track of candidates){
      const snapped=snapClipStart(track,S.playhead,duration,null);
      if(canPlace(track,snapped,duration,null)){target=track;start=snapped;break}
    }
    remember();
    if(!target){
      // Tracks support layered clips directly; do not create a special Overlay track.
      target=source;
      start=Math.max(0,S.playhead);
    }
    clip.timelineStart=start;
    target.clips.push(clip);
    S.selected={trackId:target.id,id:clip.id};
    updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
    $('#export-status').textContent='Clip pasted at playhead';
  }
  function removeSelected(){
    const selected=selectedClip();
    if(!selected||selected.track.locked)return;
    remember();
    selected.track.clips=selected.track.clips.filter(clip=>clip.id!==selected.clip.id);
    S.selected=null;S.keyframeSelection=null;
    updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
  }
  $('#delete-clip-btn').onclick=removeSelected;
  const duplicateButton=document.createElement('button');
  duplicateButton.className='tool-btn';duplicateButton.type='button';duplicateButton.textContent='Duplicate clip';
  duplicateButton.onclick=duplicateSelected;

  function numberField(label,key,value,step){
    return '<label class="field">'+label+'<span class="number-control"><input type="text" inputmode="decimal" data-field="'+key+'" value="'+escapeHtml(value)+'" autocomplete="off"><button type="button" data-step="'+key+'" data-dir="-1">'+icon('minus')+'</button><button type="button" data-step="'+key+'" data-dir="1">'+icon('plus')+'</button></span><span class="field-error" data-error="'+key+'"></span></label>';
  }
  function renderInspector(){
    const host=$('#inspector-body');
    host.replaceChildren();
    const selected=selectedClip();
    syncAnimationButton();
    $('#delete-clip-btn').hidden=!selected||S.view==='animation';
    syncKeyframeControls();
    if(!selected){host.innerHTML='<div class="empty">Select a clip<br>to adjust its properties.</div>';return}
    const track=selected.track,clip=selected.clip;
    const media=clip.type==='text'?null:mediaById(clip.sourceId);
    const rect=api.rect(clip,media,S.project.timeline,S.playhead);
    let markup;
    if(S.view==='animation'){
      markup='<h3>'+escapeHtml(mediaName(clip))+'</h3><p class="animation-inspector-note">Add a keyframe in a property row, then move the playhead and adjust that value.</p>';
      markup+='<div class="property-block"><span class="property-title">POSITION</span>'+numberField('X · px','x',rect.x,'1')+numberField('Y · px','y',rect.y,'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">SIZE</span>'+numberField('Scale · %','scale',Math.round((rect.scale??1)*10000)/100,'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">ROTATION</span>'+numberField('Angle · °','rotation',rect.rotation||0,'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">BLUR</span>'+numberField('Amount · px','blur',rect.blur||0,'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">OPACITY</span>'+numberField('Opacity · %','opacity',Math.round((rect.opacity??1)*100),'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">COLOR</span>'+numberField('Brightness · %','brightness',Math.round((rect.brightness??0)*100),'1')+numberField('Contrast · %','contrast',Math.round((rect.contrast??1)*100),'1')+numberField('Saturation · %','saturation',Math.round((rect.saturation??1)*100),'1')+'</div>';
      if(clip.type==='text')markup+='<div class="property-block"><span class="property-title">TEXT COLOR</span><label class="field">Text color<input type="text" id="text-color" data-field="color" value="'+escapeHtml(clip.color||'#ffffff')+'" autocomplete="off"><span class="field-error" data-error="color"></span></label><div id="text-color-wheel"></div></div>';
    }else{
    markup='<h3>'+escapeHtml(mediaName(clip))+'</h3><div id="duplicate-slot"></div><div class="muted">'+escapeHtml(track.name)+' · '+clip.type.toUpperCase()+'</div>';
    markup+='<div class="property-block"><span class="property-title">TIMING · SECONDS</span>';
    markup+=numberField('Timeline start','timelineStart',clip.timelineStart,'0.1');
    if(clip.freeze)markup+=numberField('Freeze duration','freezeDuration',Math.round((clip.sourceOut-clip.sourceIn)*100)/100,'0.1');
    else markup+='<div class="field-grid">'+numberField('Source in','sourceIn',clip.sourceIn,'0.1')+numberField('Source out','sourceOut',clip.sourceOut,'0.1')+'</div>';
    markup+='</div>';
    if(clip.type==='text'){
      markup+='<div class="property-block"><span class="property-title">TEXT OVERLAY</span><label class="field">Text<input type="text" id="text-content" value="'+escapeHtml(clip.text)+'" autocomplete="off"></label>';
      markup+=numberField('Font size','fontSize',clip.fontSize,'1');
      markup+='<label class="field">Text color<input type="text" id="text-color" data-field="color" value="'+escapeHtml(clip.color||'#ffffff')+'" autocomplete="off"><span class="field-error" data-error="color"></span></label><div id="text-color-wheel"></div>'+numberField('Opacity · %','opacity',Math.round((clip.opacity??1)*100),'1')+numberField('Brightness · %','brightness',Math.round((rect.brightness??0)*100),'1')+numberField('Contrast · %','contrast',Math.round((rect.contrast??1)*100),'1')+numberField('Saturation · %','saturation',Math.round((rect.saturation??1)*100),'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">TRANSFORM</span><div class="field-grid">'+numberField('X · px','x',rect.x,'1')+numberField('Y · px','y',rect.y,'1')+numberField('Rotation · °','rotation',rect.rotation||0,'1')+numberField('Blur · px','blur',rect.blur||0,'1')+'</div></div>';
    }else if(clip.type!=='audio'){
      markup+='<div class="property-block"><span class="property-title">TRANSFORM · PIXELS</span><div class="field-grid">'+numberField('X','x',rect.x,'1')+numberField('Y','y',rect.y,'1')+numberField('Width','width',rect.width,'1')+numberField('Height','height',rect.height,'1')+numberField('Rotation · °','rotation',rect.rotation||0,'1')+numberField('Blur · px','blur',rect.blur||0,'1')+'</div>'+numberField('Opacity · %','opacity',Math.round((rect.opacity??1)*100),'1')+'</div>';
      markup+='<div class="property-block"><span class="property-title">COLOR ADJUSTMENT</span>'+numberField('Brightness · %','brightness',Math.round((rect.brightness??0)*100),'1')+numberField('Contrast · %','contrast',Math.round((rect.contrast??1)*100),'1')+numberField('Saturation · %','saturation',Math.round((rect.saturation??1)*100),'1')+'</div>';
    }
    if(media?.hasAudio||clip.type==='audio')markup+='<div class="property-block"><span class="property-title">AUDIO · %</span>'+numberField('Volume','volume',Math.round((clip.volume??1)*100),'1')+'</div>';
    }
    host.innerHTML=markup;
    $('#duplicate-slot')?.append(duplicateButton);
    host.querySelectorAll('[data-step]').forEach(button=>button.onclick=()=>{
      const input=host.querySelector('[data-field="'+button.dataset.step+'"]');
      if(!input)return;
      input.value=String((Number(input.value)||0)+Number(button.dataset.dir)*Number(input.dataset.step||1));
      commitField(input);
    });
    host.querySelectorAll('[data-field]').forEach(input=>{
      const step=['timelineStart','sourceIn','sourceOut','freezeDuration'].includes(input.dataset.field)?'.1':'1';
      input.dataset.step=step;
      input.addEventListener('keydown',event=>{if(event.key==='Enter'){event.preventDefault();input.blur()}});
      input.addEventListener('change',()=>commitField(input));
    });

    if(clip.type==='text'&&$('#text-color-wheel'))window.TMVColorWheel.mount($('#text-color-wheel'),clip.color||'#ffffff',{
      start:()=>remember(),change:color=>{clip.color=color;$('#text-color').value=color;renderAt(S.playhead)},end:()=>{renderAt(S.playhead);scheduleSave()}
    });
    $('#text-color-wheel')?.querySelectorAll('button').forEach((button,index)=>button.innerHTML=icon(index?'plus':'minus'));
    $('#text-content')?.addEventListener('keydown',event=>{if(event.key==='Enter'){event.preventDefault();event.target.blur()}});
    $('#text-content')?.addEventListener('change',event=>{
      remember();clip.text=event.target.value||' ';renderTracks();renderAt(S.playhead);scheduleSave();
    });
  }
  function commitField(input){
    const selected=selectedClip();
    if(!selected)return;
    const clip=selected.clip,track=selected.track,property=input.dataset.field;
    const error=$('[data-error="'+property+'"]');
    if(property==='freezeDuration'){
      const value=Number(input.value),media=mediaById(clip.sourceId),max=Math.max(.1,Number(media?.duration)||60);
      if(!Number.isFinite(value)||value<.1||value>max){
        if(error)error.textContent='Freeze duration must be between 0.1 and '+Math.round(max)+' seconds.';
        input.setAttribute('aria-invalid','true');return;
      }
      if(error)error.textContent='';
      input.removeAttribute('aria-invalid');
      const current=clip.sourceOut-clip.sourceIn;
      if(Math.abs(current-value)<.0001)return;
      remember();
      const boundary=end(clip),delta=value-current;
      clip.sourceOut=clip.sourceIn+value;
      for(const other of track.clips)if(other!==clip&&other.timelineStart>=boundary-.0001)other.timelineStart=Math.max(0,other.timelineStart+delta);
      S.selected={trackId:track.id,id:clip.id};
      updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
      return;
    }
    if(property==='color'){
      const value=input.value.trim();
      if(!/^#[0-9a-fA-F]{6}$/.test(value)){if(error)error.textContent='Use a six-digit hex color.';input.setAttribute('aria-invalid','true');return}
      if(clip.color===value)return;
      remember();clip.color=value;
    }else{
      const value=Number(input.value);
      if(!Number.isFinite(value)){if(error)error.textContent='Enter a valid number.';input.setAttribute('aria-invalid','true');return}
      let min=-Infinity,max=Infinity;
      if(['timelineStart','sourceIn'].includes(property))min=0;
      if(['x','y'].includes(property)){min=-16384;max=16384}
      if(property==='sourceOut')min=clip.sourceIn+.1;
      if(property==='sourceOut'&&clip.type!=='text')max=mediaById(clip.sourceId)?.duration||clip.sourceOut;
      if(property==='fontSize'){min=8;max=512}
      if(['width','height'].includes(property))min=10;
      if(property==='opacity'||property==='volume'||property==='contrast'||property==='saturation'){min=0;max=property==='volume'?150:property==='contrast'?400:property==='saturation'?300:100}
      if(property==='brightness'){min=-100;max=100}
      if(property==='rotation'){min=-36000;max=36000}
      if(property==='blur'){min=0;max=100}
      if(property==='scale'){min=1;max=800}
      const media=clip.type==='text'?null:mediaById(clip.sourceId);
      const rect=api.rect(clip,media,S.project.timeline,S.playhead);
      if(['width','height'].includes(property))max=16384;
      if(property==='scale')max=Math.min(800,16384/Math.max(rect.width,rect.height)*(rect.scale||1)*100);
      if(value<min||value>max){if(error)error.textContent='Value outside the allowed range.';input.setAttribute('aria-invalid','true');return}
      if(error)error.textContent='';
      input.removeAttribute('aria-invalid');
      const normalized=['opacity','volume','scale','brightness','contrast','saturation'].includes(property)?value/100:value;
      const current=['x','y','width','height','scale','rotation','blur','opacity','brightness','contrast','saturation'].includes(property)?rect[property]:clip[property];
      if(current===normalized)return;
      remember();
      const group=groupForProperty(property);
      if(group){S.keyframeGroup=group;S.keyframeSelection=null}
      const frame=group?keyframeForEdit(clip,S.playhead,group):null;
      if(frame)frame[property]=normalized;
      else clip[property]=['width','height'].includes(property)?normalized/(rect.scale||1):normalized;
      if(property==='timelineStart')clip.timelineStart=findFree(track,value,clip.sourceOut-clip.sourceIn,clip);
    }
    S.selected={trackId:track.id,id:clip.id};
    updateDuration();renderTracks();renderInspector();renderAt(S.playhead);scheduleSave();
  }

  async function frameBlob(bytes,token,fromPlayback=false,allowIntermediate=false,frameTime=null,clock=null){
    const bitmap=await createImageBitmap(new Blob([bytes],{type:'image/jpeg'}));
    if(fromPlayback&&clock){
      while(clock.nextAt!==null&&performance.now()<clock.nextAt&&token===S.seekToken&&S.playing)
        await new Promise(resolve=>setTimeout(resolve,Math.min(25,Math.max(1,clock.nextAt-performance.now()))));
    }
    if((token!==S.seekToken&&!allowIntermediate)||(fromPlayback&&!S.playing)){bitmap.close();return}
    // The selection geometry and playhead use the timestamp of this exact image.
    if(fromPlayback&&Number.isFinite(frameTime))S.playhead=Math.min(S.total,frameTime);
    ctx.clearRect(0,0,canvas.width,canvas.height);
    ctx.drawImage(bitmap,0,0,canvas.width,canvas.height);
    if(fromPlayback&&clock)clock.nextAt=performance.now()+1000/clock.fps;
    bitmap.close();
    if(!fromPlayback&&token===S.seekToken&&!allowIntermediate)scrubExactToken=token;
    if(fromPlayback)updatePlayhead();else syncPreviewSelection();
  }
  function freezeTimelinePreview(){
    timelinePreviewFrozen=true;previewPending=null;++S.seekToken;

    if(previewAbort){previewAbort.abort();previewAbort=null}
    if(previewRaf){cancelAnimationFrame(previewRaf);previewRaf=0}
  }
  function queueLayerDragDraw(){
    if(layerDrawRaf||!layerDrag)return;
    layerDrawRaf=requestAnimationFrame(()=>{layerDrawRaf=0;drawLayerDragPreview()});
  }
  function drawLayerDragPreview(){
    const drag=layerDrag;if(!drag)return;
    const rect=drag.currentRect||drag.rect;
    ctx.clearRect(0,0,canvas.width,canvas.height);
    ctx.drawImage(drag.baseBitmap||drag.snapshot,0,0,canvas.width,canvas.height);
    if(!drag.baseBitmap){ctx.fillStyle='#000';ctx.fillRect(drag.rect.x,drag.rect.y,drag.rect.width,drag.rect.height)}
    if(drag.layerBitmap){
            ctx.save();ctx.globalAlpha=Math.max(0,Math.min(1,Number(drag.clip.opacity??1)));
      ctx.translate(rect.x+rect.width/2,rect.y+rect.height/2);ctx.rotate(Number(rect.rotation||0)*Math.PI/180);
      ctx.filter=Number(rect.blur)>0?'blur('+Number(rect.blur)+'px)':'none';
      ctx.drawImage(drag.layerBitmap,-rect.width/2,-rect.height/2,rect.width,rect.height);ctx.restore();
    }else if(drag.clip.type==='text'){
      ctx.save();ctx.translate(rect.x+rect.width/2,rect.y+rect.height/2);ctx.rotate(Number(rect.rotation||0)*Math.PI/180);ctx.beginPath();ctx.rect(-rect.width/2,-rect.height/2,rect.width,rect.height);ctx.clip();
      ctx.globalAlpha=Math.max(0,Math.min(1,Number(drag.clip.opacity??1)));
      const fontSize=Math.max(8,Number(drag.clip.fontSize)||48)*(rect.scale||1);
      ctx.fillStyle=drag.clip.color||'#fff';ctx.font=fontSize+'px Kanit, sans-serif';ctx.textBaseline='top';
      const lineHeight=fontSize*1.2;
      String(drag.clip.text||' ').split('\n').forEach((line,index)=>ctx.fillText(line,-rect.width/2,-rect.height/2+index*lineHeight));
      ctx.restore();
    }else if(!drag.baseBitmap){
      ctx.drawImage(drag.snapshot,drag.rect.x,drag.rect.y,drag.rect.width,drag.rect.height,rect.x,rect.y,rect.width,rect.height);
    }
    if(drag.frontBitmap)ctx.drawImage(drag.frontBitmap,0,0,canvas.width,canvas.height);
  }
  function clearScrubLayers(){
    ++scrubLayerEpoch;scrubExactToken=-1;
    if(scrubDrawRaf){cancelAnimationFrame(scrubDrawRaf);scrubDrawRaf=0}
    for(const controller of scrubLayerControllers)controller.abort();
    scrubLayerPending.clear();
    for(const entry of scrubLayerFrames.values())entry.bitmap.close();
    scrubLayerFrames.clear();scrubLayerBytes=0;
  }
  function queueScrubPaint(){
    if(!timelineScrubbing||scrubDrawRaf)return;
    scrubDrawRaf=requestAnimationFrame(()=>{scrubDrawRaf=0;if(timelineScrubbing&&!S.playing)renderScrubPose(S.playhead,true)});
  }
  function requestScrubLayer(clip,media,time,rect){
    const frame=clip.type==='image'?0:Math.round((clip.sourceIn+time-clip.timelineStart)*60);
    const key=JSON.stringify([S.projectId,clip.sourceId,frame,Math.round(rect.width),Math.round(rect.height)]);
    const cached=scrubLayerFrames.get(clip.id);
    if(cached){scrubLayerFrames.delete(clip.id);scrubLayerFrames.set(clip.id,cached)}
    if(cached?.key===key){scrubLayerPending.delete(clip.id);return cached}
    if(scrubLayerBusy.get(clip.id)?.key!==key){
      scrubLayerPending.set(clip.id,{key,clipId:clip.id,sourceId:clip.sourceId,projectId:S.projectId,time,epoch:scrubLayerEpoch});
    }else scrubLayerPending.delete(clip.id);
    pumpScrubLayers();
    return cached?.projectId===S.projectId&&cached.sourceId===media.id?cached:null;
  }
  function pumpScrubLayers(){
    for(const [clipId,job] of scrubLayerPending){
      if(scrubLayerRunning>=2)break;
      if(scrubLayerBusy.has(clipId))continue;
      scrubLayerPending.delete(clipId);
      if(job.epoch!==scrubLayerEpoch||job.projectId!==S.projectId)continue;
      scrubLayerBusy.set(clipId,job);++scrubLayerRunning;
      const controller=new AbortController();scrubLayerControllers.add(controller);
      const document=api.clone(S.project);
      fetch('/api/projects/'+encodeURIComponent(job.projectId)+'/preview/drag-layer',{
        method:'POST',signal:controller.signal,headers:{'Content-Type':'application/json'},
        body:JSON.stringify({time:job.time,clipId,document})
      }).then(async response=>{
        if(!response.ok)throw new Error('Source frame unavailable.');
        const bitmap=await createImageBitmap(await response.blob());
        if(controller.signal.aborted||job.epoch!==scrubLayerEpoch||job.projectId!==S.projectId){bitmap.close();return}
        const size=bitmap.width*bitmap.height*4;
        if(size>SCRUB_LAYER_MEMORY_LIMIT){bitmap.close();return}
        const old=scrubLayerFrames.get(clipId);
        if(old){old.bitmap.close();scrubLayerBytes-=old.size;scrubLayerFrames.delete(clipId)}
        while(scrubLayerBytes+size>SCRUB_LAYER_MEMORY_LIMIT){
          const first=scrubLayerFrames.keys().next();if(first.done)break;
          const entry=scrubLayerFrames.get(first.value);entry.bitmap.close();scrubLayerBytes-=entry.size;scrubLayerFrames.delete(first.value);
        }
        scrubLayerFrames.set(clipId,{...job,bitmap,size});scrubLayerBytes+=size;
        queueScrubPaint();
      }).catch(()=>{}).finally(()=>{
        scrubLayerControllers.delete(controller);scrubLayerBusy.delete(clipId);--scrubLayerRunning;pumpScrubLayers();
      });
    }
  }
  function renderScrubPose(time,paint){
    if(!S.projectId||S.playing||layerDrag)return;
    const timeline=S.project.timeline,layers=[];
    let ready=true;
    for(const track of timeline.tracks){
      if(track.muted)continue;
      for(const clip of track.clips){
        if(clip.type==='audio'||time<clip.timelineStart||time>=end(clip))continue;
        const media=clip.type==='text'?null:mediaById(clip.sourceId);
        if(clip.type!=='text'&&!media?.hasVideo)continue;
        const rect=api.rect(clip,media,timeline,time);
        const entry=media?requestScrubLayer(clip,media,time,rect):null;
        if(media&&!entry)ready=false;
        layers.push({clip,rect,bitmap:entry?.bitmap});
      }
    }
    if(!paint||!ready||scrubExactToken===S.seekToken)return;
    ctx.save();ctx.fillStyle='#000';ctx.fillRect(0,0,canvas.width,canvas.height);
    for(const {clip,rect,bitmap} of layers){
      ctx.save();ctx.globalAlpha=Math.max(0,Math.min(1,Number(clip.opacity??1)));
      ctx.translate(rect.x+rect.width/2,rect.y+rect.height/2);ctx.rotate(Number(rect.rotation||0)*Math.PI/180);
      ctx.filter=rect.blur>0?'blur('+rect.blur+'px)':'none';
      if(bitmap){
        ctx.drawImage(bitmap,-rect.width/2,-rect.height/2,rect.width,rect.height);
      }else{
        ctx.beginPath();ctx.rect(-rect.width/2,-rect.height/2,rect.width,rect.height);ctx.clip();
        const fontSize=Math.max(8,Number(clip.fontSize)||48)*(rect.scale||1);
        ctx.fillStyle=clip.color||'#fff';ctx.font=fontSize+'px Kanit, sans-serif';ctx.textBaseline='top';
        const lineHeight=fontSize*1.2;
        String(clip.text||' ').split('\n').forEach((line,index)=>ctx.fillText(line,-rect.width/2,-rect.height/2+index*lineHeight));
      }
      ctx.restore();
    }
    ctx.restore();$('#preview-empty').hidden=layers.length>0;syncPreviewSelection();
  }
  function renderAt(time){
    if(S.playing||!S.projectId||timelinePreviewFrozen)return Promise.resolve();
    previewLatestTime=time;
    ++S.seekToken;
    if(previewAbort&&!timelineScrubbing){previewAbort.abort();previewAbort=null}
    if(previewRaf)return previewRun||Promise.resolve();
    const dispatch=timestamp=>{
      if(S.playing||!S.projectId){previewRaf=0;return}
      if(timestamp-previewLastDispatch<1000/60-.25){previewRaf=requestAnimationFrame(dispatch);return}
      previewRaf=0;
      previewLastDispatch=timestamp;
      const time=previewLatestTime,projectId=S.projectId;
      const token=S.seekToken;
      renderScrubPose(time,timelineScrubbing);
      previewPending={time,projectId,token,fps:Number(S.project.timeline.fps)||60};
      if(!previewRun)previewRun=Promise.resolve().then(drainPreview).finally(()=>{previewRun=null;if(previewPending&&!S.playing)renderAt(previewPending.time)});
    };
    previewRaf=requestAnimationFrame(dispatch);
    return previewRun||Promise.resolve();
  }
  async function drainPreview(){
    while(previewPending&&!S.playing){
      const job=previewPending;previewPending=null;
      if(job.projectId!==S.projectId)continue;
      const token=job.token,document=api.clone(S.project);
      previewAbort=new AbortController();
      const frameKey=previewFrameKey(document,job.time,job.projectId),memoryFrame=getPreviewFrame(frameKey);
      const active=document.timeline.tracks.some(track=>!track.muted&&track.clips.some(clip=>job.time>=clip.timelineStart&&job.time<end(clip)));
      $('#preview-empty').hidden=active;syncPreviewSelection();
      if(!active){ctx.fillStyle='#000';ctx.fillRect(0,0,canvas.width,canvas.height);continue}
      if(memoryFrame){
        if(token===S.seekToken&&job.projectId===S.projectId){await frameBlob(memoryFrame,token);if(token===S.seekToken&&!timelineScrubbing)scheduleDragFrames(job.time)}
        continue;
      }

      try{
        const response=await fetch('/api/projects/'+encodeURIComponent(job.projectId)+'/preview/frame',{method:'POST',signal:previewAbort.signal,headers:{'Content-Type':'application/json'},body:JSON.stringify({time:job.time,document})});
        if(!response.ok)throw new Error('FFmpeg preview failed ('+response.status+').');
        const bytes=await response.arrayBuffer();
        if(job.projectId!==S.projectId)continue;
        rememberPreviewFrame(frameKey,bytes);
        if(token!==S.seekToken)continue;
        await frameBlob(bytes,token);
        if(token===S.seekToken&&!timelineScrubbing)scheduleDragFrames(job.time);
      }catch(error){if(error.name!=='AbortError'&&token===S.seekToken)$('#export-status').textContent=error.message;}
    }
  }
  async function consumeJpegs(response,token,playbackStart){
    let frameIndex=0;
    const fps=Number(response.headers.get('X-TMV-Fps'))||Number(S.project.timeline.fps)||60;
    const clock={nextAt:null,fps};
    const reader=response.body.getReader();
    let buffer=new Uint8Array(0);
    const find=(bytes,a,b)=>{
      for(let i=0;i<=bytes.length-2;i++)if(bytes[i]===a&&bytes[i+1]===b)return i;
      return -1;
    };
    while(true){
      const part=await reader.read();
      if(part.done)break;
      const next=new Uint8Array(buffer.length+part.value.length);
      next.set(buffer);next.set(part.value,buffer.length);buffer=next;
      while(true){
        let start=find(buffer,255,216);
        if(start<0){buffer=buffer.length&&buffer[buffer.length-1]===255?buffer.slice(-1):new Uint8Array(0);break}
        const end=find(buffer.subarray(start+2),255,217);
        if(end<0){if(start)buffer=buffer.slice(start);break}
        const finish=start+2+end+2;
        const frame=buffer.slice(start,finish);
        buffer=buffer.slice(finish);
        const frameTime=playbackStart+frameIndex++/fps;
        if(token===S.seekToken&&S.playing){
          const scope=timelineScope();
          if(S.view==='animation'&&frameTime>=scope.end){pause(false);break}
          await frameBlob(frame,token,true,false,frameTime,clock);
        }
      }
    }
  }
  function play(){
    if(S.playing||!S.total)return;
    const scope=timelineScope();
    if(S.playhead>=scope.end||S.playhead<scope.start)S.playhead=scope.start;
    cancelDragFrameLoad();
    previewPending=null;if(previewAbort)previewAbort.abort();
    S.playing=true;
    const fps=Number(S.project.timeline.fps)||60;
    const token=++S.seekToken,start=Math.round(S.playhead*fps)/fps;
    let playbackId=null,playbackError=null;
    playbackAbort=new AbortController();
    $('#play-btn').innerHTML=icon('pause');

    fetch(projectUrl('/preview/stream'),{
      method:'POST',signal:playbackAbort.signal,
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify({start,document:S.project})
    }).then(response=>{
      if(!response.ok)throw new Error('FFmpeg playback failed ('+response.status+').');
      playbackId=response.headers.get('X-TMV-Playback');
      playbackPoll=setInterval(async()=>{
        try{
          const status=await request(projectUrl('/preview/status'));
          if(status.id!==playbackId||token!==S.seekToken)return;
          if(status.error){playbackError=status.error;pause(false);$('#export-status').textContent=status.error;}
        }catch{}
      },500);
      return consumeJpegs(response,token,start);
    }).catch(error=>{if(error.name!=='AbortError'&&token===S.seekToken)playbackError=error.message})
      .finally(async()=>{
        if(token!==S.seekToken)return;
        clearInterval(playbackPoll);
        try{const status=await request(projectUrl('/preview/status'));if(status.id===playbackId&&status.error)playbackError=status.error}catch{}
        if(S.playing&&token===S.seekToken)pause(false);
        if(playbackError&&token===S.seekToken)$('#export-status').textContent=playbackError;
      });
    syncKeyframeControls();
  }
  function pause(refresh=true){
    if(!S.playing)return;
    S.playing=false;
    clearInterval(playbackPoll);
    if(playbackAbort)playbackAbort.abort();
    playbackAbort=null;
    $('#play-btn').innerHTML=icon('play');
    syncKeyframeControls();

    if(refresh)renderAt(S.playhead);
    scheduleSave();
  }
  function stepFrame(direction){
    if(S.playing)pause(false);
    const fps=Number(S.project.timeline.fps)||60;
    const scope=timelineScope(),first=Math.max(0,Math.ceil(scope.start*fps)),last=Math.max(first,Math.ceil(scope.end*fps)-1);
    const frame=Math.max(first,Math.min(last,Math.round(S.playhead*fps)+direction));
    S.playhead=frame/fps;
    updatePlayhead();renderAt(S.playhead);scheduleSave();
  }
  $('#frame-back').onclick=()=>stepFrame(-1);
  $('#frame-forward').onclick=()=>stepFrame(1);
  $('#play-btn').onclick=()=>S.playing?pause():play();
  $('#undo-btn').onclick=undo;
  $('#redo-btn').onclick=redo;
  $('#project-name').addEventListener('input',scheduleSave);
  const timelineCenter=()=>timelinePanel.getBoundingClientRect().left+timelinePanel.clientWidth/2;
  $('#zoom-in').onclick=()=>zoomTimeline(S.zoom+10,timelineCenter());
  $('#zoom-out').onclick=()=>zoomTimeline(S.zoom-10,timelineCenter());
  document.addEventListener('keydown',event=>{
    const editing=['INPUT','TEXTAREA'].includes(document.activeElement?.tagName);
    if((event.ctrlKey||event.metaKey)&&event.key.toLowerCase()==='z'){event.preventDefault();event.shiftKey?redo():undo();return}
    if(editing)return;
    if((event.ctrlKey||event.metaKey)&&event.key.toLowerCase()==='c'){if(selectedClip()){event.preventDefault();S.view==='animation'||S.keyframeSelection?copyKeyframe():copySelected()}return}
    if((event.ctrlKey||event.metaKey)&&event.key.toLowerCase()==='v'){if(S.clipboard){event.preventDefault();S.clipboard.kind==='keyframe'?pasteKeyframe():S.view!=='animation'&&pasteAtPlayhead()}return}
    if(event.code==='Space'){event.preventDefault();S.playing?pause():play()}
    else if(event.key==='ArrowLeft'){event.preventDefault();stepFrame(-1)}
    else if(event.key==='ArrowRight'){event.preventDefault();stepFrame(1)}
    else if(event.key.toLowerCase()==='s'&&S.view!=='animation'){event.preventDefault();split()}
    else if(event.key.toLowerCase()==='f'&&S.view!=='animation'){event.preventDefault();freezeFrame()}
    else if(event.key==='Delete'||event.key==='Backspace'){if(S.keyframeSelection){event.preventDefault();deleteKeyframe()}else if(S.view!=='animation')removeSelected()}
  });

  function syncPreviewSelection(){
    const box=$('#preview-selection');
    if(!box)return;
    const selected=selectedClip();
    const time=S.playhead;
    if(!selected||selected.clip.type==='audio'||time<selected.clip.timelineStart||time>=end(selected.clip)){
      box.hidden=true;box.dataset.clipId='';return;
    }
    const clip=selected.clip,media=clip.type==='text'?null:mediaById(clip.sourceId);
    if(clip.type!=='text'&&!media){box.hidden=true;return}
    const rect=layerDrag?.clip.id===clip.id?layerDrag.currentRect:api.rect(clip,media,S.project.timeline,time);
    const panelRect=$('#preview-panel').getBoundingClientRect(),canvasRect=canvas.getBoundingClientRect();
    box.hidden=false;
    box.style.left=(canvasRect.left-panelRect.left+rect.x/S.project.timeline.outputWidth*canvasRect.width)+'px';
    box.style.top=(canvasRect.top-panelRect.top+rect.y/S.project.timeline.outputHeight*canvasRect.height)+'px';
    box.style.width=(rect.width/S.project.timeline.outputWidth*canvasRect.width)+'px';
    box.style.height=(rect.height/S.project.timeline.outputHeight*canvasRect.height)+'px';
    box.style.transform='rotate('+(rect.rotation||0)+'deg)';
    if(box.dataset.clipId!==clip.id){
      box.dataset.clipId=clip.id;
      const resizeHandles=clip.type==='text'?'':'<button type="button" class="layer-rotate" data-handle="rotate" aria-label="Drag to rotate" title="Drag to rotate · Shift: 15° steps"><svg class="ui-icon" viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5"><path d="M16 7a6 6 0 1 0 0 6M16 3v4h-4"/></svg></button><span class="layer-handle nw" data-handle="nw"></span><span class="layer-handle ne" data-handle="ne"></span><span class="layer-handle sw" data-handle="sw"></span><span class="layer-handle se" data-handle="se"></span>';
      box.innerHTML=resizeHandles;
    }
    const rotate=box.querySelector('.layer-rotate');
    if(rotate)rotate.classList.toggle('is-inset',parseFloat(box.style.top)<40);
  }
  function previewHit(clientX,clientY){
    const bounds=canvas.getBoundingClientRect();
    if(clientX<bounds.left||clientX>bounds.right||clientY<bounds.top||clientY>bounds.bottom)return null;
    const timeline=S.project.timeline;
    const x=(clientX-bounds.left)/bounds.width*timeline.outputWidth;
    const y=(clientY-bounds.top)/bounds.height*timeline.outputHeight;
    for(let trackIndex=tracks().length-1;trackIndex>=0;trackIndex--){
      const track=tracks()[trackIndex];
      if(track.muted)continue;
      for(let clipIndex=track.clips.length-1;clipIndex>=0;clipIndex--){
        const clip=track.clips[clipIndex];
        if(clip.type==='audio'||S.playhead<clip.timelineStart||S.playhead>=end(clip))continue;
        const media=clip.type==='text'?null:mediaById(clip.sourceId);
        if(clip.type!=='text'&&(!media||!media.hasVideo))continue;
        const rect=api.rect(clip,media,timeline,S.playhead),angle=-(rect.rotation||0)*Math.PI/180;
        const cx=rect.x+rect.width/2,cy=rect.y+rect.height/2,dx=x-cx,dy=y-cy;
        const localX=cx+dx*Math.cos(angle)-dy*Math.sin(angle),localY=cy+dx*Math.sin(angle)+dy*Math.cos(angle);
        if(localX>=rect.x&&localX<=rect.x+rect.width&&localY>=rect.y&&localY<=rect.y+rect.height)return {track,clip};
      }
    }
    return null;
  }
  $('#preview-panel').addEventListener('click',event=>{
    const hit=previewHit(event.clientX,event.clientY);
    if(!hit)return;
    const selected=selectedClip();
    if(selected?.clip.id!==hit.clip.id)selectClip(hit.track,hit.clip);
  });
  $('#preview-selection').addEventListener('click',event=>event.stopPropagation());
  $('#preview-selection').addEventListener('pointerdown',event=>{
    const selected=selectedClip();
    if(!selected||event.button!==0)return;
    const handle=event.target.closest('[data-handle]')?.dataset.handle||'';
    if(selected.clip.type==='text'&&['nw','ne','sw','se'].includes(handle))return;
    const hit=handle?null:previewHit(event.clientX,event.clientY);
    if(hit&&hit.clip.id!==selected.clip.id){
      event.preventDefault();event.stopPropagation();
      selectClip(hit.track,hit.clip);
      return;
    }
    if(selected.clip.type==='text')return;
    if(selected.track.locked)return;
    if(S.playing)pause(false);
    event.preventDefault();event.stopPropagation();
    if(previewRaf){cancelAnimationFrame(previewRaf);previewRaf=0}
    previewPending=null;
    previewAbort?.abort();
    remember();
    const clip=selected.clip,media=clip.type==='text'?null:mediaById(clip.sourceId);
    const snapshot=document.createElement('canvas');snapshot.width=canvas.width;snapshot.height=canvas.height;snapshot.getContext('2d').drawImage(canvas,0,0);
    const rect={...api.rect(clip,media,S.project.timeline,S.playhead)},descriptor=dragFrameDescriptor(S.projectId,api.clone(S.project),S.playhead,clip.id),cached=descriptor&&dragFrameCache?.key===descriptor.key?dragFrameCache:null;
    layerDrag={clip,media,rect,currentRect:{...rect},fontSize:clip.fontSize,handle,x:event.clientX,y:event.clientY,canvas:canvas.getBoundingClientRect(),snapshot,key:descriptor?.key||'',baseBitmap:cached?.baseBitmap||null,layerBitmap:cached?.layerBitmap||null,frontBitmap:cached?.frontBitmap||null,didMove:false,keyframe:null};

    const bounds=layerDrag.canvas,timeline=S.project.timeline;
    layerDrag.centerX=bounds.left+(rect.x+rect.width/2)/timeline.outputWidth*bounds.width;
    layerDrag.centerY=bounds.top+(rect.y+rect.height/2)/timeline.outputHeight*bounds.height;
    layerDrag.lastRotationAngle=Math.atan2(event.clientY-layerDrag.centerY,event.clientX-layerDrag.centerX);
    layerDrag.rotationDelta=0;
    if(descriptor&&!cached)loadDragFrames(descriptor);
    $('#preview-selection').setPointerCapture(event.pointerId);
  });
  $('#preview-selection').addEventListener('pointermove',event=>{
    if(!layerDrag)return;
    const drag=layerDrag,timeline=S.project.timeline,base=drag.rect;
    const dx=(event.clientX-drag.x)*timeline.outputWidth/drag.canvas.width,dy=(event.clientY-drag.y)*timeline.outputHeight/drag.canvas.height;
    let rect={...base},scale=1;
    if(drag.handle==='rotate'){
      const angle=Math.atan2(event.clientY-drag.centerY,event.clientX-drag.centerX);
      let delta=angle-drag.lastRotationAngle;
      if(delta>Math.PI)delta-=2*Math.PI;
      if(delta< -Math.PI)delta+=2*Math.PI;
      drag.rotationDelta+=delta;drag.lastRotationAngle=angle;
      rect.rotation=(base.rotation||0)+drag.rotationDelta*180/Math.PI;
      if(event.shiftKey)rect.rotation=Math.round(rect.rotation/15)*15;
      rect.rotation=Math.max(-36000,Math.min(36000,rect.rotation));
    }else if(!drag.handle){
      // Moving never mutates width or height; all deltas use the pointer-down rectangle.
      rect.x=Math.max(-16384,Math.min(16384,base.x+dx));
      rect.y=Math.max(-16384,Math.min(16384,base.y+dy));
    }else{
      const left=drag.handle.includes('w'),top=drag.handle.includes('n');
      const horizontal=(left?-dx:dx)/base.width,vertical=(top?-dy:dy)/base.height;
      const change=Math.abs(horizontal)>=Math.abs(vertical)?horizontal:vertical;
      const minimum=Math.max(20/base.width,20/base.height,.01/(base.scale||1)),maximum=Math.min(16384/base.width,16384/base.height,8/(base.scale||1));
      scale=Math.max(Math.min(minimum,maximum),Math.min(maximum,1+change));
      rect.width=base.width*scale;rect.height=base.height*scale;
      rect.scale=(base.scale||1)*scale;
      rect.x=left?base.x+base.width-rect.width:base.x;rect.y=top?base.y+base.height-rect.height:base.y;
    }
    rect.x=Math.max(-16384,Math.min(16384,rect.x));rect.y=Math.max(-16384,Math.min(16384,rect.y));
    drag.didMove=true;
    const group=drag.handle==='rotate'?'rotation':drag.handle?'size':'position';
    S.keyframeGroup=group;S.keyframeSelection=null;
    drag.keyframe=keyframeForEdit(drag.clip,S.playhead,group);
    const target=drag.keyframe||drag.clip;
    if(group==='position'){target.x=rect.x;target.y=rect.y}
    else if(group==='rotation')target.rotation=rect.rotation||0;
    else{
      target.scale=rect.scale;
      const position=keyframeForEdit(drag.clip,S.playhead,'position')||drag.clip;
      position.x=rect.x;position.y=rect.y;
      if(position!==drag.clip)drag.changedKeyframe=true;
    }
    drag.currentRect=rect;
    syncPreviewSelection();
    queueLayerDragDraw();
  });
  const finishLayerDrag=()=>{
    if(!layerDrag)return;
    const changedKeyframe=layerDrag.didMove&&(!!layerDrag.keyframe||layerDrag.changedKeyframe);
    if(layerDrawRaf){cancelAnimationFrame(layerDrawRaf);layerDrawRaf=0}
    layerDrag=null;
    if(changedKeyframe)renderTracks();
    renderInspector();renderAt(S.playhead);scheduleSave();
  };
  $('#preview-selection').addEventListener('pointerup',finishLayerDrag);
  $('#preview-selection').addEventListener('pointercancel',finishLayerDrag);

  async function exportVideo(){
    const button=$('#export-btn');
    button.disabled=true;$('#export-status').textContent='Saving project before export…';
    try{
      await saveNow();
      const job=await request(projectUrl('/export'),{method:'POST'});
      const timer=setInterval(async()=>{
        try{
          const status=await request(projectUrl('/export/'+encodeURIComponent(job.jobId)+'/status'));
          if(status.status==='running'){$('#export-status').textContent='Exporting · '+Math.round(status.progress*100)+'%';return}
          clearInterval(timer);button.disabled=false;
          if(status.status!=='done')throw new Error(status.error||'Export failed.');
          $('#export-status').textContent='Export ready';
          const link=document.createElement('a');
          link.href=projectUrl('/export/'+encodeURIComponent(job.jobId)+'/download');
          link.download=(S.project.name||'TMV')+'.mp4';
          link.click();
        }catch(error){clearInterval(timer);button.disabled=false;$('#export-status').textContent=error.message}
      },700);
    }catch(error){button.disabled=false;$('#export-status').textContent=error.message}
  }
  $('#export-btn').onclick=exportVideo;
  const previewResizeObserver=new ResizeObserver(fitPreviewCanvas);previewResizeObserver.observe($('#preview-panel'));
  window.addEventListener('resize',()=>{renderTracks();fitPreviewCanvas()});
  window.addEventListener('pagehide',()=>{if(S.playing)pause(false);if(previewAbort)previewAbort.abort();cancelDragFrameLoad();closeDragFrameCache();clearScrubLayers();clearTimeout(saveTimer)});

  async function init(){
    initIcons();initDropdown();initLayout();initWorkspaceNavigation();
    $('#docs-btn').onclick=()=>$('#docs-dialog').showModal();
    $('#close-docs-btn').onclick=()=>$('#docs-dialog').close();
    $('#docs-dialog').addEventListener('click',event=>{if(event.target===$('#docs-dialog'))$('#docs-dialog').close()});
    $('#confirm-delete-project').onclick=deleteProject;
    $('#cancel-delete-project').onclick=()=>$('#project-delete-dialog').close();
    $('#projects-dialog').addEventListener('click',event=>{if(event.target===$('#projects-dialog'))$('#projects-dialog').close()});
    try{
      $('#export-status').textContent='Preparing projects and imported media…';
      await initProjects();
      setWorkspaceView(location.hash==='#animation'?'animation':'edit',false);
      updateDuration();resizeCanvas();renderMedia();renderTracks();renderInspector();
      updateHistoryButtons();
      await renderAt(S.playhead);
    }catch(error){$('#export-status').textContent='Cannot open TMV project: '+error.message}
  }
  init();
})();
