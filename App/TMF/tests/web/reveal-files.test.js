import test from 'node:test';
import assert from 'node:assert/strict';
import { groupLaunchEntries, revealFiles } from '../../web/js/reveal-files.mjs';

test('external files are grouped by parent, directories stay directories, and duplicate files collapse', () => {
  assert.deepEqual(groupLaunchEntries([
    {path:'/music/a.mp3'}, {path:'/music/b.mp3'}, {path:'/music/a.mp3'},
    {path:'/photos',isDir:true}, {path:'/root.txt'},
  ]), [{folder:'/music',paths:['/music/a.mp3','/music/b.mp3']},
    {folder:'/photos',paths:[]}, {folder:'/',paths:['/root.txt']}]);
});

test('reveal materializes distant list rows, selects without preview, and scrolls/focuses the first target', () => {
  const entries=Array.from({length:500},(_,i)=>({path:`/files/${i}.txt`}));
  const calls=[], highlighted=[];
  revealFiles(['/files/420.txt','/files/350.txt'], {
    entries,
    materialize:i=>calls.push(['materialize',i]),
    select:(i,options)=>calls.push(['select',i,options]),
    element:i=>({classList:{add:name=>highlighted.push([i,name])},
      focus:options=>calls.push(['focus',i,options]),
      scrollIntoView:options=>calls.push(['scroll',i,options])}),
  });
  assert.deepEqual(calls[0],['materialize',420]);
  assert.deepEqual(calls.filter(c=>c[0]==='select'),[
    ['select',350,{toggle:false,suppressPreview:true}],
    ['select',420,{toggle:true,suppressPreview:true}],
  ]);
  assert.deepEqual(highlighted,[[350,'is-revealed'],[420,'is-revealed']]);
  assert.deepEqual(calls.at(-1),['scroll',350,{block:'center',inline:'nearest'}]);
});

test('missing files and empty requests do not open or select anything', () => {
  for(const paths of [[],['/gone']]) revealFiles(paths, {
    entries:[{path:'/present'}],
    materialize:()=>assert.fail(), select:()=>assert.fail(), element:()=>assert.fail(),
  });
});
