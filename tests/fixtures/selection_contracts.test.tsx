import {test, expect} from 'inlay:test';

export function render() {
  const [mode, show] = useState('');
  const [changed, change] = useState(false);
  const [result, set] = useState('');
  const names = ['Red', 'Green', 'Blue', ...Array.from({length: 36}, (_, i) => 'Item ' + i)];
  if (changed) names.push(names.splice(1, 1)[0]);
  const options = names.map(k => <Option key={k} id={k} label={k} value={k}/>);
  return <Col globalKeys onKeyDown={e => { if (e.key === 'F2') change(true); if (e.key === 'F3') change(false); }} cls="w-full h-full gap-2">
    <Text id="result">{'log:' + result}</Text>
    <Row>{['pick','table','radio','dates','move','urls','layers','menu','lock'].map(m =>
      <Button id={m} key={m} onClick={() => {show(m); change(false); set('');}}>{m}</Button>)}</Row>
    {mode === 'pick' && <Col>
      <Select id="field" onChange={v => set(String(v))}>{options}</Select>
      <Combobox id="search" onChange={v => set(String(v))}>{options}</Combobox>
      <Form onSubmit={v => set(JSON.stringify(v))}>
        <Select id="implicit" name="index"><Option label="Paris"/><Option label="北京"/></Select>
        <Button type="submit">Submit</Button>
      </Form>
    </Col>}
    {mode === 'table' && <Table onRowClick={e => set(String(e.row))}>
      <TableHeader hidden><TableCell><Text>Header</Text></TableCell></TableHeader>
      <TableRow hidden={changed}><TableCell><Button id="erase">Erase</Button></TableCell></TableRow>
      <TableRow id="visible"><TableCell visible={false}><Text>Secret</Text></TableCell><TableCell><Text>Public</Text></TableCell></TableRow>
    </Table>}
    {mode === 'radio' && <Form onInvalid={() => set('required')}>
      <RadioGroup required name="plan" items={[{label:'Blocked',disabled:true,value:'off'},'Fast']}/>
      <Button type="submit">Confirm</Button>
    </Form>}
    {mode === 'dates' && <Calendar mode="range" defaultMonth="2024-02" defaultValue={{start:'2024-02-09',end:'2024-02-09'}}
      disabledDates={changed ? ['2024-02-09','2024-02-10'] : []}
      onChange={v => set(v.start + '/' + v.end)}/>}
    {mode === 'move' && <Col><Button id="before">Start</Button>
      <Sortable onReorder={e => set(String(e.to))}>
        <SortableItem itemId="first"><Text>First</Text></SortableItem>
        <SortableItem itemId="hidden" hidden><Text>Hidden</Text></SortableItem>
        <SortableItem itemId="last" hidden={changed}><Text>Last</Text></SortableItem>
      </Sortable>
    </Col>}
    {mode === 'urls' && <Form onInvalid={e => set(e.join(','))}>
      {['[hello]','[:::]','[1:2:3]','256.0.0.1','a]b','ex|ample','[::1]','[2001:db8::1]:443','127.0.0.1'].map((host,i) =>
        <Input key={host} name={'h'+i} type="url" defaultValue={'https://'+host+'/doc'}/>)}
      <Button type="submit">Validate</Button>
    </Form>}
    {mode === 'menu' && <Menu label="Actions" onSelect={e => set(old => old + '|' + e.value)}>
      <MenuItem value="copy" onSelect={e => set(e.index + ':' + e.label + ':' + e.value)}>Copy</MenuItem>
    </Menu>}
    {mode === 'lock' && <Checkbox id="agree" disabled={changed} onChange={()=>set('clicked')}>Agree</Checkbox>}
    {mode === 'layers' && <Col>
      <Modal open zIndex={900} title="High" onClose={()=>show('')}><Button onClick={()=>set('high')}>Top</Button></Modal>
      <Modal open zIndex={400} title="Low"><Button onClick={()=>set('low')}>Bottom</Button></Modal>
    </Col>}
  </Col>;
}

test('keyed choices keep their target while reordered', async t => {
  for (const id of ['field','search']) {
    await t.click('pick'); await t.click({id}); await t.frame(32);
    await t.key('ArrowDown'); await t.key('F2'); await t.frame(32);
    const target = {role:'ListItem', text:'Green'};
    await t.expectInViewport(target);
    if (id === 'field') expect((await t.get(target)).focused).toBeTruthy();
    await t.key('Enter'); await t.frame(32);
    expect((await t.get({id:'result'})).label).toBe('log:Green');
  }
  await t.click({id:'implicit'}); await t.frame(32); await t.click('北京'); await t.frame(32);
  await t.click('Submit'); expect((await t.get({id:'result'})).label).toBe('log:{"index":1}');
});

test('hidden table sections remove children, not source indices', async t => {
  await t.click('table'); await t.click({id:'erase'}); await t.key('F2'); await t.frame(5);
  for (const label of ['Header','Erase','Secret']) expect((await t.find(label)).found).toBeFalsy();
  expect((await t.find('Public')).found).toBeTruthy();
  await t.key('F3'); await t.frame(5);
  expect((await t.get({id:'erase'})).focused).toBeFalsy();
  await t.key('F2'); await t.frame(5);
  await t.click({id:'visible'}); await t.key('Enter');
  expect((await t.get({id:'result'})).label).toBe('log:1');
});

test('required radio group focuses its first available option', async t => {
  await t.click('radio'); await t.click('Confirm'); await t.frame(5);
  expect((await t.get({role:'Radio',text:'Fast'})).focused).toBeTruthy();
});

test('range can restart when the pending start becomes unavailable', async t => {
  await t.click('dates'); await t.click('2024-02-10'); await t.key('F2'); await t.frame(5);
  await t.click('2024-02-18'); await t.click('2024-02-20');
  expect((await t.get({id:'result'})).label).toBe('log:2024-02-18/2024-02-20');
});

test('keyboard reorder skips hidden targets', async t => {
  await t.click('move'); await t.click('Start'); await t.key('Tab'); await t.key('ArrowDown',{alt:true});
  expect((await t.get({id:'result'})).label).toBe('log:2');
  await t.click('move'); await t.click('Start'); await t.key('Tab'); await t.key('F2'); await t.key('ArrowDown',{alt:true});
  expect((await t.get({id:'result'})).label).toBe('log:');
});

test('host rules agree between native fields and script', async t => {
  await t.click('urls'); await t.click('Validate');
  expect((await t.get({id:'result'})).label).toBe('log:h0,h1,h2,h3,h4,h5');
  for (const host of ['[hello]','[:::]','[1:2:3]','256.0.0.1','a]b','ex|ample']) {
    let invalid = false;
    try { new URL('https://' + host + '/'); } catch (_) { invalid = true; }
    expect(invalid).toBeTruthy();
  }
  const url = new URL('https://[::1]:443/目录?q=中 文');
  url.pathname = 'in box'; url.hash = 'x y';
  expect(url.href).toBe('https://[::1]/in%20box?q=%E4%B8%AD%20%E6%96%87#x%20y');
  const p = new URLSearchParams('q=a+b%20c%ZZ&v=%E4%B8%AD%');
  expect(p.get('q')).toBe('a b c%ZZ'); expect(p.get('v')).toBe('中%');
  const it = p.keys(); it.next(); p.append('next', "!~'() *"); p.delete('v');
  expect(it.next().value).toBe('next'); expect(p.toString()).toBe('q=a+b+c%25ZZ&next=%21%7E%27%28%29+*');
});

test('clone preserves the graph and typed array offsets', () => {
  const buf=new ArrayBuffer(8), a=new Uint8Array(buf,2,4), b=new Uint8Array(buf,3,2), d=new Date(1);
  a[1]=10;
  const c=structuredClone({buf,a,b,again:a,d,againDate:d,holes:new Array(3)});
  c.a[1]=42;
  expect(c.a===c.again && c.buf===c.a.buffer && c.d===c.againDate).toBeTruthy();
  expect(c.a.byteOffset).toBe(2); expect(c.b[0]).toBe(42); expect(b[0]).toBe(10);
  expect(0 in c.holes).toBeFalsy();
});

test('menu item and parent receive the same command', async t => {
  await t.click('menu'); await t.click('Actions'); await t.frame(32); await t.key('Enter');
  expect((await t.get({id:'result'})).label).toBe('log:0:Copy:copy|copy');
});

test('disabling a focused choice releases focus without restoring it later', async t => {
  await t.click('lock'); await t.key('Tab');
  expect((await t.get({id:'agree'})).focused).toBeTruthy();
  await t.key('F2'); await t.frame(5);
  expect((await t.get({id:'agree'})).focused).toBeFalsy();
  await t.key('F3'); await t.frame(5); await t.key('Enter');
  expect((await t.get({id:'agree'})).focused).toBeFalsy();
  expect((await t.get({id:'result'})).label).toBe('log:');
});

test('the higher modal owns Enter even if declared first', async t => {
  await t.click('layers'); await t.frame(32); await t.key('Enter');
  expect((await t.get({id:'result'})).label).toBe('log:high');
});
