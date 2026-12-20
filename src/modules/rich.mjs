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
const blockName=s=>typeof s==='string'&&/^[a-z][a-z0-9-]{0,31}$/.test(s);
export function createSchema(definition={}){
    check(definition&&typeof definition==='object'&&!Array.isArray(definition),'Invalid schema');
    const list=definition.blocks??[];
    check(Array.isArray(list),'Schema blocks must be an array');
    const extra=[];
    for(const name of list){
        check(blockName(name)&&!blocks.includes(name)&&!extra.includes(name),'Invalid or duplicate custom block: '+String(name));
        extra.push(name);
    }
    const all=[...blocks,...extra];
    let tree=null;
    if(definition.tree!==undefined){
        const raw=definition.tree;
        check(raw&&typeof raw==='object'&&!Array.isArray(raw),'Invalid schema tree constraints');
        tree=Object.create(null);
        for(const parent of Object.keys(raw)){
            check(parent==='document'||all.includes(parent),'Unknown tree parent: '+parent);
            const children=raw[parent];
            check(Array.isArray(children)&&children.every(c=>all.includes(c)),'Unknown or invalid tree child under '+parent);
            tree[parent]=Object.freeze([...new Set(children)]);
        }
        if(!own(tree,'document'))tree.document=Object.freeze([...all]);
        for(const name of all)if(!own(tree,name))tree[name]=Object.freeze([]);
        tree=Object.freeze(tree);
    }
    return Object.freeze({blocks:all,custom:extra,names:new Set(all),tree});
}
function validateBlockTree(v,tree){
    const ancestors=[];
    function visit(type,depth){
        if(depth>ancestors.length)throw RangeError('Invalid block nesting: missing parent at depth '+depth);
        const parent=depth===0?'document':ancestors[depth-1];
        if(!tree[parent]?.includes(type))throw RangeError('Block '+type+' is not allowed under '+parent);
        ancestors.length=depth;ancestors.push(type);
    }
    visit(v.rootLine.type,v.rootLine.indent);
    // All breaks in one piece introduce siblings with the same type and depth.
    for(const {marks} of v.lineGroups)visit(marks.block||'paragraph',marks.indent||0);
}
const defaultSchema=createSchema();
const boolMarks=['bold','italic','underline','strikethrough','code'];
const safeLink=v=>typeof v==='string' && /^(https?:\/\/|mailto:)[^\s<>"']+$/i.test(v);
const chars=s=>Array.from(s);
const validText=s=>typeof s==='string'&&!/[\u0000\ud800-\udfff]/u.test(s);
const copy=v=>JSON.parse(JSON.stringify(v));
function attributes(attrs, allowed=defaultSchema.names){
    check(attrs && typeof attrs==='object' && !Array.isArray(attrs),'Expected formatting object');
    const clean={};
    for(const k of Object.keys(attrs).sort()){
        const v=attrs[k];
        const valid=boolMarks.includes(k)?typeof v==='boolean':k==='block'?allowed.has(v):k==='indent'?Number.isInteger(v)&&v>=0&&v<=8:
            (k==='color'||k==='highlight')?typeof v==='string'&&/^#[0-9a-f]{6}$/i.test(v):k==='link'?safeLink(v):
            k==='image'?typeof v==='string' && /^(?:[\w.-]+\/)*[\w.-]+\.(png|jpe?g|webp)$/i.test(v)&&!v.includes('..'):
            k==='embed'?actorOK(v):k==='table'?Array.isArray(v)&&v.length&&v.every(r=>Array.isArray(r)&&r.length&&r.length===v[0].length&&r.every(validText)):false;
        check(valid||(v===null&&[...boolMarks,'block','indent','color','highlight','link','image','embed','table'].includes(k)),'Invalid document attribute: '+k);
        clean[k]=k==='table'&&v?copy(v):v;
    }
    return clean;
}
const schema=6;
// Consecutive clocks from one writer share a header. Numbers toggle a prior
// operation, strings extend the preceding insert, tuples edit arbitrary anchors.
const isErasure=row=>Array.isArray(row)&&row.length===1;
function packOp(o){
    if(o.kind==='toggle')return o.enabled?o.target:-o.target;
    if(o.kind==='replace'&&!o.paragraph){
        if(!o.ranges.length&&o.runs.length===1&&!Object.keys(o.runs[0].marks).length){
            const text=o.runs[0].text;
            return o.after===o.actor+':'+(o.clock-1)+':0'?text:[o.after,text];
        }
        if(!o.runs.length&&o.ranges.length===1){
            const [id,count]=o.ranges[0];
            return count===1&&id===o.actor+':'+(o.clock-1)+':0'?[o.after]:[o.after,id,count];
        }
    }
    return o;
}
function unpackOp(actor,clock,row,outbound=false){
    if(typeof row==='number')return {actor,clock,kind:'toggle',target:Math.abs(row),enabled:row>0};
    if(typeof row==='string')row=[actor+':'+(clock-1)+':0',row];
    if(Array.isArray(row)){
        check(row.length>=1&&row.length<=3,'Invalid text record');
        if(row.length===1)row=[row[0],actor+':'+(clock-1)+':0',1];
        const insert=row.length===2;
        return {actor,clock,kind:'replace',ranges:insert?[]:[[row[1],row[2]]],after:row[0],
                runs:insert?[{text:row[1],marks:outbound?{}:plain}]:[]};
    }
    check(row&&row.actor===actor&&row.clock===clock,'Mismatched operation identity');
    return outbound?copy(row):row;
}
// Clocks may be very sparse. Use dictionary properties: QuickJS numeric Map
// keys for small consecutive integers share the low bits of the hash.
function clocks(writer){
    // Array-index property names enumerate in ascending order. Larger Lamport
    // clocks are ordinary string properties and can arrive in any order.
    const ids=Object.keys(writer).map(Number);
    return ids.at(-1)>=0xffffffff?ids.sort((a,b)=>a-b):ids;
}
// Validate packed text directly; creating all the expanded runs here would
// defeat the reduction in the event pass, especially for formatted archives.
function readRecord(actor,clock,row,allowed,treeEntry,previous){
    if(typeof row==='number'){
        check(clockOK(Math.abs(row))&&Math.abs(row)<clock,'Invalid undo');
        return row;
    }
    if(typeof row==='string'){
        check(clock>1&&validText(row)&&row.length,'Invalid text run');
        return row;
    }
    if(Array.isArray(row)&&(row.length===1||row.length===2)){
        const after=row[0];
        // A repeated anchor in this consecutive group was checked at a lower clock.
        check(after==='root'||(Array.isArray(previous)&&previous[0]===after)||
            (idOK(after)&&Number(after.split(':')[1])<clock),'Forward or cyclic insertion');
        if(row.length===1)check(clock>1,'Invalid character interval');
        else check(validText(row[1])&&row[1].length,'Invalid text run');
        return row;
    }
    return packOp(validateAny(unpackOp(actor,clock,row),allowed,treeEntry));
}
function store(log,op){
    let writer=log.get(op.actor);
    if(!writer)log.set(op.actor,writer=Object.create(null));
    writer[op.clock]=packOp(op);
}
function archiveGroups(log){
    const groups=[];
    for(const actor of [...log.keys()].sort()){
        const writer=log.get(actor);
        let group,last;
        for(const clock of clocks(writer)){
            if(!group||clock!==last+1){group=[actor,clock];groups.push(group);}
            group.push(writer[clock]);last=clock;
        }
    }
    return groups;
}
function exportOps(log){
    const result=[];
    for(const [actor,writer] of log)for(const n in writer)result.push(unpackOp(actor,Number(n),writer[n],true));
    return result.sort(compare);
}
// Reduce the event graph, never the log. External edges need the original
// nodes for sibling ordering, formatting, selective undo and cursor resolution.
function replayOps(log,added=[],anchors=[]){
    const ordered=[],keep=new Set(),toggles=new Map(),disabled=new Set();
    // Only the latest toggle affects a target. Delivery order may differ from
    // clock order, even within one actor's pending batch.
    function toggle(actor,clock,row){
        const id=actor+':'+Math.abs(row);
        if(clock>Math.abs(toggles.get(id)??0))toggles.set(id,row>0?clock:-clock);
    }
    function pin(id){
        if(id&&id!=='root')keep.add(id.slice(0,id.lastIndexOf(':')));
    }
    function edges(o){
        if(o.kind==='replace')pin(o.after);
        if(o.paragraph)pin(o.paragraph.id);
        if(o.ranges)for(const [id] of o.ranges)pin(id);
    }
    for(const id of anchors)pin(id);
    for(const o of added){
        if(o.kind==='toggle')toggle(o.actor,o.clock,packOp(o));
        else{edges(o);ordered.push(o);}
    }
    for(const [actor,writer] of log)for(const n in writer){
        const row=writer[n];
        if(typeof row==='number')toggle(actor,Number(n),row);
        else if(Array.isArray(row)){
            if(row.length===2)pin(row[0]);
            if(row.length===3)pin(row[1]);
        }else if(typeof row==='object')edges(row);
    }
    for(const [id,last] of toggles)if(last<0){disabled.add(id);keep.add(id);}
    for(const [actor,writer] of log){
        const ids=clocks(writer);
        let last,tail;
        for(let i=0;i<ids.length;i++){
            const n=ids[i],row=writer[n];
            if(typeof row==='number')continue;
            const text=typeof row==='string'?row:Array.isArray(row)&&row.length===2?row[1]:null;
            const free=text!==null&&singleScalar(text)&&!keep.has(actor+':'+n);
            if(free&&isErasure(writer[n+1])&&!keep.has(actor+':'+(n+1))){
                ++i;continue;
            }
            const o=unpackOp(actor,n,row);
            if(typeof row==='string'&&last===n-1)o.after=tail;
            // Only a string record links to offset zero of the previous clock.
            // A consecutive chain needs one offset table and one layout piece.
            let end=i;
            while(free&&end+1<ids.length){
                const m=ids[end+1],next=writer[m];
                if(m!==ids[end]+1||typeof next!=='string'||!singleScalar(next)||
                    keep.has(actor+':'+m)||isErasure(writer[m+1]))break;
                ++end;
            }
            if(end>i){
                const parts=[text];
                for(let j=i+1;j<=end;++j)parts.push(writer[ids[j]]);
                o.runs[0].text=parts.join('');
                o.runs[0].series={actor,clock:n};
                last=ids[end];tail=actor+':'+n+':'+(end-i);i=end;
            }
            ordered.push(o);
        }
    }
    return {ordered:ordered.sort(compare),disabled};
}
const treeKindSet=new Set(['insert','remove','move','paste']);
const isTreeKind=kind=>treeKindSet.has(kind);
const clockOK=n=>Number.isSafeInteger(n)&&n>0&&n<Number.MAX_SAFE_INTEGER;
function validateAny(o, allowed, treeEntry){
    return isTreeKind(o?.kind)?validateTreeOp(o, treeEntry):validate(o, allowed);
}
function validate(o, allowed=defaultSchema.names){
    check(o && actorOK(o.actor) && clockOK(o.clock),'Invalid operation id');
    const base={actor:o.actor,clock:o.clock,kind:o.kind};
    const prior=id=>id==='root'||(idOK(id)&&Number(id.split(':')[1])<o.clock);
    if(o.kind==='toggle'){
        check(clockOK(o.target)&&o.target<o.clock&&typeof o.enabled==='boolean','Invalid undo');
        return {...base,target:o.target,enabled:o.enabled};
    }
    if(o.kind==='cells'||o.kind==='insertAxis'||o.kind==='deleteAxis'){
        check(idOK(o.table)&&prior(o.table),'Invalid table identity');
        const born=Number(o.table.split(':')[1]);
        function axisId(id){
            if(Number.isSafeInteger(id)&&id>=0)return id;
            const [actor,clock]=typeof id==='string'?id.split(':'):[];
            check(actorOK(actor)&&clockOK(Number(clock))&&actor+':'+Number(clock)===id&&
                Number(clock)>born&&Number(clock)<o.clock,'Invalid table coordinate');
            return id;
        }
        const table=o.table;
        if(o.kind==='cells'){
            check(Array.isArray(o.changes)&&o.changes.length,'Empty table edit');
            const seen=new Set();
            const changes=o.changes.map(c=>{
                check(c&&validText(c.value),'Invalid cell value');
                const row=axisId(c.row),column=axisId(c.column),address=row+'/'+column;
                check(!seen.has(address),'Duplicate cell');seen.add(address);
                return {row,column,value:c.value};
            });
            return {...base,table,changes};
        }
        const axis=o.axis;
        check(axis==='row'||axis==='column','Invalid table axis');
        if(o.kind==='insertAxis')return {...base,table,axis,after:axisId(o.after)};
        check(o.id!==0,'Cannot remove the header row or first column');
        return {...base,table,axis,id:axisId(o.id)};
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
        const format=attributes(o.format,allowed);
        check(ranges.length&&Object.keys(format).length,'Empty format operation');
        check(!format.table&&!format.embed&&!format.image,'Use insertObject for an embedded object');
        if(ranges.some(([id])=>id==='root'))check(own(format,'block')||own(format,'indent'),'Root requires a paragraph type or indent');
        return {...base,ranges,format};
    }
    check(prior(o.after),'Forward or cyclic insertion');
    check(Array.isArray(o.runs),'Expected replacement runs');
    const runs=o.runs.map(r=>{
        check(r&&validText(r.text)&&r.text.length,'Invalid text run');
        const marks=attributes(r.marks,allowed);
        const count=['table','image','embed'].filter(k=>marks[k]).length;
        check(!count||(count===1&&r.text==='\ufffc'),'Objects must occupy one replacement character');
        return {text:r.text,marks:Object.keys(marks).length?marks:plain};
    });
    const op={...base,ranges,after:o.after,runs};
    if(own(o,'paragraph')){
        const p=o.paragraph;
        check(p && prior(p.id) && allowed.has(p.type),'Invalid paragraph patch');
        op.paragraph={id:p.id,type:p.type};
    }
    return op;
}
// Immutable runs own their offsets. A projected piece records only its start
// in each coordinate system, even after an insertion at the very beginning.
const plain=Object.freeze({});
function pieceId(p,offset){
    const s=p.index.series;
    return s?s.actor+':'+(s.clock+p.at+offset)+':0':p.prefix+(p.at+offset);
}
const runIndexes=new WeakMap();
// Share the last scalar for each hash slot. Never retain arbitrary text runs.
const scalarIndexes=new Array(256);
const singleScalar=text=>text.length===1||text.length===2&&text.codePointAt(0)>65535;
function runIndex(r){
    const scalar=singleScalar(r.text);
    const slot=scalar?r.text.codePointAt(0)%scalarIndexes.length:0;
    if(scalar&&scalarIndexes[slot]?.text===r.text)return scalarIndexes[slot];
    let index=runIndexes.get(r);
    if(index)return index;
    if(r.text.length>=256&&typeof __inlay_rich_offsets==='function'){
        const data=__inlay_rich_offsets(r.text),length=data[0],byte=data[1];
        let cursor=2;
        const column=()=>{const start=cursor;cursor+=length+1;return data.subarray(start,cursor);};
        const utf8=byte===length?null:column(),utf16=r.text.length===length?null:column();
        index={text:r.text,utf8,utf16,length,byte,breaks:data.subarray(cursor)};
        if(r.series)index.series=r.series;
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
    index={text,utf8,utf16,length,breaks,byte};
    if(r.series)index.series=r.series;
    if(scalar)scalarIndexes[slot]=index;
    else runIndexes.set(r,index);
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
// Seed coordinates are zero-based. Inserted rows and columns use their
// operation ID. Hidden axes remain anchors for inserts made by another writer.
function tableAxis(n,axis,edits){
    const next=new Map(),removed=new Set();
    for(const {op,enabled} of edits){
        if(op.axis!==axis)continue;
        if(op.kind==='insertAxis'){
            const id=key(op);
            if(!next.has(op.after))next.set(op.after,[]);
            next.get(op.after).push(id);
            if(!enabled)removed.add(id);
        }else if(enabled)removed.add(op.id);
    }
    const ids=[],stack=[];
    for(let i=0;i<n;i++){
        stack.push(i);
        while(stack.length){
            const id=stack.pop();
            if(!removed.has(id))ids.push(id);
            const children=next.get(id);
            if(children)for(const child of children)stack.push(child);
        }
    }
    return ids;
}
function tableView(id,initial,edits){
    const rows=tableAxis(initial.length,'row',edits),cols=tableAxis(initial[0].length,'column',edits);
    if(!edits.length)return {id,rows,cols,values:initial};
    const byRow=new Map(rows.map((key,i)=>[key,i])),byCol=new Map(cols.map((key,i)=>[key,i]));
    const values=rows.map(row=>cols.map(col=>initial[row]?.[col]??''));
    const merges=new Map();
    let spans=initial.some(row=>row.some(v=>v.startsWith(mergeAnchor)));
    for(const {op,enabled} of edits)if(enabled&&op.kind==='cells'){
        const changes=op.changes;
        // A merge applies only if its original cells still form the same rectangle.
        if(changes.some(c=>c.value===mergeCover)){
            const first=changes[0],cell=decodeTableCell(first.value);
            const top=byRow.get(first.row),left=byCol.get(first.column);
            if(!cell.anchor||top===undefined||left===undefined)continue;
            const {rowSpan,colSpan}=cell.anchor;
            if(changes.length!==rowSpan*colSpan)continue;
            const texts=[];
            const intact=changes.every((c,i)=>{
                const r=top+Math.floor(i/colSpan),k=left+i%colSpan;
                if(rows[r]!==c.row||cols[k]!==c.column)return false;
                const old=decodeTableCell(values[r][k]);
                if(old.covered||old.anchor)return false;
                if(old.text)texts.push(old.text);
                return true;
            });
            if(!intact||texts.join(' ')!==cell.text)continue;
            spans=true;
            const original=changes.map(c=>{
                const row=byRow.get(c.row),column=byCol.get(c.column);
                return {row,column,value:values[row][column]};
            });
            for(const c of original)merges.set(c.row*cols.length+c.column,original);
        }else{
            for(const change of changes){
                const r=byRow.get(change.row),k=byCol.get(change.column);
                if(r===undefined||k===undefined)continue;
                const original=merges.get(r*cols.length+k);
                if(!original||decodeTableCell(change.value).anchor)continue;
                for(const c of original){
                    values[c.row][c.column]=c.value;
                    merges.delete(c.row*cols.length+c.column);
                }
            }
        }
        for(const c of changes){
            const r=byRow.get(c.row),k=byCol.get(c.column);
            if(c.value.startsWith(mergeAnchor))spans=true;
            if(r!==undefined&&k!==undefined)values[r][k]=c.value;
        }
    }
    if(!spans)return {id,rows,cols,values};
    // Check imported spans and spans whose axes changed during replay.
    const covered=new Set();
    for(let r=0;r<rows.length;r++)for(let c=0;c<cols.length;c++){
        const raw=values[r][c];
        if(raw===mergeCover){if(!covered.has(r*cols.length+c))values[r][c]='';continue;}
        if(!raw.startsWith(mergeAnchor))continue;
        const {anchor,text}=decodeTableCell(raw);
        if(!anchor)continue;
        const bottom=r+anchor.rowSpan,right=c+anchor.colSpan;
        let valid=bottom<=rows.length&&right<=cols.length;
        for(let y=r;valid&&y<bottom;y++)for(let x=c;x<right;x++){
            if((y!==r||x!==c)&&(values[y][x]!==mergeCover||covered.has(y*cols.length+x))){valid=false;break;}
        }
        if(!valid){values[r][c]=plainCell(text);continue;}
        for(let y=r;y<bottom;y++)for(let x=c;x<right;x++)covered.add(y*cols.length+x);
    }
    return {id,rows,cols,values};
}
const mergeAnchor='\uE001',mergeCover='\uE000',mergeSep='\uE002';
function plainCell(value){
    return typeof value==='string'&&(value===mergeCover||value.startsWith(mergeAnchor))?mergeAnchor+mergeSep+value:value;
}
function decodeTableCell(value){
    if(typeof value==='string'&&value.startsWith(mergeAnchor+mergeSep))return {text:value.slice(2),anchor:null,covered:false};
    if(typeof value!=='string')return {text:'',anchor:null,covered:false};
    if(value===mergeCover)return {text:'',anchor:null,covered:true};
    if(value.startsWith(mergeAnchor)){
        const end=value.indexOf(mergeSep);
        if(end>mergeAnchor.length){
            const [rs,cs]=value.slice(mergeAnchor.length,end).split('x').map(Number);
            if(Number.isInteger(rs)&&rs>=1&&Number.isInteger(cs)&&cs>=1)
                return {text:value.slice(end+1),anchor:{rowSpan:rs,colSpan:cs},covered:false};
        }
    }
    return {text:value,anchor:null,covered:false};
}
function encodeMergedCell(rowSpan,colSpan,text){return mergeAnchor+rowSpan+'x'+colSpan+mergeSep+text;}
function displayTable(table){return table.map(row=>row.map(value=>decodeTableCell(value).text));}
function tableLayout(raw){
    const rows=raw.length,cols=raw[0]?.length||0;
    const occupied=Array.from({length:rows},()=>Array(cols).fill(false)),cells=[];
    for(let r=0;r<rows;r++)for(let c=0;c<cols;c++){
        if(occupied[r][c])continue;
        const cell=decodeTableCell(raw[r][c]);
        const rs=cell.anchor?.rowSpan??1,cs=cell.anchor?.colSpan??1;
        check(r+rs<=rows&&c+cs<=cols,'Merged cell exceeds table bounds');
        for(let rr=r;rr<r+rs;rr++)for(let cc=c;cc<c+cs;cc++){
            check(!occupied[rr][cc]&&((rr===r&&cc===c)||raw[rr][cc]===mergeCover),'Invalid merged cell coverage');
            occupied[rr][cc]=true;
        }
        cells.push({row:r,column:c,rowSpan:rs,colSpan:cs,text:cell.text,header:r===0});
    }
    return {rows,cols,cells};
}
function mergedGrid(layout,opts={}){
    const id=opts.id||'table';
    const columns=Array.from({length:layout.cols},(_,i)=>({key:String(i),title:'',sortable:false,resizable:true,minWidth:48}));
    return ui.table({id,cls:'w-full',columns,spanCells:layout.cells,cellIdPrefix:id,headerHeight:34,rowHeight:34,cellPaddingX:8,
        onCellClick:opts.onClick?e=>opts.onClick(e.row,e.column):undefined});
}
function projection(rootLine){
    return {rootLine,pieces:[],lineGroups:[],tables:new Map(),length:0,lineCount:1,bytes:0,units:0,text:''};
}
function runSlice(index,begin,end){
    return index.utf16?index.text.slice(index.utf16[begin],index.utf16[end]):index.text.slice(begin,end);
}
function appendPiece(v,prefix,at,marks,index,begin,end){
    const firstBreak=breakIndex(index.breaks,begin),count=breakIndex(index.breaks,end)-firstBreak;
    const length=end-begin;
    const piece={prefix,at,start:v.length,end:v.length+length,marks,begin,index,
        unit:v.units,byte:v.bytes,paragraph:v.lineCount-1,firstBreak};
    v.pieces.push(piece);
    if(count){
        if(marks.block==='ordered'){
            const previous=v.lineGroups.at(-1);
            piece.listStart=previous?.listStart??v.lineCount;
            if(!previous&&v.rootLine.type==='ordered')piece.listStart=0;
        }
        v.lineGroups.push(piece);v.lineCount+=count;
    }
    v.length+=length;
    v.units+=index.utf16?index.utf16[end]-index.utf16[begin]:length;
    v.bytes+=index.utf8?index.utf8[end]-index.utf8[begin]:length;
}
function project(ordered,disabled){
    const tableEdits=new Map();
    const events=new Map(),stack=[];
    let first='paragraph',firstIndent=0;
    function event(prefix,point){
        let list=events.get(prefix);
        if(!list)events.set(prefix,list=[]);
        list.push(point);
    }
    function effect(ref,op){
        const [id,count]=ref;
        if(id==='root'){
            if(own(op.format,'block'))first=op.format.block;
            if(own(op.format,'indent'))firstIndent=op.format.indent??0;
            return;
        }
        const colon=id.lastIndexOf(':'),prefix=id.slice(0,colon+1),i=Number(id.slice(colon+1));
        event(prefix,{i,op,delta:1});event(prefix,{i:i+count,op,delta:-1});
    }
    for(const o of ordered){
        if(isTreeKind(o.kind))continue;
        const enabled=!disabled.has(key(o));
        if(o.table){
            if(!tableEdits.has(o.table))tableEdits.set(o.table,[]);
            tableEdits.get(o.table).push({op:o,enabled});continue;
        }
        if(enabled){
            for(const ref of o.ranges)effect(ref,o);
            if(o.paragraph)effect([o.paragraph.id,1],{actor:o.actor,clock:o.clock,format:{block:o.paragraph.type}});
        }
        if(o.kind!=='replace'||!o.runs.length)continue;
        if(o.after==='root')stack.push(o);
        else{
            const colon=o.after.lastIndexOf(':');
            event(o.after.slice(0,colon+1),{i:Number(o.after.slice(colon+1))+1,child:o});
        }
    }
    const locations=new Map(),chunks=[];
    const v=projection({start:0,type:first,id:'root',indent:firstIndent});
    while(stack.length){
        let a=stack[stack.length-1];
        if(a.kind){
            const id=key(a),prefix=id+':',enabled=!disabled.has(id);
            const edges=events.get(prefix)??[];
            events.delete(prefix);
            edges.sort((x,y)=>x.i-y.i);
            a=stack[stack.length-1]={prefix,runs:a.runs,enabled,visible:enabled,run:0,offset:0,index:0,edges,edge:0};
            if(!a.runs[0].series)locations.set(prefix,[]);
        }
        const point=a.edges[a.edge];
        if(point?.i===a.index){
            // Stable sort and a LIFO stack put the newest child first. A child
            // stays visible when its anchor is hidden by deletion or undo.
            while(a.edges[a.edge]?.i===a.index){
                const {child,op,delta}=a.edges[a.edge++];
                if(child){stack.push(child);continue;}
                const active=a.active??=new Map(),count=(active.get(op)||0)+delta;
                if(count)active.set(op,count);else active.delete(op);
            }
            a.visible=a.enabled;a.patch=null;
            if(a.active?.size)for(const op of [...a.active.keys()].sort(compare)){
                if(!op.format){a.visible=false;break;}
                a.patch={...a.patch,...op.format};
            }
            continue;
        }
        if(a.run===a.runs.length){stack.pop();continue;}
        const r=a.runs[a.run];
        if(a.offset===runIndex(r).length){++a.run;a.offset=0;continue;}
        const at=a.index,visible=a.visible;
        let marks=a.patch?{...r.marks,...a.patch}:r.marks;
        const start=v.length,begin=a.offset,index=runIndex(r);
        const until=point?Math.min(index.length,begin+point.i-at):index.length;
        if(visible){
            if(marks.table){
                const id=a.prefix+at,t=tableView(id,marks.table,tableEdits.get(id)||[]);
                v.tables.set(start,t);marks={...marks,table:t.values};
            }
            chunks.push(runSlice(index,begin,until));
            appendPiece(v,a.prefix,at,marks,index,begin,until);
        }
        a.index+=until-begin;a.offset=until;
        locations.get(a.prefix)?.push({at,limit:a.index,start,end:v.length});
    }
    function locate(id){
        if(id==='root')return 0;
        const at=id.lastIndexOf(':'),i=Number(id.slice(at+1)),list=locations.get(id.slice(0,at+1));
        if(!list)return;
        let lo=0,hi=list.length;
        while(lo<hi){const mid=(lo+hi)>>1;if(list[mid].limit<=i)lo=mid+1;else hi=mid;}
        const p=list[lo];if(p)return Math.min(p.end,p.start+i-p.at+1);
    }
    v.text=chunks.join('');
    v.locate=locate;
    return v;
}
function slicePieces(v,from,to,append){
    if(from===to)return;
    for(let i=pieceIndex(v,from);i<v.pieces.length&&v.pieces[i].start<to;i++){
        const p=v.pieces[i],delta=Math.max(from-p.start,0);
        append(p.prefix,p.at+delta,p.marks,p.index,p.begin+delta,p.begin+Math.min(to,p.end)-p.start);
    }
}
// Convert a batch of independent scalar inserts into one text index. The
// clock of each scalar is implicit; the log and the exported IDs never change.
function mergeTail(v,actor,n,base=0){
    const batch=64,cut=v.pieces.length-batch;
    if(cut<base||n%batch)return;
    const text=[];
    for(let i=cut;i<v.pieces.length;i++){
        const p=v.pieces[i];
        if(p.marks!==plain||p.at||p.index.length!==1||p.prefix!==actor+':'+(n-batch+1+i-cut)+':')return;
        text.push(p.index.text);
    }
    const p=v.pieces[cut],series={actor,clock:n-batch+1};
    const index=runIndex({text:text.join(''),series});
    truncatePieces(v,cut);
    appendPiece(v,p.prefix,0,plain,index,0,batch);
}
function truncatePieces(v,cut){
    const p=v.pieces[cut];
    v.length=p.start;v.units=p.unit;v.bytes=p.byte;v.lineCount=p.paragraph+1;
    v.pieces.length=cut;
    while(v.lineGroups.length&&v.lineGroups.at(-1).start>=v.length)v.lineGroups.pop();
}
// A virtual list can keep the old projection after edits. Only transfer the
// prefix arrays when no consumer has retained them and the edit ends at EOF.
function prefixView(v,from,to){
    const next=projection(v.rootLine);
    if(to===v.length&&!v.retained){
        const cut=pieceIndex(v,from),p=v.pieces[cut];
        next.pieces=v.pieces;next.lineGroups=v.lineGroups;
        if(p)truncatePieces(next,cut);
        else{next.length=v.length;next.units=v.units;next.bytes=v.bytes;next.lineCount=v.lineCount;}
        if(p&&p.start<from)appendPiece(next,p.prefix,p.at,p.marks,p.index,p.begin,p.begin+from-p.start);
    }else slicePieces(v,0,from,(...part)=>appendPiece(next,...part));
    return next;
}
function spliceText(v,from,to,op,inverse){
    const left=offsetAt(v,from,true),right=offsetAt(v,to,true);
    const next=prefixView(v,from,to);
    let text='';
    if(inverse){
        for(const part of inverse.removed){
            const {index,begin,end}=part;
            appendPiece(next,part.prefix,part.at,part.marks,index,begin,end);
            text+=runSlice(index,begin,end);
        }
    }else if(op){
        const prefix=key(op)+':';
        for(const r of op.runs){
            const index=runIndex(r);
            appendPiece(next,prefix,next.length-from,r.marks,index,0,index.length);
            text+=r.text;
        }
        if(to===v.length)mergeTail(next,op.actor,op.clock);
    }
    slicePieces(v,to,v.length,(...part)=>appendPiece(next,...part));
    next.text=v.text.slice(0,left)+text+v.text.slice(right);
    return next;
}
function visiblePosition(v,id){
    if(id==='root')return 0;
    const colon=id.lastIndexOf(':'),prefix=id.slice(0,colon+1),offset=Number(id.slice(colon+1));
    for(let i=v.pieces.length-1;i>=0;i--){
        const p=v.pieces[i];
        const s=p.index.series;
        if(s){
            if(offset!==0||!prefix.startsWith(s.actor+':'))continue;
            const delta=Number(prefix.slice(s.actor.length+1,-1))-s.clock-p.at;
            if(delta>=0&&delta<p.end-p.start)return p.start+delta+1;
        }else if(p.prefix===prefix&&offset>=p.at&&offset<p.at+p.end-p.start)return p.start+offset-p.at+1;
    }
}
function canSplice(v,op){
    return op.kind==='replace'&&!op.paragraph&&!v.tables.size&&!op.runs.some(r=>r.marks.table);
}

function projectDocument({ordered:ops,disabled},tree){
    const candidate=project(ops,disabled);
    if(!tree||!candidate.length)return candidate;
    try{
        validateBlockTree(candidate,tree);
        return candidate;
    }catch(error){
        // Only resolve an independently valid pair. A later clock may depend on the other edit.
        const formats=ops.filter(o=>o.kind==='format');
        function without(op,field){
            const format={...op.format};
            delete format[field];
            const filtered=ops.map(o=>o===op?{...op,format}:o);
            const view=project(filtered,disabled);
            try{validateBlockTree(view,tree);return view;}
            catch(err){if(!(err instanceof RangeError))throw err;}
        }
        const types=new Map();
        for(const op of formats)if(own(op.format,'block')){
            if(!types.has(op.clock))types.set(op.clock,[]);
            types.get(op.clock).push(op);
        }
        for(const op of formats.sort(compare)){
            if(!own(op.format,'indent')||!types.has(op.clock))continue;
            const resolved=without(op,'indent');
            if(resolved&&types.get(op.clock).some(t=>t.actor!==op.actor&&without(t,'block')))return resolved;
        }
        throw error;
    }
}
function pieceIndex(v,i){
    let lo=0,hi=v.pieces.length;
    while(lo<hi){const mid=(lo+hi)>>1;if(v.pieces[mid].end<=i)lo=mid+1;else hi=mid;}
    return lo;
}
function marksOf(v,i){return i<0?{}:v.pieces[pieceIndex(v,i)]?.marks||{};}
function breakIndex(breaks,offset){
    let lo=0,hi=breaks.length;
    while(lo<hi){
        const mid=(lo+hi)>>>1;
        if(breaks[mid]<offset)lo=mid+1;else hi=mid;
    }
    return lo;
}
// A visible piece borrows a slice of the immutable run's newline offsets.
function paragraphIndex(v,i){
    const p=v.pieces[pieceIndex(v,i)];
    return p?p.paragraph+breakIndex(p.index.breaks,p.begin+i-p.start)-p.firstBreak:v.lineCount-1;
}
function lineAt(v,i){
    if(!i)return v.rootLine;
    let lo=0,hi=v.lineGroups.length;
    while(lo+1<hi){
        const mid=(lo+hi)>>>1;
        if(v.lineGroups[mid].paragraph<i)lo=mid;else hi=mid;
    }
    const p=v.lineGroups[lo];
    const n=p.index.breaks[p.firstBreak+i-p.paragraph-1]-p.begin;
    return {start:p.start+n+1,type:p.marks.block||'paragraph',id:pieceId(p,n),indent:p.marks.indent||0,
        ordinal:p.listStart===undefined?0:i-p.listStart+1};
}
function lineEnd(v,i){return i+1<v.lineCount?lineAt(v,i+1).start-1:v.length;}
function cleanMarks(m){
    const result={};
    for(const k of Object.keys(m).sort())if(k!=='block'&&m[k]!==null&&m[k]!==false)result[k]=m[k];
    return result;
}
function sliceBlocks(v,from,to,startLine=lineAt(v,paragraphIndex(v,from))){
    const blocks=[{type:startLine.type,...(startLine.indent?{indent:startLine.indent}:{}),runs:[]}];
    let last='',runs=blocks[0].runs;
    for(let j=pieceIndex(v,from);j<v.pieces.length&&v.pieces[j].start<to;++j){
        const p=v.pieces[j],m=cleanMarks(p.marks),key=JSON.stringify(m);
        const text=v.text.slice(offsetAt(v,Math.max(from,p.start),true),offsetAt(v,Math.min(to,p.end),true));
        for(const chunk of text.split(/([\n\ufffc])/)){
            if(!chunk)continue;
            if(chunk==='\n'){runs=[];blocks.push({type:p.marks.block||'paragraph',...(p.marks.indent?{indent:p.marks.indent}:{}),runs});last='';continue;}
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
        if(i)runs.push({text:'\n',marks:{block:b.type,...(b.indent?{indent:b.indent}:{})}});
        for(const r of b.runs)runs.push(r);
    });
    return runs;
}
const lineNodeId=id=>id==='root'?'rich:root':id;
function richBaseForest(v){
    if(!v.length)return [];
    const blocks=v.blocks||(v.blocks=sliceBlocks(v,0,v.length));
    const root=[],stack=[];
    for(let i=0;i<blocks.length;i++){
        const b=blocks[i],line=lineAt(v,i),depth=b.indent||0;
        check(line&&depth<=stack.length,'Invalid block nesting: missing parent at depth '+depth);
        const text=(b.runs||[]).map(r=>r.text).join('');
        const node={id:lineNodeId(line.id),type:b.type,text,runs:copy(b.runs||[]),children:[]};
        if(depth===0)root.push(node);else stack[depth-1].children.push(node);
        stack.length=depth;stack.push(node);
    }
    return root;
}
function findTreeNode(nodes,id){
    for(const n of nodes){if(n.id===id)return n;const found=findTreeNode(n.children,id);if(found)return found;}
    return null;
}
const internals=new WeakMap();
export function createDocument(actor,initial='',documentSchema=defaultSchema){
    check(actorOK(actor)&&actor!=='seed'&&validText(initial),'Invalid replica or initial text');
    check(documentSchema&&documentSchema.blocks&&documentSchema.names instanceof Set,'Expected a schema from createSchema');
    const allowedBlocks=documentSchema.blocks,allowed=documentSchema.names,allowedTree=documentSchema.tree??null;
    const treeEntry=treeSchema(documentSchema);
    const log=new Map(),peers=new Map(),listeners=new Set();
    let clock=0,view=null,version=0,revision=0,hasStructure=false;
    const current=()=>view||(view=projectDocument(replayOps(log),allowedTree));
    const localEvents=new Set();
    // A single cursor splits undone edits from the applied prefix. Local
    // inverses use the same dense slots and expire together on remote changes.
    const history=[],inverses=[];
    let head=0;
    function record(n,edit){
        if(head<history.length){
            history.length=head;
            if(inverses.length>head)inverses.length=head;
        }
        if(edit!==undefined)inverses[head]=edit;
        history.push(n);++head;
    }
    function recover(){
        head=history.length=inverses.length=0;
        const writer=log.get(actor);
        if(!writer)return;
        for(const n of clocks(writer)){
            const row=writer[n];
            if(typeof row!=='number')record(n);
            else if(row>0&&history[head]===row)++head;
            else if(row<0&&history[head-1]===-row)--head;
        }
    }
    function resolve(cursor){
        const v=current(),{actor,anchor,head}=cursor;
        const locate=id=>v.hidden?.has(id)?v.hidden.get(id):v.locate?.(id)??visiblePosition(v,id);
        let a=locate(anchor),b=anchor===head?a:locate(head);
        if((a===undefined&&!v.hidden?.has(anchor))||(b===undefined&&!v.hidden?.has(head))){
            // Replay once for all hidden peer endpoints. Only keep positions,
            // never another document or a second set of pieces.
            const ids=new Set([anchor,head]);
            for(const p of peers.values()){ids.add(p.anchor);ids.add(p.head);}
            const replay=projectDocument(replayOps(log,[],ids),allowedTree);
            v.hidden=new Map();
            for(const id of ids)v.hidden.set(id,replay.locate(id));
            a=v.hidden.get(anchor);b=v.hidden.get(head);
        }
        return {actor,anchor:a,head:b};
    }
    function toggleProjection(v,op){
        const edit=inverses[op.enabled?head:head-1];
        if(edit===undefined)return null;
        const records=log.get(actor),row=records[op.target];
        if(typeof edit==='number'){
            // A single scalar and its immediate erasure need only the offset.
            const erased=isErasure(row);
            const n=erased?op.target-1:op.target;
            return op.enabled===erased?spliceText(v,edit,edit+1,null):
                spliceText(v,edit,edit,unpackOp(actor,n,records[n]));
        }
        return op.enabled?spliceText(v,edit.from,edit.to,unpackOp(actor,op.target,row)):
            spliceText(v,edit.from,edit.end,null,edit);
    }
    function editProjection(v,op,from,to){
        const removed=[];
        slicePieces(v,from,to,(prefix,at,marks,index,begin,end)=>removed.push({prefix,at,marks,index,begin,end}));
        const next=spliceText(v,from,to,op);
        const end=to+next.length-v.length;
        const tiny=from===to&&end===from+1||end===from&&to===from+1&&
            op.ranges[0][0]===actor+':'+(op.clock-1)+':0'&&inverses[head-1]===from;
        return {view:next,inverse:tiny?from:{from,to,end,removed}};
    }
    function range(from,to){
        check(Number.isInteger(from)&&Number.isInteger(to)&&from>=0&&from<=to&&to<=current().length,'Selection outside document');
        const ids=[],v=current();
        if(from===to)return ids;
        // A replay can split a run differently after undo. Wire intervals depend
        // only on consecutive character IDs, never on those temporary cuts.
        let prefix='',limit=0;
        for(let j=pieceIndex(v,from);j<v.pieces.length&&v.pieces[j].start<to;++j){
            const p=v.pieces[j];
            const begin=Math.max(p.start,from),count=Math.min(p.end,to)-begin;
            const at=p.at+begin-p.start;
            if(p.index.series){
                for(let k=0;k<count;++k)ids.push([pieceId(p,begin-p.start+k),1]);
                prefix='';continue;
            }
            if(p.prefix===prefix&&at===limit)ids[ids.length-1][1]+=count;
            else ids.push([p.prefix+at,count]);
            prefix=p.prefix;limit=at+count;
        }
        return ids;
    }
    function tableAt(at){
        const t=current().tables.get(at);
        check(t,'Expected a table at this position');return t;
    }
    function writeCells(t,changes){
        return local({kind:'cells',table:t.id,changes:changes.map(c=>({
            row:t.rows[c.row],column:t.cols[c.column],value:c.value
        }))});
    }
    function checkAxis(t,axis,index,insert){
        for(let r=0;r<t.rows.length;r++)for(let c=0;c<t.cols.length;c++){
            const {anchor}=decodeTableCell(t.values[r][c]);
            if(!anchor)continue;
            const start=axis==='row'?r:c,span=axis==='row'?anchor.rowSpan:anchor.colSpan;
            check(index<start||index>=start+span||(insert&&index===start),'Split merged cells before resizing this range');
        }
    }
    function boundary(i){range(i,i);return i===0?'root':range(i-1,i)[0][0];}
    function changed(content=true,validated=null){
        if(content){view=validated;++revision;}
        ++version;
        for(const f of [...listeners])f(content);
    }
    function validateCandidate(added,localOp){
        const plan=replayOps(log,added.values()),{ordered,disabled}=plan;
        if(!ordered.length)return projection({start:0,type:'paragraph',id:'root',indent:0});
        const candidate=projectDocument(plan,allowedTree);
        const structural=hasStructure||ordered.some(o=>isTreeKind(o.kind));
        if(structural){
            const next=materializeTree(ordered,treeEntry,true,disabled,richBaseForest(candidate));
            if(localOp&&next.rejected.has(key(localOp)))throw next.rejected.get(key(localOp));
        }
        hasStructure=structural;
        return candidate;
    }
    function remoteProjection(op){
        if(!view||allowedTree||hasStructure||op.clock<=clock||!canSplice(view,op))return null;
        const from=visiblePosition(view,op.after);
        if(from===undefined)return null;
        let to=from;
        for(const [,count] of op.ranges){
            if(count>view.length-to)return null;
            to+=count;
        }
        const expected=range(from,to);
        if(expected.length!==op.ranges.length||expected.some(([id,n],i)=>id!==op.ranges[i][0]||n!==op.ranges[i][1]))return null;
        // Native offset conversion can reject a run. Finish it before moving any prefix arrays.
        for(const run of op.runs)runIndex(run);
        return spliceText(view,from,to,op);
    }
    function accept(batch){
        check(Array.isArray(batch),'Expected operations');
        const added=new Map();
        for(let i=0;i<batch.length;i++){
            const o=validateAny(batch[i],allowed,treeEntry),id=key(o),row=log.get(o.actor)?.[o.clock];
            const prior=row===undefined?added.get(id):unpackOp(o.actor,o.clock,row);
            if(prior){check(JSON.stringify(prior)===JSON.stringify(o),'Replica clock collision: '+id);continue;}
            added.set(id,o);
        }
        if(!added.size)return 0;
        const delta=added.size===1?remoteProjection(added.values().next().value):null;
        const candidate=delta??validateCandidate(added);
        inverses.length=0;
        for(const o of added.values()){clock=Math.max(clock,o.clock);store(log,o);}
        if([...added.values()].some(o=>o.actor===actor))recover();
        changed(true,candidate);
        return added.size;
    }
    function local(data,from=0,to=0){
        const o=validateAny({...data,actor,clock:clock+1},allowed,treeEntry);
        const v=current();
        if(o.kind==='replace'&&o.runs.length){
            const added=o.runs.reduce((n,r)=>n+runIndex(r).byte,0);
            check(v.bytes+added-offsetAt(v,to,false)+offsetAt(v,from,false)<1048576,
                'Input limit: split the document before inserting more text');
        }
        let candidate=null,inverse;
        if(allowedTree||hasStructure||isTreeKind(o.kind))candidate=validateCandidate(new Map([[key(o),o]]),o);
        else if(o.kind==='toggle')candidate=toggleProjection(v,o);
        else if(canSplice(v,o))({view:candidate,inverse}=editProjection(v,o,from,to));
        store(log,o);clock=o.clock;
        if(o.kind==='toggle')head+=o.enabled?1:-1;
        else record(clock,inverse);
        changed(true,candidate);
        for(const fn of [...localEvents])fn(o);
        return copy(o);
    }
    if(initial)accept([{actor:'seed',clock:1,kind:'replace',after:'root',ranges:[],runs:[{text:initial,marks:{}}]}]);

    // The new document stays private until every record validates. Project the
    // formatted prefix once, then append plain suffix pieces without creating
    // intermediate strings. Overlapping clocks and other anchors need full replay.
    function restore(groups){
        check(Array.isArray(groups),'Expected operation groups');
        for(const g of groups)check(Array.isArray(g)&&g.length>=3&&actorOK(g[0])&&clockOK(g[1])&&
            clockOK(g[1]+(g.length-3)),'Invalid operation group');
        groups.sort((a,b)=>a[1]-b[1]);
        let prefixClock=0;
        for(const g of groups){
            for(let i=g.length-1;i>=2;--i){
                if(typeof g[i]==='object'&&!Array.isArray(g[i])){
                    prefixClock=Math.max(prefixClock,g[1]+(i-2));break;
                }
            }
        }
        let suffix=!allowedTree,base=0,owner;
        // Rebuild the local stack once, even if the writers alternated on every edit.
        let localTail=groups.length;
        while(localTail&&groups[localTail-1][0]===actor)--localTail;
        function tail(){
            const p=view.pieces.at(-1);
            return p?pieceId(p,p.end-p.start-1):'root';
        }
        function append(writer,n,text,fresh){
            const index=runIndex({text});
            if(fresh)record(n,index.length===1?view.length:undefined);
            appendPiece(view,writer+':'+n+':',0,plain,index,0,index.length);
            if(!fresh)mergeTail(view,writer,n,base);
        }
        function replayToggles(writer,records,group,i,n){
            // The archive has no observers between consecutive toggles. Check
            // every target but only apply the net movement of the history cursor.
            const before=head;
            let end=i;
            while(typeof group[end]==='number'){
                const row=group[end],slot=row>0?head:head-1;
                if(history[slot]!==Math.abs(row)||inverses[slot]===undefined)break;
                head+=row>0?1:-1;
                records[n++]=row;group[end++]=null;
            }
            const redoing=head>before;
            for(let slot=before;slot!==head;){
                const target=history[redoing?slot++:--slot];
                const erased=isErasure(records[target]);
                if(redoing===erased){
                    const p=view.pieces.at(-1);
                    truncatePieces(view,view.pieces.length-1);
                    if(p.end-p.start>1)appendPiece(view,p.prefix,p.at,plain,p.index,0,p.end-p.start-1);
                }else{
                    const birth=erased?target-1:target,insert=records[birth];
                    append(writer,birth,typeof insert==='string'?insert:insert[1],false);
                }
            }
            return end;
        }
        for(let g=0;g<groups.length;++g){
            const group=groups[g],[writer,start]=group;
            if(!log.has(writer))log.set(writer,Object.create(null));
            const records=log.get(writer);
            if(start<=clock)suffix=false;
            for(let i=2;i<group.length;i++){
                const n=start+(i-2),row=group[i];
                check(!own(records,n),'Duplicate operation clock');
                if(suffix&&n>prefixClock){
                    if(!view){
                        view=validateCandidate(new Map());
                        base=view.pieces.length;
                        view.locate=undefined;
                        suffix=!hasStructure&&!view.tables.size;
                    }
                    // Only the current writer can undo a tail edit directly.
                    if(owner!==writer){
                        owner=writer;
                        if(g>=localTail)recover();
                        else head=history.length=inverses.length=0;
                    }
                    const after=typeof row==='string'?writer+':'+(n-1)+':0':Array.isArray(row)&&row.length===2?row[0]:null;
                    if(suffix&&after===tail()){
                        const text=typeof row==='string'?row:row[1];
                        check(validText(text)&&text.length,'Invalid text run');
                        records[n]=row;group[i]=null;
                        // An immediate erasure leaves no visible piece. Keep both
                        // records so undo and remote descendants retain their IDs.
                        const next=group[i+1];
                        if(isErasure(next)&&next[0]===after&&singleScalar(text)){
                            records[n+1]=next;group[++i]=null;
                            record(n,view.length);record(n+1,view.length);
                        }else if(singleScalar(text)&&typeof next==='string'){
                            // Consume a chain directly from the archive. An erasure
                            // needs the preceding insert for the paired branch above.
                            const parts=[text];
                            record(n,view.length);
                            while(i+1<group.length){
                                const ch=group[i+1];
                                if(typeof ch!=='string'||!singleScalar(ch)||isErasure(group[i+2]))break;
                                check(validText(ch),'Invalid text run');
                                const clock=n+parts.length;
                                record(clock,view.length+parts.length);
                                records[clock]=ch;group[++i]=null;parts.push(ch);
                            }
                            const index=runIndex({text:parts.join(''),series:parts.length>1?{actor:writer,clock:n}:undefined});
                            appendPiece(view,writer+':'+n+':',0,plain,index,0,index.length);
                        }else append(writer,n,text,true);
                        continue;
                    }
                    if(suffix&&typeof row==='number'){
                        const end=replayToggles(writer,records,group,i,n);
                        if(end>i){i=end-1;continue;}
                    }
                    suffix=false;
                }
                records[n]=readRecord(writer,n,row,allowed,treeEntry,records[n-1]);
                group[i]=null;
            }
            clock=Math.max(clock,start+(group.length-3));
        }
        if(suffix&&view){
            const chunks=[view.text];
            for(let i=base;i<view.pieces.length;++i){
                const p=view.pieces[i];
                chunks.push(runSlice(p.index,p.begin,p.begin+p.end-p.start));
            }
            view.text=chunks.join('');
        }else{
            view=null;
            view=validateCandidate(new Map());
        }
        if(!suffix||owner!==actor)recover();
        if(log.size)changed(true,view);
    }
    const doc={
        actor,get text(){return current().text},get length(){return current().length},get version(){return version},get revision(){return revision},
        get canUndo(){return head>0},get canRedo(){return head<history.length},
        subscribe(fn){listeners.add(fn);return ()=>{listeners.delete(fn);};},
        unitAt(i){range(i,i);return offsetAt(current(),i,true);},
        indexFromUnit(n){return indexAtOffset(current(),n,true);},
        byteAt(i){range(i,i);return offsetAt(current(),i,false);},
        indexAt(byte){return indexAtOffset(current(),byte,false);},
        paragraph(i){
            range(i,i);const v=current(),at=paragraphIndex(v,i),line=lineAt(v,at);
            return {start:line.start,end:lineEnd(v,at),type:line.type,index:at,...(line.indent?{indent:line.indent}:{})};
        },
        selectionMarks(from,to){
            range(from,from);range(to,to);check(from<=to,'Reversed selection');
            const v=current();
            if(from===to){
                const line=lineAt(v,paragraphIndex(v,from));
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
                const v=current(),line=lineAt(v,paragraphIndex(v,from));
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
        setIndent(from,to,indent){
            range(from,from);range(to,to);check(from<=to,'Reversed selection');
            check(Number.isInteger(indent)&&indent>=0&&indent<=8,'Indent must be an integer from 0 to 8');
            const v=current(),ids=[];
            for(let j=paragraphIndex(v,from);j<v.lineCount;++j){
                const line=lineAt(v,j);if(line.start>to)break;
                ids.push([line.id,1]);
            }
            return local({kind:'format',ranges:ids,format:{indent}});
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
        resolve,
        marksAt(i){return copy(marksOf(current(),i));},
        replace(from,to,text,marks={}){
            check(validText(text),'Invalid replacement text');
            return doc.replaceRuns(from,to,text?[{text,marks}]:[]);
        },
        format(from,to,attrs){check(to>from,'Select text to format');return local({kind:'format',ranges:range(from,to),format:attrs});},
        block(from,to,type){
            range(from,from);range(to,to);check(from<=to,'Reversed selection');const ids=[],v=current();
            for(let j=paragraphIndex(v,from);j<v.lineCount;++j){
                const line=lineAt(v,j);if(line.start>=to&&line.start>from)break;
                ids.push([line.id,1]);
            }
            return local({kind:'format',ranges:ids,format:{block:type}});
        },
        editCells(at,changes){
            const t=tableAt(at);
            check(Array.isArray(changes),'Expected cell edits');
            return writeCells(t,changes.map(c=>{
                check(c&&Number.isInteger(c.row)&&Number.isInteger(c.column)&&validText(c.value),'Invalid cell edit');
                const cell=decodeTableCell(t.values[c.row]?.[c.column]);
                check(!cell.covered,'Edit the merged anchor or split the cell first');
                const value=cell.anchor?encodeMergedCell(cell.anchor.rowSpan,cell.anchor.colSpan,c.value):plainCell(c.value);
                return {row:c.row,column:c.column,value};
            }));
        },
        mergeCells(at,top,left,bottom,right){
            const t=tableAt(at);
            check([top,left,bottom,right].every(Number.isInteger),'Invalid merge range');
            check(top>=0&&left>=0&&bottom<t.rows.length&&right<t.cols.length&&top<=bottom&&left<=right&&(bottom>top||right>left),'Merge range outside table or too small');
            const texts=[];
            for(let r=top;r<=bottom;r++)for(let c=left;c<=right;c++){
                const cell=decodeTableCell(t.values[r][c]);
                check(!cell.covered&&!cell.anchor,'Only unmerged cells can be merged');
                if(cell.text)texts.push(cell.text);
            }
            const text=texts.join(' ');
            const changes=[];
            for(let r=top;r<=bottom;r++)for(let c=left;c<=right;c++){
                changes.push({row:r,column:c,value:r===top&&c===left?encodeMergedCell(bottom-top+1,right-left+1,text):mergeCover});
            }
            return writeCells(t,changes);
        },
        splitCell(at,row,column){
            const t=tableAt(at);
            check(Number.isInteger(row)&&Number.isInteger(column)&&row>=0&&column>=0&&row<t.rows.length&&column<t.cols.length,'Invalid merged cell address');
            const cell=decodeTableCell(t.values[row][column]);
            check(cell.anchor&&!cell.covered,'Cell is not a merged anchor');
            const {rowSpan,colSpan}=cell.anchor;
            check(row+rowSpan<=t.rows.length&&column+colSpan<=t.cols.length,'Merged cell exceeds table bounds');
            const changes=[{row,column,value:plainCell(cell.text)}];
            for(let r=row;r<row+rowSpan;r++)for(let c=column;c<column+colSpan;c++)if(r!==row||c!==column){
                check(decodeTableCell(t.values[r][c]).covered,'Merged cell is incomplete');
                changes.push({row:r,column:c,value:''});
            }
            return writeCells(t,changes);
        },
        insertAxis(at,axis,index){
            const t=tableAt(at),ids=axis==='row'?t.rows:t.cols;
            check(Number.isInteger(index)&&index>0&&index<=ids.length,'Insert after the header or first column');
            checkAxis(t,axis,index,true);
            return local({kind:'insertAxis',table:t.id,axis,after:ids[index-1]});
        },
        deleteAxis(at,axis,index){
            const t=tableAt(at),ids=axis==='row'?t.rows:t.cols;
            check(Number.isInteger(index)&&index>0&&index<ids.length,'Invalid row or column to delete');
            checkAxis(t,axis,index,false);
            return local({kind:'deleteAxis',table:t.id,axis,id:ids[index]});
        },
        insertObject(at,kind,value){
            check(['image','table','embed'].includes(kind),'Unknown embed');
            if(kind==='table'&&Array.isArray(value))value=value.map(row=>Array.isArray(row)?row.map(plainCell):row);
            return doc.replace(at,at,'\ufffc',{[kind]:value});
        },
        insertNode(parent,index,type,text='',runs){
            return local({kind:'insert',id:actor+':'+(clock+1),parent,index,type,text,...(runs?{runs}:{})});
        },
        moveNode(id,parent,index){return local({kind:'move',id,parent,index});},
        removeNode(id){return local({kind:'remove',id});},
        cutNode(id){
            const node=findTreeNode(doc.nodeTree(),id);
            check(id!=='root'&&node,'Tree node to cut is missing');
            const clipboard=cloneSubtree(node);
            local({kind:'remove',id});
            return clipboard;
        },
        pasteNode(clipboard,parent,index){
            check(clipboard&&typeof clipboard==='object'&&!Array.isArray(clipboard),'Expected a cut subtree or node shape');
            return local({kind:'paste',tree:clipboard,parent,index});
        },
        nodeTree(){
            const {ordered,disabled}=replayOps(log),v=current();
            const next=materializeTree(ordered,treeEntry,true,disabled,richBaseForest(v));
            return copy(next.root.children);
        },
        treeDocument(){return makeTreeView(doc,documentSchema);},
        undo(){if(!head)return;return local({kind:'toggle',target:history[head-1],enabled:false});},
        redo(){if(head===history.length)return;return local({kind:'toggle',target:history[head],enabled:true});},
        receive(batch){return accept(batch);},
        operations(){return exportOps(log);},
        serialize(){return JSON.stringify({schema,blocks:allowedBlocks.filter(n=>!blocks.includes(n)),...(allowedTree?{tree:allowedTree}:{}),groups:archiveGroups(log)});},
        cursor(anchor,head=anchor){return {actor,anchor:boundary(anchor),head:boundary(head)};},
        presence(p){
            check(actorOK(p.actor)&&[p.anchor,p.head].every(x=>x==='root'||idOK(x)),'Invalid cursor');
            const old=peers.get(p.actor);
            if(old?.anchor===p.anchor && old.head===p.head)return;
            peers.set(p.actor,{...p});changed(false);
        },
        leave(id){if(peers.delete(id))changed(false);},
        cursors(){return [...peers.values()].map(resolve);},
        schema(){return {blocks:[...allowedBlocks],...(allowedTree?{tree:copy(allowedTree)}:{})};},
        tree(){
            const root=[],stack=[];
            for(const b of doc.blocks()){
                const depth=b.indent||0;
                if(depth>stack.length)throw RangeError('Invalid block nesting: missing parent at depth '+depth);
                const item={...b,children:[]};
                if(depth===0)root.push(item);else stack[depth-1].children.push(item);
                stack.length=depth;stack.push(item);
            }
            return copy(root);
        },
        blocks(){
            const v=current();if(!v.blocks)v.blocks=sliceBlocks(v,0,v.length);
            return copy(v.blocks);
        },
        html(){return toHTML(doc.blocks());},markdown(){return toMarkdown(doc.blocks());}
    };
    internals.set(doc,{current,log,localEvents,documentSchema,restore,get hasStructure(){return hasStructure;}});
    return doc;
}
export function openDocument(actor,json){
    const snapshot=JSON.parse(json);
    check(snapshot?.schema===schema,'Unsupported rich document schema; expected '+schema);
    const doc=createDocument(actor,'',createSchema(snapshot));
    internals.get(doc).restore(snapshot.groups);
    return doc;
}
export function compactDocument(doc){
    const state=internals.get(doc);
    check(state,'Expected a rich document');
    if(state.hasStructure)return doc.serialize();
    const v=state.current(),runs=[];
    let start=0,previous;
    for(const p of v.pieces){
        const marks=cleanMarks(p.marks);
        if(p.marks.block&&p.marks.block!=='paragraph')marks.block=p.marks.block;
        const style=marks.table||marks.embed||marks.image?null:JSON.stringify(marks);
        if(style!==null&&style===previous)continue;
        if(runs.length)runs[runs.length-1].text=v.text.slice(start,p.unit);
        runs.push({marks});
        start=p.unit;previous=style;
    }
    if(runs.length)runs[runs.length-1].text=v.text.slice(start);
    return fromRuns('snapshot',v.rootLine,runs,state.documentSchema).serialize();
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
// Only a bare object can become a block table without losing inline formatting.
function standaloneTable(b){
    if(b.type!=='paragraph'||b.runs.length!==1)return;
    const m=b.runs[0].marks;
    if(m.table&&Object.keys(m).length===1)return m.table;
}
function tableBlock(table){
    check(table.length&&table[0].length&&table.every(row=>row.length===table[0].length),
        'Expected a nonempty rectangular table');
    return {type:'paragraph',runs:[{text:'\ufffc',marks:{table}}]};
}
function htmlTable(table){
    const layout=tableLayout(table),byRow=new Map();
    for(const cell of layout.cells){if(!byRow.has(cell.row))byRow.set(cell.row,[]);byRow.get(cell.row).push(cell);}
    const row=(cells,tag)=>'<tr>'+cells.map(cell=>{
        const attrs=(cell.colSpan>1?' colspan="'+cell.colSpan+'"':'')+(cell.rowSpan>1?' rowspan="'+cell.rowSpan+'"':'');
        return '<'+tag+attrs+'>'+esc(cell.text).replace(/\r/g,'&#13;')+'</'+tag+'>';
    }).join('')+'</tr>';
    const rows=[...Array(layout.rows).keys()].map(r=>row(byRow.get(r)||[],r===0?'th':'td'));
    return '<table><thead>'+rows[0]+'</thead><tbody>'+rows.slice(1).join('')+'</tbody></table>';
}
// Consume the entire fragment. Supports plain tables and colspan/rowspan markup.
function parseHTMLTable(s){
    const rows=[];let pos=0;
    function take(pattern){
        pattern.lastIndex=pos;
        const m=pattern.exec(s);
        if(m)pos=pattern.lastIndex;
        return m;
    }
    function row(){
        const cells=[];let cell;
        while((cell=take(/\s*<(td|th)(\s[^>]*)?>([^<]*)<\/\1\s*>/iy))){
            const rawAttrs=cell[2]||'';let colSpan=1,rowSpan=1;
            let rest=rawAttrs;
            for(const attr of rawAttrs.matchAll(/\s+(colspan|rowspan)\s*=\s*"([0-9]+)"/gi)){
                const n=Number(attr[2]);
                check(Number.isInteger(n)&&n>=1&&n<=128,'Invalid HTML table span');
                if(attr[1].toLowerCase()==='colspan')colSpan=n;else rowSpan=n;
                rest=rest.replace(attr[0],'');
            }
            check(!rest.trim(),'Unsupported HTML table cell attributes');
            cells.push({text:decode(cell[3]),colSpan,rowSpan});
        }
        check(take(/\s*<\/tr\s*>/iy),'Expected plain text table cells');
        rows.push(cells);
    }
    if(take(/\s*<thead\s*>/iy)){
        check(take(/\s*<tr\s*>/iy),'Missing table header row');row();
        check(take(/\s*<\/thead\s*>/iy),'Expected one table header row');
    }
    const body=take(/\s*<tbody\s*>/iy);
    while(take(/\s*<tr\s*>/iy))row();
    if(body)check(take(/\s*<\/tbody\s*>/iy),'Invalid table body');
    check(!s.slice(pos).trim(),'Unsupported table markup');
    const occupied=Array.from({length:rows.length},()=>[]);let cols=0;
    const placed=rows.map((cells,r)=>{
        const out=[];let c=0;
        for(const cell of cells){
            while(occupied[r][c])c++;
            check(r+cell.rowSpan<=rows.length,'HTML row span exceeds table height');
            for(let rr=r;rr<r+cell.rowSpan;rr++){
                for(let cc=c;cc<c+cell.colSpan;cc++){
                    check(!occupied[rr][cc],'Overlapping HTML table spans');
                    occupied[rr][cc]=true;
                }
            }
            out.push({col:c,...cell});cols=Math.max(cols,c+cell.colSpan);c+=cell.colSpan;
        }
        return out;
    });
    for(let r=0;r<rows.length;r++)for(let c=0;c<cols;c++)check(occupied[r]?.[c],'Ragged HTML table rows');
    const grid=Array.from({length:rows.length},()=>Array(cols).fill(''));
    for(let r=0;r<placed.length;r++)for(const cell of placed[r]){
        grid[r][cell.col]=cell.colSpan>1||cell.rowSpan>1?encodeMergedCell(cell.rowSpan,cell.colSpan,cell.text):plainCell(cell.text);
        for(let rr=r;rr<r+cell.rowSpan;rr++)for(let cc=cell.col;cc<cell.col+cell.colSpan;cc++)if(rr!==r||cc!==cell.col)grid[rr][cc]=mergeCover;
    }
    return tableBlock(grid);
}
// GFM trims cell padding and splits physical lines. References preserve the
// edge spaces and line breaks that would otherwise change the cell contents.
function markdownTable(table){
    const shown=displayTable(table);
    const cell=s=>esc(s).replace(/[\\|*_~`\[\]]/g,'\\$&')
        .replace(/^ | $|[\r\n\t]/g,c=>'&#'+c.charCodeAt(0)+';');
    const row=cells=>'| '+cells.join(' | ')+' |';
    const lines=shown.map(cells=>row(cells.map(cell)));
    lines.splice(1,0,row(shown[0].map(()=>'---')));
    return lines.join('\n');
}
function trimPadding(s){
    let start=0,end=s.length;
    while(start<end&&(s[start]===' '||s[start]==='\t'))++start;
    while(end>start&&(s[end-1]===' '||s[end-1]==='\t'))--end;
    return s.slice(start,end);
}
// An even run of backslashes before a pipe still ends the cell.
function markdownCells(line){
    const s=trimPadding(line),cells=[];
    let start=s[0]==='|'?1:0;
    for(let i=start;i<s.length;++i){
        if(s[i]==='\\'){++i;continue;}
        if(s[i]!=='|')continue;
        cells.push(s.slice(start,i));start=i+1;
    }
    if(start<s.length)cells.push(s.slice(start));
    return cells.map(trimPadding);
}
function markdownCell(s){
    return s.replace(/\\([!-/:-@\[-`{-~])|<(?=[a-z!/?])|&(?:#x[0-9a-f]+|#\d+|\w+);/gi,(token,escaped)=>{
        check(token!=='<','Unsupported HTML in Markdown table cell');
        return escaped||decode(token);
    });
}
function toHTML(blocks){
    const out=[];
    for(let i=0;i<blocks.length;){
        const b=blocks[i],task=b.type==='task'||b.type==='done',t=task?'ul':tags[b.type];
        if(!t)throw Error('Unsupported HTML block type: '+b.type);
        const table=standaloneTable(b);
        if(table){out.push(htmlTable(table));++i;continue;}
        if(t==='ol'||t==='ul'){
            const items=[];
            while(i<blocks.length){
                const item=blocks[i],checklist=item.type==='task'||item.type==='done';
                if((checklist?'ul':tags[item.type])!==t)break;
                items.push('<li'+(checklist?' data-checked="'+(item.type==='done')+'"':'')+(item.indent?' data-indent="'+item.indent+'"':'')+'>'+item.runs.map(htmlRun).join('')+'</li>');++i;
            }
            out.push('<'+t+'>'+items.join('')+'</'+t+'>');
        }else{out.push('<'+t+(b.indent?' data-indent="'+b.indent+'"':'')+'>'+b.runs.map(htmlRun).join('')+'</'+t+'>');++i;}
    }
    return out.join('\n');
}
const prefixes={paragraph:'',title:'# ',heading:'## ',quote:'> ',task:'- [ ] ',done:'- [x] ',bullet:'- ',ordered:'1. ',code:'    '};
function toMarkdown(blocks){
    let count=0;
    return blocks.map((b,i)=>{
        if(b.type!=='ordered')count=0;
        const table=standaloneTable(b);
        if(table)return (i&&!standaloneTable(blocks[i-1])?'\n':'')+markdownTable(table)+(i+1<blocks.length?'\n':'');
        if(b.type!=='ordered'&&prefixes[b.type]===undefined)throw Error('Unsupported Markdown block type: '+b.type);
        const prefix='  '.repeat(b.indent||0)+(b.type==='ordered'?`${++count}. `:prefixes[b.type]);
        const content=b.runs.map(r=>{
            const m=r.marks,keys=Object.keys(m);
            if(keys.length>1||m.color||m.highlight||m.underline||m.table||m.embed||m.image||
                (keys.length&&/[\\*_~`\[\]<>#()>-]/.test(r.text))||(m.link&&/[()]/.test(m.link)))return htmlRun(r);
            const t=r.text.replace(/[\\*_~`\[\]<>#()>-]/g,'\\$&');
            if(m.link)return '['+t+']('+m.link+')';
            const mark=m.bold?'**':m.italic?'_':m.strikethrough?'~~':m.code?'`':'';
            return mark+t+mark;
        }).join('');
        if(b.type==='paragraph'){
            if(content.startsWith('    '))return prefix+'<span>    </span>'+content.slice(4);
            return prefix+content.replace(/^( *\d+)\. /,'$1\\. ').replace(/^( *)\+ /,'$1\\+ ');
        }
        return prefix+content;
    }).join('\n');
}
function fromBlocks(actor,blocks,documentSchema=defaultSchema){
    return fromRuns(actor,blocks[0],flatten(blocks),documentSchema);
}
function fromRuns(actor,first,runs,documentSchema){
    const ops=[];let clock=0;
    if(first&&(first.type!=='paragraph'||first.indent))
        ops.push({actor:'seed',clock:++clock,kind:'format',ranges:[['root',1]],format:{block:first.type,...(first.indent?{indent:first.indent}:{})}});
    if(runs.length)ops.push({actor:'seed',clock:++clock,kind:'replace',after:'root',ranges:[],runs});
    const doc=createDocument(actor,'',documentSchema);doc.receive(ops);return doc;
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
    const attrIndent=raw=>{
        if(!raw?.trim())return 0;
        const match=raw.trim().match(/^data-indent="([0-8])"$/i);check(match,'Unsupported HTML block metadata');
        return Number(match[1]);
    };
    for(const m of html.matchAll(/<(p|div|h1|h2|h3|blockquote|pre|ul|ol|table)(\s[^>]*)?>([\s\S]*?)<\/\1\s*>/gi)){
        check(!html.slice(at,m.index).trim(),'Unsupported HTML block');at=m.index+m[0].length;
        const name=m[1].toLowerCase(),indent=attrIndent(m[2]),body=m[3];
        if(name==='table'){check(!indent,'Unsupported HTML block metadata');out.push(parseHTMLTable(body));continue;}
        if(name==='ul'||name==='ol'){
            check(!indent,'Unsupported HTML block metadata');
            let pos=0;
            for(const li of body.matchAll(/<li((?:\s+data-(?:checked|indent)="[^"]*")*)\s*>([\s\S]*?)<\/li>/gi)){
                check(!body.slice(pos,li.index).trim(),'Invalid list');pos=li.index+li[0].length;
                let checked,level;const keys=new Set();
                for(const attr of li[1].matchAll(/data-(checked|indent)="([^"]*)"/g)){
                    check(!keys.has(attr[1]),'Duplicate list attribute');keys.add(attr[1]);
                    if(attr[1]==='checked'){check(attr[2]==='true'||attr[2]==='false','Invalid list checked state');checked=attr[2]==='true';}
                    else{check(/^[0-8]$/.test(attr[2]),'Invalid list indent');level=Number(attr[2]);}
                }
                out.push({type:checked===undefined?names[name]:checked?'done':'task',runs:inlineHTML(li[2]),...(level?{indent:level}:{})});
            }
            check(!body.slice(pos).trim(),'Invalid list');
        }else out.push({type:names[name],runs:inlineHTML(body),...(indent?{indent}:{})});
    }
    if(!at)return [{type:'paragraph',runs:inlineHTML(html)}];
    check(!html.slice(at).trim(),'Unsupported HTML block');return out;
}
export function fromHTML(actor,html,documentSchema){return fromBlocks(actor,parseHTML(html),documentSchema);}
function markdownLine(line){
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
}
export function fromMarkdown(actor,md,documentSchema){
    const lines=md.replace(/\r\n?/g,'\n').split('\n'),out=[];
    for(let i=0;i<lines.length;){
        const line=lines[i],divider=lines[i+1];
        if(line.includes('|')&&!/^(?:    |\t)/.test(line)&&divider?.includes('-')&&/^[ \t|:-]+$/.test(divider)){
            const header=markdownCells(line),rule=markdownCells(divider);
            check(header.length===rule.length&&rule.every(c=>/^:?-+:?$/.test(c)),
                'Expected one Markdown delimiter per table column');
            // One blank line on each side separates the table from adjacent blocks.
            if(i&&lines[i-1]===''&&out[out.length-1]?.runs.length===0)out.pop();
            const table=[header.map(markdownCell)];i+=2;
            while(i<lines.length&&!/^[ \t]*$/.test(lines[i]))table.push(markdownCells(lines[i++]).map(markdownCell));
            out.push(tableBlock(table.map(row=>row.map(plainCell))));
            if(i<lines.length)++i;
        }else{
            let source=line,level=0;
            const spacing=line.match(/^( +)(?=(?:[-+] |\d+\. ))/);
            if(spacing&&spacing[1].length%2===0&&spacing[1].length<=16){
                level=spacing[1].length/2;source=line.slice(spacing[1].length);
            }
            const parsed=markdownLine(source);
            if(level&&['bullet','ordered','task','done'].includes(parsed.type))parsed.indent=level;
            out.push(parsed);++i;
        }
    }
    return fromBlocks(actor,out,documentSchema);
}

// A Lamport clock may jump. Preserve holes so a late operation is still
// requested even after a newer one has arrived from the same writer.
function inventory(log){
    const result=[];
    for(const [actor,writer] of log){
        let span;
        for(const clock of clocks(writer)){
            if(span&&span[2]+1===clock)span[2]=clock;
            else result.push(span=[actor,clock,clock]);
        }
    }
    return result.sort((a,b)=>a[1]-b[1]||(a[0]<b[0]?-1:1));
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
    for(const [actor,writer] of log)for(const n in writer){
        const clock=Number(n);
        const list=groups.get(actor);
        if(list){
            let lo=0,hi=list.length;
            while(lo<hi){const m=(lo+hi)>>1;if(list[m][2]<clock)lo=m+1;else hi=m;}
            if(lo<list.length&&list[lo][1]<=clock)continue;
        }
        result.push(unpackOp(actor,clock,writer[n],true));
    }
    return result.sort(compare);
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
export function RichView({document:doc,id,embed,onEditCell,nodeViews={},height,onActivate}){
    const v=internals.get(doc).current();
    v.retained=true;
    if(!height&&!v.blocks)v.blocks=sliceBlocks(v,0,v.length);
    const count=v.lineCount;
    function renderBlock(i){
        const line=lineAt(v,i),blockStart=line.start;
        const b=v.blocks?v.blocks[i]:sliceBlocks(v,blockStart,lineEnd(v,i),line)[0];
        const view=nodeViews[b.type];
        if(view){
            const custom=view({type:b.type,index:i,indent:b.indent||0,runs:copy(b.runs),text:b.runs.map(r=>r.text).join(''),document:doc});
            return ui.col({key:String(i),cls:'w-full gap-1',...(onActivate?{onClick:onActivate}:{})},custom);
        }
        const prefix=b.type==='bullet'?'•  ':b.type==='ordered'?(line.ordinal||1)+'.  ':b.type==='quote'?'│  ':b.type==='task'?'☐  ':b.type==='done'?'☑  ':'';
        const items=[],parts=[];
        function flush(){
            if(parts.length)items.push(ui.text({cls:b.type==='title'?'type-title text-fg':b.type==='heading'?'type-heading text-fg':b.type==='code'?'type-code text-fg':'type-body text-fg',wrap:true,selectable:!onActivate},...parts.splice(0)));
        }
        if(prefix)parts.push(prefix);
        let cursor=blockStart;
        for(const {text,marks:m} of b.runs){
            const runAt=cursor;cursor+=Array.from(text).length;
            if(m.table||m.image||m.embed){
                flush();
                if(m.image)items.push(ui.image({src:m.image,width:180,height:100,alt:m.image}));
                if(m.embed)items.push(embed?embed(m.embed):ui.text('['+m.embed+']'));
                if(m.table){const layout=tableLayout(m.table),merged=layout.cells.some(cell=>cell.rowSpan>1||cell.colSpan>1),shown=displayTable(m.table);
                    if(merged)items.push(mergedGrid(layout,{id:(onEditCell?'layout-table-':'')+runAt,onClick:onEditCell?(row,column)=>onEditCell(runAt,row,column):undefined}));
                    else items.push(ui.table({id:(onEditCell?'layout-table-':'')+runAt,cellIdPrefix:onEditCell?'layout-table-'+runAt:undefined,columns:shown[0].map((title,c)=>({title,key:String(c),sortable:false})),rows:shown.slice(1),height:36+40*(shown.length-1)+8,
                    onCellClick:onEditCell?e=>onEditCell(runAt,e.row+1,e.column):undefined}));}
            } else {
                const props={...m};delete props.link;if(m.highlight){props.bg=m.highlight;props.color=m.color||contrastInk(m.highlight);delete props.highlight;}if(b.type==='done')props.strikethrough=true;
                parts.push(m.link?ui.link({...props,href:m.link,underline:true},text):ui.span(props,text));
            }
        }
        flush();
        if(!b.indent)return ui.col({key:String(i),cls:'w-full gap-1',...(onActivate?{onClick:onActivate}:{})},...items);
        return ui.row({key:String(i),cls:'w-full items-start gap-2',...(onActivate?{onClick:onActivate}:{})},ui.box({width:b.indent*24,height:1}),ui.col({cls:'flex-1 min-w-0 gap-1'},...items));
    }
    if(height&&count){
        return ui.virtualList({id,cls:'w-full',height,count,variableHeight:true,estimatedItemHeight:28,overscan:4,rowGap:8,
            renderItem:i=>renderBlock(i)});
    }
    return ui.col({cls:'w-full gap-2'},...Array.from({length:count},(_,i)=>renderBlock(i)));
}
function localLayout(blocks){
    const starts=[];let cursor=0;
    blocks.forEach((b,i)=>{
        starts.push(cursor);
        for(const r of b.runs)cursor+=Array.from(r.text).length;
        if(i+1<blocks.length)++cursor;
    });
    return starts;
}
function byteToScalar(text,byte){
    let at=0,steps=0;
    for(const ch of text){if(at>=byte)return steps;const cp=ch.codePointAt(0);at+=cp<128?1:cp<2048?2:cp<65536?3:4;++steps;}
    return steps;
}
function localHighlights(b){
    const text=b.runs.map(r=>r.text).join('');
    const bytes=[0];let n=0;
    for(const ch of text){const cp=ch.codePointAt(0);n+=cp<128?1:cp<2048?2:cp<65536?3:4;bytes.push(n);}
    const out=[];let at=0;
    for(const r of b.runs){
        const length=Array.from(r.text).length,m=r.marks;
        const span={};for(const k of ['bold','italic','underline','strikethrough','code'])if(m[k])span[k]=true;
        if(m.color)span.color=m.color;if(m.highlight){span.bg=m.highlight;span.color=m.color||contrastInk(m.highlight);}
        if(length&&Object.keys(span).length)out.push({offset:bytes[at],length:bytes[at+length]-bytes[at],...span});
        at+=length;
    }
    return out;
}
export function RichBlocks(p){
    const doc=p.document,id=p.id;
    const [,refresh]=useState(0),previous=useRef(doc);
    useEffect(()=>{
        if(previous.current!==doc){previous.current=doc;refresh(x=>x+1);}
        return doc.subscribe(()=>refresh(x=>x+1));
    },[doc]);
    const blocks=doc.blocks();
    const report=op=>{if(op)p.onChange?.(op);};
    function fresh(i){
        const all=doc.blocks(),offset=localLayout(all);
        return {start:offset[i],text:all[i].runs.map(r=>r.text).join('')};
    }
    function editBlock(i,e){
        if(p.readOnly)return;
        const {start,text}=fresh(i);
        const from=start+byteToScalar(text,e.start),to=start+byteToScalar(text,e.end);
        const inherited=inlineProps(doc.selectionMarks(from,from));
        report(doc.replace(from,to,e.text,inherited));
    }
    function blockCommand(i,e){
        const {start,text}=fresh(i),command=e.command;
        const chars=Array.from(text),anchor=byteToScalar(text,e.anchor),cursor=byteToScalar(text,e.cursor);
        const lo=Math.min(anchor,cursor),hi=Math.max(anchor,cursor);
        if(command==='undo'||command==='redo'){report(command==='redo'?doc.redo():doc.undo());return;}
        if(command==='copy'||command==='cut'){
            if(lo===hi)return;
            const value=chars.slice(lo,hi).join('');
            if(typeof clipboardWrite!=='function'||!clipboardWrite(value))return;
            if(command==='cut')report(doc.replace(start+lo,start+hi,''));
            return;
        }
        if(command==='paste'||command==='pastePlain'){
            if(typeof clipboardRead!=='function')return;
            const value=(clipboardRead()||'').replace(/\r\n?/g,'\n');
            if(!value)return;
            const marks=command==='pastePlain'?{}:inlineProps(doc.selectionMarks(start+lo,start+lo));
            report(doc.replace(start+lo,start+hi,value,marks));return;
        }
        if(command==='toggleTask'){
            const para=doc.paragraph(start);if(para.type==='task'||para.type==='done')report(doc.block(start,start,para.type==='task'?'done':'task'));
        }
    }
    function setBlockText(i,value){
        if(p.readOnly)return;
        const {start,text}=fresh(i);
        if(text===value)return;
        const before=chars(text),after=chars(value);
        let first=0,end=before.length,last=after.length;
        while(first<end&&first<last&&before[first]===after[first])first++;
        while(end>first&&last>first&&before[end-1]===after[last-1]){end--;last--;}
        const inserted=after.slice(first,last).join('');
        check(!inserted.includes('\ufffc'),'Use replaceRuns to update embedded objects');
        const from=start+first;
        report(doc.replace(from,start+end,inserted,inlineProps(doc.selectionMarks(from,from))));
    }
    const items=blocks.map((b,i)=>{
        const text=b.runs.map(r=>r.text).join('');
        const indent=b.indent||0;
        const view=p.nodeViews?.[b.type];
        let content;
        if(view){
            content=ui.col({key:String(i),cls:indent?'flex-1 min-w-0 gap-1':'w-full min-w-0 gap-1'},view({
                type:b.type,index:i,indent,text,runs:copy(b.runs),document:doc,
                editable:!p.readOnly,update:value=>setBlockText(i,value),
            }));
        }else{
            const marker=b.type==='bullet'?'•':b.type==='quote'?'│':b.type==='task'?'☐':b.type==='done'?'☑':null;
            content=ui.row({key:String(i),cls:'w-full items-start gap-2'},
                marker?ui.text({cls:'type-body text-secondary',width:18,selectable:false},marker):null,
                ui.input({id:id+'-block-'+i,ariaLabel:(p.labels?.block||'段落')+' '+(i+1),cls:'flex-1 min-w-0',
                    multiline:true,autoGrow:true,minHeight:p.minBlockHeight||36,maxHeight:p.maxBlockHeight||480,
                    wordWrap:true,submitOnEnter:false,value:text,readOnly:!!p.readOnly,
                    canUndo:doc.canUndo,canRedo:doc.canRedo,onEditCommand:e=>blockCommand(i,e),
                    highlights:localHighlights(b),onReplace:e=>editBlock(i,e)}));
        }
        if(!indent)return content;
        return ui.row({key:String(i),cls:'w-full items-start gap-2'},ui.box({width:indent*24,height:1}),content);
    });
    return ui.col({cls:'w-full gap-2'},
        p.readOnly?null:ui.row({cls:'w-full items-center gap-2'},
            ui.button({id:id+'-undo',size:'sm',variant:'ghost',disabled:!doc.canUndo,onClick:()=>report(doc.undo())},'撤销'),
            ui.button({id:id+'-redo',size:'sm',variant:'ghost',disabled:!doc.canRedo,onClick:()=>report(doc.redo())},'重做'),
            ui.text({id:id+'-count',cls:'type-caption text-muted'},doc.length+' 字符')),
        ui.scroll({cls:'w-full',height:p.height||360},ui.col({cls:'w-full gap-2'},...items)));
}
const treeIdOK=id=>typeof id==='string'&&/^[A-Za-z0-9_.:-]{1,128}$/.test(id);
function treeSchema(schema){
    check(schema&&Array.isArray(schema.blocks)&&schema.names instanceof Set,'Expected a schema from createSchema');
    if(schema.tree)return {schema,tree:schema.tree};
    const loose=Object.create(null);
    for(const parent of ['document',...schema.blocks])loose[parent]=Object.freeze([...schema.blocks]);
    return {schema,tree:Object.freeze(loose)};
}
function treeRuns(runs,names){
    if(runs===undefined)return undefined;
    check(Array.isArray(runs),'Expected tree runs');
    return runs.map(r=>{
        check(r&&validText(r.text)&&r.text.length,'Invalid tree run');
        const marks=attributes(r.marks,names),count=['table','image','embed'].filter(k=>marks[k]).length;
        check(!count||(count===1&&r.text==='\ufffc'),'Objects must occupy one replacement character');
        return {text:r.text,marks};
    });
}
function treeShape(nodes,parentType,entry){
    const allowed=parentType===null?entry.schema.blocks:entry.tree[parentType];
    check(Array.isArray(nodes),'Expected tree node array');
    const clean=[];
    for(const n of nodes){
        check(n&&typeof n==='object'&&allowed.includes(n.type),'Block '+String(n?.type)+' is not allowed under '+parentType);
        check(n.text===undefined||validText(n.text),'Invalid node text');
        const runs=treeRuns(n.runs,entry.schema.names);
        const text=runs?runs.map(r=>r.text).join(''):(n.text??'');
        if(runs)check(n.text===undefined||n.text===text,'Tree node text disagrees with runs');
        clean.push({type:n.type,text,...(runs?{runs}:{}),children:treeShape(n.children??[],n.type,entry)});
    }
    return clean;
}
function cloneSubtree(n){return {type:n.type,text:n.text,...(n.runs?{runs:copy(n.runs)}:{}),children:n.children.map(cloneSubtree)};}
function materializeTree(log,schemaEntry,skipConflicts=false,disabled=null,baseNodes=null){
    const {tree:schemaTree}=schemaEntry;
    const root={id:'root',type:'document',text:'',children:[]},map=new Map([['root',root]]),parentOf=new Map(),rejected=new Map();
    if(baseNodes){
        const attach=(nodes,parentId)=>{
            for(const n of nodes){
                check(treeIdOK(n.id)&&!map.has(n.id),'Duplicate or invalid tree node id');
                const node={id:n.id,type:n.type,text:n.text,...(n.runs?{runs:copy(n.runs)}:{}),children:[]};
                map.set(n.id,node);parentOf.set(n.id,parentId);
                map.get(parentId).children.push(node);
                attach(n.children||[],n.id);
            }
        };
        attach(baseNodes,'root');
    }
    const descendants=(id,target)=>{for(let p=target;p&&p!=='root';p=parentOf.get(p))if(p===id)return true;return false;};
    const allowedUnder=parent=>{const list=schemaTree[parent];check(list,'No schema constraints for parent '+parent);return list;};
    const conflict=msg=>skipConflicts&&/own subtree|outside parent|Missing new tree parent|Missing tree parent|Missing paste parent|Tree node to (move|remove) is missing/.test(msg);
    const apply=o=>{
        if(o.kind==='insert'){
            check(treeIdOK(o.id)&&!map.has(o.id),'Duplicate or invalid tree node id');
            const parent=map.get(o.parent);check(parent,'Missing tree parent: '+o.parent);
            check(Number.isInteger(o.index)&&o.index>=0&&o.index<=parent.children.length,'Tree insert index outside parent');
            check(allowedUnder(parent.type).includes(o.type),'Block '+o.type+' is not allowed under '+parent.type);
            const node={id:o.id,type:o.type,text:o.text,...(o.runs?{runs:copy(o.runs)}:{}),children:[]};
            parent.children.splice(o.index,0,node);map.set(o.id,node);parentOf.set(o.id,o.parent);return;
        }
        if(o.kind==='remove'){
            check(o.id!=='root'&&map.has(o.id),'Tree node to remove is missing');
            const parent=map.get(parentOf.get(o.id)),at=parent.children.findIndex(n=>n.id===o.id);
            const stack=parent.children.splice(at,1);
            while(stack.length){
                const node=stack.pop();
                for(const child of node.children)stack.push(child);
                map.delete(node.id);parentOf.delete(node.id);
            }
            return;
        }
        if(o.kind==='move'){
            const node=map.get(o.id);check(o.id!=='root'&&node,'Tree node to move is missing');
            const parent=map.get(o.parent);check(parent,'Missing new tree parent: '+o.parent);
            check(o.parent!==o.id&&!descendants(o.id,o.parent),'Cannot move a tree node into its own subtree');
            check(allowedUnder(parent.type).includes(node.type),'Block '+node.type+' is not allowed under '+parent.type);
            const old=map.get(parentOf.get(o.id)),oldAt=old.children.findIndex(n=>n.id===o.id);
            const siblings=old===parent?parent.children.filter(n=>n.id!==o.id):parent.children;
            check(Number.isInteger(o.index)&&o.index>=0&&o.index<=siblings.length,'Tree move index outside parent');
            old.children.splice(oldAt,1);parent.children.splice(o.index,0,node);parentOf.set(o.id,o.parent);return;
        }
        if(o.kind==='paste'){
            const parent=map.get(o.parent);check(parent,'Missing paste parent: '+o.parent);
            const clean=treeShape([o.tree],parent.type,schemaEntry)[0];
            check(Number.isInteger(o.index)&&o.index>=0&&o.index<=parent.children.length,'Tree paste index outside parent');
            const pasteKey=o.actor+':'+o.clock;
            const build=(shape,id,parentId,index)=>{
                const node={id,type:shape.type,text:shape.text,...(shape.runs?{runs:copy(shape.runs)}:{}),children:[]};
                check(!map.has(id),'Pasted tree node id collides');
                map.set(id,node);parentOf.set(id,parentId);
                map.get(parentId).children.splice(index,0,node);
                shape.children.forEach((child,i)=>build(child,id+'.'+i,id,i));
            };
            build(clean,pasteKey,o.parent,o.index);return;
        }
        throw RangeError('Unknown tree operation');
    };
    for(const o of log){
        if(!isTreeKind(o.kind)||(disabled&&disabled.has(key(o))))continue;
        try{apply(o);}
        catch(err){if(err instanceof RangeError&&conflict(err.message)){rejected.set(key(o),err);continue;}throw err;}
    }
    treeShape(root.children,'document',schemaEntry);
    return {root,rejected};
}
function makeTreeView(core,schema){
    return {
        actor:core.actor,get version(){return core.version;},
        subscribe:core.subscribe,tree:core.nodeTree,
        schema(){return schema;},
        insert:core.insertNode,
        move:core.moveNode,cut:core.cutNode,paste:core.pasteNode,remove:core.removeNode,
        undo:core.undo,redo:core.redo,receive:core.receive,operations:core.operations,serialize:core.serialize
    };
}
export function createTreeDocument(actor,schema,initial=[]){
    check(actorOK(actor)&&actor!=='seed','Invalid tree replica actor');
    const entry=treeSchema(schema);
    const seeds=[];
    if(initial.length){
        const shapes=treeShape(initial,'document',entry);
        let seedClock=0;
        const add=(shape,parent,index)=>{
            const id='seed:'+(++seedClock);
            seeds.push({actor:'seed',clock:seedClock,kind:'insert',id,type:shape.type,text:shape.text,...(shape.runs?{runs:shape.runs}:{}),parent,index});
            for(let i=0;i<shape.children.length;i++)add(shape.children[i],id,i);
        };
        shapes.forEach((shape,i)=>add(shape,'root',i));
    }
    const core=createDocument(actor,'',schema);
    if(seeds.length)core.receive(seeds);
    return core.treeDocument();
}
function treeSchemaFromRich(raw){
    return createSchema({blocks:raw.blocks.filter(n=>!blocks.includes(n)),...(raw.tree?{tree:raw.tree}:{})});
}
export function treeFromRich(doc,actor){
    check(doc&&typeof doc.blocks==='function'&&typeof doc.schema==='function','Expected a rich document');
    const forest=[],stack=[];
    for(const b of doc.blocks()){
        const text=b.runs.map(r=>r.text).join('');
        check(!text.includes('\n'),'Tree adapter cannot encode a line break inside one block');
        const depth=b.indent||0;
        check(depth<=stack.length,'Cannot convert rich indentation without its parent block');
        const item={type:b.type,text,runs:copy(b.runs),children:[]};
        if(depth===0)forest.push(item);else stack[depth-1].children.push(item);
        stack.length=depth;stack.push(item);
    }
    return createTreeDocument(actor,treeSchemaFromRich(doc.schema()),forest);
}
export function richFromTree(tree,actor){
    check(tree&&typeof tree.tree==='function'&&typeof tree.schema==='function','Expected a tree document');
    const raw=tree.schema(),schema=treeSchemaFromRich(raw),out=[];
    const visit=(nodes,depth)=>{
        for(const n of nodes){
            check(typeof n.text==='string'&&!n.text.includes('\n'),'Tree node text cannot contain a line break');
            const runs=n.runs?copy(n.runs):(n.text?[{text:n.text,marks:{}}]:[]);
            out.push({type:n.type,...(depth?{indent:depth}:{}),runs});
            visit(n.children,depth+1);
        }
    };
    visit(tree.tree(),0);
    return fromBlocks(actor,out,schema);
}
function validateTreeOp(o,entry){
    check(o&&actorOK(o.actor)&&clockOK(o.clock),'Invalid tree operation id');
    const base={actor:o.actor,clock:o.clock,kind:o.kind};
    if(o.kind==='insert'){
        check(treeIdOK(o.id)&&typeof o.type==='string'&&entry.schema.names.has(o.type)&&validText(o.text??''),'Invalid tree insert');
        check(treeIdOK(o.parent)&&Number.isInteger(o.index)&&o.index>=0,'Invalid tree insert placement');
        const runs=treeRuns(o.runs,entry.schema.names),text=o.text??'';
        if(runs)check(text===runs.map(r=>r.text).join(''),'Tree insert text disagrees with runs');
        return {...base,id:o.id,type:o.type,text,...(runs?{runs}:{}),parent:o.parent,index:o.index};
    }
    if(o.kind==='remove'){check(treeIdOK(o.id)&&o.id!=='root','Invalid tree removal');return {...base,id:o.id};}
    if(o.kind==='move'){
        check(treeIdOK(o.id)&&o.id!=='root'&&treeIdOK(o.parent)&&Number.isInteger(o.index)&&o.index>=0,'Invalid tree move');
        return {...base,id:o.id,parent:o.parent,index:o.index};
    }
    if(o.kind==='paste'){
        check(treeIdOK(o.parent)&&Number.isInteger(o.index)&&o.index>=0&&o.tree&&typeof o.tree==='object'&&!Array.isArray(o.tree),'Invalid tree paste');
        return {...base,tree:treeShape([o.tree],null,entry)[0],parent:o.parent,index:o.index};
    }
    throw RangeError('Unknown tree operation');
}
const labels={bold:'加粗 · Ctrl+B',italic:'斜体 · Ctrl+I',underline:'下划线 · Ctrl+U',strikethrough:'删除线',code:'行内代码',
    title:'大标题',heading:'小标题',paragraph:'正文',quote:'引用',bullet:'项目列表',ordered:'编号列表',task:'任务列表',done:'切换任务状态',
    undo:'撤销 · Ctrl+Z',redo:'重做 · Ctrl+Y',link:'超链接 · Ctrl+K',color:'文字颜色',highlight:'高亮',clear:'清除格式',
    blockCode:'代码块',find:'查找与替换 · Ctrl+F',apply:'应用',cancel:'取消',remove:'移除',previous:'上一处',next:'下一处',
    cell:'编辑单元格',addRow:'下方加行',addColumn:'右侧加列',dropRow:'删除当前行',dropColumn:'删除当前列',indent:'增加缩进',outdent:'减少缩进',
    editObject:'编辑对象',removeObject:'删除对象',replace:'替换',table:'插入表格',image:'本地图片',preview:'阅读视图',edit:'返回编辑',more:'更多工具',copy:'复制',cut:'剪切',paste:'粘贴'};
const blockLabels={paragraph:'正文',title:'大标题',heading:'小标题',quote:'引用',bullet:'项目列表',ordered:'编号列表',code:'代码块',task:'待办',done:'已完成'};
const inlineProps=m=>{
    const out={...m};for(const k of ['block','indent','table','image','embed'])delete out[k];return out;
};
// Use scalar boundaries from the projection. Avoid building and JSON-copying
// every paragraph just to discover that most of them have no decoration.
function highlightsFor(doc){
    const v=internals.get(doc).current(),out=[];
    let type=v.rootLine.type,n=0;
    function markerAt(start){
        if(type!=='ordered')n=0;
        const marker=type==='ordered'?++n:({bullet:-1,quote:-2,task:-3,done:-4}[type]||0);
        if(marker)out.push({offset:offsetAt(v,start,false),length:0,marker,color:type==='done'?'success':'secondary'});
    }
    function addSpan(start,end,m,object){
        const offset=offsetAt(v,start,false),length=offsetAt(v,end,false)-offset;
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
        if(!(span.heading||span.bold||span.italic||span.underline||span.strikethrough||span.code||span.color||span.bg))return;
        const prev=out[out.length-1];
        if(!object&&prev&&!prev.atomic&&prev.offset+prev.length===offset&&
            ['bold','italic','underline','strikethrough','code','heading','color','bg'].every(k=>prev[k]===span[k]))prev.length+=length;
        else out.push(span);
    }
    markerAt(0);
    for(const piece of v.pieces){
        const m=piece.marks,object=!!(m.image||m.table||m.embed),nextType=m.block||'paragraph';
        const styled=object||m.bold||m.italic||m.underline||m.link||m.strikethrough||m.code||m.highlight||m.color;
        let start=piece.start;
        for(let i=piece.firstBreak;start<piece.end;++i){
            // Every newline in this piece starts a paragraph of the same nextType.
            if(!styled&&type==='paragraph'&&nextType==='paragraph')break;
            const br=piece.index.breaks[i];
            const end=br===undefined?piece.end:Math.min(piece.end,piece.start+br-piece.begin);
            if(start<end&&(styled||type!=='paragraph'))addSpan(start,end,m,object);
            if(end===piece.end)break;
            start=end+1;
            type=nextType;
            markerAt(start);
        }
    }
    return out;
}
const lazyEditThreshold=32768;
export function RichEditor(p){
    const doc=p.document,id=p.id;
    const [,refresh]=useState(0),range=useRef([0,0]),anchor=useRef(null),editing=useRef(false);
    const [pending,setPending]=useState({}),[notice,notify]=useState('');
    const [panel,open]=useState(''),[field,setField]=useState(''),[replacement,setReplacement]=useState('');
    const [preview,show]=useState(false),[expanded,expand]=useState(false);
    const lazy=useRef(doc.text.length>lazyEditThreshold),[activation,activate]=useState(0);
    const history=useRef(Object.create(null)),previous=useRef(doc);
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
        previous.current=doc;lazy.current=doc.text.length>lazyEditThreshold;range.current=[0,0];anchor.current=null;history.current=Object.create(null);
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
    useEffect(()=>{if(activation)focusElement(id);},[activation]);
    function mutate(fn,after=null,focus=true){
        if(p.readOnly)return;
        const before=doc.cursor(...range.current.map(n=>Math.min(n,doc.length)));
        editing.current=true;
        let op;
        try{
            op=fn();notify('');
            if(!op)return;
            if(op.kind==='toggle'){
                const record=history.current[op.target];
                if(record){const pos=doc.resolve(op.enabled?record.after:record.before);after=[pos.anchor??0,pos.head??0];}
            }
            if(typeof after==='function')after=after(op);
            if(!after)after=range.current;
            const next=after.map(n=>Math.min(doc.length,n));
            if(op.kind!=='toggle')history.current[op.clock]={before,after:doc.cursor(...next)};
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
    function adjustIndent(delta){
        if(!['bullet','ordered','task','done'].includes(block.type))return;
        const [lo,hi]=selection();const target=Math.max(0,Math.min(8,(block.indent||0)+delta));
        if(target===(block.indent||0))return;
        setPending({});mutate(()=>doc.setIndent(lo,hi,target),[lo,hi]);
    }
    function applyBlock(type){
        if(!doc.schema().blocks.includes(type))throw Error('Unknown block type: '+type);
        const [lo,hi]=selection();setPending({});
        return mutate(()=>doc.block(lo,hi,type===block.type?'paragraph':type));
    }
    function style(type){
        const [lo,hi]=selection();setPending({});
        mutate(()=>doc.block(lo,hi,type===block.type?'paragraph':type));
    }
    function undo(redo){setPending({});mutate(()=>redo?doc.redo():doc.undo());}
    function runPlugin(plugin){
        if(p.readOnly||!plugin||typeof plugin.run!=='function')return;
        const [lo,hi]=selection();
        const ctx={
            doc,from:lo,to:hi,
            replace(from,to,text,changeMarks={}){
                check(Number.isInteger(from)&&Number.isInteger(to)&&from>=0&&to>=from&&to<=doc.length,'Plugin range outside document');
                attributes(changeMarks);const length=chars(String(text)).length;
                return mutate(()=>doc.replace(from,to,String(text),changeMarks),[from+length,from+length]);
            },
            format(from,to,attrs){
                check(Number.isInteger(from)&&Number.isInteger(to)&&from>=0&&to>from&&to<=doc.length,'Plugin format range');
                attributes(attrs);setPending({});return mutate(()=>doc.format(from,to,attrs),[from,to]);
            },
            block(from,to,type){
                check(Number.isInteger(from)&&Number.isInteger(to)&&from>=0&&to>=from&&to<=doc.length,'Plugin block range');
                attributes({block:type});setPending({});
                return mutate(()=>doc.block(from,to,type),[from,to]);
            },
            select(from,to=from){
                check(Number.isInteger(from)&&Number.isInteger(to)&&from>=0&&to>=from&&to<=doc.length,'Plugin selection range');
                restore(from,to);
            },
            notice(message={}){notify(String(message));},
            native(name,permission,command,input=''){
                const callable=globalThis.invokeNativePlugin;
                if(typeof callable!=='function')throw Error('Native plugin dispatch is not available in this host');
                return callable(String(name),String(permission),String(command),String(input));
            },
        };
        try{plugin.run(ctx);}catch(err){notify(String(err.message));repaint();}
    }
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
            if(list)attrs.indent=para.indent||0;else delete attrs.indent;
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
    // Keep an open draft attached to the original object and coordinate IDs.
    // A remote insert may move any of them while the native input owns focus.
    const draft=useRef(null);
    function editCell(at,row,column){
        const t=internals.get(doc).current().tables.get(at);
        if(!t||p.readOnly)return;
        const raw=t.values[row][column],cell=decodeTableCell(raw);
        if(cell.covered)return;
        draft.current={table:t.id,row:t.rows[row],column:t.cols[column],value:raw,text:cell.text};
        remember(at,at+1,false);setField(cell.text);notify('');open('cell');
    }
    function activeCell(){
        const v=internals.get(doc).current(),d=draft.current;
        if(!v.tables.size)return;
        const at=v.locate(d.table)-1,t=v.tables.get(at);
        if(t?.id!==d.table)return;
        const row=t.rows.indexOf(d.row),column=t.cols.indexOf(d.column);
        if(row<0||column<0)return;
        return {at,t,row,column};
    }
    function finishCell(value){
        const pos=activeCell();
        if(!pos){notify('原单元格已删除，请复制草稿或取消');return;}
        const {at,t,row,column}=pos;
        if(value!==draft.current.text){
            if(t.values[row][column]!==draft.current.value){notify('此格已被其他作者修改，请复制草稿或重新打开');return;}
            if(!mutate(()=>doc.editCells(at,[{row,column,value}]),[at+1,at+1]))return;
        }else restore(at+1,at+1);
        open('');notify('');
    }
    function resize(axis,insert){
        const pos=activeCell();
        if(!pos||field!==draft.current.text)return;
        const {at}=pos,i=pos[axis];
        if(mutate(()=>insert?doc.insertAxis(at,axis,i+1):doc.deleteAxis(at,axis,i),[at+1,at+1]))open('');
    }
    function cellTools(){
        const pos=activeCell(),locked=!pos||field!==draft.current.text;
        const cell=pos?decodeTableCell(pos.t.values[pos.row][pos.column]):null;
        const next=pos&&pos.column+1<pos.t.cols.length?decodeTableCell(pos.t.values[pos.row][pos.column+1]):null;
        const canMerge=!locked&&!!cell&&!cell.covered&&!cell.anchor&&!!next&&!next.covered&&!next.anchor;
        const canSplit=!locked&&!!cell&&!!cell.anchor;
        function mergeRight(){
            const cur=activeCell();
            if(!cur||field!==draft.current.text||!canMerge)return;
            if(!mutate(()=>doc.mergeCells(cur.at,cur.row,cur.column,cur.row,cur.column+1),[cur.at+1,cur.at+1]))return;
            editCell(cur.at,cur.row,cur.column);
        }
        function splitHere(){
            const cur=activeCell();
            if(!cur||field!==draft.current.text||!canSplit)return;
            if(!mutate(()=>doc.splitCell(cur.at,cur.row,cur.column),[cur.at+1,cur.at+1]))return;
            editCell(cur.at,cur.row,cur.column);
        }
        return ui.row({cls:'w-full gap-1 items-center',wrap:true},
            ui.text({id:id+'-address',cls:'type-caption text-secondary'},pos?
                '第 '+(pos.row+1)+' 行 · 第 '+(pos.column+1)+' 列':'原单元格已删除'),
            control('mergeRight','合并右侧',mergeRight,!canMerge),
            control('splitCell','拆分单元格',splitHere,!canSplit),
            control('addRow','下方加行',()=>resize('row',true),locked),
            control('addColumn','右侧加列',()=>resize('column',true),locked),
            control('dropRow','删行',()=>resize('row',false),locked||!pos.row),
            control('dropColumn','删列',()=>resize('column',false),locked||!pos.column));
    }
    function edit(k){
        if(k==='table'&&object?.table){editCell(objectAt,0,0);return;}
        notify('');open(k);
        let chosen=doc.marksAt(a);
        if(k==='image'&&object?.image){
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
        setField(k==='find'?(a===b?'':doc.copy(a,b).text):k==='table'?'标题\t数值\n项目\t1':chosen[k]||marks[k]||'');
    }
    function dismiss(){open('');notify('');restore(...range.current);}
    function apply(value){
        if(panel==='cell'){finishCell(value);return;}
        try{
            if(panel==='table'||panel==='image'){
                const data=panel==='table'?value.replace(/\r/g,'').split('\n').map(row=>row.split('\t').map(plainCell)):value;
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
        if((e.ctrl||e.meta)&&!e.alt&&(e.key===']'||e.key==='[')){
            if(['bullet','ordered','task','done'].includes(block.type))adjustIndent(e.key===']'?1:-1);return;
        }
        for(const plugin of p.plugins||[]){
            const sc=plugin.shortcut;if(!sc)continue;
            const mod=!!(e.ctrl||e.meta);
            if(e.key.toLowerCase()===sc.key.toLowerCase()&&mod===!!sc.mod&&!!e.shift===!!sc.shift&&!!e.alt===!!sc.alt){
                runPlugin(plugin);return;
            }
        }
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
    const pluginControl=plugin=>ui.button({key:'plugin-'+plugin.key,id:id+'-plugin-'+plugin.key,size:'sm',variant:'ghost',
        ariaLabel:plugin.ariaLabel||plugin.label,tooltip:plugin.title||plugin.label,onClick:()=>runPlugin(plugin),height:30,minWidth:30,radius:6,fontSize:13},plugin.label);
    const divider=()=>ui.box({width:1,height:16,bg:'border'});
    const tools=ui.row({cls:'w-full items-center gap-1',wrap:true},
        control('undo','↶',()=>undo(false),!doc.canUndo),control('redo','↷',()=>undo(true),!doc.canRedo),divider(),
        blockTool('paragraph','¶'),blockTool('title','H1'),blockTool('heading','H2'),divider(),
        ...boolMarks.map((k,i)=>control(k,['B','I','U','S','<>'][i],()=>mark(k),false,!!marks[k])),divider(),
        blockTool('bullet','• −'),blockTool('ordered','1.'),blockTool('quote','“'),divider(),
        control('link','链接',()=>edit('link'),false,!!marks.link),control('color','字色',()=>edit('color'),false,!!marks.color),
        control('find','查找',()=>edit('find'),false,panel==='find'),control('more','···',()=>expand(!expanded),false,expanded),
        (p.blockTools||[]).length||(p.plugins||[]).length?divider():null,
        ...(p.blockTools||[]).map(b=>control('block-'+b.type,b.label||blockLabels[b.type]||b.type,()=>applyBlock(b.type),false,block.type===b.type)),
        ...(p.plugins||[]).map(pluginControl),
        control('preview','阅读',()=>{open('');show(true);}));
    const extra=expanded?ui.row({cls:'w-full items-center gap-1',wrap:true},
        blockTool('code','代码块'),blockTool('task','待办'),control('done','完成',()=>style(block.type==='done'?'task':'done'),false,block.type==='done'),
        control('outdent','减少缩进',()=>adjustIndent(-1),!['bullet','ordered','task','done'].includes(block.type)),control('indent','增加缩进',()=>adjustIndent(1),!['bullet','ordered','task','done'].includes(block.type)),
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
        panel==='cell'?cellTools():null,
        panel==='find'?ui.row({cls:'w-full items-center gap-2'},
            ui.input({id:id+'-replacement',ariaLabel:'替换为',cls:'flex-1 min-w-0',placeholder:'替换为',value:replacement,onChange:setReplacement}),
            control('replace','替换',()=>replaceAt(a,b,()=>doc.replace(a,b,replacement,inlineProps(marks))),found<0)):null,
        panel==='color'||panel==='highlight'?ui.row({cls:'w-full items-center gap-2'},
            ...palette.map(c=>ui.button({key:c,id:id+'-swatch-'+c.slice(1),ariaLabel:c,tooltip:c,bg:c,width:28,height:24,onClick:()=>apply(c)},' ')),
            control('remove','移除',()=>apply(''))):panel==='link'?control('remove','移除链接',()=>apply('')):null):null;
    const reader=preview||p.readOnly;
    const lazyEdit=!reader&&lazy.current&&!panel;
    const active=!reader&&!lazyEdit;
    const highlights=useMemo(()=>active?highlightsFor(doc):[],[doc,doc.revision,active]);
    const paint=highlights.slice();
    if(active)for(const hit of hits)paint.push({offset:doc.byteAt(hit.from),length:doc.byteAt(hit.to)-doc.byteAt(hit.from),bg:'wash-accent',borderColor:'accent'});
    const peers=doc.cursors();
    if(active)for(const peer of peers){
        if(peer.head===undefined||peer.anchor===undefined)continue;
        const start=doc.byteAt(Math.min(peer.anchor,peer.head)),end=doc.byteAt(Math.max(peer.anchor,peer.head));
        if(end>start)paint.push({offset:start,length:end-start,bg:'wash-accent'});
        paint.push({offset:doc.byteAt(peer.head),length:0,remoteCaret:true,borderColor:'accent'});
    }
    const objectTable=object?.table?displayTable(object.table):null;
    const objectLayout=object?.table?tableLayout(object.table):null;
    const objectMerged=!!objectLayout&&objectLayout.cells.some(cell=>cell.rowSpan>1||cell.colSpan>1);
    const inspector=object&&!panel&&!preview&&!p.readOnly?ui.col({cls:'w-full gap-1'},
        ui.row({cls:'w-full items-center gap-2'},
            ui.text({cls:'type-caption text-secondary flex-1',id:id+'-object'},object.table?
                '表格 · '+object.table.length+' 行 × '+object.table[0].length+' 列':object.image||object.embed),
            object.embed?null:control('editObject','编辑',()=>edit(object.table?'table':'image')),
            control('removeObject','删除',()=>replaceAt(objectAt,objectAt+1,()=>doc.replace(objectAt,objectAt+1,'')))),
        objectTable?(objectMerged?mergedGrid(objectLayout,{id:id+'-cells',onClick:(row,column)=>editCell(objectAt,row,column)}):
            ui.table({id:id+'-cells',horizontalScroll:true,headerHeight:24,rowHeight:32,
            columns:objectTable[0].map((title,i)=>({title,key:String(i),sortable:false,width:146})),
            rows:objectTable.slice(1),height:Math.min(196,36+32*(objectTable.length-1)+8),
            onCellClick:e=>editCell(objectAt,e.row+1,e.column)})):
        object.image?ui.image({src:object.image,width:180,height:100,alt:object.image}):p.embed?.(object.embed)):null;
    const status=ui.row({cls:'w-full gap-2 items-center',wrap:true},
        ui.text({cls:'type-caption text-secondary',id:id+'-style'},p.blockTools?.find(b=>b.type===block.type)?.label||blockLabels[block.type]||block.type),
        ui.text({cls:'type-caption text-muted',id:id+'-count'},(a===b?'':'选中 '+(b-a)+' · ')+doc.length+' 字符'),
        ui.spacer(),ui.text({cls:'type-caption text-secondary',id:id+'-peers'},peers.map(c=>c.actor+' @ '+(c.head??'…')).join(' · ')));
    return ui.col({cls:'w-full gap-2'},
        reader?(p.readOnly?null:control('edit','返回编辑',()=>show(false))):(panel==='cell'||lazyEdit)?null:tools,
        reader||lazyEdit||panel==='cell'?null:extra,reader&&panel!=='cell'?null:panelUI,
        reader?RichView({document:doc,id:id+'-reader',embed:p.embed,nodeViews:p.nodeViews,height:p.height||264,onEditCell:p.readOnly?undefined:(at,row,column)=>{editCell(at,row,column);show(false);}}):
        lazyEdit?ui.box({id,cls:'w-full',height:p.height||264},RichView({document:doc,id:id+'-lazy-reader',embed:p.embed,nodeViews:p.nodeViews,height:p.height||264,onActivate:()=>{lazy.current=false;activate(n=>n+1);}})):
        ui.input({id,ariaLabel:p.label||'正文',placeholder:p.placeholder||'开始书写…',multiline:true,wordWrap:true,submitOnEnter:false,
            cls:'w-full p-4 bg-surface text-fg',height:p.height||264,fontSize:p.fontSize||16,radius:8,
            value:text,onCaret:caret,onReplace:change,highlights:paint,canUndo:doc.canUndo,canRedo:doc.canRedo,
            onEditCommand:command,onKeyDown:shortcut}),
        inspector,notice?ui.text({id:id+'-error',color:'danger',wrap:true},notice):null,lazyEdit?null:status);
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