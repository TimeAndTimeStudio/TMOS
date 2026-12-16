const test=require('node:test');
const assert=require('node:assert/strict');
const {wavHeader}=require('../server.js');

test('voiceover WAV header describes mono 48 kHz PCM and its recorded payload length',()=>{
  const payloadBytes=96000,header=wavHeader(payloadBytes);
  assert.equal(header.length,44);
  assert.equal(header.toString('ascii',0,4),'RIFF');
  assert.equal(header.readUInt32LE(4),36+payloadBytes);
  assert.equal(header.toString('ascii',8,12),'WAVE');
  assert.equal(header.readUInt16LE(20),1);
  assert.equal(header.readUInt16LE(22),1);
  assert.equal(header.readUInt32LE(24),48000);
  assert.equal(header.readUInt32LE(28),96000);
  assert.equal(header.readUInt16LE(32),2);
  assert.equal(header.readUInt16LE(34),16);
  assert.equal(header.toString('ascii',36,40),'data');
  assert.equal(header.readUInt32LE(40),payloadBytes);
});
