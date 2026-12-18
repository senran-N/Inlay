// An operation log over immutable character identities. A later insert at a
// boundary precedes older children. Concurrent siblings use the actor as tie
// breaker. Undo changes the visibility of one's own operation, not its children.
const check=(v,why)=>{if(!v)throw RangeError(why)};
const actorOK=s=>typeof s==='string' && /^[a-zA-Z0-9._-]{1,64}$/.test(s);
const idOK=s=>typeof s==='string' && /^[a-zA-Z0-9._-]{1,64}:[1-9]\d*:(0|[1-9]\d*)$/.test(s) &&
    Number.isSafeInteger(Number(s.split(':')[2])+1);
const key=o=>o.actor+':'+o.clock;
const compare=(a,b)=>a.clock-b.clock || (a.actor===b.actor?0:a.actor<b.actor?-1:1);
const own=(o,k)=>Object.prototype.hasOwnProperty.call(o,k);
const blocks=['paragraph','title','heading','quote','bullet','ordered','code','task','done'];
const boolMarks=['bold','italic','underline','strikethrough','code'];
const safeLink=v=>typeof v==='string' && /^(https?:\/\/|mailto:)[^\s<>"']+$/i.test(v);
const chars=s=>Array.from(s);
const validText=s=>typeof s==='string'&&!/[\u0000\ud800-\udfff]/u.test(s);
const copy=v=>JSON.parse(JSON.stringify(v));
function attributes(attrs){
    check(attrs && typeof attrs==='object' && !Array.isArray(attrs),'Expected formatting object');
    const clean={};
    for(const k of Object.keys(attrs).sort()){
        const v=attrs[k];
        const valid=boolMarks.includes(k)?typeof v==='boolean':k==='block'?blocks.includes(v):
            (k==='color'||k==='highlight')?typeof v==='string'&&/^#[0-9a-f]{6}$/i.test(v):k==='link'?safeLink(v):
            k==='image'?typeof v==='string' && /^(?:[\w.-]+\/)*[\w.-]+\.(png|jpe?g|webp)$/i.test(v)&&!v.includes('..'):
            k==='embed'?actorOK(v):k==='table'?Array.isArray(v)&&v.length&&v.every(r=>Array.isArray(r)&&r.length&&r.length===v[0].length&&r.every(validText)):false;
        check(valid||(v===null&&[...boolMarks,'block','color','highlight','link','image','embed','table'].includes(k)),'Invalid document attribute: '+k);
        clean[k]=k==='table'&&v?copy(v):v;
    }
    return clean;
}
const schema=3;
const clockOK=n=>Number.isSafeInteger(n)&&n>0&&n<Number.MAX_SAFE_INTEGER;
function validate(o){
    check(o && actorOK(o.actor) && clockOK(o.clock),'Invalid operation id');
    const base={actor:o.actor,clock:o.clock,kind:o.kind};
    const prior=id=>id==='root'||(idOK(id)&&Number(id.split(':')[1])<o.clock);
    if(o.kind==='toggle'){
        check(clockOK(o.target)&&o.target<o.clock&&typeof o.enabled==='boolean','Invalid undo');
        return {...base,target:o.target,enabled:o.enabled};
    }
    check(o.kind==='replace'||o.kind==='format','Unknown rich operation');
    check(Array.isArray(o.ranges),'Expected character intervals');
    const ranges=o.ranges.map(ref=>{
        check(Array.isArray(ref)&&ref.length===2&&prior(ref[0])&&Number.isSafeInteger(ref[1])&&ref[1]>0&&
            (ref[0]==='root'?o.kind==='format'&&ref[1]===1:Number.isSafeInteger(Number(ref[0].split(':')[2])+ref[1])),
            'Invalid character interval');
        return [ref[0],ref[1]];
    });
    if(o.kind==='format'){
        const format=attributes(o.format);
        check(ranges.length&&Object.keys(format).length,'Empty format operation');
        check(!format.table&&!format.embed&&!format.image,'Use insertObject for an embedded object');
        if(ranges.some(([id])=>id==='root'))check(own(format,'block'),'Root requires a paragraph type');
        return {...base,ranges,format};
    }
    check(prior(o.after),'Forward or cyclic insertion');
    check(Array.isArray(o.runs),'Expected replacement runs');
    const runs=o.runs.map(r=>{
        check(r&&validText(r.text)&&r.text.length,'Invalid text run');
        const marks=attributes(r.marks);
        const count=['table','image','embed'].filter(k=>marks[k]).length;
        check(!count||(count===1&&r.text==='\ufffc'),'Objects must occupy one replacement character');
        return {text:r.text,marks};
    });
    const op={...base,ranges,after:o.after,runs};
    if(own(o,'paragraph')){
        const p=o.paragraph;
        check(p && prior(p.id) && blocks.includes(p.type),'Invalid paragraph patch');
        op.paragraph={id:p.id,type:p.type};
    }
    return op;
}
// Immutable runs own their offsets. A projected piece records only its start
// in each coordinate system, even after an insertion at the very beginning.
const runIndexes=new WeakMap();
function runIndex(r){
    let index=runIndexes.get(r);
    if(index)return index;
    if(r.text.length>=256&&typeof __inlay_rich_offsets==='function'){
        const data=__inlay_rich_offsets(r.text),length=data[0],byte=data[1];
        let cursor=2;
        const column=()=>{const start=cursor;cursor+=length+1;return data.subarray(start,cursor);};
        const utf8=byte===length?null:column(),utf16=r.text.length===length?null:column();
        index={utf8,utf16,length,byte,breaks:data.subarray(cursor)};
        runIndexes.set(r,index);
        return index;
    }
    const text=r.text,breaks=[];
    const ascii=!/[^\x00-\x7f]/.test(text);
    const utf8=ascii?null:new Uint32Array(text.length+1);
    const utf16=/[\ud800-\udbff]/.test(text)?new Uint32Array(text.length+1):null;
    let length=0,byte=0;
    if(ascii){
        for(let i=text.indexOf('\n');i>=0;i=text.indexOf('\n',i+1))breaks.push(i);
        length=byte=text.length;
    }else{
        for(let i=0;i<text.length;){
            const cp=text.codePointAt(i);
            if(cp===10)breaks.push(length);
            byte+=cp<128?1:cp<2048?2:cp<65536?3:4;
            i+=cp>65535?2:1;
            utf8[++length]=byte;if(utf16)utf16[length]=i;
        }
    }
    index={utf8,utf16,length,breaks,byte};
    runIndexes.set(r,index);
    return index;
}
function offsetAt(view,i,unit){
    if(i===view.length)return unit?view.text.length:view.bytes;
    const p=view.pieces[pieceIndex(view,i)],table=unit?p.index.utf16:p.index.utf8;
    const delta=i-p.start;
    return (unit?p.unit:p.byte)+(table?table[p.begin+delta]-table[p.begin]:delta);
}
function indexAtOffset(view,n,unit){
    check(Number.isSafeInteger(n)&&n>=0,'Invalid text offset');
    if(n>=(unit?view.text.length:view.bytes))return view.length;
    const list=view.pieces;
    let lo=0,hi=list.length;
    while(lo+1<hi){const mid=(lo+hi)>>1;if((unit?list[mid].unit:list[mid].byte)<=n)lo=mid;else hi=mid;}
    const p=list[lo],table=unit?p.index.utf16:p.index.utf8;
    const delta=n-(unit?p.unit:p.byte);
    if(!table)return p.start+delta;
    const target=table[p.begin]+delta;
    lo=p.begin;hi=p.begin+p.end-p.start;
    while(lo+1<hi){const mid=(lo+hi)>>1;if(table[mid]<=target)lo=mid;else hi=mid;}
    return p.start+lo-p.begin;
}
function project(ops){
    const ordered=[...ops.values()].sort(compare),disabled=new Set();
    const children=new Map(),events=new Map();
    let first='paragraph';
    // Split at the boundaries of edits. Never expand a peer's interval into
    // per-character entries. Nested and crossing ranges retain clock order.
    function event(prefix,i){
        if(!events.has(prefix))events.set(prefix,new Map());
        const points=events.get(prefix);
        if(!points.has(i))points.set(i,{i,add:[],drop:[]});
        return points.get(i);
    }
    function effect(ref,op){
        const [id,count]=ref;
        if(id==='root'){first=op.format.block||'paragraph';return;}
        const colon=id.lastIndexOf(':'),prefix=id.slice(0,colon+1),i=Number(id.slice(colon+1));
        event(prefix,i).add.push(op);event(prefix,i+count).drop.push(op);
    }
    for(const o of ordered)if(o.kind==='toggle'){
        const target=o.actor+':'+o.target;
        if(o.enabled)disabled.delete(target);else disabled.add(target);
    }
    for(const o of ordered){
        if(o.kind==='toggle')continue;
        const enabled=!disabled.has(key(o));
        if(enabled){
            for(const ref of o.ranges)effect(ref,o);
            if(o.paragraph)effect([o.paragraph.id,1],{actor:o.actor,clock:o.clock,format:{block:o.paragraph.type}});
        }
        if(o.kind!=='replace'||!o.runs.length)continue;
        if(!children.has(o.after))children.set(o.after,[]);
        children.get(o.after).push({prefix:key(o)+':',runs:o.runs,enabled,run:0,offset:0,index:0,line:0});
    }
    // A child appears immediately *after* its anchor, even if the anchor is
    // deleted or undone. The location of the anchor precedes all its children.
    for(const [id,list] of children)if(id!=='root'){
        const colon=id.lastIndexOf(':');
        event(id.slice(0,colon+1),Number(id.slice(colon+1))+1).children=list;
    }
    const locations=new Map(),pieces=[],chunks=[];
    let bytes=0,units=0;
    const lines=[{start:0,type:first,id:'root'}];
    let length=0;
    const stack=[...(children.get('root')||[])];
    while(stack.length){
        const a=stack[stack.length-1];
        if(!a.edges){
            a.edges=[...(events.get(a.prefix)?.values()||[])].sort((x,y)=>x.i-y.i);
            a.edge=0;a.active=new Map();a.visible=a.enabled;
            locations.set(a.prefix,[]);
        }
        const point=a.edges[a.edge];
        if(point?.i===a.index){
            ++a.edge;
            for(const op of point.drop){
                const n=a.active.get(op);
                if(n===1)a.active.delete(op);else a.active.set(op,n-1);
            }
            for(const op of point.add)a.active.set(op,(a.active.get(op)||0)+1);
            a.visible=a.enabled;a.patch=null;
            for(const op of [...a.active.keys()].sort(compare)){
                if(!op.format){a.visible=false;break;}
                a.patch={...a.patch,...op.format};
            }
            if(point.children)for(const child of point.children)stack.push(child);
            continue;
        }
        if(a.run===a.runs.length){stack.pop();continue;}
        const r=a.runs[a.run];
        if(a.offset===runIndex(r).length){++a.run;a.offset=0;a.line=0;continue;}
        const at=a.index,visible=a.visible,marks=a.patch?{...r.marks,...a.patch}:r.marks;
        const start=length,begin=a.offset,index=runIndex(r);
        const until=point?Math.min(index.length,begin+point.i-at):index.length;
        if(visible){

            length+=until-begin;
            while(a.line<index.breaks.length && index.breaks[a.line]<until){
                const n=index.breaks[a.line++]-begin;
                if(n>=0)lines.push({start:start+n+1,type:marks.block||'paragraph',id:a.prefix+(at+n)});
            }
            const left=index.utf16?index.utf16[begin]:begin,right=index.utf16?index.utf16[until]:until;
            chunks.push(r.text.slice(left,right));
            pieces.push({prefix:a.prefix,at,start,end:length,marks,begin,index,unit:units,byte:bytes});
            units+=right-left;
            bytes+=index.utf8?index.utf8[until]-index.utf8[begin]:until-begin;
        }
        a.index+=until-begin;a.offset=until;
        locations.get(a.prefix).push({at,limit:a.index,start,end:length});
    }
    function locate(id){
        if(id==='root')return 0;
        const at=id.lastIndexOf(':'),i=Number(id.slice(at+1)),list=locations.get(id.slice(0,at+1));
        if(!list)return;
        let lo=0,hi=list.length;
        while(lo<hi){const mid=(lo+hi)>>1;if(list[mid].limit<=i)lo=mid+1;else hi=mid;}
        const p=list[lo];if(p)return Math.min(p.end,p.start+i-p.at+1);
    }
    return {pieces,length,locate,first,lines,text:chunks.join(''),bytes};
}
function pieceIndex(v,i){
    let lo=0,hi=v.pieces.length;
    while(lo<hi){const mid=(lo+hi)>>1;if(v.pieces[mid].end<=i)lo=mid+1;else hi=mid;}
    return lo;
}
function marksOf(v,i){return i<0?{}:v.pieces[pieceIndex(v,i)]?.marks||{};}
function paragraphIndex(v,i){
    let lo=0,hi=v.lines.length;
    while(lo+1<hi){const mid=(lo+hi)>>1;if(v.lines[mid].start<=i)lo=mid;else hi=mid;}
    return lo;
}
function cleanMarks(m){
    const result={};
    for(const k of Object.keys(m).sort())if(k!=='block'&&m[k]!==null&&m[k]!==false)result[k]=m[k];
    return result;
}
function sliceBlocks(v,from,to){
    const blocks=[{type:v.lines[paragraphIndex(v,from)].type,runs:[]}];
    let last='',runs=blocks[0].runs;
    for(let j=pieceIndex(v,from);j<v.pieces.length&&v.pieces[j].start<to;++j){
        const p=v.pieces[j],m=cleanMarks(p.marks),key=JSON.stringify(m);
        const text=v.text.slice(offsetAt(v,Math.max(from,p.start),true),offsetAt(v,Math.min(to,p.end),true));
        for(const chunk of text.split(/([\n\ufffc])/)){
            if(!chunk)continue;
            if(chunk==='\n'){runs=[];blocks.push({type:p.marks.block||'paragraph',runs});last='';continue;}
            if(last===key&&chunk!=='\ufffc')runs[runs.length-1].text+=chunk;
            else runs.push({text:chunk,marks:m});
            last=chunk==='\ufffc'?'':key;
        }
    }
    return blocks;
}
function flatten(blocks){
    const runs=[];
    blocks.forEach((b,i)=>{
        if(i)runs.push({text:'\n',marks:{block:b.type}});
        for(const r of b.runs)runs.push(r);
    });
    return runs;
}
const internals=new WeakMap();
export function createDocument(actor,initial=''){
    check(actorOK(actor)&&actor!=='seed'&&validText(initial),'Invalid replica or initial text');
    const log=new Map(),undo=[],redo=[],peers=new Map(),listeners=new Set();
    let clock=0,view=null,version=0,revision=0;
    const current=()=>view||(view=project(log));
    const localEvents=new Set();
    function range(from,to){
        check(Number.isInteger(from)&&Number.isInteger(to)&&from>=0&&from<=to&&to<=current().length,'Selection outside document');
        const ids=[],v=current();
        if(from===to)return ids;
        for(let j=pieceIndex(v,from);j<v.pieces.length&&v.pieces[j].start<to;++j){
            const p=v.pieces[j];
            const begin=Math.max(p.start,from),count=Math.min(p.end,to)-begin;
            const first=p.prefix+(begin-p.start+p.at);
            ids.push([first,count]);
        }
        return ids;
    }
    function boundary(i){range(i,i);return i===0?'root':range(i-1,i)[0][0];}
    function changed(content=true){if(content){view=null;++revision;}++version;for(const f of [...listeners])f(content);}
    function receive(batch){
        check(Array.isArray(batch),'Expected operations');
        const added=new Map();
        for(const raw of batch){
            const o=validate(raw), id=key(o), prior=log.get(id)||added.get(id);
            if(prior){check(JSON.stringify(prior)===JSON.stringify(o),'Replica clock collision: '+id);continue;}
            added.set(id,o);
        }
        for(const [id,o] of added){clock=Math.max(clock,o.clock);log.set(id,o);}
        if(added.size){
            if([...added.values()].some(o=>o.actor===actor))recover();
            changed();
        }
        return added.size;
    }
    function local(data,from=0,to=0){
        const o=validate({...data,actor,clock:clock+1});
        const v=current();
        if(o.kind==='replace'&&o.runs.length){
            const added=o.runs.reduce((n,r)=>n+runIndex(r).byte,0);
            check(v.bytes+added-offsetAt(v,to,false)+offsetAt(v,from,false)<1048576,
                'Input limit: split the document before inserting more text');
        }
        log.set(key(o),o);clock=o.clock;
        if(o.kind!=='toggle'){undo.push(clock);redo.length=0;}
        else {const source=o.enabled?redo:undo,target=o.enabled?undo:redo;target.push(source.pop());}
        changed();
        for(const fn of [...localEvents])fn(o);
        return copy(o);
    }
    if(initial)receive([{actor:'seed',clock:1,kind:'replace',after:'root',ranges:[],runs:[{text:initial,marks:{}}]}]);
    function recover(){
        undo.length=redo.length=0;
        for(const o of [...log.values()].sort(compare))if(o.actor===actor){
            if(o.kind!=='toggle'){undo.push(o.clock);redo.length=0;continue;}
            const source=o.enabled?redo:undo, target=o.enabled?undo:redo;
            if(source[source.length-1]===o.target)target.push(source.pop());
        }
    }
    const doc={
        actor,get text(){return current().text},get length(){return current().length},get version(){return version},get revision(){return revision},
        get canUndo(){return !!undo.length},get canRedo(){return !!redo.length},
        subscribe(fn){listeners.add(fn);return ()=>{listeners.delete(fn);};},
        unitAt(i){range(i,i);return offsetAt(current(),i,true);},
        indexFromUnit(n){return indexAtOffset(current(),n,true);},
        byteAt(i){range(i,i);return offsetAt(current(),i,false);},
        indexAt(byte){return indexAtOffset(current(),byte,false);},
        paragraph(i){
            range(i,i);const v=current(),at=paragraphIndex(v,i),line=v.lines[at];
            return {start:line.start,end:at+1<v.lines.length?v.lines[at+1].start-1:v.length,type:line.type,index:at};
        },
        selectionMarks(from,to){
            range(from,from);range(to,to);check(from<=to,'Reversed selection');
            const v=current();
            if(from===to){
                const line=v.lines[paragraphIndex(v,from)];
                return copy(cleanMarks(marksOf(v,from>line.start?from-1:from)));
            }
            let shared;
            for(let j=pieceIndex(v,from);j<v.pieces.length&&v.pieces[j].start<to;++j){
                const p=v.pieces[j];
                if(/^\n+$/.test(v.text.slice(offsetAt(v,Math.max(from,p.start),true),offsetAt(v,Math.min(to,p.end),true))))continue;
                if(!shared)shared=cleanMarks(p.marks);
                else for(const k in shared)if(shared[k]!==p.marks[k])delete shared[k];
            }
            return copy(shared||{});
        },
        copy(from,to){
            range(from,from);range(to,to);check(from<=to,'Reversed selection');
            const v=current(),selected=sliceBlocks(v,from,to);
            return {text:v.text.slice(offsetAt(v,from,true),offsetAt(v,to,true)),html:toHTML(selected),runs:copy(flatten(selected))};
        },
        replaceRuns(from,to,runs,firstBlock){
            check(Array.isArray(runs)&&runs.every(r=>r&&validText(r.text)),'Invalid formatted runs');
            const data={kind:'replace',ranges:range(from,to),after:boundary(from),runs};
            if(firstBlock){
                const v=current(),line=v.lines[paragraphIndex(v,from)];
                if(from===line.start && (to>=doc.paragraph(from).end || runs.some(r=>r.text.includes('\n'))))
                    data.paragraph={id:line.id,type:firstBlock};
            }
            return local(data,from,to);
        },
        pasteHTML(from,to,html){
            const blocks=parseHTML(html);check(blocks.some(b=>b.runs.length)||blocks.length>1,'Empty HTML fragment');
            return doc.replaceRuns(from,to,flatten(blocks),blocks[0].type);
        },
        replaceMarkdown(from,to,md){
            const blocks=fromMarkdown('fragment',md).blocks();
            return doc.replaceRuns(from,to,flatten(blocks),blocks[0].type);
        },
        clear(from,to){
            return doc.format(from,to,{bold:false,italic:false,underline:false,strikethrough:false,code:false,link:null,color:null,highlight:null});
        },
        search(query,caseSensitive=false){
            if(!query)return [];
            const re=new RegExp(query.replace(/[.*+?^${}()|[\]\\]/g,'\\$&'),caseSensitive?'gu':'giu'),v=current();
            const found=[];
            for(const m of v.text.matchAll(re))found.push({from:indexAtOffset(v,m.index,true),to:indexAtOffset(v,m.index+m[0].length,true)});
            return found;
        },
        resolve(cursor){
            const v=current();return {actor:cursor.actor,anchor:v.locate(cursor.anchor),head:v.locate(cursor.head)};
        },
        marksAt(i){return copy(marksOf(current(),i));},
        replace(from,to,text,marks={}){
            check(validText(text),'Invalid replacement text');
            return doc.replaceRuns(from,to,text?[{text,marks}]:[]);
        },
        format(from,to,attrs){check(to>from,'Select text to format');return local({kind:'format',ranges:range(from,to),format:attrs});},
        block(from,to,type){
            range(from,from);range(to,to);check(from<=to,'Reversed selection');const ids=[],v=current();
            for(let j=paragraphIndex(v,from);j<v.lines.length;++j){
                const line=v.lines[j];if(line.start>=to&&line.start>from)break;
                ids.push([line.id,1]);
            }
            return local({kind:'format',ranges:ids,format:{block:type}});
        },
        insertObject(at,kind,value){check(['image','table','embed'].includes(kind),'Unknown embed');return doc.replace(at,at,'\ufffc',{[kind]:value});},
        undo(){if(!undo.length)return;return local({kind:'toggle',target:undo[undo.length-1],enabled:false});},
        redo(){if(!redo.length)return;return local({kind:'toggle',target:redo[redo.length-1],enabled:true});},
        receive,operations(){return copy([...log.values()].sort(compare));},
        serialize(){return JSON.stringify({schema,operations:[...log.values()].sort(compare)});},
        cursor(anchor,head=anchor){return {actor,anchor:boundary(anchor),head:boundary(head)};},
        presence(p){
            check(actorOK(p.actor)&&[p.anchor,p.head].every(x=>x==='root'||idOK(x)),'Invalid cursor');
            const old=peers.get(p.actor);
            if(old?.anchor===p.anchor && old.head===p.head)return;
            peers.set(p.actor,{...p});changed(false);
        },
        leave(id){if(peers.delete(id))changed(false);},
        cursors(){const v=current();return [...peers.values()].map(p=>({actor:p.actor,anchor:v.locate(p.anchor),head:v.locate(p.head)}));},
        blocks(){
            const v=current();if(!v.blocks)v.blocks=sliceBlocks(v,0,v.length);
            return copy(v.blocks);
        },
        html(){return toHTML(doc.blocks());},markdown(){return toMarkdown(doc.blocks());}
    };
    internals.set(doc,{current,log,localEvents});
    return doc;
}
export function openDocument(actor,json){
    const snapshot=JSON.parse(json);
    check(snapshot?.schema===schema,'Unsupported rich document schema; expected '+schema);
    const doc=createDocument(actor);doc.receive(snapshot.operations);return doc;
}
const esc=s=>String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');
const decode=s=>s.replace(/&(#x[0-9a-f]+|#\d+|quot|amp|apos|lt|gt|nbsp);/gi,(_,name)=>{
    if(name[0]==='#'){
        const code=name[1].toLowerCase()==='x'?parseInt(name.slice(2),16):Number(name.slice(1));
        check(code>0&&code<=0x10ffff&&!(code>=0xd800&&code<=0xdfff),'Invalid HTML scalar');
        return String.fromCodePoint(code);
    }
    return {quot:'"',amp:'&',apos:"'",lt:'<',gt:'>',nbsp:'\u00a0'}[name.toLowerCase()];
});
const tags={paragraph:'p',title:'h1',heading:'h2',quote:'blockquote',code:'pre',bullet:'ul',ordered:'ol'};
const inline={bold:'strong',italic:'em',underline:'u',strikethrough:'s',code:'code'};
const invert=o=>Object.fromEntries(Object.entries(o).map(([a,b])=>[b,a]));
function htmlRun({text,marks:m}){
    let str=esc(text);
    if(m.image)str='<img src="'+esc(m.image)+'">';
    if(m.table||m.embed)str='<span data-object="'+encodeURIComponent(JSON.stringify(m.table?{table:m.table}:{embed:m.embed}))+'">&#xfffc;</span>';
    for(const k of Object.keys(inline))if(m[k])str='<'+inline[k]+'>'+str+'</'+inline[k]+'>';
    if(m.color||m.highlight){
        const css=[m.color?'color:'+m.color:'',m.highlight?'background-color:'+m.highlight:''].filter(Boolean).join(';');
        str='<span style="'+css+'">'+str+'</span>';
    }
    if(m.link)str='<a href="'+esc(m.link)+'">'+str+'</a>';
    return str;
}
function toHTML(blocks){
    const out=[];
    for(let i=0;i<blocks.length;){
        const b=blocks[i],task=b.type==='task'||b.type==='done',t=task?'ul':tags[b.type];
        if(t==='ol'||t==='ul'){
            const items=[];
            while(i<blocks.length){
                const item=blocks[i],checklist=item.type==='task'||item.type==='done';
                if((checklist?'ul':tags[item.type])!==t)break;
                items.push('<li'+(checklist?' data-checked="'+(item.type==='done')+'"':'')+'>'+item.runs.map(htmlRun).join('')+'</li>');++i;
            }
            out.push('<'+t+'>'+items.join('')+'</'+t+'>');
        }else{out.push('<'+t+'>'+b.runs.map(htmlRun).join('')+'</'+t+'>');++i;}
    }
    return out.join('\n');
}
const prefixes={paragraph:'',title:'# ',heading:'## ',quote:'> ',task:'- [ ] ',done:'- [x] ',bullet:'- ',ordered:'1. ',code:'    '};
function toMarkdown(blocks){
    let count=0;
    return blocks.map(b=>{
        if(b.type!=='ordered')count=0;
        const prefix=b.type==='ordered'?`${++count}. `:prefixes[b.type];
        return prefix+b.runs.map(r=>{
            const m=r.marks,keys=Object.keys(m);
            if(keys.length>1||m.color||m.highlight||m.underline||m.table||m.embed||m.image||
                (keys.length&&/[\\*_~`\[\]<>#()>-]/.test(r.text))||(m.link&&/[()]/.test(m.link)))return htmlRun(r);
            const t=r.text.replace(/[\\*_~`\[\]<>#()>-]/g,'\\$&');
            if(m.link)return '['+t+']('+m.link+')';
            const mark=m.bold?'**':m.italic?'_':m.strikethrough?'~~':m.code?'`':'';
            return mark+t+mark;
        }).join('');
    }).join('\n');
}
function fromBlocks(actor,blocks){
    const ops=[];let clock=0;
    if(blocks[0]&&blocks[0].type!=='paragraph')ops.push({actor:'seed',clock:++clock,kind:'format',ranges:[['root',1]],format:{block:blocks[0].type}});
    const runs=flatten(blocks);
    if(runs.length)ops.push({actor:'seed',clock:++clock,kind:'replace',after:'root',ranges:[],runs});
    const doc=createDocument(actor);doc.receive(ops);return doc;
}
function cssMarks(css){
    const out={};
    for(const kv of css.split(';')){
        if(!kv.trim())continue;
        const colon=kv.indexOf(':'),key=kv.slice(0,colon).trim().toLowerCase(),value=kv.slice(colon+1).trim();
        check(colon>0,'Malformed inline style');
        if(key==='font-weight')out.bold=value==='bold'||Number(value)>=600;
        else if(key==='font-style')out.italic=value==='italic'||value==='oblique';
        else if(key==='text-decoration'||key==='text-decoration-line'){
            out.underline=value.includes('underline');out.strikethrough=value.includes('line-through');
        }else if(key==='color'||key==='background-color'){
            const rgb=value.match(/^rgb\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)$/i);
            const c=rgb?'#'+rgb.slice(1).map(x=>Number(x).toString(16).padStart(2,'0')).join(''):value;
            out[key==='color'?'color':'highlight']=c;
        }else check(['font-family','font-size','white-space','line-height','letter-spacing'].includes(key),'Unsupported inline style');
    }
    return attributes(out);
}
// Only inert text, validated local assets and allowlisted marks enter the model.
function inlineHTML(s){
    const runs=[],stack=[],names={...invert(inline),b:'bold',i:'italic',del:'strikethrough',strike:'strikethrough'};
    let marks={};
    for(const part of s.split(/(<[^>]*>)/g)){
        if(!part)continue;
        if(!part.startsWith('<')){runs.push({text:decode(part),marks});continue;}
        if(/^<br\s*\/?>$/i.test(part)){runs.push({text:'\n',marks:{}});continue;}
        const end=part.match(/^<\/(\w+)>$/i);
        if(end){const prev=stack.pop();check(prev&&prev.tag===end[1].toLowerCase(),'Mismatched inline tag');marks=prev.marks;continue;}
        const tag=part.match(/^<(strong|b|em|i|s|del|strike|code|u|span|a|img)((?:\s+[\w-]+\s*=\s*(?:"[^"]*"|'[^']*'))*)\s*\/?>$/i);
        check(tag,'Unsupported or unsafe inline markup');
        const name=tag[1].toLowerCase(),attrs=Object.create(null);
        for(const m of tag[2].matchAll(/([\w-]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g)){
            const k=m[1].toLowerCase();
            check(!own(attrs,k)&&['href','src','style','alt','title','data-object','rel','target'].includes(k),'Unknown inline attribute');
            attrs[k]=decode(m[2]??m[3]);
        }
        if(name==='img'){
            check(attrs.src,'Missing image asset');runs.push({text:'\ufffc',marks:{...marks,...attributes({image:attrs.src})}});continue;
        }
        const attr=names[name]?{[names[name]]:true}:name==='a'?{link:attrs.href}:{};
        if(attrs['data-object']){
            const obj=attributes(JSON.parse(decodeURIComponent(attrs['data-object'])));
            check(name==='span' && (obj.table||obj.embed),'Invalid embedded object');Object.assign(attr,obj);
        }
        stack.push({tag:name,marks});marks={...marks,...attributes(attr),...cssMarks(attrs.style||'')};
    }
    check(!stack.length,'Unclosed inline tag');return runs;
}
function parseHTML(html){
    check(typeof html==='string'&&validText(html),'Invalid HTML text');
    const out=[],names={...invert(tags),div:'paragraph',h3:'heading'};let at=0;
    for(const m of html.matchAll(/<(p|div|h1|h2|h3|blockquote|pre|ul|ol)>([\s\S]*?)<\/\1>/gi)){
        check(!html.slice(at,m.index).trim(),'Unsupported HTML block');at=m.index+m[0].length;
        const name=m[1].toLowerCase();
        if(name==='ul'||name==='ol'){
            let pos=0;
            for(const li of m[2].matchAll(/<li(?: data-checked="(true|false)")?>([\s\S]*?)<\/li>/gi)){
                check(!m[2].slice(pos,li.index).trim(),'Invalid list');pos=li.index+li[0].length;
                out.push({type:li[1]?(li[1]==='true'?'done':'task'):names[name],runs:inlineHTML(li[2])});
            }
            check(!m[2].slice(pos).trim(),'Invalid list');
        }else out.push({type:names[name],runs:inlineHTML(m[2])});
    }
    if(!at)return [{type:'paragraph',runs:inlineHTML(html)}];
    check(!html.slice(at).trim(),'Unsupported HTML block');return out;
}
export function fromHTML(actor,html){return fromBlocks(actor,parseHTML(html));}
export function fromMarkdown(actor,md){
    return fromBlocks(actor,md.replace(/\r\n?/g,'\n').split('\n').map(line=>{
        const num=line.match(/^\d+\. /);
        const type=num?'ordered':Object.keys(prefixes).find(k=>prefixes[k]&&line.startsWith(prefixes[k]))||'paragraph';
        const s=line.slice(num?num[0].length:prefixes[type].length);
        let html='',pos=0,depth=0;
        const pattern=/\\(.)|<[^>]+>|\[([^\]]+)\]\(([^)]+)\)|(\*\*|~~|_|`)(.+?)\4/g;
        for(const match of s.matchAll(pattern)){
            const part=match[0];
            html+=depth?s.slice(pos,match.index):esc(s.slice(pos,match.index));pos=match.index+part.length;
            if(part[0]==='<'){
                html+=part;
                if(part[1]==='/')--depth;else if(!/^<(?:img|br)\b/i.test(part))++depth;
            }else if(depth)html+=part;
            else if(match[1])html+=esc(match[1]);
            else if(match[2])html+=htmlRun({text:match[2],marks:{link:match[3]}});
            else if(match[4])html+=htmlRun({text:match[5],marks:{[{'**':'bold','~~':'strikethrough','_':'italic','`':'code'}[match[4]]]:true}});
        }
        return {type,runs:inlineHTML(html+esc(s.slice(pos)))};
    }));
}
// A Lamport clock may jump. Preserve holes so a late operation is still
// requested even after a newer one has arrived from the same writer.
function inventory(log){
    const result=[],last=new Map();
    for(const op of [...log.values()].sort(compare)){
        const tail=last.get(op.actor);
        if(tail&&tail[2]+1===op.clock){tail[2]=op.clock;continue;}
        const span=[op.actor,op.clock,op.clock];
        result.push(span);last.set(op.actor,span);
    }
    return result;
}
function missing(log,seen){
    check(Array.isArray(seen),'Invalid sync inventory');
    const groups=new Map();
    for(const span of seen){
        check(Array.isArray(span)&&span.length===3&&actorOK(span[0])&&clockOK(span[1])&&clockOK(span[2])&&span[1]<=span[2],
            'Invalid clock interval');
        const [actor,start]=span;
        if(!groups.has(actor))groups.set(actor,[]);
        const list=groups.get(actor);
        check(!list.length||list[list.length-1][2]<start,'Overlapping or unsorted clock intervals');
        list.push(span);
    }
    const result=[];
    for(const op of log.values()){
        const list=groups.get(op.actor);
        if(list){
            let lo=0,hi=list.length;
            while(lo<hi){const m=(lo+hi)>>1;if(list[m][2]<op.clock)lo=m+1;else hi=m;}
            if(lo<list.length&&list[lo][1]<=op.clock)continue;
        }
        result.push(op);
    }
    return copy(result.sort(compare));
}
export function connectDocument(doc,send){
    const {log,localEvents}=internals.get(doc);
    let closed=false;
    function emit(packet){
        check(!closed,'Document connection closed');
        send({schema,...packet});
    }
    const delta=op=>emit({kind:'ops',ops:[copy(op)]});
    localEvents.add(delta);
    return {
        sync(){emit({kind:'sync',seen:inventory(log)});},
        cursor(a,b=a){emit({kind:'cursor',cursor:doc.cursor(a,b)});},
        receive(packet){
            if(closed)return; // Already queued frames may arrive after disposal.
            check(packet?.schema===schema,'Unsupported rich protocol; update all peers');
            if(packet.kind==='sync'){
                check(packet.reply===undefined||typeof packet.reply==='boolean','Invalid sync reply');
                const ops=missing(log,packet.seen);
                if(ops.length)emit({kind:'ops',ops});
                if(!packet.reply)emit({kind:'sync',reply:true,seen:inventory(log)});
            }else if(packet.kind==='ops')doc.receive(packet.ops);
            else if(packet.kind==='cursor')doc.presence(packet.cursor);
            else if(packet.kind==='leave'){
                check(actorOK(packet.actor),'Invalid departing actor');doc.leave(packet.actor);
            }else throw Error('Unknown collaboration packet');
        },
        close(){
            if(closed)return;
            localEvents.delete(delta);closed=true;
            send({schema,kind:'leave',actor:doc.actor});
        }
    };
}
function contrastInk(bg){
    const rgb=[1,3,5].map(i=>parseInt(bg.slice(i,i+2),16)/255).map(x=>x<=.04045?x/12.92:((x+.055)/1.055)**2.4);
    return .2126*rgb[0]+.7152*rgb[1]+.0722*rgb[2]>.179?'#000000':'#ffffff';
}
export function RichView({document:doc,embed}){
    let n=0;
    return ui.col({cls:'w-full gap-2'},...doc.blocks().map((b,i)=>{
        const prefix=b.type==='bullet'?'•  ':b.type==='ordered'?(++n)+'.  ':b.type==='quote'?'│  ':b.type==='task'?'☐  ':b.type==='done'?'☑  ':'';
        if(b.type!=='ordered')n=0;
        const items=[],parts=[];
        function flush(){
            if(parts.length)items.push(ui.text({cls:b.type==='title'?'type-title text-fg':b.type==='heading'?'type-heading text-fg':b.type==='code'?'type-code text-fg':'type-body text-fg',wrap:true,selectable:true},...parts.splice(0)));
        }
        if(prefix)parts.push(prefix);
        for(const {text,marks:m} of b.runs){
            if(m.table||m.image||m.embed){
                flush();
                if(m.image)items.push(ui.image({src:m.image,width:180,height:100,alt:m.image}));
                if(m.embed)items.push(embed?embed(m.embed):ui.text('['+m.embed+']'));
                if(m.table)items.push(ui.table({columns:m.table[0].map((title,c)=>({title,key:String(c),sortable:false})),rows:m.table.slice(1),height:40*m.table.length}));
            } else {
                const props={...m};delete props.link;if(m.highlight){props.bg=m.highlight;props.color=m.color||contrastInk(m.highlight);delete props.highlight;}if(b.type==='done')props.strikethrough=true;
                parts.push(m.link?ui.link({...props,href:m.link,underline:true},text):ui.span(props,text));
            }
        }
        flush();return ui.col({key:String(i),cls:'w-full gap-1'},...items);
    }));
}
const labels={bold:'加粗 · Ctrl+B',italic:'斜体 · Ctrl+I',underline:'下划线 · Ctrl+U',strikethrough:'删除线',code:'行内代码',
    title:'大标题',heading:'小标题',paragraph:'正文',quote:'引用',bullet:'项目列表',ordered:'编号列表',task:'任务列表',done:'切换任务状态',
    undo:'撤销 · Ctrl+Z',redo:'重做 · Ctrl+Y',link:'超链接 · Ctrl+K',color:'文字颜色',highlight:'高亮',clear:'清除格式',
    blockCode:'代码块',find:'查找与替换 · Ctrl+F',apply:'应用',cancel:'取消',remove:'移除',previous:'上一处',next:'下一处',
    editObject:'编辑对象',removeObject:'删除对象',replace:'替换',table:'插入表格',image:'本地图片',preview:'阅读视图',edit:'返回编辑',more:'更多工具',copy:'复制',cut:'剪切',paste:'粘贴'};
const blockLabels={paragraph:'正文',title:'大标题',heading:'小标题',quote:'引用',bullet:'项目列表',ordered:'编号列表',code:'代码块',task:'待办',done:'已完成'};
const inlineProps=m=>{
    const out={...m};for(const k of ['block','table','image','embed'])delete out[k];return out;
};
// Use scalar boundaries from the projection. Avoid building and JSON-copying
// every paragraph just to discover that most of them have no decoration.
function highlightsFor(doc){
    const v=internals.get(doc).current(),out=[];
    let n=0;
    for(let j=0;j<v.lines.length;++j){
        const {start,type}=v.lines[j],end=j+1<v.lines.length?v.lines[j+1].start-1:v.length;
        if(type!=='ordered')n=0;
        const marker=type==='ordered'?++n:({bullet:-1,quote:-2,task:-3,done:-4}[type]||0);
        if(marker)out.push({offset:offsetAt(v,start,false),length:0,marker,color:type==='done'?'success':'secondary'});
        for(let k=pieceIndex(v,start);k<v.pieces.length&&v.pieces[k].start<end;++k){
            const piece=v.pieces[k],m=piece.marks,object=!!(m.image||m.table||m.embed);
            if(type==='paragraph'&&!object&&!m.bold&&!m.italic&&!m.underline&&!m.link&&!m.strikethrough&&!m.code&&!m.highlight&&!m.color)continue;
            const offset=offsetAt(v,Math.max(start,piece.start),false),length=offsetAt(v,Math.min(end,piece.end),false)-offset;
            if(!length)continue;
            const span={offset,length,bold:!!m.bold,italic:!!m.italic,underline:!!(m.link||m.underline),
                strikethrough:!!m.strikethrough||type==='done',code:!!m.code||type==='code',atomic:object,object};
            if(type==='title'||type==='heading')span.heading=type==='title'?1:2;
            if(m.highlight){
                span.bg=m.highlight;
                span.color=contrastInk(m.highlight);
            }else if(object||span.code)span.bg='wash-accent';
            if(m.color)span.color=m.color;
            else if(!span.color&&m.link)span.color='accent';
            else if(!span.color&&(type==='quote'||type==='done'))span.color='secondary';
            if(object)span.borderColor='accent';
            if(!(span.heading||span.bold||span.italic||span.underline||span.strikethrough||span.code||span.color||span.bg))continue;
            const prev=out[out.length-1];
            if(!object&&prev&&!prev.atomic&&prev.offset+prev.length===offset&&
                ['bold','italic','underline','strikethrough','code','heading','color','bg'].every(k=>prev[k]===span[k]))prev.length+=length;
            else out.push(span);
        }
    }
    return out;
}
export function RichEditor(p){
    const doc=p.document,id=p.id;
    const [,refresh]=useState(0),range=useRef([0,0]),anchor=useRef(null),editing=useRef(false);
    const [pending,setPending]=useState({}),[notice,notify]=useState('');
    const [panel,open]=useState(''),[field,setField]=useState(''),[replacement,setReplacement]=useState('');
    const [preview,show]=useState(false),[expanded,expand]=useState(false);
    const history=useRef(new Map()),previous=useRef(doc);
    const repaint=()=>refresh(n=>n+1);
    const name=k=>p.labels?.[k]||labels[k]||k;
    function remember(a,b,announce=true){
        range.current=[a,b];anchor.current=doc.cursor(a,b);
        if(announce)p.onCursor?.(anchor.current);
    }
    function restore(a,b,focus=true){
        a=Math.min(a,doc.length);b=Math.min(b,doc.length);
        remember(a,b,focus);
        if(focus)focusElement(id);
        selectInput(id,doc.byteAt(a),doc.byteAt(b));
        repaint();
    }
    if(previous.current!==doc){
        previous.current=doc;range.current=[0,0];anchor.current=null;history.current.clear();
    }
    useEffect(()=>{
        setPending({});open('');notify('');show(false);
        return doc.subscribe(content=>{
            if(content&&anchor.current&&!editing.current){
                const cur=doc.resolve(anchor.current);
                if(cur.head!==undefined&&cur.anchor!==undefined)restore(cur.anchor,cur.head,false);
            }
            if(!editing.current)repaint();
        });
    },[doc]);
    const selection=()=>[Math.min(doc.length,...range.current),Math.min(doc.length,Math.max(...range.current))];
    const [a,b]=selection(),block=doc.paragraph(a),marks={...doc.selectionMarks(a,b),...pending};
    const text=doc.text;
    function mutate(fn,after=null,focus=true){
        if(p.readOnly)return;
        const before=doc.cursor(...range.current.map(n=>Math.min(n,doc.length)));
        editing.current=true;
        let op;
        try{
            op=fn();notify('');
            if(!op)return;
            if(op.kind==='toggle'){
                const record=history.current.get(op.target);
                if(record){const pos=doc.resolve(op.enabled?record.after:record.before);after=[pos.anchor??0,pos.head??0];}
            }
            if(typeof after==='function')after=after(op);
            if(!after)after=range.current;
            const next=after.map(n=>Math.min(doc.length,n));
            if(op.kind!=='toggle')history.current.set(op.clock,{before,after:doc.cursor(...next)});
            if(focus)restore(...next);else remember(...next);
            repaint();
        }catch(err){notify(String(err.message));repaint();return;}
        finally{editing.current=false;}
        p.onChange?.(op);
        return op;
    }
    function format(attrs){
        const [lo,hi]=selection();attributes(attrs);
        if(lo===hi){setPending({...pending,...attrs});restore(lo,hi);}
        else {setPending({});mutate(()=>doc.format(lo,hi,attrs));}
    }
    function mark(k){format({[k]:!marks[k]});}
    function style(type){
        const [lo,hi]=selection();setPending({});
        mutate(()=>doc.block(lo,hi,type===block.type?'paragraph':type));
    }
    function undo(redo){setPending({});mutate(()=>redo?doc.redo():doc.undo());}
    function caret(e){
        if(editing.current)return;
        const lo=doc.indexAt(e.anchor),hi=doc.indexAt(e.cursor);
        if(anchor.current&&range.current[0]===lo&&range.current[1]===hi)return;
        setPending({});remember(lo,hi);repaint();
    }
    function change(e){
        if(p.readOnly)return;
        const start=doc.indexAt(e.start),stop=doc.indexAt(e.end),insert=e.text;
        const para=doc.paragraph(start);
        const inherited=inlineProps(doc.selectionMarks(start,start));
        if(inherited.link&&doc.marksAt(start).link!==inherited.link)delete inherited.link;
        const attrs={...inherited,...pending};
        if(!insert&&stop===start)return;
        if(insert==='\n'){
            const list=['bullet','ordered','quote','task','done'].includes(para.type);
            if(list&&start===stop&&para.start===para.end){
                setPending({});mutate(()=>doc.block(start,stop,'paragraph'),[start,start]);return;
            }
            attrs.block=(list||para.type==='code')?(para.type==='done'?'task':para.type):'paragraph';
            setPending({});
        }
        const end=start+chars(insert).length;
        mutate(()=>doc.replace(start,stop,insert,attrs),[end,end],false);
    }
    function replaceAt(lo,hi,fn){
        const size=doc.length-(hi-lo);
        return mutate(fn,()=>{const end=lo+doc.length-size;return [end,end];});
    }
    function command(e){
        if(e.anchor!==undefined)remember(doc.indexAt(e.anchor),doc.indexAt(e.cursor),false);
        const [lo,hi]=selection(),op=e.command;
        if(op==='toggleTask'){
            const type=doc.paragraph(lo).type;
            if(type==='task'||type==='done')mutate(()=>doc.block(lo,lo,type==='task'?'done':'task'),[lo,lo]);
            return;
        }
        if(op==='undo'||op==='redo'){undo(op==='redo');return;}
        try{
            if(op==='copy'||op==='cut'){
                if(lo===hi)return;
                const clip=doc.copy(lo,hi);
                if(typeof clipboardWriteRich!=='function'||!clipboardWriteRich(clip.text,clip.html))throw Error('剪贴板不可用，选区已保留');
                if(op==='cut')replaceAt(lo,hi,()=>doc.replace(lo,hi,''));
                else notify('');
                return;
            }
            if(typeof clipboardRead!=='function')throw Error('宿主未开放剪贴板');
            const html=op==='paste'?clipboardReadHTML():null;
            if(html){
                let blocks;
                try{blocks=parseHTML(html);}catch{blocks=null;}
                if(blocks&&(blocks.length>1||blocks.some(b=>b.runs.length))){replaceAt(lo,hi,()=>doc.replaceRuns(lo,hi,flatten(blocks),blocks[0].type));return;}
            }
            const value=(clipboardRead()||'').replace(/\r\n?/g,'\n');
            if(!value)throw Error('剪贴板中没有可粘贴的文字');
            const pasted=replaceAt(lo,hi,()=>doc.replace(lo,hi,value,inlineProps(marks)));
            if(html&&pasted)notify('来源格式不受支持，已粘贴纯文本');
        }catch(err){notify(String(err.message));}
    }
    const itemAt=i=>{
        const m=doc.marksAt(i);
        return m.table||m.image||m.embed?m:null;
    };
    const objectAt=a+1>=b?(itemAt(a)?a:a===b&&a>0&&itemAt(a-1)?a-1:-1):-1;
    const object=objectAt>=0?itemAt(objectAt):null;
    function edit(k){
        notify('');open(k);
        let chosen=doc.marksAt(a);
        if((k==='table'||k==='image')&&object?.[k]){
            chosen=object;remember(objectAt,objectAt+1,false);
        }
        if(k==='link'&&a===b){
            const link=chosen.link||marks.link;
            if(link){
                let start=a,end=a;
                const v=internals.get(doc).current();
                while(start>0&&marksOf(v,start-1).link===link)--start;
                while(end<v.length&&marksOf(v,end).link===link)++end;
                remember(start,end,false);
            }
        }
        setField(k==='find'?(a===b?'':doc.copy(a,b).text):k==='table'?chosen.table?.map(row=>row.join('\t')).join('\n')||'标题\t数值\n项目\t1':chosen[k]||marks[k]||'');
    }
    function dismiss(){open('');notify('');restore(...range.current);}
    function apply(value){
        try{
            if(panel==='table'||panel==='image'){
                const data=panel==='table'?value.replace(/\r/g,'').split('\n').map(row=>row.split('\t')):value;
                const item=attributes({[panel]:data});
                if(!replaceAt(a,b,()=>doc.replace(a,b,'\ufffc',item)))return;
            }else format({[panel]:value||null});
            open('');notify('');
        }catch(err){notify(String(err.message));}
    }
    const hits=useMemo(()=>panel==='find'?doc.search(field):[],[doc,doc.revision,panel,field]);
    const found=hits.findIndex(h=>h.from===a&&h.to===b);
    function jump(dir){
        if(!hits.length)return;
        const next=found<0?(dir===1?0:hits.length-1):(found+dir+hits.length)%hits.length;
        restore(hits[next].from,hits[next].to);
    }
    function shortcut(e){
        if(e.key==='Escape'&&panel){dismiss();return;}
        if((!e.ctrl&&!e.meta)||e.alt)return;
        const k={b:'bold',i:'italic',u:'underline'}[e.key];
        if(k)mark(k);
        else if(e.key==='k')edit('link');else if(e.key==='f')edit('find');
        else if(e.key==='1')style('title');else if(e.key==='2')style('heading');else if(e.key==='0')style('paragraph');
    }
    const control=(k,label,fn,disabled=false,active=false)=>ui.button({key:k,id:id+'-'+k,size:'sm',variant:active?'primary':'ghost',
        ariaLabel:name(k),tooltip:name(k),disabled,onClick:fn,height:30,minWidth:30,radius:6,
        fontSize:13,bold:k==='bold',italic:k==='italic'},label);
    const blockTool=(k,label)=>control(k==='code'?'blockCode':k,label,()=>style(k),false,block.type===k);
    const divider=()=>ui.box({width:1,height:16,bg:'border'});
    const tools=ui.row({cls:'w-full items-center gap-1',wrap:true},
        control('undo','↶',()=>undo(false),!doc.canUndo),control('redo','↷',()=>undo(true),!doc.canRedo),divider(),
        blockTool('paragraph','¶'),blockTool('title','H1'),blockTool('heading','H2'),divider(),
        ...boolMarks.map((k,i)=>control(k,['B','I','U','S','<>'][i],()=>mark(k),false,!!marks[k])),divider(),
        blockTool('bullet','• −'),blockTool('ordered','1.'),blockTool('quote','“'),divider(),
        control('link','链接',()=>edit('link'),false,!!marks.link),control('color','字色',()=>edit('color'),false,!!marks.color),
        control('find','查找',()=>edit('find'),false,panel==='find'),control('more','···',()=>expand(!expanded),false,expanded),
        control('preview','阅读',()=>{open('');show(true);}));
    const extra=expanded?ui.row({cls:'w-full items-center gap-1',wrap:true},
        blockTool('code','代码块'),blockTool('task','待办'),control('done','完成',()=>style(block.type==='done'?'task':'done'),false,block.type==='done'),
        control('highlight','高亮',()=>edit('highlight'),false,!!marks.highlight),
        control('clear','清除格式',()=>format({bold:false,italic:false,underline:false,strikethrough:false,code:false,link:null,color:null,highlight:null})),
        control('table','表格',()=>edit('table')),control('image','图片',()=>edit('image')),
        ...['cut','copy','paste'].map((k,i)=>control(k,['剪切','复制','粘贴'][i],()=>command({command:k}),k!=='paste'&&a===b))):null;
    const fieldId=id+'-attribute';
    useEffect(()=>{if(panel)focusElement(fieldId);},[panel]);
    const palette=panel==='highlight'?['#f9df8b','#c8e8d3','#cddffd','#fbd0da']:['#2160c4','#a63450','#17735a','#8654c7'];
    const panelUI=panel?ui.col({cls:'w-full gap-1'},
        ui.row({cls:'w-full items-center gap-1'},ui.input({id:fieldId,ariaLabel:name(panel),cls:'flex-1 min-w-0',value:field,
            multiline:panel==='table',height:panel==='table'?86:32,submitOnEnter:panel!=='table',escapeBlurs:false,
            placeholder:({link:'https://…',color:'#336699',highlight:'#f9df8b',find:'查找',table:'用 Tab 分列、换行分行',image:'assets/photo.png'})[panel],
            onChange:setField,onSubmit:v=>panel==='find'?jump(1):apply(v),onKeyDown:e=>{if(e.key==='Escape')dismiss();}}),
            ...(panel==='find'?[ui.text({cls:'type-caption text-secondary',id:id+'-matches'},(found+1)+' / '+hits.length),
                control('previous','↑',()=>jump(-1),!hits.length),control('next','↓',()=>jump(1),!hits.length)]:[control('apply','应用',()=>apply(field))]),
            control('cancel','取消',dismiss)),
        panel==='find'?ui.row({cls:'w-full items-center gap-2'},
            ui.input({id:id+'-replacement',ariaLabel:'替换为',cls:'flex-1 min-w-0',placeholder:'替换为',value:replacement,onChange:setReplacement}),
            control('replace','替换',()=>replaceAt(a,b,()=>doc.replace(a,b,replacement,inlineProps(marks))),found<0)):null,
        panel==='color'||panel==='highlight'?ui.row({cls:'w-full items-center gap-2'},
            ...palette.map(c=>ui.button({key:c,id:id+'-swatch-'+c.slice(1),ariaLabel:c,tooltip:c,bg:c,width:28,height:24,onClick:()=>apply(c)},' ')),
            control('remove','移除',()=>apply(''))):panel==='link'?control('remove','移除链接',()=>apply('')):null):null;
    const highlights=useMemo(()=>highlightsFor(doc),[doc,doc.revision]);
    const paint=highlights.slice();
    for(const hit of hits)paint.push({offset:doc.byteAt(hit.from),length:doc.byteAt(hit.to)-doc.byteAt(hit.from),bg:'wash-accent',borderColor:'accent'});
    const peers=doc.cursors();
    for(const peer of peers){
        if(peer.head===undefined||peer.anchor===undefined)continue;
        const start=doc.byteAt(Math.min(peer.anchor,peer.head)),end=doc.byteAt(Math.max(peer.anchor,peer.head));
        if(end>start)paint.push({offset:start,length:end-start,bg:'wash-accent'});
        paint.push({offset:doc.byteAt(peer.head),length:0,remoteCaret:true,borderColor:'accent'});
    }
    const inspector=object&&!panel&&!preview&&!p.readOnly?ui.col({cls:'w-full gap-1'},
        ui.row({cls:'w-full items-center gap-2'},
            ui.text({cls:'type-caption text-secondary flex-1',id:id+'-object'},object.table?
                '表格 · '+object.table.length+' 行 × '+object.table[0].length+' 列':object.image||object.embed),
            object.embed?null:control('editObject','编辑',()=>edit(object.table?'table':'image')),
            control('removeObject','删除',()=>replaceAt(objectAt,objectAt+1,()=>doc.replace(objectAt,objectAt+1,'')))),
        object.table?ui.table({columns:object.table[0].map((title,i)=>({title,key:String(i),sortable:false})),
            rows:object.table.slice(1),height:Math.min(156,40*object.table.length)}):
        object.image?ui.image({src:object.image,width:180,height:100,alt:object.image}):p.embed?.(object.embed)):null;
    const status=ui.row({cls:'w-full gap-2 items-center',wrap:true},
        ui.text({cls:'type-caption text-secondary',id:id+'-style'},blockLabels[block.type]),
        ui.text({cls:'type-caption text-muted',id:id+'-count'},(a===b?'':'选中 '+(b-a)+' · ')+doc.length+' 字符'),
        ui.spacer(),ui.text({cls:'type-caption text-secondary',id:id+'-peers'},peers.map(c=>c.actor+' @ '+(c.head??'…')).join(' · ')));
    const reader=preview||p.readOnly;
    return ui.col({cls:'w-full gap-2'},
        reader?(p.readOnly?null:control('edit','返回编辑',()=>show(false))):tools,
        reader?null:extra,reader?null:panelUI,
        reader?ui.scroll({cls:'w-full',height:p.height||264},RichView(p)):
        ui.input({id,ariaLabel:p.label||'正文',placeholder:p.placeholder||'开始书写…',multiline:true,wordWrap:true,submitOnEnter:false,
            cls:'w-full p-4 bg-surface text-fg',height:p.height||264,fontSize:p.fontSize||16,radius:8,
            value:text,onCaret:caret,onReplace:change,highlights:paint,canUndo:doc.canUndo,canRedo:doc.canRedo,
            onEditCommand:command,onKeyDown:shortcut}),
        inspector,notice?ui.text({id:id+'-error',color:'danger',wrap:true},notice):null,status);
}
// One authorized room per transport. A relay broadcasts frames to its other
// members. Re-attach on reconnect; either side can initiate reconciliation.
export function attachSocket(doc,socket,onError){
    const send=packet=>{if(socket.readyState===1)socket.send(JSON.stringify(packet));};
    const connection=connectDocument(doc,send);
    const open=()=>connection.sync();
    const message=event=>{
        try{
            check(typeof event.data==='string','Expected a JSON collaboration frame');
            connection.receive(JSON.parse(event.data));
        }catch(error){if(onError)onError(error);else throw error;}
    };
    socket.addEventListener('open',open);socket.addEventListener('message',message);
    if(socket.readyState===1)open();
    return {cursor:connection.cursor, sync:open, close(){
        socket.removeEventListener('open',open);socket.removeEventListener('message',message);
        connection.close();
    }};
}