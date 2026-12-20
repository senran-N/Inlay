const key='editorial:6',chunkSize=21845;
const partKey=(id:number)=>`${key}:${id}`;
type Store=Pick<typeof localStorage,'getItem'|'setItem'|'removeItem'|'length'|'key'>;
type Manifest={base:number[],delta:number[],length:number,change:number,prefix:number,suffix:number};

function manifest(store:Store):Manifest|null{
  const raw=store.getItem(key);
  if(raw===null)return null;
  const m=JSON.parse(raw);
  if(!m||!Array.isArray(m.base)||!Array.isArray(m.delta)||!m.base.length||m.base.length>=256||m.delta.length>=256||
     ![m.length,m.change,m.prefix,m.suffix].every(n=>Number.isSafeInteger(n)&&n>=0)||
     !m.length||m.prefix+m.suffix>m.length||m.prefix+m.suffix+m.change===0||
     (m.change===0)!==(m.delta.length===0))
    throw Error('稿件索引损坏');
  const ids=m.base.concat(m.delta);
  if(!ids.every((id:number)=>Number.isInteger(id)&&id>=0&&id<256)||
     new Set(m.base).size!==m.base.length||new Set(m.delta).size!==m.delta.length)
    throw Error('稿件分片索引损坏');
  return m;
}
export function readDrafts(store:Store){
  const m=manifest(store);
  if(!m)return null;
  function read(ids:number[],length:number){
    const text=ids.map(id=>{
      const part=store.getItem(partKey(id));
      if(!part)throw Error('稿件缺少分片');
      return part;
    }).join('');
    if(text.length!==length)throw Error('稿件长度不符');
    return text;
  }
  const a=read(m.base,m.length);
  if(!m.change&&m.prefix+m.suffix===a.length)return [a,a];
  const middle=read(m.delta,m.change);
  return [a,a.slice(0,m.prefix)+middle+a.slice(a.length-m.suffix)];
}

// Reclaim only unreferenced chunks, including writes interrupted in another session.
function prune(store:Store,active:Manifest|null){
  const keep=new Set(active?.base.concat(active.delta).map(partKey));
  for(let i=store.length-1;i>=0;i--){
    const name=store.key(i);
    if(name&&name.startsWith(key+':')&&!keep.has(name))store.removeItem(name);
  }
}
const isLowSurrogate=(n:number)=>n>=0xdc00&&n<=0xdfff;
function sharedEnds(a:string,b:string){
  if(a===b)return {prefix:a.length,suffix:0};
  const limit=Math.min(a.length,b.length);
  let prefix=0,suffix=0;
  while(prefix<limit&&a.charCodeAt(prefix)===b.charCodeAt(prefix))++prefix;
  if(isLowSurrogate(b.charCodeAt(prefix)))--prefix;
  while(suffix<limit-prefix&&a.charCodeAt(a.length-1-suffix)===b.charCodeAt(b.length-1-suffix))++suffix;
  if(isLowSurrogate(b.charCodeAt(b.length-suffix)))--suffix;
  return {prefix,suffix};
}
export function saveDrafts(store:Store,a:string,b:string){
  if(!a.length||!b.length)throw Error('稿件为空');
  let active=manifest(store);
  prune(store,active);
  const live=new Set(active?.base.concat(active.delta));
  let next=0;
  function write(text:string,start:number,end:number,old:number[]=[],source=old){
    const ids:number[]=[];
    function append(limit:number){
      while(start<limit){
        // At most three UTF-8 bytes per UTF-16 unit. Keep surrogate pairs together.
        let stop=Math.min(start+chunkSize,limit);
        if(isLowSurrogate(text.charCodeAt(stop)))--stop;
        if(stop<=start)throw Error('稿件含无效字符');
        const part=text.slice(start,stop);
        let id=old[ids.length];
        if(id===undefined||ids.includes(id)||store.getItem(partKey(id))!==part){
          while(live.has(next))++next;
          if(next>=256)throw Error('稿件分片过多，无法安全保存');
          id=next++;
          store.setItem(partKey(id),part);
        }
        ids.push(id);
        start=stop;
      }
    }
    // An insertion can shift many intact chunks. Search for a short prefix once
    // per chunk, then verify the entire match before sharing its key.
    for(const id of source){
      if(end-start<chunkSize-1)break;
      const part=store.getItem(partKey(id));
      if(!part||part.length<chunkSize-1||ids.includes(id))continue;
      const at=text.indexOf(part.slice(0,16),start);
      if(at<0||at+part.length>end||!text.startsWith(part,at))continue;
      append(at);
      ids.push(id);
      start=at+part.length;
    }
    append(end);
    return ids;
  }
  const {prefix,suffix}=sharedEnds(a,b);
  try{
    const base=write(a,0,a.length,active?.base);
    const delta=write(b,prefix,b.length-suffix,active?.delta,base);
    const m={base,delta,length:a.length,change:b.length-prefix-suffix,prefix,suffix};
    if(base.length>=256||delta.length>=256)throw Error('稿件分片过多，无法安全保存');
    store.setItem(key,JSON.stringify(m));
    active=m;
  }finally{
    // Cleanup cannot undo the commit. Retry it before the next save.
    try{prune(store,active);}catch{}
  }
}
