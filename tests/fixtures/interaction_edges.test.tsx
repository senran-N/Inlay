import {test, expect} from "inlay:test";

export function render() {
  const [result, log] = useState("idle");
  const [mode, set] = useState("");
  const [updated, update] = useState(false);
  const [child, show] = useState(false);
  const lock = useSignal(true);
  return <Col cls="w-full h-full p-3 gap-2" globalKeys onKeyDown={e => { if (e.key === "F2") update(true); }}>
    <Text id="log">{result}</Text>
    <Row gap={4}>{["menu", "stack", "long", "layers", "table", "sort", "rich", "form", "choices"].map(m =>
      <Button key={m} id={m} onClick={() => {log("idle"); update(false); set(m);}}>{m}</Button>)}</Row>
    {mode === "menu" && <Col>
      <Menu label="Edit" onSelect={e => log(e.value)}>
        <MenuItem hidden value="gone">Hidden</MenuItem>
        {(updated ? ["Copy", "Save", "Delete"] : ["Delete", "Copy", "Save"]).map(k =>
          <MenuItem key={k} id={k} value={k}>{k}</MenuItem>)}
      </Menu>
      <Menu label="Lock" disabled={updated} onSelect={() => log("bad")}><MenuItem>Blocked</MenuItem></Menu>
    </Col>}
    {mode === "stack" && <Row gap={168}>{["A", "B"].map((m,i) =>
      <Menu key={m} label={m} open zIndex={400+i*100} onSelect={e => log(e.value)}>
        <MenuItem value={m+1}>{m+1}</MenuItem><MenuItem value={m+2}>{m+2}</MenuItem>
      </Menu>)}</Row>}
    {mode === "long" && <Menu label="List" onSelect={e => log(e.value)}>
      {Array.from({length:36}, (_,i) => <MenuItem key={i} value={String(i)}>{"Item"+i}</MenuItem>)}
    </Menu>}
    {mode === "layers" && <Col>
      <Modal open headless zIndex={700} onClose={() => {log("wrong"); set("");}}><Button id="next" onClick={() => show(true)}>Next</Button></Modal>
      <Sheet open={child} edge="right" extent={180} zIndex={900} onClose={() => {show(false); log("top");}}><Button>OK</Button></Sheet>
    </Col>}
    {mode === "table" && <Table cls="w-full h-52" bindDisabled={lock} onRowClick={() => log("row")}
      columns={[{key:"n",title:"Amount",numeric:true,sortable:true}]} rows={[{n:2},{n:1}]} onSort={() => log("sort")}/>}
    {mode === "sort" && <Table cls="w-full h-52" sortColumn={0} sortDesc={updated}
      columns={[{key:"n",title:"Total",numeric:true,sortable:true}]} rows={[{n:11},{n:2}]}
      onSort={e => log(e.descending ? "requested" : "asc")}/>}
    {mode === "rich" && <Col>
      <Button id="start">Before</Button>
      <Text><Link href="/go" ariaLabel="Read terms" onClick={v => log(String(v))}>
        <Span>Read</Span><Span onHover={() => {}}> more</Span><Span> now</Span>
      </Link></Text><Button id="after">After</Button>
      <Text><Link href="/hover" onClick={v => log(String(v))}><Span onHover={() => {}}>Hover only</Span></Link></Text>
      <Text>{Array.from({length:128}, (_,i) => <Span key={i}>.</Span>)}<Span>END</Span></Text>
      <Text>{Array.from({length:64}, (_,i) => <Link key={i} href="/">.</Link>)}<Link onClick={() => log("final")}>Final</Link></Text>
    </Col>}
    {mode === "form" && <Form onInvalid={v => log(v.join(","))} onSubmit={() => log("bad")}>
      <Input type="url" name="host" required defaultValue="https://?q=1"/>
      <Input name="title" required defaultValue="　"/><Button type="submit">Check</Button>
    </Form>}
    {mode === "choices" && <Form onSubmit={v => log(JSON.stringify(v))}>
      <BottomTabBar><Tab label="Shown"/><Tab hidden label="Gone"/></BottomTabBar>
      <Tabs><Tab label="First"/><Tab hidden label="Missing"/></Tabs>
      <Select id="pick"><Option hidden value="x" label="Secret"/><Option value="y" label="Public"/></Select>
      <Select items={["Blue","Blue"]} name="color" defaultValue={1}/><Button type="submit">Submit</Button>
    </Form>}
  </Col>;
}

test("live URL components and relative directory segments", () => {
  const url = new URL("https://example.org/a/b?old=1");
  const params = url.searchParams;
  url.search = "q=2";
  expect(params.get("q")).toBe("2");
  params.append("x", "3");
  url.hash = "note";
  expect(url.href).toBe("https://example.org/a/b?q=2&x=3#note");
  expect(new URL("../c", url).href).toBe("https://example.org/c");
});

test("hidden menu items and stable keyboard navigation across reordering", async t => {
  await t.click({id:"menu"}); await t.click("Edit"); await t.frame(35);
  expect((await t.find("Hidden")).found).toBeFalsy();
  await t.key("ArrowDown"); await t.key("ArrowDown");
  expect((await t.get({role:"MenuItem",text:"Copy"})).focused).toBeTruthy();
  await t.key("F2"); await t.frame(5); await t.key("ArrowDown"); await t.key("Enter");
  await t.frame(40);
  expect((await t.get({id:"log"})).label).toBe("Save");
});

test("a disabled parent disarms its already open menu", async t => {
  await t.click({id:"menu"}); await t.frame(5); await t.click("Lock"); await t.frame(35);
  expect((await t.get({role:"MenuItem",text:"Blocked"})).disabled).toBeFalsy();
  await t.key("F2"); await t.frame(5); await t.key("Enter");
  expect((await t.get({role:"MenuItem",text:"Blocked"})).disabled).toBeTruthy();
  expect((await t.get({id:"log"})).label).toBe("idle");
});

test("only the active menu handles arrows and Enter", async t => {
  await t.click({id:"stack"}); await t.frame(40);
  await t.key("ArrowDown"); await t.key("ArrowDown"); await t.key("Enter");
  expect((await t.get({id:"log"})).label).toBe("B2");
});

test("keyboard navigation reveals an actionable last menu item", async t => {
  await t.click({id:"long"}); await t.click("List"); await t.frame(35);
  await t.key("ArrowUp"); await t.frame(35);
  await t.expectActionable({role:"MenuItem",text:"Item35"});
  await t.key("Enter"); expect((await t.get({id:"log"})).label).toBe("35");
});

test("Escape reaches the upper sheet before the headless dialog", async t => {
  await t.click({id:"layers"}); await t.frame(40); await t.click({id:"next"}); await t.frame(60);
  await t.key("Escape"); await t.frame(70);
  expect((await t.get({id:"log"})).label).toBe("top");
  expect((await t.find({id:"next"})).found).toBeTruthy();
  await t.key("Escape"); await t.frame(60);
});

test("disabled table blocks sorting and row clicks", async t => {
  await t.click({id:"table"}); await t.click("Amount"); await t.click({role:"StaticText",text:"2"});
  expect((await t.get({id:"log"})).label).toBe("idle");
});

test("controlled sorting waits for the host to update the prop", async t => {
  await t.click({id:"sort"});
  const order = async () => (await t.queryAll({role:"StaticText"})).map(n => n.label)
    .filter(v => v === "2" || v === "11").join(",");
  expect(await order()).toBe("2,11");
  await t.click({role:"StaticText",text:"Total"}); await t.frame(6);
  expect((await t.get({id:"log"})).label).toBe("requested");
  expect(await order()).toBe("2,11");
  await t.key("F2"); await t.frame(6);
  expect(await order()).toBe("11,2");
});

test("rich spans keep content and one accessible stop per logical link", async t => {
  await t.click({id:"rich"}); await t.click({id:"start"}); await t.key("Tab");
  expect((await t.get({role:"Link",text:"Read terms"})).focused).toBeTruthy();
  await t.key("Tab"); expect((await t.get({id:"after"})).focused).toBeTruthy();
  await t.key("Tab"); await t.key("Enter"); expect((await t.get({id:"log"})).label).toBe("/hover");
  expect((await t.queryAll({role:"StaticText"})).some(x => x.label.endsWith("END"))).toBeTruthy();
  await t.click({role:"Link",text:"Final"}); expect((await t.get({id:"log"})).label).toBe("final");
});

test("URL host required and Unicode-only whitespace rejected", async t => {
  await t.click({id:"form"}); await t.click("Check");
  expect((await t.get({id:"log"})).label).toBe("host,title");
});

test("hidden choices are excluded; identical labels keep numeric identity", async t => {
  await t.click({id:"choices"}); await t.click({id:"pick"}); await t.frame(35);
  for (const label of ["Gone", "Missing", "Secret"]) expect((await t.find(label)).found).toBeFalsy();
  expect((await t.find("Public")).found).toBeTruthy();
  await t.key("Escape"); await t.frame(35); await t.click("Submit");
  expect((await t.get({id:"log"})).label).toBe('{"color":1}');
});