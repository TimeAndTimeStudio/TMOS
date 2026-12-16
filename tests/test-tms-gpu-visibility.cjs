const test=require('node:test'), assert=require('node:assert/strict');
const fs=require('node:fs'),os=require('node:os'),path=require('node:path'),{spawnSync}=require('node:child_process');
test('GPU visibility patch scopes duplicate anchors to browser visibility, is repeatable, and fails before writing',()=>{
 const dir=fs.mkdtempSync(path.join(os.tmpdir(),'tms-visibility-'));
 try {
  const file=path.join(dir,'BUILD.gn');
  const dependency='    "//content/public/browser:browser_sources",';
  const source=`source_set("browser") {\n  visibility = [\n${dependency}\n  ]\n}\nsource_set("other") {\n  deps = [\n${dependency}\n  ]\n}\n`;
  fs.writeFileSync(file,source);
  const run=()=>spawnSync(process.execPath,[path.resolve('App/TMA/scripts/tms_gpu_visibility.cjs'),file],{encoding:'utf8'});
  assert.equal(run().status,0);
  const patched=fs.readFileSync(file,'utf8');
  assert.equal(patched.split('//tma:tma_shell').length,2);
  assert.equal(patched.split('source_set("other")')[1],source.split('source_set("other")')[1]);
  assert.equal(run().status,0);assert.equal(fs.readFileSync(file,'utf8'),patched);
  fs.writeFileSync(file,source.replace(dependency,'    "//unexpected:target",'));
  const invalid=fs.readFileSync(file,'utf8');
  assert.notEqual(run().status,0);assert.equal(fs.readFileSync(file,'utf8'),invalid);
 } finally {fs.rmSync(dir,{recursive:true,force:true});}
});
