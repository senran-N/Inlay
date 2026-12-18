import {test,expect} from 'inlay:test';

export function render(){
  const [q,query] = useState('');
  const [picked,pick] = useState('none');
  return <Col cls="w-full h-full bg-surface p-4 gap-3">
    <Text id="query">{'query='+q}</Text><Text id="chosen">{'picked='+picked}</Text>
    <Combobox id="lookup" ariaLabel="City" width={300} items={q==='abc'?[]:['New York']}
      onQueryChange={query} filterable={false} loading={q==='a'} loadingText="Looking up cities"
      emptyText="No cities" errorText={q==='ab'?'Search unavailable':''} onChange={i=>pick(i.toFixed())}/>
  </Col>
}

test('external results, busy, failure, empty, commit and query reset',async t=>{
  await t.click({id:'lookup'}); await t.settle();
  await t.preedit('東京',1,1); await t.frame(2);
  expect((await t.get({id:'query'})).label).toBe('query=');
  await t.preedit('');
  await t.type(null,'a'); await t.settle();
  expect((await t.get({id:'query'})).label).toBe('query=a');
  expect((await t.get({role:'Status',text:'Looking up cities'})).busy).toBeTruthy();
  await t.key('Enter'); await t.settle();
  expect((await t.get({id:'chosen'})).label).toBe('picked=none');
  await t.type(null,'b'); await t.settle();
  expect((await t.get({role:'Alert'})).label).toBe('Search unavailable');
  await t.type(null,'c'); await t.settle();
  expect((await t.get({role:'Status'})).label).toBe('No cities');
  await t.type(null,'d'); await t.settle();
  await t.expectInViewport({role:'ListItem',text:'New York'});
  await t.key('Enter'); await t.settle();
  expect((await t.get({id:'chosen'})).label).toBe('picked=0');
  await t.click({id:'lookup'}); await t.settle();
  expect((await t.get({id:'query'})).label).toBe('query=');
  const longQuery='München東京'.repeat(23);
  await t.type(null,longQuery); await t.settle();
  expect((await t.get({id:'query'})).label).toBe('query='+longQuery);
});
