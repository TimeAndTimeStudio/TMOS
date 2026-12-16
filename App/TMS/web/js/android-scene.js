import { LayerEditor } from './layer-editor.js';
export class AndroidScene {
  constructor({ frameSize, onError, onChange, onCaptureState = () => {} }) {
    this.frameSize=frameSize;this.onError=onError;this.onChange=onChange;this.onCaptureState=onCaptureState;this.data=null;this.closed=false;
    this.layer=document.getElementById('androidLayer');this.image=document.getElementById('androidPreview');
    this.device=document.getElementById('androidDevice');this.bitrate=document.getElementById('androidBitrate');
    this.connect=document.getElementById('androidConnect');this.refresh=document.getElementById('androidRefresh');
    this.updateButton=document.getElementById('androidUpdate');
    this.fpsMeta=document.getElementById('androidFpsMeta');
    this.editor=new LayerEditor({element:this.layer,frameSize,onCommit:async rect=>{try{this.update(await this.request('/api/android','PATCH',rect));}catch(error){onError(error.message);}}});
    this.updateButton.onclick=async()=>{this.updating=true;this.onChange();this.updateButton.textContent='Updating scrcpy…';try{const result=await this.request('/api/android/update','POST',{});this.updateButton.textContent=result.updated?`Updated to ${result.version}`:`Up to date · ${result.version}`;}catch(error){this.updateButton.textContent='Update scrcpy';onError(error.message);}finally{this.updating=false;this.onChange();}};
    this.refresh.onclick=()=>this.refreshDevices();
    this.connect.onclick=async()=>{
      this.connecting=true;this.connect.disabled=true;
      try{this.update(await this.request(this.data?.state==='ready'||this.data?.state==='connecting'?'/api/android/stop':'/api/android/start','POST',this.data?.state==='ready'||this.data?.state==='connecting'?{}:{serial:this.device.value,bitrate:Number(this.bitrate.value)}));}
      catch(error){onError(error.message);}finally{this.connecting=false;this.onChange();}
    };
    this.pump();
  }
  async request(url,method='GET',body){
    const response=await fetch(url,{method,...(body?{headers:{'Content-Type':'application/json'},body:JSON.stringify(body)}:{})});const data=await response.json();
    if(!response.ok)throw new Error(data.error?.message??'Android scene request failed');return data;
  }
  async refreshDevices(){
    this.refresh.disabled=true;
    try{const {devices}=await this.request('/api/android/devices');const old=this.device.value;this.device.replaceChildren();
      for(const device of devices){const option=document.createElement('option');option.value=device.serial;option.textContent=`${device.model}${device.state==='device'?'':` (${device.state})`}`;this.device.append(option);}
      if(!devices.length){const option=document.createElement('option');option.value='';option.textContent='Connect an Android device';this.device.append(option);}
      if([...this.device.options].some(option=>option.value===old))this.device.value=old;
    }catch(error){this.onError(error.message);}finally{this.refresh.disabled=false;}
  }
  update(data){
    this.data=data;const active=data.state==='ready';this.connect.textContent=active||data.state==='connecting'?'Disconnect':'Connect';
    const captureActive=active||data.state==='connecting';
    if(captureActive!==this.captureActive){this.captureActive=captureActive;this.onCaptureState(captureActive);}
    if(this.fpsMeta)this.fpsMeta.textContent=data.capturePaused?'Capture paused — session locked, inactive or unavailable. Output is black.':`Target ${data.requestedFps??30} · KMS ${Math.round(data.screenFps??0)} FPS · Android ${Math.round(data.androidFps??data.sourceFps??0)} FPS · composed ${Math.round(data.compositedFps??0)} FPS · encoded ${Math.round(data.encodedFps??0)} FPS · preview ${Math.round(data.previewFps??0)} FPS · dropped ${data.droppedFrames??0}`;
    if(data.error&&data.error!==this.lastError)this.onError(data.error);this.lastError=data.error;
    if(data.videoWidth&&data.videoHeight)this.editor.aspect=data.videoWidth/data.videoHeight;
    this.editor.setRect(data);
    const selected=document.getElementById('sceneSelect').value==='android';
    this.layer.hidden=!active||!selected;
    this.hasFrame=Boolean(data.hasFrame);
    if(!this.hasFrame){this.image.width=0;this.image.height=0;}
    if(!this.initialized){this.bitrate.value=data.bitrate??50000000;this.initialized=true;}
    this.onChange();
  }
  async pump(){if(this.closed)return;try{this.update(await this.request('/api/android'));}catch{}if(!this.closed)this.timer=setTimeout(()=>this.pump(),500);}
  draw(ctx){
    // The Android picture is DMA-BUF-backed and presented by TMA's native GPU
    // preview layer. Canvas is kept for the existing layer editor surface only.
    void ctx;
  }
  close(){this.closed=true;clearTimeout(this.timer);}
}
