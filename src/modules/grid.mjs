// Editable projections share Etch's virtualized Table. Transactions use source
// coordinates even while columns are moved or the displayed rows are sorted.
const assert = (ok,message) => { if (!ok) throw RangeError(message); };
const between = (x,n) => Number.isInteger(x) && x>=0 && x<n;
const quote = s => /[\t\r\n"]/.test(s) ? '"'+s.replace(/"/g,'""')+'"' : s;
export function readTSV(text) {
    return parseTSV(text,Infinity,Infinity);
}
function parseTSV(text,maxRows,maxColumns) {
    const rows=[]; let field='', row=[], quoted=false, closed=false;
    for (let i=0; i<text.length; ++i) {
        const c=text[i];
        if (quoted) {
            if (c!=='"') field+=c;
            else if (text[i+1]==='"') { field+=c; ++i; }
            else { quoted=false; closed=true; }
        } else if (c==='\t' || c==='\r' || c==='\n') {
            if(c==='\t')assert(row.length+1<maxColumns,'Paste exceeds the table');
            row.push(field); field=''; closed=false;
            if (c!=='\t') {
                rows.push(row); row=[];
                if (c==='\r' && text[i+1]==='\n') ++i;
                assert(rows.length<maxRows||i===text.length-1,'Paste exceeds the table');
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
function layout(columns) {
    assert(Array.isArray(columns)&&columns.length,'DataGrid: supply at least one column');
    const cols=Array.from(columns,c=>({...c}));
    assert(new Set(cols.map(c=>c.key)).size===cols.length && cols.every(c=>c.key),'Use unique column keys');
    for(const c of cols) if(c.type==='select') assert(c.options?.length,'Select needs options');
    const band=c=>cols[c].fixed==='right'?1:cols[c].fixed?-1:0;
    const order=cols.map((_,i)=>i).sort((a,b)=>band(a)-band(b));
    return {cols,order,band};
}
export function createGrid(columns, values) {
    const view=layout(columns),rows=values.map(r=>r.slice());
    assert(rows.length && rows.every(r=>r.length===columns.length),'Expected a nonempty rectangular table');
    return gridPage(view,rows);
}
function gridPage({cols,order,band},rows,page) {
    const history=[], redo=[];
    const start=page?.start??0,indices=rows.map((_,i)=>i);
    let sortBy=null;
    let point={row:0,column:0},anchor=point,areas=[rect(point,point)];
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
    function apply(changes,forward,from,to) {
        if(!changes?.length)return [];
        const result=changes.map(c=>forward?{...c,row:start+c.row}:{...c,row:start+c.row,value:c.previous,previous:c.value});
        page?.save(result);
        if(from)from.pop();else redo.length=0;
        to.push(changes);
        const row=indices[point.row];
        for(const c of changes)rows[c.row][c.column]=forward?c.value:c.previous;
        if(sortBy && changes.some(c=>c.column===sortBy.column)) {resort();select(indices.indexOf(row),point.column);}
        page?.saved(result.length);
        return result;
    }
    function transact(cells) {
        page?.check();
        const changes=new Map();
        for(const cell of cells){
            const {row,column,value}=cell;
            assert(between(row,rows.length)&&between(column,cols.length),'Paste exceeds the table');
            const r=indices[row],c=order[column];
            changes.set(r*cols.length+c,{row:r,column:c,key:cols[c].key,previous:rows[r][c],value:parse(cols[c],value,start+r)});
        }
        const tx=[...changes.values()].filter(c=>!Object.is(c.value,c.previous));
        return apply(tx,true,null,history);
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
            assert(!page,'DataGrid: sort at the provider and request a new page');
            assert(between(column,cols.length),'Unknown sort column');const r=indices[point.row];
            sortBy={column:order[column],descending};resort();select(indices.indexOf(r),point.column);
        },
        reorder(from,to){
            page?.check();
            assert(between(from,cols.length)&&between(to,cols.length),'Invalid column move');
            const c=order[point.column], item=order[from];cols[item].fixed=cols[order[to]].fixed;
            order.splice(from,1);order.splice(to,0,item);select(point.row,order.indexOf(c));
        },
        pin(column,side){
            page?.check();
            assert(between(column,cols.length)&&[false,'left','right'].includes(side),'Invalid pin');
            const c=order[point.column];cols[order[column]].fixed=side;order.sort((a,b)=>band(a)-band(b));select(point.row,order.indexOf(c));
        },
        edit(value){return transact([{...point,value}]);},
        copy(){return areas.map(a=>{
            const block=[];
            for(let r=a.top;r<=a.bottom;r++){
                const row=[];for(let c=a.left;c<=a.right;c++)row.push(quote(String(at(r,c)??'')));
                block.push(row.join('\t') || '""');
            }
            return block.join('\n');
        }).join('\n');},
        paste(text){
            const data=parseTSV(text,rows.length,cols.length);
            const fill=data.length===1&&data[0].length===1;
            function* cells(){
                for(const a of areas){
                    for(let r=0;r<(fill?a.bottom-a.top+1:data.length);r++)
                        for(let c=0;c<(fill?a.right-a.left+1:data[r].length);c++)
                            yield {row:a.top+r,column:a.left+c,value:fill?data[0][0]:data[r][c]};
                }
            }
            return transact(cells());
        },
        undo(){return apply(history[history.length-1],false,history,redo);},
        redo(){return apply(redo[redo.length-1],true,redo,history);}
    };
}

export function createWindowedGrid(columns,provider) {
    const {rowCount,pageSize,load,commit}=provider??{};
    assert(Number.isSafeInteger(rowCount)&&rowCount>=0,'DataGrid: supply a nonnegative safe integer rowCount');
    assert(Number.isSafeInteger(pageSize)&&pageSize>0,'DataGrid: supply a positive safe integer pageSize');
    assert(typeof load==='function'&&(commit===undefined||typeof commit==='function'),'DataGrid: supply load and optional commit functions');
    const view=layout(columns),listeners=new Set();
    if(!commit)for(const col of view.cols)col.readOnly=true;
    let state=Object.freeze({status:'empty',start:0,count:0,requestId:0});
    function publish(next){
        state=Object.freeze(next);
        for(const listener of listeners)listener();
    }
    function request(row){
        assert(between(row,rowCount),'DataGrid: request a row within rowCount');
        const start=row-row%pageSize,count=Math.min(pageSize,rowCount-start),requestId=state.requestId+1;
        const req=Object.freeze({start,count,requestId});
        const current=()=>state.requestId===requestId;
        const check=()=>assert(current(),'DataGrid: page changed, edit the current page');
        function failed(e){
            if(current())publish({...req,status:'error',error:String(e?.message??e)});
        }
        function accept(data){
            if(!current())return;
            let rows;
            try{rows=copyPage(data,req,view.cols);}catch(e){failed(e);return;}
            const grid=gridPage(view,rows,{
                start,check,
                save(changes){
                    check();
                    assert(commit.call(provider,changes.map(c=>({...c})))===true,'DataGrid: commit must accept the batch by returning true');
                },
                saved(updated){if(current())publish({...state,updated});}
            });
            if(current())publish({...req,status:'ready',grid,updated:0});
        }
        publish({...req,status:'loading'});
        let result;
        try{
            result=load.call(provider,req);
            if(typeof result?.then==='function'){Promise.resolve(result).then(accept,failed);return;}
        }catch(e){failed(e);return;}
        accept(result);
    }
    if(rowCount)request(0);
    return Object.freeze({rowCount,pageSize,get state(){return state;},request,
        subscribe(fn){listeners.add(fn);return ()=>{listeners.delete(fn);};}
    });
}

function copyPage(data,{start,count},cols){
    assert(Array.isArray(data)&&data.length===count,'DataGrid: return exactly '+count+' rows');
    const rows=[];
    for(let i=0;i<count;++i){
        const row=data[i];
        assert(Array.isArray(row)&&row.length===cols.length,'DataGrid: return one cell per column at row '+(start+i));
        rows.push(cols.map((col,j)=>{
            const value=row[j];
            if(typeof value!=='string'&&!Number.isFinite(value))
                throw RangeError('DataGrid: expected text or a finite number at row '+(start+i)+', '+col.key);
            return value;
        }));
    }
    return rows;
}

export function DataGrid(p){
    return p.model.state?h(WindowedView,p):gridEditor(p);
}
function WindowedView(p){
    const {model,id}=p,{state,rowCount}=model;
    const [,update]=useState(0);
    useEffect(()=>{
        const redraw=()=>update(x=>x+1);
        const stop=model.subscribe(redraw);
        if(model.state!==state)redraw();
        return stop;
    },[model,state]);
    const {status,start,count,requestId}=state,end=start+count;
    if(status==='empty')return ui.text({id:id+'-status'},'No rows');
    function pager(editing){
        const range=(start+1)+'-'+end+' of '+rowCount;
        const message=status==='error'?'Could not load rows: '+state.error:
            status==='loading'?'Loading rows '+range:'Rows '+range;
        const go=(name,label,row,off=false)=>ui.button({id:id+'-'+name,disabled:editing||off,onClick:()=>model.request(row)},label);
        return ui.col({cls:'w-full gap-2'},
            ui.row({cls:'w-full items-center gap-2',wrap:true},
                go('first','First',0,start===0),go('previous','Previous',start-1,start===0),
                go('next','Next',end,end===rowCount),go('last','Last',rowCount-1,end===rowCount),
                go('reload',status==='error'?'Retry':'Reload',start,status==='loading')),
            ui.row({cls:'w-full items-center gap-2',wrap:true},
                ui.text({id:id+'-status',wrap:true,cls:status==='error'?'text-danger':'text-secondary'},message),
                state.updated?ui.text({id:id+'-updated'},'Updated '+state.updated+(state.updated===1?' cell':' cells')):null));
    }
    if(status!=='ready')return pager(false);
    return h(gridEditor,{...p,key:requestId,model:state.grid,start,pager});
}
function gridEditor(p){
    const [,update]=useState(0),[draft,setDraft]=useState(null),[error,fail]=useState('');
    const g=p.model,id=p.id, active=g.active, cols=g.columns, col=cols[active.column];
    const editor=id+'-editor', title=col.title||col.key;
    const start=p.start??0;
    const refresh=()=>{
        fail('');update(x=>x+1);
        if(p.onSelectionChange){
            const cell=g.active,ranges=g.ranges;
            cell.row+=start;
            for(const range of ranges){range.top+=start;range.bottom+=start;}
            p.onSelectionChange(cell,ranges);
        }
    };
    useEffect(()=>{if(draft!==null)focusElement(editor);},[draft!==null]);
    function change(fn){
        let tx;try{tx=fn();}catch(e){fail(String(e?.message??e));return false;}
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
        ui.text({id:id+'-address',cls:'type-code text-secondary'},(start+active.row+1)+' / '+title),
        ...(input?[input,btn('apply','Apply',()=>commit(draft)),btn('cancel','Cancel',cancel)]:[
            btn('edit','Edit',()=>begin(),!!col.readOnly),btn('undo','Undo',()=>change(()=>g.undo()),!g.canUndo),
            btn('redo','Redo',()=>change(()=>g.redo()),!g.canRedo),
            p.pager?null:btn('sort','Sort',()=>{const desc=sort.current===col.key;g.sort(active.column,desc);sort.current=desc?null:col.key;refresh();}),
            btn('pin','Pin',()=>{g.pin(active.column,col.fixed==='right'?false:col.fixed?'right':'left');refresh();})]));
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
    return ui.col({cls:'w-full gap-2'},p.pager?.(draft!==null),bar,sorter,error?ui.text({id:id+'-error',color:'danger'},error):null,table);
}
