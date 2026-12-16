(() => {
  'use strict';
  const clamp=(value,min,max)=>Math.max(min,Math.min(max,value));
  function rgb(h,s,v){
    const c=v*s,x=c*(1-Math.abs(h/60%2-1)),m=v-c;
    const parts=h<60?[c,x,0]:h<120?[x,c,0]:h<180?[0,c,x]:h<240?[0,x,c]:h<300?[x,0,c]:[c,0,x];
    return parts.map(value=>Math.round((value+m)*255));
  }
  function hsv(hex){
    const [r,g,b]=[1,3,5].map(i=>parseInt(hex.slice(i,i+2),16)/255),max=Math.max(r,g,b),min=Math.min(r,g,b),delta=max-min;
    let hue=!delta?0:max===r?60*((g-b)/delta%6):max===g?60*((b-r)/delta+2):60*((r-g)/delta+4);
    return {h:(hue+360)%360,s:max?delta/max:0,v:max};
  }
  function mount(host,color,{start=()=>{},change=()=>{},end=()=>{}}={}){
    let state=hsv(/^#[\da-f]{6}$/i.test(color)?color:'#ffffff'),dragging=false;
    host.innerHTML='<canvas class="color-wheel" width="184" height="184" tabindex="0" aria-label="Text color wheel"></canvas><div class="color-brightness"><label>Brightness %</label><div class="number-control"><input type="text" inputmode="decimal" aria-label="Color brightness" autocomplete="off"><button type="button" aria-label="Decrease brightness">−</button><button type="button" aria-label="Increase brightness">+</button></div></div><span class="field-error" role="status"></span>';
    const canvas=host.querySelector('canvas'),context=canvas.getContext('2d'),input=host.querySelector('input'),error=host.querySelector('.field-error');
    function draw(){
      const size=canvas.width,center=size/2,radius=center-5,image=context.createImageData(size,size);
      for(let y=0;y<size;y++)for(let x=0;x<size;x++){
        const dx=x+.5-center,dy=y+.5-center,s=Math.hypot(dx,dy)/radius;if(s>1)continue;
        const h=(Math.atan2(dy,dx)*180/Math.PI+360)%360,parts=rgb(h,s,state.v),offset=(y*size+x)*4;
        image.data.set([...parts,255],offset);
      }
      context.putImageData(image,0,0);
      const angle=state.h*Math.PI/180,x=center+Math.cos(angle)*state.s*radius,y=center+Math.sin(angle)*state.s*radius;
      context.beginPath();context.arc(x,y,4,0,Math.PI*2);context.lineWidth=3;context.strokeStyle='#111';context.stroke();context.lineWidth=1.5;context.strokeStyle='#fff';context.stroke();
      input.value=String(Math.round(state.v*100));
    }
    function emit(){const hex='#'+rgb(state.h,state.s,state.v).map(value=>value.toString(16).padStart(2,'0')).join('');change(hex);draw()}
    function point(event){
      const rect=canvas.getBoundingClientRect(),x=(event.clientX-rect.left)/rect.width*canvas.width-canvas.width/2,y=(event.clientY-rect.top)/rect.height*canvas.height-canvas.height/2;
      state.h=(Math.atan2(y,x)*180/Math.PI+360)%360;state.s=clamp(Math.hypot(x,y)/(canvas.width/2-5),0,1);emit();
    }
    canvas.addEventListener('pointerdown',event=>{if(event.button!==0)return;event.preventDefault();start();dragging=true;canvas.setPointerCapture(event.pointerId);point(event)});
    canvas.addEventListener('pointermove',event=>{if(dragging)point(event)});
    const finish=()=>{if(!dragging)return;dragging=false;end()};
    canvas.addEventListener('pointerup',finish);canvas.addEventListener('pointercancel',finish);
    canvas.addEventListener('keydown',event=>{if(!['ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(event.key))return;event.preventDefault();event.stopPropagation();start();if(event.key==='ArrowLeft')state.h=(state.h+355)%360;if(event.key==='ArrowRight')state.h=(state.h+5)%360;if(event.key==='ArrowUp')state.s=clamp(state.s+.03,0,1);if(event.key==='ArrowDown')state.s=clamp(state.s-.03,0,1);emit();end()});
    const brightness=()=>{
      const value=Number(input.value.trim());if(!input.value.trim()||!Number.isFinite(value)||value<0||value>100){error.textContent='Enter a brightness from 0 to 100.';input.setAttribute('aria-invalid','true');return}
      error.textContent='';input.removeAttribute('aria-invalid');if(Math.abs(state.v-value/100)<.0001)return;start();state.v=value/100;emit();end();
    };
    input.addEventListener('change',brightness);input.addEventListener('keydown',event=>{if(event.key==='Enter'){event.preventDefault();input.blur()}});
    host.querySelectorAll('button').forEach((button,index)=>button.onclick=()=>{input.value=String(clamp(Math.round(state.v*100)+(index?1:-1),0,100));brightness()});
    draw();
  }
  window.TMVColorWheel={mount};
})();
