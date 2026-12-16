// Local playback through ffplay; TMS bundles the same playback path.
const { spawn } = require('child_process');
const fs = require('fs');
const config = require('./config');
const stats = require('./stats');
const queue=[];let current=null;
function processQueue(){if(current||!queue.length)return;const item=queue.shift();item.playStartedAt=Date.now();stats.record(item.id,'playerWaitMs',item.playStartedAt-item.enqueuedAt);console.log(`[player] Playing with ffplay: ${item.filePath}`);const child=spawn(process.env.TMS_FFPLAY||'ffplay',['-nodisp','-autoexit','-hide_banner','-loglevel','error',item.filePath],{stdio:'ignore'});current={item,child};child.once('error',err=>console.error(`[player] ffplay failed: ${err.message}`));child.once('close',(code,signal)=>{const active=current?.item===item; if(active)current=null;stats.record(item.id,'playerPlayMs',Date.now()-item.playStartedAt);if(code!==0)console.error(`[player] ffplay exited (${signal||code})`);fs.unlink(item.filePath,()=>{});setTimeout(processQueue,config.audio.delayBetweenCommentsMs);});}
module.exports={connectVoice:async()=>{},enqueueAudioFile:item=>{queue.push({...item,enqueuedAt:Date.now()});processQueue();},stop:()=>{queue.length=0;current?.child.kill('SIGTERM');}};
