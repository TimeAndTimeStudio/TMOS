import { spawn } from 'node:child_process';
import { ValidationError } from '../core/errors.js';

export function createTikTokGateway({ gatewayDir, credentials, eventsUrl='http://127.0.0.1:8654/events', onStarted=()=>{}, onStopped=()=>{}, spawnFn=spawn, logger=null, startupDelayMs=10000 }={}) {
 let child=null,timer=null,state='stopped',startedAt=null,lastError='';
 function status(){return{state,startedAt,lastError,delayMs:startupDelayMs,remainingMs:state==='waiting'&&startedAt?Math.max(0,startedAt-Date.now()):0};}
 function start(){
  if(['waiting','starting','running'].includes(state))return status();
  const {username,apiKey}=credentials();
  if(!username||!apiKey)throw new ValidationError('Set the TikTok username and EulerStream API key in TTS Settings');
  state='waiting';lastError='';startedAt=Date.now()+startupDelayMs;
  timer=setTimeout(()=>{
   timer=null;state='starting';
   try {
    child=spawnFn(process.execPath,['index.js'],{cwd:gatewayDir,env:{...process.env,TMS_TIKTOK_USERNAME:username,TMS_EULERSTREAM_API_KEY:apiKey,TMS_TTS_EVENTS_URL:eventsUrl},stdio:['ignore','pipe','pipe']});
    child.stdout?.on('data',chunk=>{const line=String(chunk).trim();if(line)logger?.info('TikTok gateway',{message:line.replace(apiKey,'[redacted]')});});
    child.stderr?.on('data',chunk=>{const line=String(chunk).trim();if(line)logger?.warn('TikTok gateway',{message:line.replace(apiKey,'[redacted]')});});
    child.once('spawn',()=>{state='running';startedAt=Date.now();onStarted();});
    child.once('error',error=>{lastError=error.message;state='error';child=null;onStopped();logger?.error('TikTok gateway failed to start',{message:error.message});});
    child.once('exit',(code,signal)=>{if(child){child=null;state=code===0?'stopped':'error';if(code!==0)lastError=`Gateway exited (${signal||code})`;onStopped();}});
   } catch(error){lastError=error.message;state='error';child=null;onStopped();logger?.error('TikTok gateway failed to start',{message:error.message});}
  },startupDelayMs);
  timer.unref?.();return status();
 }
 function stop(){if(timer){clearTimeout(timer);timer=null;}const active=child;child=null;state='stopped';startedAt=null;lastError='';onStopped();if(active){active.kill('SIGTERM');const killTimer=setTimeout(()=>{if(active.exitCode===null&&active.signalCode===null)active.kill('SIGKILL');},1500);killTimer.unref?.();}return status();}
 return{start,stop,status};
}
