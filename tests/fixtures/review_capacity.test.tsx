import {test,expect} from 'inlay:test';
const lines = Array.from({length:100},(_,i)=>'item '+i).join('\n');
const actions = Array.from({length:9},(_,i)=>({id:'a'+i,label:'A'+i}));
const notes = Array.from({length:65},(_,i)=>({line:i===64?0:i+29,body:'Note '+i}));
export function render(){
  const [chosen,set]=useState('');
  return <Col cls="w-full h-full bg-surface p-4 gap-2">
    <Text id="chosen">{'choice:'+chosen}</Text>
    <DiffView width={1030} height={500} mode="unified" oldText={lines} newText={lines+'!'}
      annotations={notes} hunkActions={actions} onHunkAction={e=>set(e.actionId)}/>
  </Col>
}
test('retain the ninth hunk action and sixty-fifth annotation',async t=>{
  await t.settle();
  await t.expectInViewport({role:'StaticText',text:'Note 64'});
  await t.click({role:'Button',text:'A8'});await t.settle();
  expect((await t.get({id:'chosen'})).label).toBe('choice:a8');
});
