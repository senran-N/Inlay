import {test,expect} from 'inlay:test';
export function render(){
 const [tab,pick]=useState('B');
 const [opt,set]=useState('B');
 const [locked,lock]=useState(false);
 return <Col cls="w-full h-full p-4 gap-3" globalKeys onKeyDown={e=>{if(e.key==='F2')lock(true)}}>
  <Button id="before">Before</Button>
  <Tabs value={tab} onChange={v=>pick(String(v))}>{(tab==='C'?['A','B']:['A','B','C']).map(x=><Tab id={'tab-'+x} key={x} value={x}>{x}</Tab>)}</Tabs>
  <Button id="mid">Middle</Button>
  <RadioGroup id="rg" ariaLabel="Radio" value={opt} onChange={set} items={['A','B','C'].map(x=>({value:x,label:x,disabled:locked}))}/>
  <Button id="after">After</Button>
  <Text id="log">{tab+':'+opt}</Text>
 </Col>}
test('removing selected tab and disabling all radios does not submit a new selection', async t=>{
 await t.key('Tab'); expect((await t.get({id:'before'})).focused).toBeTruthy();
 await t.key('Tab'); expect((await t.get({id:'tab-B'})).focused).toBeTruthy();
 await t.key('ArrowRight');await t.settle();
 expect((await t.get({id:'log'})).label).toBe('C:B');
 expect((await t.get({id:'tab-B'})).focused).toBeTruthy();
 await t.key('Tab');expect((await t.get({id:'mid'})).focused).toBeTruthy();
 await t.key('Tab');expect((await t.get({role:'Radio',text:'B'})).focused).toBeTruthy();
 await t.key('F2');await t.settle();
 expect((await t.queryAll({role:'Radio'})).some(n=>n.focused)).toBeFalsy();
 expect((await t.get({id:'log'})).label).toBe('C:B');
});