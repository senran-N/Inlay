import {createGrid,DataGrid} from 'inlay:grid';
import {readDrafts,saveDrafts} from './drafts';
import {createDocument,openDocument,connectDocument,RichEditor,RichView} from 'inlay:rich';

const inventory=createGrid([
  {key:'name',title:'稿件',width:178}, {key:'state',title:'进度',fixed:'right',width:110,type:'select',options:['校对','待审','已签']},
  {key:'id',title:'编号',fixed:'left',width:84,readOnly:true}, {key:'pages',title:'页数',type:'number',min:1,max:999,required:true,width:88},
  {key:'date',title:'交稿日期',type:'date',width:140}, {key:'owner',title:'编辑',width:126}, {key:'notes',title:'备注',width:250},
],Array.from({length:36},(_,i)=>[
  ['海岸的四季','植物园手记','城市里的候鸟'][i%3]+' · '+(i+1),['校对','待审','已签'][i%3], 'F'+(100+i),
  i+4,'2026-12-'+(12+i%18),['林','苏','陆'][i%3],'核对图注与页码',
]));
const initial='海岸的四季\n六月，潮水从礁石上退去。潮池里还留着一小片天。\n“海边的钟，每天慢五十分钟。”\n核对潮汐表的日期\n确认照片的拍摄时间';
function read(actor:string,stored?:string){
  if(stored!==undefined)return openDocument(actor,stored);
  const doc=createDocument(actor,initial);
  if(actor==='lin'){
    doc.block(0,1,'title');
    const mark=(text:string)=>initial.indexOf(text);
    doc.format(mark('潮水'),mark('潮水')+2,{bold:true});
    doc.format(mark('一小片天'),mark('一小片天')+4,{highlight:'#f9df8b'});
    doc.block(mark('“'),mark('“'),'quote');
    doc.block(mark('核对'),mark('核对'),'done');
    doc.block(doc.length,doc.length,'task');
  }
  return doc;
}
function workspace(){
  const drafts=readDrafts(localStorage);
  const a=read('lin',drafts?.[0]),b=read('su',drafts?.[1]);
  let online=true;
  const links:ReturnType<typeof connectDocument>[]=[];
  links.push(connectDocument(a,packet=>{if(online)links[1].receive(packet);}));
  links.push(connectDocument(b,packet=>{if(online)links[0].receive(packet);}));
  const sync=()=>links[0].sync();
  sync();
  const docs=[a,b],snapshots=['',''],versions=[-1,-1];
  function snapshot(i:number){
    const doc=docs[i];
    if(versions[i]!==doc.revision){
      const text=doc.serialize(),peer=snapshots[1-i];
      snapshots[i]=text===peer?peer:text;
      versions[i]=doc.revision;
    }
    return snapshots[i];
  }
  return {docs,consistent:()=>snapshot(0)===snapshot(1),setOnline:(v:boolean)=>{online=v;if(v)sync();},save(){
    saveDrafts(localStorage,snapshot(0),snapshot(1));
  },cursor:(i:number,anchor:number,head:number)=>{links[i].cursor(anchor,head);}};
}
export function render(){
  const room=useMemo(workspace,[]);
  const [tab,choose]=useState(0),[online,set]=useState(true),[note,tell]=useState('双击单元格编辑，拖动选择，按 Ctrl 添加区域。');
  const [,refresh]=useState(0);
  const i=tab===2?1:0,doc=room.docs[i],peer=room.docs[1-i];
  const point=doc.cursors()[0];
  const [unsaved,warn]=useState(false);
  const save=()=>{
    try{room.save();warn(false);}catch{warn(true);}
    refresh(n=>n+1);
  };
  return <Col cls="w-full h-full bg-surface p-5 gap-4">
    <Row cls="w-full items-center gap-3">
      <Text cls="type-heading text-fg">合刊</Text>
      <Text cls="type-caption text-secondary">十二月 · 编辑室</Text>
      <Spacer/>
      <Button id="network" variant="ghost" onClick={()=>{room.setOnline(!online);set(!online);save();}}>{online?'断开同步':'重新同步'}</Button>
    </Row>
    <Row cls="w-full gap-2 items-center">
      {['稿件表','林的文稿','苏的文稿'].map((label,n)=><Button id={'page'+n} key={label} variant={tab===n?'primary':'ghost'} onClick={()=>choose(n)}>{label}</Button>)}
    </Row>
    {unsaved?<Row cls="w-full gap-2 items-center">
      <Text id="unsaved" cls="type-caption text-danger">保存失败，修改仍在内存中。请勿关闭窗口。</Text>
      <Button id="retry-save" onClick={save}>重试保存</Button>
    </Row>:null}
    <Scroll cls="w-full flex-1 min-h-0"><Col cls="w-full gap-3">
    {tab===0?<>
      <Text id="message" cls="type-caption text-secondary">{note}</Text>
      <DataGrid id="inventory" model={inventory} height={374} reorderable onChange={tx=>tell('已更新 '+tx.length+' 格 · '+tx[0].key+' = '+tx[0].value)}/>
    </>:<>
      <Text id="status" cls="type-caption text-secondary">{(online?'本机双副本同步':'离线编辑')+' · '+doc.actor+(point?' · '+point.actor+' @ '+point.head:'')}</Text>
      <RichEditor id={'draft'+i} document={doc} label="正文" height={245} onChange={save}
        onCursor={c=>{const p=doc.resolve(c);if(p.anchor!==undefined&&p.head!==undefined)room.cursor(i,p.anchor,p.head);}}/>
      <Divider/>
      <Text id="consistency" cls="type-caption text-secondary">{peer.actor+' · '+(room.consistent()?'内容一致':'有待合并的修改')}</Text>
      <RichView document={peer}/>
    </>}
    </Col></Scroll>
  </Col>;
}