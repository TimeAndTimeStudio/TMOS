'use strict';

const test=require('node:test');
const assert=require('node:assert/strict');
const {exec}=require('../server.js');

test('tracked exec helper returns stdout and stderr separately',async()=>{
  const result=await exec('/bin/sh',['-c','printf out; printf err >&2']);
  assert.deepEqual(result,{stdout:'out',stderr:'err'});
});

test('tracked exec helper preserves failure code and captured streams',async()=>{
  await assert.rejects(exec('/bin/sh',['-c','printf out; printf err >&2; exit 7']),error=>{
    assert.equal(error.code,7);
    assert.equal(error.stdout,'out');
    assert.equal(error.stderr,'err');
    return true;
  });
});
