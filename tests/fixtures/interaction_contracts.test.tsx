import { test, expect } from "inlay:test";

const query = "北".repeat(96);
const hits = fuzzyMatch(query, "🎵" + query);
const columns = Array.from({length: 33}, (_, i) => ({
  key: "k" + i, title: "C" + i, numeric: i === 16 || i === 32, width: 46
}));
const rows = ["11", "2", "8", "N/A"].map(v => columns.map(c => c.numeric ? v : "-"));

export function render() {
  const [result, setResult] = useState("idle");
  const [menu, setMenu] = useState(false);
  const [left, setLeft] = useState(false);
  const [right, setRight] = useState(false);
  const [column, setColumn] = useState(16);
  return <Col cls="w-full h-full p-4 gap-2">
    <Text id="result">{result}</Text>
    <Button id="start" onClick={() => setLeft(true)}>Open sheets</Button>
    <Text>See <Link href="" onClick={v => setResult(JSON.stringify(v))}><Span>Read</Span><Span bold> terms</Span></Link>.</Text>
    <Link href="" onClick={v => setResult("solo:" + JSON.stringify(v))}>Solo</Link>
    <Menu label="Commands" open={menu} onOpenChange={setMenu} onSelect={e => setResult(e.value)}>
      <MenuItem value="delete" danger>Delete</MenuItem>
      <MenuItem value="blocked" disabled>Disabled</MenuItem>
      <MenuItem value="copy">Copy</MenuItem>
    </Menu>
    <BottomTabBar disabled value="first" onChange={() => setResult("unexpected")}>
      <Tab value="first" label="First"/><Tab value="second" label="Second"/>
    </BottomTabBar>
    <Button id="sort" onClick={() => setColumn(32)}>Change column</Button>
    <Table cls="w-full h-56" columns={columns} rows={rows} sortColumn={column} sortDesc={column === 32}/>
    <Sheet edge="left" extent={240} zIndex={500} open={left} onClose={() => setLeft(false)}>
      <Button id="more" onClick={() => setRight(true)}>More</Button>
    </Sheet>
    <Sheet edge="right" extent={200} zIndex={600} open={right} onClose={() => setRight(false)}>
      <Button>Top sheet</Button>
    </Sheet>
  </Col>;
}

test("fuzzy positions retain the full query and UTF-16 offsets", () => {
  expect(hits.matched).toBeTruthy();
  expect(hits.positions.length).toBe(96);
  expect(hits.positions[95]).toBe(97);
});

test("Tab visits one logical link across multiple runs; empty href is a string", async t => {
  await t.key("Tab");
  expect((await t.get({id:"start"})).focused).toBeTruthy();
  await t.key("Tab");
  expect((await t.get({role:"Link",text:"Read terms"})).focused).toBeTruthy();
  await t.key("Enter");
  expect((await t.get({id:"result"})).label).toBe('""');
  await t.key("Tab");
  expect((await t.get({role:"Link",text:"Solo"})).focused).toBeTruthy();
  await t.key("Enter");
  expect((await t.get({id:"result"})).label).toBe('solo:""');
});

test("menu focus and selection activate the same enabled item", async t => {
  await t.click("Commands");
  await t.frame(30);
  await t.key("ArrowUp");
  const copy = await t.get({role:"MenuItem",text:"Copy"});
  expect(copy.focused && copy.selected).toBeTruthy();
  await t.key("Enter");
  await t.frame(30);
  expect((await t.get({id:"result"})).label).toBe("copy");
  const tab = {role:"Tab",text:"Second"};
  expect((await t.get(tab)).disabled).toBeTruthy();
  await t.click(tab);
  expect((await t.get({id:"result"})).label).toBe("copy");
});

test("numeric comparison and missing-last ordering survive wide tables", async t => {
  const order = async () => (await t.queryAll({role:"StaticText"})).map(n => n.label)
    .filter(x => ["2", "8", "11", "N/A"].includes(x)).join(",");
  expect(await order()).toBe("2,2,8,8,11,11,N/A,N/A");
  await t.click({id:"sort"});
  await t.frame(4);
  expect(await order()).toBe("11,11,8,8,2,2,N/A,N/A");
});

test("one Escape closes one sheet, then the remaining scrim works", async t => {
  await t.click({id:"start"});
  await t.frame(90);
  await t.click({id:"more"});
  await t.frame(90);
  expect((await t.find("Top sheet")).found).toBeTruthy();
  await t.key("Escape");
  await t.frame(100);
  expect((await t.find("Top sheet")).found).toBeFalsy();
  expect((await t.find({id:"more"})).found).toBeTruthy();
  await t.click({role:"Tab",text:"Second"});
  await t.frame(100);
  expect((await t.find({id:"more"})).found).toBeFalsy();
});
