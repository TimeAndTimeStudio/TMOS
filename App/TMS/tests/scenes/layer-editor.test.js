import test from'node:test';import assert from'node:assert/strict';import{transformRect,LayerEditor}from'../../web/js/layer-editor.js';
const bounds={width:1920,height:1080},rect={x:100,y:100,width:640,height:360};
test('drag keeps a layer inside output bounds',()=>{assert.deepEqual(transformRect(rect,-1000,2000,'',bounds),{x:0,y:720,width:640,height:360});});
test('resizing a corner keeps its opposite corner fixed',()=>{const r=transformRect(rect,100,50,'nw',bounds);assert.equal(r.x+r.width,740);assert.equal(r.y+r.height,460);assert.equal(r.width,540);});
test('Android corner resize preserves the display aspect ratio',()=>{const r=transformRect({x:10,y:10,width:180,height:320},300,100,'se',bounds,9/16);assert.ok(Math.abs(r.width/r.height-9/16)<.003);assert.ok(r.x+r.width<=1920);assert.ok(r.y+r.height<=1080);});
test('dragging beyond a small preview clamps to its scene coordinates',()=>{const r=transformRect({x:0,y:0,width:120,height:80},1e5,1e5,'se',{width:640,height:360});assert.equal(r.width,640);assert.equal(r.height,360);});
test('native overlay crop editor works without a pixel canvas',()=>{
  const editor=Object.create(LayerEditor.prototype);
  editor.rect={x:0,y:0,width:400,height:200,cropLeft:.25,cropTop:0,cropRight:0,cropBottom:0};
  editor.croppable=true;editor.frameSize=()=>({width:1000,height:500});
  editor.element={style:{},querySelector:()=>null};
  editor.paint();
  assert.equal(editor.element.style.left,'10%');
  assert.equal(editor.element.style.width,'30%');
});
