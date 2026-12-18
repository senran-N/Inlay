// Editable projections share Etch's virtualized Table. Transactions use source
// coordinates even while columns are moved or the displayed rows are sorted.
const assert = (ok,message) => { if (!ok) throw RangeError(message); };
const between = (x,n) => Number.isInteger(x) && x>=0 && x<n;
const quote = s => /[\t\r\n"]/.test(s) ? '"'+s.replace(/"/g,'""')+'"' : s;
export function readTSV(text) {
    const rows=[]; let field='', row=[], quoted=false, closed=false;
    for (let i=0; i<text.length; ++i) {
        const c=text[i];
        if (quoted) {
            if (c!=='"') field+=c;
            else if (text[i+1]==='"') { field+=c; ++i; }
            else { quoted=false; closed=true; }
        } else if (c==='\t' || c==='\r' || c==='\n') {
            row.push(field); field=''; closed=false;
            if (c!=='\t') {
                rows.push(row); row=[];
                if (c==='\r' && text[i+1]==='\n') ++i;
            }
        } else {
            assert(!closed,'Unexpected text after quoted field');
            if(c==='"' && !field) quoted=true; else field+=c;
        }
    }
    assert(!quoted,'Unclosed quoted field');
    if(row.length || field || closed || !rows.length) rows.push([...row,field]);
    return rows;
}
function parse(col,raw,row) {
    assert(!col.readOnly, col.key+': read-only');
    let v=raw;
    if (raw==='' || raw==null) { assert(!col.required,col.key+': required'); v=''; }
    else if(col.type==='number') {
        assert(typeof raw==='number'||(typeof raw==='string'&&raw.trim()),col.key+': number required');
        v=Number(raw);assert(Number.isFinite(v) && v>=(col.min??-Infinity) && v<=(col.max??Infinity),col.key+': invalid number');
    } else {
        v=String(raw);
        if(col.type==='date') {
            const d=new Date(v+'T00:00:00Z');
            assert(/^\d{4}-\d\d-\d\d$/.test(v)&&Number.isFinite(+d)&&d.toISOString().slice(0,10)===v,col.key+': invalid date');
        }
        if(col.type==='select') assert(col.options.includes(v),col.key+': unknown choice');
    }
    const why=col.validate?.(v,row); if(why) throw Error(col.key+': '+why);
    return v;
}
const rect=(a,b)=>({top:Math.min(a.row,b.row),bottom:Math.max(a.row,b.row),left:Math.min(a.column,b.column),right:Math.max(a.column,b.column)});
export function createGrid(columns, values) {
    const cols=columns.map(c=>({...c})), rows=values.map(r=>r.slice());
    assert(cols.length && rows.length && rows.every(r=>r.length===cols.length),'Expected a nonempty rectangular table');
    assert(new Set(cols.map(c=>c.key)).size===cols.length && cols.every(c=>c.key),'Use unique column keys');
    for(const c of cols) if(c.type==='select') assert(c.options?.length,'Select needs options');
    const history=[], redo=[];
    let order=cols.map((_,i)=>i), indices=rows.map((_,i)=>i), sortBy=null;
    let point={row:0,column:0},anchor=point,areas=[rect(point,point)];
    const band=c=>cols[c].fixed==='right'?1:cols[c].fixed?-1:0;
    order.sort((a,b)=>band(a)-band(b));
    function select(row,column,extend=false,add=false) {
        assert(between(row,rows.length)&&between(column,cols.length),'Cell outside grid');
        point={row,column};
        if (!extend) anchor=point;
        areas=[...(add?areas:extend?areas.slice(0,-1):[]),rect(anchor,point)];
    }
    function resort() {
        if(!sortBy)return;
        const {column:c, descending}=sortBy;
        indices.sort((a,b)=>{
            const x=rows[a][c], y=rows[b][c];
            const delta=cols[c].type==='number'?Number(x)-Number(y):String(x).localeCompare(String(y));
            return (descending?-delta:delta)||a-b;
        });
    }
    function apply(changes,forward) {
        const row=indices[point.row];
        for(const c of changes)rows[c.row][c.column]=forward?c.value:c.previous;
        if(sortBy && changes.some(c=>c.column===sortBy.column)) {resort();select(indices.indexOf(row),point.column);}
        return changes.map(c=>forward?{...c}:{...c,value:c.previous,previous:c.value});
    }
    function transact(cells) {
        const changes=new Map();
        for(const cell of cells){
            const {row,column,value}=cell;
            assert(between(row,rows.length)&&between(column,cols.length),'Paste exceeds the table');
            const r=indices[row],c=order[column];
            changes.set(r*cols.length+c,{row:r,column:c,key:cols[c].key,previous:rows[r][c],value:parse(cols[c],value,r)});
        }
        const tx=[...changes.values()].filter(c=>!Object.is(c.value,c.previous));
        if(!tx.length)return [];
        history.push(tx);redo.length=0;return apply(tx,true);
    }
    const at=(r,c)=>rows[indices[r]][order[c]];
    return {
        get active(){return {...point}},get ranges(){return areas.map(a=>({...a}))},get values(){return rows.map(r=>r.slice())},
        get columns(){return order.map(c=>({...cols[c]}))},get display(){return indices.map(r=>order.map(c=>rows[r][c]))},
        get value(){return at(point.row,point.column)},get canUndo(){return !!history.length},get canRedo(){return !!redo.length},
        select,transact,
        move(key,shift=false,ctrl=false,page=10){
            let {row:r,column:c}=point;
            switch(key){
            case 'ArrowLeft': --c;break; case 'ArrowRight':++c;break;
            case 'ArrowUp': --r;break; case 'ArrowDown': ++r;break;
            case 'PageUp':r-=page;break;case 'PageDown':r+=page;break;
            case 'Home':c=0;if(ctrl)r=0;break;case 'End':c=cols.length-1;if(ctrl)r=rows.length-1;break;
            default:return false;
            }
            select(Math.max(0,Math.min(r,rows.length-1)),Math.max(0,Math.min(c,cols.length-1)),shift);return true;
        },
        sort(column,descending=false){
            assert(between(column,cols.length),'Unknown sort column');const r=indices[point.row];
            sortBy={column:order[column],descending};resort();select(indices.indexOf(r),point.column);
        },
        reorder(from,to){
            assert(between(from,cols.length)&&between(to,cols.length),'Invalid column move');
            const c=order[point.column], item=order[from];cols[item].fixed=cols[order[to]].fixed;
            order.splice(from,1);order.splice(to,0,item);select(point.row,order.indexOf(c));
        },
        pin(column,side){
            assert(between(column,cols.length)&&[false,'left','right'].includes(side),'Invalid pin');
            const c=order[point.column];cols[order[column]].fixed=side;order.sort((a,b)=>band(a)-band(b));select(point.row,order.indexOf(c));
        },
        edit(value){return transact([{...point,value}]);},
        copy(){return areas.map(a=>{
            const block=[];
            for(let r=a.top;r<=a.bottom;r++){
                const row=[];for(let c=a.left;c<=a.right;c++)row.push(quote(String(at(r,c)??'')));
                block.push(row.join('\t'));
            }
            return block.join('\n');
        }).join('\n');},
        paste(text){
            const data=readTSV(text),cells=[];
            for(const a of areas){
                const fill=data.length===1&&data[0].length===1;
                for(let r=0;r<(fill?a.bottom-a.top+1:data.length);r++)
                    for(let c=0;c<(fill?a.right-a.left+1:data[r].length);c++)
                        cells.push({row:a.top+r,column:a.left+c,value:fill?data[0][0]:data[r][c]});
            }
            return transact(cells);
        },
        undo(){const tx=history.pop();if(!tx)return [];redo.push(tx);return apply(tx,false);},
        redo(){const tx=redo.pop();if(!tx)return [];history.push(tx);return apply(tx,true);}
    };
}

export function DataGrid(p){
    const [,update]=useState(0),[draft,setDraft]=useState(null),[error,fail]=useState('');
    const g=p.model,id=p.id, active=g.active, cols=g.columns, col=cols[active.column];
    const editor=id+'-editor', title=col.title||col.key;
    const refresh=()=>{fail('');update(x=>x+1);p.onSelectionChange?.(g.active,g.ranges);};
    useEffect(()=>{if(draft!==null)focusElement(editor);},[draft!==null]);
    function change(fn){
        let tx;try{tx=fn();}catch(e){fail(String(e.message));return false;}
        if(tx?.length)p.onChange?.(tx);refresh();return true;
    }
    function begin(text){if(col.readOnly){fail('Read-only');return;}fail('');setDraft(text??String(g.value??''));}
    function cancel(){setDraft(null);fail('');focusElement(id);}
    function commit(v){if(change(()=>g.edit(v)))cancel();}
    function key(e){
        const k=e.key, cmd=e.ctrl||e.meta;
        if(draft!==null){if(k==='Escape')cancel();return;}
        if(cmd){
            if(k==='c'){if(!clipboardWrite(g.copy()))fail('Clipboard unavailable');return;}
            if(k==='v'){const value=clipboardRead();if(value)change(()=>g.paste(value));else fail('Clipboard is empty');return;}
            if(k==='z'||k==='y'){change(()=>k==='y'||e.shift?g.redo():g.undo());return;}
            if(k==='a'){g.select(0,0);g.select(g.display.length-1,cols.length-1,true);refresh();return;}
        }
        if(k==='Delete'||k==='Backspace'){change(()=>g.paste(''));return;}
        if(k==='Enter'||k==='F2'){begin();return;}
        if(g.move(k,e.shift,cmd,Math.max(1,Math.floor(((p.height||300)-36)/34))))refresh();
    }
    const sort=useRef(null);
    const btn=(name,label,cb,off=false)=>ui.button({id:id+'-'+name,disabled:off,onClick:cb},label);
    const field={id:editor,ariaLabel:title,cls:'flex-1 min-w-0',onKeyDown:key,escapeBlurs:false};
    const input=draft===null?null:col.type==='select'?
        ui.select({...field,items:col.options,value:col.options.indexOf(draft),onChange:i=>setDraft(col.options[i])}):
        col.type==='date'?ui.datePicker({...field,value:draft||null,onChange:setDraft}):
        ui.input({...field,value:draft,inputKind:col.type==='number'?'number':'text',onChange:setDraft,onSubmit:commit});
    const bar=ui.row({cls:'w-full items-center gap-2',wrap:true},
        ui.text({id:id+'-address',cls:'type-code text-secondary'},(active.row+1)+' / '+title),
        ...(input?[input,btn('apply','Apply',()=>commit(draft)),btn('cancel','Cancel',cancel)]:[
            btn('edit','Edit',()=>begin(),!!col.readOnly),btn('undo','Undo',()=>change(()=>g.undo()),!g.canUndo),
            btn('redo','Redo',()=>change(()=>g.redo()),!g.canRedo),
            btn('sort','Sort',()=>{const desc=sort.current===col.key;g.sort(active.column,desc);sort.current=desc?null:col.key;refresh();}),btn('pin','Pin',()=>{g.pin(active.column,col.fixed==='right'?false:col.fixed?'right':'left');refresh();})]));
    const sorter=p.reorderable?ui.sortable({id:id+'-order',axis:'x',disabled:input!==null,onReorder:e=>{
        g.reorder(e.from,e.to); refresh();p.onColumnOrder?.(g.columns.map(c=>c.key));
    }},...cols.map(c=>ui.sortableItem({key:c.key,itemId:c.key,cls:'px-2 py-1'},ui.text({cls:'type-caption text-secondary'},c.title||c.key)))):null;
    const table=ui.table({id,width:p.width??'100%',height:p.height??300,horizontalScroll:true,
        columns:cols.map(c=>({...c,numeric:c.type==='number',width:c.width??124,sortable:false})),rows:g.display,
        cellRanges:g.ranges,activeRow:active.row,activeColumn:active.column,
        onCellDrag:e=>{
            if(input)return;
            if(e.first)g.select(e.fromRow,e.fromColumn,e.shift,e.additive);
            g.select(e.row,e.column,true);refresh();
        },
        onCellClick:e=>{if(input)return;g.select(e.row,e.column,e.shift,e.additive);refresh();if(e.doubleClick&&!cols[e.column].readOnly)setDraft(String(g.value??''));},
        onKeyDown:key,onTextInput:text=>{if(text&&draft===null)begin(text);}
    });
    return ui.col({cls:'w-full gap-2'},bar,sorter,error?ui.text({id:id+'-error',color:'danger'},error):null,table);
}