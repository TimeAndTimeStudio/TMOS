'use strict';

const test=require('node:test');
const assert=require('node:assert/strict');
const model=require('../public/model.js');

test('opacity and color adjustments interpolate through animation keyframes',()=>{
  const saved=model.project();
  saved.timeline.tracks[0].clips=[{
    id:'text-clip',type:'text',text:'Test',color:'#ffffff',fontSize:48,width:300,height:100,
    sourceIn:0,sourceOut:4,timelineStart:2,opacity:1,brightness:0,contrast:1,saturation:1,
    keyframes:[
      {time:0,opacity:1,brightness:0,contrast:1,saturation:1},
      {time:2,opacity:.25,brightness:.5,contrast:2,saturation:0}
    ]
  }];
  const project=model.migrate(saved),clip=project.timeline.tracks[0].clips[0];
  assert.equal(project.timeline.fps,60);
  const pose=model.rect(clip,null,project.timeline,3);
  assert.equal(pose.opacity,.625);
  assert.equal(pose.brightness,.25);
  assert.equal(pose.contrast,1.5);
  assert.equal(pose.saturation,.5);
});

test('legacy 30 FPS projects migrate to 60 FPS without moving clip or keyframe times',()=>{
  const saved=model.project();
  saved.version=7;
  saved.timeline.fps=30;
  saved.timeline.tracks[0].clips=[{
    id:'legacy',type:'text',text:'Legacy',color:'#ffffff',fontSize:48,width:300,height:100,
    sourceIn:0,sourceOut:8,timelineStart:3.25,opacity:1,brightness:0,contrast:1,saturation:1,
    keyframes:[{time:1.5,opacity:.5,x:10,y:20}]
  }];
  const migrated=model.migrate(saved),clip=migrated.timeline.tracks[0].clips[0];
  assert.equal(migrated.timeline.fps,60);
  assert.equal(clip.timelineStart,3.25);
  assert.equal(clip.sourceOut,8);
  assert.equal(clip.keyframes[0].time,1.5);
});

test('new animation groups include opacity and color controls',()=>{
  assert.deepEqual(model.keyframeGroups.opacity,['opacity']);
  assert.deepEqual(model.keyframeGroups.color,['brightness','contrast','saturation']);
});
