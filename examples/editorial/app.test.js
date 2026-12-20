import {test,expect} from 'inlay:test';
import {createDocument,openDocument} from 'inlay:rich';
import {readDrafts,saveDrafts} from './drafts';
export {render} from './app.tsx';

test('edit offline in two replicas then reconnect',async t=>{
  await t.settle();await t.click({id:'page1'});await t.settle();
  await t.click({id:'network'});await t.settle();
  await t.click({id:'draft0'});await t.key('Home',{ctrl:true});await t.type(null,'A');await t.settle();
  expect((await t.get({id:'consistency'})).label).toContain('有待合并');
  await t.click({id:'page2'});await t.settle();await t.click({id:'draft1'});
  await t.key('Home',{ctrl:true});await t.type(null,'B');await t.settle();
  await t.click({id:'network'});await t.settle();
  expect((await t.get({id:'consistency'})).label).toContain('内容一致');
  const value=(await t.get({id:'draft1'})).value;
  expect(value).toContain('A');expect(value).toContain('B');
  await t.click({id:'page1'});await t.settle();expect((await t.get({id:'draft0'})).value).toBe(value);
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});

test('save both archives with undo history',async t=>{
  const a=createDocument('lin','字'.repeat(21800)+'😀'.repeat(100));
  const b=createDocument('su','β');
  a.replace(1,1,'X');b.replace(0,0,'🎵');
  const values=[a.serialize(),b.serialize()];
  saveDrafts(localStorage,...values);
  const restored=readDrafts(localStorage);
  expect(restored[0]===values[0]&&restored[1]===values[1]).toBeTruthy();
  const copy=openDocument('lin',restored[0]);copy.undo();expect(copy.text[1]).toBe('字');
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});

test('share offline text, retry interrupted saves and release unused chunks',async t=>{
  const map=new Map(),encoder=new TextEncoder(),buffer=new Uint8Array(65536);
  const interrupt=Error('interrupted');
  // Packaged snapshots use 44 fixed bytes and 8 length bytes per key/value pair.
  let size=44,peak=size,writes=0,fail;
  const store={get length(){return map.size;},key:i=>[...map.keys()][i],getItem:k=>map.get(k)?.text??null,
    setItem(k,text){
      if(++writes===fail||k===fail)throw interrupt;
      const {read,written}=encoder.encodeInto(text,buffer);
      expect(text.isWellFormed()&&read===text.length).toBeTruthy();
      const bytes=8+encoder.encode(k).length+written;
      size+=bytes-(map.get(k)?.bytes??0);
      peak=Math.max(peak,size);
      map.set(k,{text,bytes});
    },removeItem(k){
      if(fail==='cleanup')throw interrupt;
      ++writes;size-=map.get(k).bytes;map.delete(k);
    }};
  const check=(a,b)=>{
    const pair=readDrafts(store);
    expect(pair[0]===a&&pair[1]===b).toBeTruthy();
  };
  expect(readDrafts(store)===null).toBeTruthy();
  const head='字'.repeat(21844),tail='中'.repeat(1024);
  const a=head+'😀🐈'+tail,b=head+'😁🀈'+tail,bytes=3*(head.length+tail.length)+8;
  saveDrafts(store,a,b);check(a,b);
  expect(size<bytes+512).toBeTruthy();
  for(const at of [2,'editorial:6']){
    fail=at;writes=0;
    let error;
    try{saveDrafts(store,b,a);}catch(e){error=e;}
    expect(error===interrupt).toBeTruthy();check(a,b);
  }
  fail=undefined;
  saveDrafts(store,b,a);check(b,a);
  expect(peak<bytes+4096).toBeTruthy();
  fail='cleanup';
  saveDrafts(store,'短','短');check('短','短');
  expect(size>bytes).toBeTruthy();
  fail=undefined;
  saveDrafts(store,'短','短');check('短','短');
  expect(size<512).toBeTruthy();
  saveDrafts(store,a+'x','B'+a+'y');check(a+'x','B'+a+'y');
  expect(size<bytes+4096).toBeTruthy();
  const missing=[...map.keys()].find(k=>store.getItem(k).includes('🐈'));
  expect(map.delete(missing)).toBeTruthy();
  writes=0;
  let failed=false;
  try{readDrafts(store);}catch{failed=true;}
  expect(failed&&writes===0).toBeTruthy();
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});
