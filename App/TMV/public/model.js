/* Shared project rules: FFmpeg preview and export use the same project geometry. */
(function (root, factory) {
  const api = factory();
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.TMV = api;
})(typeof globalThis === 'object' ? globalThis : this, function () {
  'use strict';
  const uid = () => globalThis.crypto.randomUUID();
  const clone = value => JSON.parse(JSON.stringify(value));
  const end = clip => clip.timelineStart + clip.sourceOut - clip.sourceIn;
  const duration = timeline => Math.max(0, ...timeline.tracks.flatMap(t => t.clips.map(end)));
  const newTrack = (_type = 'media', name = '') => ({id:uid(),type:'media',name:name||'Track',muted:false,locked:false,clips:[]});
  const project = () => ({version:8,name:'Untitled project',timeline:{outputWidth:1920,outputHeight:1080,fps:60,tracks:[newTrack('media','Track 1')]},playhead:0,zoom:80});
  const keyframeGroups={position:['x','y'],size:['scale'],rotation:['rotation'],blur:['blur'],opacity:['opacity'],color:['brightness','contrast','saturation']};
  const keyframeProperties=Object.values(keyframeGroups).flat();
  function animatedValues(clip,pose){
    return Object.fromEntries(keyframeProperties.filter(property=>(clip.keyframes||[]).some(frame=>Number.isFinite(frame[property]))).map(property=>[property,pose[property]??0]));
  }
  function propertyPoints(clip,property){
    const points=[];
    for(const frame of (clip.keyframes||[]).filter(frame=>frame&&Number.isFinite(Number(frame.time))&&Number.isFinite(frame[property])).slice().sort((a,b)=>a.time-b.time)){
      const point={time:Number(frame.time),value:frame[property]};
      if(points.length&&points.at(-1).time===point.time)points[points.length-1]=point;
      else points.push(point);
    }
    return points;
  }
  function normalizeClip(clip) {
    if(!clip||typeof clip!=='object')return null;
    const sourceIn=Number.isFinite(Number(clip.sourceIn))?Math.max(0,Number(clip.sourceIn)):0;
    const sourceOut=Number(clip.sourceOut);
    const normalized={
      ...clip,id:typeof clip.id==='string'&&clip.id?clip.id:uid(),sourceIn,
      sourceOut:Number.isFinite(sourceOut)&&sourceOut>sourceIn?sourceOut:sourceIn+Math.max(.1,Number(clip.duration)||5),
      timelineStart:Number.isFinite(Number(clip.timelineStart))?Math.max(0,Number(clip.timelineStart)):0,
      opacity:Number.isFinite(Number(clip.opacity))?Number(clip.opacity):1,
      brightness:Number.isFinite(Number(clip.brightness))?Math.max(-1,Math.min(1,Number(clip.brightness))):0,
      contrast:Number.isFinite(Number(clip.contrast))?Math.max(0,Math.min(4,Number(clip.contrast))):1,
      saturation:Number.isFinite(Number(clip.saturation))?Math.max(0,Math.min(3,Number(clip.saturation))):1,
      volume:Number.isFinite(Number(clip.volume))?Number(clip.volume):1,
      rotation:Number.isFinite(Number(clip.rotation))?Number(clip.rotation):0,
      blur:Number.isFinite(Number(clip.blur))?Math.max(0,Number(clip.blur)):0,
      scale:Number.isFinite(Number(clip.scale))?Math.max(.01,Math.min(8,Number(clip.scale))):1
    };
    const length=normalized.sourceOut-normalized.sourceIn;
    const prior={x:Number.isFinite(Number(clip.x))?Number(clip.x):0,y:Number.isFinite(Number(clip.y))?Number(clip.y):0,rotation:normalized.rotation,blur:normalized.blur,scale:normalized.scale,opacity:normalized.opacity,brightness:normalized.brightness,contrast:normalized.contrast,saturation:normalized.saturation};
    normalized.keyframes=(Array.isArray(clip.keyframes)?clip.keyframes:[])
      .filter(frame=>frame&&Number.isFinite(Number(frame.time))&&Number(frame.time)>=0&&Number(frame.time)<=length+.0001)
      .sort((a,b)=>Number(a.time)-Number(b.time))
      .map(frame=>{
        const value={time:Number(frame.time)};
        for(const property of keyframeProperties)if(Object.hasOwn(frame,property)&&Number.isFinite(Number(frame[property]))){
          const number=Number(frame[property]);
          value[property]=property==='blur'?Math.max(0,number):property==='opacity'?Math.max(0,Math.min(1,number)):property==='brightness'?Math.max(-1,Math.min(1,number)):property==='contrast'?Math.max(0,Math.min(4,number)):property==='saturation'?Math.max(0,Math.min(3,number)):number;
        }
        if('x' in value||'y' in value){value.x??=prior.x;value.y??=prior.y}
        Object.assign(prior,value);return value;
      }).filter(frame=>keyframeProperties.some(property=>Number.isFinite(frame[property])));
    return normalized;
  }
  function visualValues(clip, timelineTime, defaults={}) {
    const base={
      x:Number.isFinite(Number(clip.x))?Number(clip.x):Number(defaults.x)||0,
      y:Number.isFinite(Number(clip.y))?Number(clip.y):Number(defaults.y)||0,
      rotation:Number.isFinite(Number(clip.rotation))?Number(clip.rotation):0,
      blur:Number.isFinite(Number(clip.blur))?Math.max(0,Number(clip.blur)):0,
      scale:Number.isFinite(Number(clip.scale))?Number(clip.scale):1,
      opacity:Number.isFinite(Number(clip.opacity))?Math.max(0,Math.min(1,Number(clip.opacity))):1,
      brightness:Number.isFinite(Number(clip.brightness))?Number(clip.brightness):0,
      contrast:Number.isFinite(Number(clip.contrast))?Number(clip.contrast):1,
      saturation:Number.isFinite(Number(clip.saturation))?Number(clip.saturation):1
    };
    if(!Number.isFinite(timelineTime))return base;
    const local=Math.max(0,timelineTime-Number(clip.timelineStart||0)),values={...base};
    for(const property of keyframeProperties){
      const points=propertyPoints(clip,property);
      if(!points.length)continue;
      values[property]=points.at(-1).value;
      if(local<=points[0].time){values[property]=points[0].value;continue}
      for(let index=1;index<points.length;index++){
        const left=points[index-1],right=points[index];
        if(local<=right.time){const fraction=(local-left.time)/Math.max(.000001,right.time-left.time);values[property]=left.value+(right.value-left.value)*fraction;break}
      }
    }
    return values;
  }
  function keyframeExpression(clip,property,defaultValue=0,timeOffset=0){
    const base=Number.isFinite(Number(clip[property]))?Number(clip[property]):Number(defaultValue)||0;
    const offset=Number.isFinite(Number(timeOffset))?Number(timeOffset):0;
    const points=propertyPoints(clip,property).map(point=>({...point,time:point.time+offset}));
    if(!points.length)return String(base);
    let expression=String(points.at(-1).value);
    for(let index=points.length-2;index>=0;index--){
      const left=points[index],right=points[index+1],span=Math.max(.000001,right.time-left.time);
      const interpolation=left.value+'+('+right.value+'-('+left.value+'))*(t-('+left.time+'))/'+span;
      expression='if(lt(t,'+right.time+'),'+interpolation+','+expression+')';
    }
    return points.length===1?expression:'if(lt(t,'+points[0].time+'),'+points[0].value+','+expression+')';
  }
  function rect(clip, media, timeline, timelineTime) {
    if (clip.type === 'text') {
      const values=visualValues(clip,timelineTime);
      return {width:Math.max(80,Number(clip.width)||300)*values.scale,height:Math.max(30,Number(clip.height)||100)*values.scale,x:values.x,y:values.y,rotation:values.rotation,blur:values.blur,scale:values.scale,opacity:values.opacity,brightness:values.brightness,contrast:values.contrast,saturation:values.saturation};
    }
    const sw=media?.width||timeline.outputWidth,sh=media?.height||timeline.outputHeight;
    const fit=Math.min(timeline.outputWidth/sw,timeline.outputHeight/sh);
    const width=clip.width??sw*fit,height=clip.height??sh*fit;
    const defaults={x:clip.x??(timeline.outputWidth-width)/2,y:clip.y??(timeline.outputHeight-height)/2};
    const values=visualValues(clip,timelineTime,defaults);
    return {width:width*values.scale,height:height*values.scale,x:values.x,y:values.y,rotation:values.rotation,blur:values.blur,scale:values.scale,opacity:values.opacity,brightness:values.brightness,contrast:values.contrast,saturation:values.saturation};
  }
  function migrate(saved) {
    const p=project();
    if (!saved?.timeline) return p;
    p.name=saved.name||p.name;
    p.playhead=Math.max(0,Number(saved.playhead)||0);
    p.zoom=Math.max(24,Math.min(240,Number(saved.zoom??saved.timelineZoom)||80));
    const old=saved.timeline;
    // Timeline values and keyframe timestamps are seconds, so changing the
    // output cadence does not move clips or animation points in time.
    p.timeline.fps=60;
    p.timeline.outputWidth=Number(old.outputHeight)>Number(old.outputWidth)?1080:1920;
    p.timeline.outputHeight=p.timeline.outputWidth===1080?1920:1080;
    const wasLegacy=Number(saved.version||0)<5;
    const rows=Array.isArray(old.tracks)?clone(old.tracks):Object.entries(old.tracks||{}).map(([key,clips])=>{
      const track=newTrack('media','Track '+(Number(key)+1));
      track.clips=clone(Array.isArray(clips)?clips:[]).filter(Boolean);
      for(const clip of track.clips)if(clip.type!=='audio'){
        if(key==='0'){delete clip.x;delete clip.y;delete clip.width;delete clip.height;}
        else for(const field of ['x','width','y','height'])if(Number.isFinite(clip[field]))clip[field]*=['x','width'].includes(field)?p.timeline.outputWidth/(old.outputWidth||1280):p.timeline.outputHeight/(old.outputHeight||720);
      }
      return track;
    });
    p.timeline.tracks=rows.filter(Boolean).map((track,index)=>({
      id:typeof track.id==='string'&&track.id?track.id:uid(),type:'media',
      name:typeof track.name==='string'&&track.name&&!/^(Video|Audio) \d+$/.test(track.name)?track.name:'Track '+(index+1),
      muted:Boolean(track.muted),locked:Boolean(track.locked),
      clips:(Array.isArray(track.clips)?track.clips:[]).map(normalizeClip).filter(Boolean)
    }));
    if(wasLegacy&&p.timeline.tracks.some(track=>track.clips.length))p.timeline.tracks=p.timeline.tracks.filter(track=>track.clips.length);
    if(!p.timeline.tracks.length)p.timeline.tracks=[newTrack('media','Track 1')];
    return p;
  }
  function validate(timeline, media) {
    const errors=[];
    if(!timeline||![[1920,1080],[1080,1920]].some(([w,h])=>timeline.outputWidth===w&&timeline.outputHeight===h)||timeline.fps!==60)errors.push('Choose 1920×1080 or 1080×1920 at 60 FPS.');
    if(!Array.isArray(timeline?.tracks)||!timeline.tracks.length)return [...errors,'Tracks must be a non-empty list.'];
    const ids=new Set(),clipIds=new Set();let count=0;
    for(const track of timeline.tracks){
      if(!track||typeof track.id!=='string'||ids.has(track.id)||track.type!=='media'||!Array.isArray(track.clips)||typeof track.muted!=='boolean'||typeof track.locked!=='boolean'){errors.push('Invalid track.');continue;}
      ids.add(track.id);
      for(const clip of track.clips){
        count++;
        if(!clip||typeof clip.id!=='string'||clipIds.has(clip.id)){errors.push('Invalid clip ID.');continue;}
        clipIds.add(clip.id);
        const isText=clip.type==='text',source=isText?null:media.get(clip.sourceId);
        if(!isText&&!source){errors.push('Source media not found.');continue;}
        if(![clip.sourceIn,clip.sourceOut,clip.timelineStart].every(Number.isFinite)||clip.sourceIn<0||clip.sourceOut<=clip.sourceIn||clip.timelineStart<0||(source&&clip.sourceOut>source.duration+.05))errors.push('Clip timing is outside its source.');
        if(isText){
          if(typeof clip.text!=='string'||!Number.isFinite(clip.fontSize)||clip.fontSize<8||clip.fontSize>512)errors.push('Invalid text overlay.');
        }else if(!['video','image','audio'].includes(clip.type)||(clip.type==='audio'?!source.hasAudio:!source.hasVideo))errors.push('Clip is incompatible with its track.');
        if(!Number.isFinite(clip.opacity??1)||(clip.opacity??1)<0||(clip.opacity??1)>1||!Number.isFinite(clip.volume??1)||(clip.volume??1)<0||(clip.volume??1)>1.5)errors.push('Invalid opacity or volume.');
        if(!Number.isFinite(clip.rotation??0)||(clip.rotation??0)<-36000||(clip.rotation??0)>36000||!Number.isFinite(clip.blur??0)||(clip.blur??0)<0||(clip.blur??0)>100)errors.push('Invalid rotation or blur.');
        if(!Number.isFinite(clip.brightness??0)||(clip.brightness??0)<-1||(clip.brightness??0)>1||!Number.isFinite(clip.contrast??1)||(clip.contrast??1)<0||(clip.contrast??1)>4||!Number.isFinite(clip.saturation??1)||(clip.saturation??1)<0||(clip.saturation??1)>3)errors.push('Invalid color adjustment.');
        if(!Number.isFinite(clip.scale??1)||(clip.scale??1)<.01||(clip.scale??1)>8)errors.push('Size must be between 1% and 800%.');
        if(!Array.isArray(clip.keyframes)||clip.keyframes.some(frame=>!frame||!Number.isFinite(frame.time)||frame.time<0||frame.time>clip.sourceOut-clip.sourceIn+.0001||!keyframeProperties.some(property=>Number.isFinite(frame[property]))||keyframeProperties.some(property=>Object.hasOwn(frame,property)&&!Number.isFinite(frame[property]))||(('x' in frame)!==('y' in frame))||frame.blur<0||frame.blur>100||frame.rotation< -36000||frame.rotation>36000||frame.opacity<0||frame.opacity>1||frame.brightness< -1||frame.brightness>1||frame.contrast<0||frame.contrast>4||frame.saturation<0||frame.saturation>3))errors.push('Invalid clip keyframes.');
        if(clip.type!=='audio'){
          const bounds=rect(clip,source,timeline);
          if(!Object.values(bounds).every(Number.isFinite)||bounds.width<=0||bounds.height<=0||bounds.width>16384||bounds.height>16384||Math.abs(bounds.x)>16384||Math.abs(bounds.y)>16384)errors.push('Invalid clip transform.');
          for(const frame of clip.keyframes||[]){
            if(('scale' in frame)&&(!Number.isFinite(frame.scale)||frame.scale<.01||frame.scale>8))errors.push('Invalid size keyframe.');
            if(Math.abs(frame.x??0)>16384||Math.abs(frame.y??0)>16384)errors.push('Invalid keyframe position.');
            const pose=rect(clip,source,timeline,clip.timelineStart+frame.time);
            if(pose.width>16384||pose.height>16384)errors.push('Size keyframe is too large.');
          }
        }
      }
      const sorted=[...track.clips].filter(Boolean).sort((a,b)=>a.timelineStart-b.timelineStart);
      for(let i=1;i<sorted.length;i++)if(sorted[i].timelineStart<end(sorted[i-1])-.00001)errors.push('Clips on the same track cannot overlap.');
    }
    if(!count)errors.push('Add at least one clip.');
    return [...new Set(errors)];
  }
  return {uid,clone,end,duration,newTrack,project,rect,visualValues,keyframeExpression,keyframeGroups,animatedValues,migrate,validate};
});
