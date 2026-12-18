import {test, expect} from 'inlay:test';

let renderedRows = 0;
const rows = Array.from({length: 10000}, (_, i) => 'Row ' + i);
export function render() {
  const [filter, setFilter] = useState('');
  const [open, setOpen] = useState(false);
  const [draft, setDraft] = useState('');
  const [added, setAdded] = useState('');
  const [tab, setTab] = useState(0);
  const visible = useMemo(() => {
    const all = added ? [added, ...rows] : rows;
    return filter ? all.filter(row => row.includes(filter)) : all;
  }, [filter, added]);
  function save() {
    if (!draft) return;
    setAdded(draft);
    setOpen(false);
  }
  return <Col width={480} height={620} gap={8} padding={10}>
    <Tabs id="tabs" items={['Records', 'Summary']} active={tab} onChange={setTab}/>
    <Input id="filter" ariaLabel="Filter records" width={280} height={34} value={filter} onChange={setFilter}/>
    <Button id="clear" width={140} height={32} onClick={() => setFilter('')}>Clear filter</Button>
    <Badge>{String(visible.length) + ' records'}</Badge>
    <Button id="new" width={140} height={32} onClick={() => setOpen(true)}>New Item</Button>
    {tab === 0 ? <VirtualList id="rows" width={450} height={340} count={visible.length}
      itemHeight={26} renderItem={i => { ++renderedRows; return <Text height={26}>{visible[i]}</Text>; }}/> : <Text>Summary</Text>}
    <Modal id="modal" open={open} title="New Item" onClose={() => setOpen(false)}>
      <Col width={280} gap={8}>
        <Input id="draft" ariaLabel="Item name" width={240} height={34} value={draft}
          onChange={setDraft} onSubmit={save}/>
        <Button width={120} height={32} onClick={save}>Save item</Button>
      </Col>
    </Modal>
  </Col>;
}

test('filter 10000 rows by typing', async t => {
  await t.type({id:'filter'}, 'Row 9876');
  expect((await t.find({text:'Row 9876',role:'StaticText'})).found).toBeTruthy();
  expect((await t.find({text:'Row 0',role:'StaticText'})).found).toBeFalsy();
  await t.click({id:'clear'});
});

test('create a record through the dialog', async t => {
  await t.click({text:'New Item',role:'Button'});
  await t.type({id:'draft'}, 'New record');
  await t.key('Enter');
  expect((await t.find({text:'New record',role:'StaticText'})).found).toBeTruthy();
});

test('scroll to different virtual rows', async t => {
  const before = await t.get({text:'Row 0',role:'StaticText'});
  const initial = renderedRows;
  const scroll = await t.scroll({id:'rows'}, 0, -2, 30);
  expect(scroll.listRefills).toBeGreaterThan(0);
  expect(scroll.eventCallbacks).toBe(0);
  expect(renderedRows).toBeGreaterThan(initial);
  expect(renderedRows - initial).toBeLessThan(rows.length);
  expect((await t.find({id:before.id})).found).toBeFalsy();
});

test('idle frames execute zero JS ticks', async t => {
  await t.frame(30);
  // Resolving the async driver request rebuilds the test component itself.
  // The returned delta is sampled before that resolution.
  const quiet = await t.frame(30);
  expect(quiet.idleJsTicks).toBe(0);
  expect(quiet.listRefills).toBe(0);
  expect(quiet.eventCallbacks).toBe(0);
});
