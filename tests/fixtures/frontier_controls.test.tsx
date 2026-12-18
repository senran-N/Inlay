import {test,expect} from 'inlay:test';
export function render(){
  const [line,jump]=useState(0);
  const [range,report]=useState('');
  const [selected,select]=useState('');
  return <Col cls="w-full h-full p-4 gap-2 bg-surface">
    <Tree>
      <TreeItem id="root" label="Sources" defaultOpen>
        <TreeItem id="locked" label="Generated" disabled/>
        <TreeItem id="entry" label="app.tsx" onSelect={e=>select(e.label)}/>
      </TreeItem>
      <TreeItem id="docs" label="Docs"/>
    </Tree>
    <Text id="selection">{'File: '+selected}</Text>
    <Button id="jump" onClick={()=>jump(912)}>Go to 912</Button>
    <Text id="lines">{'Range: '+range}</Text>
    <CodeEditor id="ed" buffer="editor" width={610} height={230} showLineNumbers revealLine={line}
      onVisibleRangeChange={r=>report(r.startLine+':'+r.endLine)}/>
  </Col>
}
test('arrow navigation skips disabled and collapsed tree rows',async t=>{
  await t.click({id:'root'});
  await t.key('ArrowDown');expect((await t.get({id:'entry'})).focused).toBeTruthy();
  await t.key('Enter');await t.settle();expect((await t.get({id:'selection'})).label).toBe('File: app.tsx');
  await t.key('End');expect((await t.get({id:'docs'})).focused).toBeTruthy();
  await t.key('ArrowUp');expect((await t.get({id:'entry'})).focused).toBeTruthy();
  await t.key('Home');await t.key('ArrowLeft');await t.settle();
  await t.key('ArrowDown');expect((await t.get({id:'docs'})).focused).toBeTruthy();
});
test('editor reveals a source line once and reports the actual viewport',async t=>{
  await t.setEditorText(Array.from({length:1200},(_,i)=>'line '+(i+1)).join('\n'));
  await t.click({id:'jump'}); await t.settle();
  const label=(await t.get({id:'lines'})).label;
  const [,first,last]=label.split(':').map(Number);
  if(!(first<=912&&last>=912&&first>890&&last<935)) throw Error(label);
  await t.scroll({id:'ed'},0,2,3);await t.settle();
  expect((await t.get({id:'lines'})).label===label).toBeFalsy();
  expect((await t.frame(10)).eventCallbacks).toBe(0);
});
