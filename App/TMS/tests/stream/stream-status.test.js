import test from 'node:test';import assert from 'node:assert/strict';
import {isStreamActive,streamView}from'../../web/js/stream-status.js';
test('error and idle discard stale stream statistics and hide the overview',()=>{
 for(const state of ['error','idle']){const view=streamView({state,stats:{fps:60},target:'old stream',uptimeMs:40000});assert.equal(view.active,false);assert.equal(view.stats,null);assert.equal(view.target,null);assert.equal(view.uptimeMs,0);}
 for(const state of ['starting','live','stopping'])assert.equal(isStreamActive(state),true);
});
