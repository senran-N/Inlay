const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const {spawnSync} = require("node:child_process");

const cli = process.argv[2];
const root = fs.mkdtempSync(path.join(os.tmpdir(), "inlay check-"));
const fixture = path.join(__dirname, "fixtures/check");
const edit = path.join(root, "src/Counter.tsx");
const env = {...process.env, SDL_VIDEODRIVER: "inlay-no-display", SDL_GPU_DRIVER: "inlay-no-gpu"};
const run = (args, extra = {}) => {
    const r = spawnSync(cli, args, {env: {...env, ...extra}, encoding: "utf8", timeout: 20000});
    if (r.error) throw r.error;
    return {status: r.status, text: r.stdout + r.stderr};
};
function snapshot(dir) {
    return fs.readdirSync(dir, {withFileTypes: true}).map(f => {
        const p = path.join(dir, f.name);
        return [f.name, f.isDirectory() ? snapshot(p) : [fs.statSync(p).mtimeMs, fs.readFileSync(p, "base64")]];
    });
}
function check(target, status, expected) {
    const before = snapshot(root);
    const r = run(["check", target]);
    assert.equal(r.status, status, r.text);
    assert.match(r.text, expected);
    assert.deepEqual(snapshot(root), before, "check wrote to the app");
}
try {
    fs.cpSync(fixture, root, {recursive: true});
    const missing = run(["check", root], {INLAY_TYPESCRIPT: path.join(root, "no-such-compiler")});
    assert.equal(missing.status, 2, missing.text);
    assert.match(missing.text, /INLAY_TYPESCRIPT/);
    const available = run(["check", root]);
    if (!process.env.INLAY_TYPESCRIPT && available.status === 2 && available.text.includes("cannot load TypeScript")) {
        console.log("TypeScript unavailable; set INLAY_TYPESCRIPT to run the semantic-check fixtures.");
        process.exitCode = 77;
    } else {
        check(root, 0, /OK \(TypeScript/);
        // Check actual TSX automation entries, not just the app's SDK globals.
        check(path.join(__dirname, "fixtures/choices.test.tsx"), 0, /OK \(TypeScript/);
        check(path.join(__dirname, "fixtures/interaction_contracts.test.tsx"), 0, /OK \(TypeScript/);
        check(path.join(__dirname, "fixtures/interaction_edges.test.tsx"), 0, /OK \(TypeScript/);
        check(path.join(__dirname, "../examples/settings"), 0, /OK \(TypeScript/);
        const good = fs.readFileSync(edit, "utf8");
        for (const name of ['frontier_controls','frontier_audit','choice_identity','remote_choices','interaction_depth','pixel_audit','review_range','wide_table','range_slider','review_capacity','grid_edit','rich_edit'])
            check(path.join(__dirname, 'fixtures', name + '.test.tsx'), 0, /OK \(TypeScript/);
        fs.writeFileSync(edit, good.replace(/  return .+;/, '  return <RadioGroup items={["A"]} onChange={v=>v.toFixed(2)}/>;'));
        check(root, 1, /toFixed/);
        const designSample = '\uFEFFexport function Counter() {\r\n' +
            '  return <Row cls="w-full"><Col cls="flex-1"><Text cls="type-body text-fg bg-surface">文章</Text></Col>' +
            '<Button icon="download" tooltip="保存" /></Row>;\r\n}\r\n';
        fs.writeFileSync(edit, designSample);
        const review = (...flags) => run(['check', root, '--design', ...flags]);
        const flagged = review();
        assert.equal(flagged.status, 1, flagged.text);
        assert.match(flagged.text, /Counter\.tsx:2:\d+: error INLAY101/);
        assert.match(flagged.text, /INLAY106/);
        assert.equal(fs.readFileSync(edit, 'utf8'), designSample);
        assert.equal(run(['check', root, '--fix']).status, 2);
        const fixed = review('--fix');
        assert.equal(fixed.status, 0, fixed.text);
        assert.equal(fs.readFileSync(edit, 'utf8'), designSample.replace('flex-1', 'flex-1 min-w-0')
            .replace('<Button ', '<Button ariaLabel="保存" '));
        const stable = snapshot(root);
        assert.equal(review('--fix').status, 0);
        assert.deepEqual(snapshot(root), stable);
        fs.writeFileSync(edit, good.replace(/  return .+;/,
            '  return <Col revealKey={count}><Text cls="type-body type-title bg-[#fff] text-[#111] dark:text-[#eee]">A</Text>' +
            '<Text fontSize={9}>B</Text><Input /></Col>;'));
        const manual = review('--fix');
        assert.equal(manual.status, 1, manual.text);
        for (const code of [101, 102, 103, 104, 105]) assert.ok(manual.text.includes('INLAY' + code), manual.text);
        assert.match(manual.text, /dark text contrast/);
        assert.doesNotMatch(manual.text, /light text contrast/);
        fs.writeFileSync(edit, good.replace(/  return .+;/,
            '  return <Text bg="#ffffff" color="#888888" fontSize={28}>Display</Text>;'));
        const large = review();
        assert.equal(large.status, 0, large.text);
        // Layout wrappers and mapped rows do not create new visual surfaces.
        // A control, independent sibling, or popup is not a nested panel.
        const panels = good.replace(/  return .+;/,
            '  return <Col><Card><Row><Col material="raised"><Text>A</Text></Col></Row>' +
            '{[1].map(n => <Box key={n} cls="rounded-lg border border-subtle"><Text>B</Text></Box>)}' +
            '<Button cls="rounded-lg border">OK</Button><Col cls="border-b border-line"><Text>C</Text></Col>' +
            '<Box cls="rounded-lg bg-surface"><Text>Group</Text></Box><Card />' +
            '<Modal open={false}><Card><Text>D</Text></Card></Modal></Card><Card><Text>E</Text></Card></Col>;');
        fs.writeFileSync(edit, panels);
        const nested = review('--fix');
        assert.equal(nested.status, 0, nested.text);
        assert.match(nested.text, /warning INLAY107/);
        assert.equal(nested.text.match(/INLAY107/g)?.length, 4, nested.text);
        assert.equal(fs.readFileSync(edit, 'utf8'), panels);
        fs.writeFileSync(edit, good);
        fs.writeFileSync(edit, good.replace(/  return .+;/, '  return <Text fontSize={9}>Dense</Text>;'));
        const dense = review();
        assert.equal(dense.status, 0, dense.text);
        assert.match(dense.text, /warning INLAY103/);
        fs.writeFileSync(edit, good.replace(/  return .+;/, '  return <Button {...{icon:"trash" as const}}/>;'));
        const unnamed = review();
        assert.equal(unnamed.status, 1, unnamed.text);
        assert.match(unnamed.text, /error INLAY101/);
        fs.writeFileSync(edit, good.replace(/  return .+;/, '  return <Col><Checkbox/><Slider showValue={false}/></Col>;'));
        const missingLabels = review();
        assert.equal(missingLabels.status, 1, missingLabels.text);
        assert.equal(missingLabels.text.match(/error INLAY101/g)?.length, 2);
        const blocked = run(['test', root, '--design', '--json']);
        assert.equal(blocked.status, 1, blocked.text);
        assert.match(blocked.text, /design check failed/);
        assert.match(blocked.text, /error INLAY101/);
        fs.writeFileSync(edit, good.replace(/  return .+;/,
            '  return <Box bg="#ffffff"><Text color="#dddddd">Inherited</Text></Box>;'));
        const inherited = review();
        const inheritedSource = fs.readFileSync(edit, 'utf8');
        assert.equal(inherited.status, 1, inherited.text);
        assert.match(inherited.text, /INLAY105: .*1\.36:1/);
        assert.equal(review('--fix').status, 1);
        assert.equal(fs.readFileSync(edit, 'utf8'), inheritedSource);
        fs.writeFileSync(edit, good.replace(/  return .+;/,
            '  return <Text bg="#ffffff" color="#dddddd">Repair</Text>;'));
        const noDesign = run(['test', root, '--fix', '--json']);
        assert.equal(noDesign.status, 1, noDesign.text);
        assert.match(noDesign.text, /--fix requires --design/);
        assert.match(fs.readFileSync(edit, 'utf8'), /color="#dddddd"/);
        const repaired = review('--fix');
        assert.equal(repaired.status, 0, repaired.text);
        assert.match(fs.readFileSync(edit, 'utf8'), /color="#767676"/);
        assert.equal(review().status, 0);
        fs.writeFileSync(edit, good.replace(/  return .+;/,
            '  return <Box bg={String("#fff")}><Text color="#dddddd">Dynamic</Text></Box>;'));
        assert.match(review().text, /unchecked: .*1 text contrast/);
        // Branches include a transparent ghost, a component slot, a template and a mixed fill.
        const branch = [
          'function Slot(p:{children:JSX.Element}){return <Button variant="ghost">{p.children}</Button>}',
          'export function Counter(){const [on]=useState(false);const ink=on?"#000000":"#dddddd";',
          'return <Col bg="#ffffff"><Box cls={on?"bg-surface":""}><Slot><Text color={`${ink}`}>Mixed</Text></Slot></Box></Col>}'
        ].join('\n');
        fs.writeFileSync(edit,branch);
        const conditional=review();
        assert.equal(conditional.status,1,conditional.text);
        assert.match(conditional.text,/INLAY105: .*1\.36:1/);
        fs.writeFileSync(edit,branch.replace('on?"#000000":"#dddddd"','String("#121212")'));
        assert.match(review().text,/unchecked contrast/);
        fs.writeFileSync(edit,good.replace(/  return .+;/,'  return <Text bg="#FFFFFF88" color="#222222">Alpha</Text>;'));
        assert.match(review().text,/unchecked contrast/);
        for(const name of ['counter','palette','todo','settings','review','folio','workbench','sensor-monitor']){
            const official=run(['check',path.join(__dirname,'../examples',name),'--design']);
            assert.equal(official.status,0,official.text);
            assert.doesNotMatch(official.text,/unchecked contrast|unchecked:|INLAY105/);
        }
        fs.writeFileSync(edit, good);
        const folio = run(['check', path.join(__dirname, '../examples/folio'), '--design']);
        assert.equal(folio.status, 0, folio.text);
        fs.writeFileSync(edit, good.replace('variant="ghost"',
            'variant="secondary" size="sm" cls="type-title type-heading type-label type-body type-caption text-fg bg-accent border-strong text-on-accent md:hover:bg-hover focus:ring-accent/50 hidden lg:flex"'));
        check(root, 0, /OK \(TypeScript/);
        fs.writeFileSync(edit, good.replace('variant="ghost"', 'className="w-full md:bg-red-500"'));
        check(root, 1, /Counter\.tsx:5:36: error INLAY001:.*md:bg-red-500/);
        fs.writeFileSync(edit, good.replace('variant="ghost"', 'cls={count ? "px-3" : "hover:text-missing"}'));
        check(root, 1, /Counter\.tsx:5:\d+: error INLAY001:.*hover:text-missing/);
        fs.writeFileSync(edit, good.replace('"ghost"', '"ghostly"'));
        check(path.join(root, "src/app.tsx"), 1, /src[\\/]Counter\.tsx:5:18: error TS(?:2820|2322):.*ghostly/);
        fs.writeFileSync(edit, good.replace("labels.count", "labels.noSuchKey"));
        check(root, 1, /Counter\.tsx:5:\d+: error TS2339:.*noSuchKey/);
        fs.writeFileSync(edit, good.replace('from "./labels.json"', 'from "./absent.json"'));
        check(root, 1, /Counter\.tsx:1:\d+: error TS2307:.*absent\.json/);
        fs.writeFileSync(edit, good);
        assert.equal(run(["types", path.join(root, "src/app.tsx")]).status, 0);
        const dts = path.join(root, ".inlay/inlay-env.d.ts");
        assert.match(fs.readFileSync(dts, "utf8"), /'reload'/);
        assert.ok(!fs.existsSync(path.join(root, "src/.inlay")));
        fs.writeFileSync(dts, "not valid TypeScript: stale generated file.");
        check(root, 0, /OK \(TypeScript/);
        const generated = path.join(root, "new palette");
        assert.equal(run(["init", generated]).status, 0);
        check(generated, 0, /OK \(TypeScript/);
        const file = path.join(generated, "app.tsx");
        const driver = path.join(generated, "controls.test.ts");
        const query = 'import { test, expect } from "inlay:test"; test("field", async t => { const n = await t.find({ id: "name" }); if (n.found) expect(n.focused).toBeTruthy(); });';
        fs.writeFileSync(driver, query.replace("n.focused", "n.isFocused"));
        check(generated, 1, /controls\.test\.ts:.*error TS(?:2339|2551).*isFocused/);
        fs.writeFileSync(driver, query);
        check(generated, 0, /OK \(TypeScript/);
        const source = fs.readFileSync(file, "utf8");
        const i = source.indexOf('variant="ghost"');
        assert.ok(i >= 0);
        const lines = source.slice(0, i).split("\n");
        const location = "app.tsx:" + lines.length + ":" + (lines.at(-1).length + 1);
        fs.writeFileSync(file, source.replace('variant="ghost"', 'variant="ghostly"'));
        check(generated, 1, new RegExp(location.replace(".", "\\.") + ": error TS(?:2322|2820):.*ghostly"));
        fs.writeFileSync(file, source.replace('variant="ghost"', 'variant="primary"'));
        check(generated, 0, /OK \(TypeScript/);
        console.log("Valid → wrong Button variant → wrong/missing JSON → fixed; check left all app files untouched.");
    }
} finally {
    fs.rmSync(root, {recursive: true, force: true});
}
