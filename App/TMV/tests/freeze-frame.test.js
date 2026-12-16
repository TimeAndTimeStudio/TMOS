'use strict';

const test=require('node:test');
const assert=require('node:assert/strict');
const model=require('../public/model.js');
const {freezeFrameArgs,freezeMediaDuration,clampFreezeTime}=require('../server.js');

test('freeze frame extraction asks FFmpeg for exactly one still frame',()=>{
  const args=freezeFrameArgs({input:'/media/source.mp4',output:'/media/freeze.png',time:4.5,duration:10,width:1920,height:1080});
  assert.ok(args.includes('-frames:v'));
  assert.equal(args[args.indexOf('-frames:v')+1],'1');
  assert.ok(args.includes('-an'));
  assert.equal(args[args.indexOf('-ss')+1],'4.500');
  assert.equal(args.at(-1),'/media/freeze.png');
  assert.ok(args.includes('-vcodec'));
  assert.equal(args[args.indexOf('-vcodec')+1],'png');
});

test('freeze frame time is clamped to the end of the source',()=>{
  assert.equal(clampFreezeTime(12,5),5);
  assert.equal(clampFreezeTime(-3,5),0);
  assert.equal(clampFreezeTime('abc',5),0);
  assert.equal(clampFreezeTime(2.5,5),2.5);
});

test('freeze frame output is padded to the project frame without stretching',()=>{
  const args=freezeFrameArgs({input:'/media/source.mp4',output:'/media/freeze.png',time:0,duration:1,width:1080,height:1920});
  const filter=args[args.indexOf('-vf')+1];
  assert.match(filter,/scale=1080:1920:force_original_aspect_ratio=decrease/);
  assert.match(filter,/pad=1080:1920:\(ow-iw\)\/2:\(oh-ih\)\/2:color=black/);
  assert.match(filter,/setsar=1/);
});

test('freeze stills keep a long source duration but a short default drop length',()=>{
  assert.equal(freezeMediaDuration(3),60);
  assert.equal(freezeMediaDuration(90),90);
  assert.equal(freezeMediaDuration(0),60);
  assert.equal(freezeMediaDuration(undefined),60);
  assert.equal(freezeMediaDuration(1000),600);
});

test('a freeze clip validates against its long-lived still image',()=>{
  const timeline=model.project().timeline;
  const media=new Map([['freeze',{id:'freeze',hasVideo:true,hasAudio:false,width:1920,height:1080,duration:60}]]);
  const clip={id:'freeze-clip',sourceId:'freeze',type:'image',sourceIn:0,sourceOut:12,timelineStart:2,opacity:1,volume:1,rotation:0,blur:0,keyframes:[]};
  timeline.tracks[0].clips=[clip];
  assert.deepEqual(model.validate(timeline,media),[]);
  clip.sourceOut=61;
  assert.deepEqual(model.validate(timeline,media),['Clip timing is outside its source.']);
});
