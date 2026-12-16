const test=require('node:test'),assert=require('node:assert/strict');
const fs=require('node:fs'),os=require('node:os'),path=require('node:path'),{spawnSync}=require('node:child_process');
test('image verifier accepts the real DRM device group and rejects missing broker hardening',()=>{
 const root=path.resolve(__dirname,'..');
 const verifier=fs.readFileSync(path.join(root,'build/verify-usb.sh'),'utf8');
 const start=verifier.indexOf("grep -Eq '^CapabilityBoundingSet=");
 const end=verifier.indexOf('verify_advance packages 2',start);
 assert.ok(start>=0&&end>start);
 const check=verifier.slice(start,end);
 const unit=fs.readFileSync(path.join(root,'runtime/config/tms-kms/tms-kms-broker.service'),'utf8');
 const dir=fs.mkdtempSync(path.join(os.tmpdir(),'kms-unit-verify-'));
 try {
  const file=path.join(dir,'broker.service');
  const run=value=>{fs.writeFileSync(file,value);return spawnSync('bash',['-c',check],{env:{...process.env,kms_unit:file},encoding:'utf8'});};
  assert.equal(run(unit).status,0);
  for(const value of ['NoNewPrivileges=yes','ProtectSystem=strict','DevicePolicy=closed','PrivateDevices=no','DeviceAllow=char-drm rw'])
   assert.notEqual(run(unit.replace(value,'')).status,0,value);
  assert.notEqual(run(unit.replace('CAP_CHOWN CAP_SYS_ADMIN','CAP_CHOWN')).status,0);
  assert.notEqual(run(unit.replace('DeviceAllow=char-drm rw','DeviceAllow=/dev/dri/card* rw')).status,0);
 } finally {fs.rmSync(dir,{recursive:true,force:true});}
});
