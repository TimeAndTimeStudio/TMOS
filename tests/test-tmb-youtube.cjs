'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const source = fs.readFileSync(require('node:path').join(__dirname, '../App/TMB/assets/tmb/youtube_shields.js'), 'utf8');
function fixture() {
 const context = vm.createContext({ URL, location: {href:'https://www.youtube.com/watch?v=test'},
  document: { documentElement:{}, getElementById:()=>null, addEventListener(){} },
  MutationObserver:class { observe(){} disconnect(){} }, setTimeout(){} });
 vm.runInContext(`
 class Response {
  constructor(value, url) { this.value=value; this.url=url; }
  async json() { return JSON.parse(this.value); }
  async text() { return this.value; }
 }
 class XMLHttpRequest {
  constructor(value,url,type='') {this.value=value;this.responseURL=url;this.responseType=type;}
  get response() {return this.responseType==='json'?JSON.parse(this.value):this.value;}
  get responseText() {if(this.responseType && this.responseType!=='text')throw new Error('InvalidStateError');return this.value;}
 }
 globalThis.Response=Response; globalThis.XMLHttpRequest=XMLHttpRequest;
 `,context);
 vm.runInContext(source, context);
 return context;
}
const payload = JSON.stringify({videoDetails:{videoId:'test'}, streamingData:{formats:[{url:'original'}]},
 playabilityStatus:{status:'UNPLAYABLE',reason:'Ad blockers are not allowed'}, adPlacements:[{}],playerAds:[{}],adSlots:[{}]});
function verify(text) {
 const value=JSON.parse(text);
 assert.equal(value.playabilityStatus.status,'UNPLAYABLE');
 assert.equal(value.playabilityStatus.reason,'Ad blockers are not allowed');
 assert.equal(value.streamingData.formats[0].url,'original');
 for(const key of ['adPlacements','playerAds','adSlots'])assert.equal(key in value,false);
}
test('YouTube adapter covers fetch JSON/text and XHR JSON/text without falsifying errors',async()=>{
 const c=fixture();c.payload=payload;
 verify(await vm.runInContext(`new Response(payload,'https://www.youtube.com/youtubei/v1/player').text()`,c));
 verify(JSON.stringify(await vm.runInContext(`new Response(payload,'https://www.youtube.com/youtubei/v1/player').json()`,c)));
 for(const type of ['','text','json']) {
  c.type=type;
  const result=vm.runInContext(`new XMLHttpRequest(payload,'https://www.youtube.com/youtubei/v1/player',type).response`,c);
  verify(typeof result==='string'?result:JSON.stringify(result));
 }
 verify(vm.runInContext(`new XMLHttpRequest(payload,'https://www.youtube.com/youtubei/v1/player').responseText`,c));
 assert.throws(()=>vm.runInContext(`new XMLHttpRequest(payload,'https://www.youtube.com/youtubei/v1/player','json').responseText`,c),/InvalidStateError/);
});
test('unrelated hosts/paths, HTML, malformed data and unchanged whitespace remain untouched',async()=>{
 const c=fixture();c.payload=payload;
 for(const url of ['https://youtube.com.evil.test/youtubei/v1/player','https://www.youtube.com/api/stats', 'https://example.com/youtubei/v1/player']) {
  c.url=url;assert.equal(await vm.runInContext('new Response(payload,url).text()',c),payload);
 }
 for(const text of ['<html>adPlacements</html>','{bad',' { "videoDetails": {"videoId":"test"} } ']) {
  c.payload=text;assert.equal(await vm.runInContext(`new Response(payload,'https://www.youtube.com/watch?v=test').text()`,c),text);
 }
});
test('embed/kids hosts, playlist arrays and repeated injection are supported',async()=>{
 const c=fixture();c.payload=JSON.stringify([{playerResponse:JSON.parse(payload)}]);
 const once=vm.runInContext('Response.prototype.text',c);
 vm.runInContext(source,c);assert.equal(vm.runInContext('Response.prototype.text',c),once);
 for(const host of ['www.youtube-nocookie.com','www.youtubekids.com','music.youtube.com']) {
  c.url=`https://${host}/playlist?list=test`;
  const value=JSON.parse(await vm.runInContext('new Response(payload,url).text()',c));
  verify(JSON.stringify(value[0].playerResponse));
 }
});
