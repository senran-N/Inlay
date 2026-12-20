import {test,expect} from 'inlay:test';

export function render(){
  const [value,setValue]=useState(40);
  const [range,setRange]=useState<[number,number]>([20,80]);
  const [end,setEnd]=useState('none');
  return <Col cls="w-full h-full bg-surface p-6 gap-5">
    <Slider id="styled" ariaLabel="Styled volume" value={value} min={0} max={100} step={5} width={340} showValue={false}
      onChange={setValue} onChangeEnd={v=>setEnd('end '+v)}
      trackColor="#31465a" fillColor="#2d6cdf" hoverFillColor="#4d7fe0" activeFillColor="#2f9a68"
      thumbColor="#ffd166" hoverThumbColor="#ffb347" activeThumbColor="#ef476f"
      thumbBorderColor="#102030" thumbBorderWidth={2} trackHeight={12} trackRadius={2}
      thumbSize={28} thumbRadius={5} focusRingColor="#62d6ff"/>
    <Slider range id="styledRange" ariaLabel="Styled range" value={range} min={0} max={100} step={5} width={340} height={52}
      lowerLabel="Low" upperLabel="High" onChange={setRange}
      trackColor="#262626" fillColor="#6a4c93" hoverFillColor="#8a6cae" activeFillColor="#ff9f1c"
      thumbColor="#ffffff" hoverThumbColor="#ffe8a3" activeThumbColor="#ff595e"
      trackHeight={6} trackRadius={3} thumbSize={22} thumbRadius={2} thumbBorderColor="#555555" thumbBorderWidth={3}/>
    <Slider id="plain" ariaLabel="Default slider" value={value} min={0} max={100} step={5} width={340} showValue={false} onChange={setValue}/>
    <Text id="values">{'volume '+value+' · '+range.join(',')+' · '+end}</Text>
  </Col>
}
test('custom slider parts keep native pointer, range and keyboard behavior',async t=>{
  await t.settle();
  const styled={role:'Slider',text:'Styled volume'};
  expect((await t.get(styled)).valueNum).toBe(40);
  const sb=(await t.get(styled)).bounds;
  expect(sb.w).toBeGreaterThan(320);expect(sb.h>=28).toBeTruthy();
  await t.drag({id:'styled'},[.1,.5],[.86,.5]);await t.settle();
  const dragged=(await t.get(styled)).valueNum!;
  expect(dragged).toBe(90);
  expect((await t.get({id:'values'})).label).toContain('volume 90');
  expect((await t.get({id:'values'})).label).toContain('end 90');
  await t.key('PageDown');await t.key('Home');await t.settle();
  expect((await t.get(styled)).valueNum).toBe(0);
  await t.key('End');await t.settle();
  expect((await t.get(styled)).valueNum).toBe(100);
  expect((await t.get({role:'Slider',text:'Low'})).valueNum).toBe(20);
  expect((await t.get({role:'Slider',text:'High'})).valueNum).toBe(80);
  await t.drag({id:'styledRange'},[.22,.35],[.36,.35]);await t.settle();
  const low=(await t.get({role:'Slider',text:'Low'})).valueNum!;
  const high=(await t.get({role:'Slider',text:'High'})).valueNum!;
  expect(high).toBe(80);expect(low).toBe(35);
  expect((await t.get({id:'values'})).label).toContain('· 35,80');
  expect((await t.get({role:'Slider',text:'Default slider'})).valueNum).toBe(100);
  await t.click({id:'plain'});await t.settle();
  const centered=(await t.get({role:'Slider',text:'Default slider'})).valueNum!;
  expect(centered>=45&&centered<=55).toBeTruthy();
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});