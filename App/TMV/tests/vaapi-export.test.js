'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { exportArgs } = require('../server.js');

test('TMV video exports upload frames to AMD VA-API and encode H.264 in hardware', () => {
  const args = exportArgs({
    args: ['-i', 'input.mp4'],
    graph: '[0:v]null[outv];anullsrc[aout]',
    fps: 60,
    remain: 5,
  }, 'output.mp4');
  const joined = args.join(' ');
  assert.ok(joined.includes('-vaapi_device /dev/dri/renderD128'));
  assert.ok(joined.includes('[outv]format=nv12,hwupload[outv_hw]'));
  assert.ok(joined.includes('-map [outv_hw]'));
  assert.ok(joined.includes('-c:v h264_vaapi -rc_mode CQP -qp 22'));
  assert.ok(joined.includes('-r 60'));
  assert.ok(!joined.includes('mpeg4'));
});
