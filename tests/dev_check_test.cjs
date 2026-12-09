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
    if (available.status === 2 && available.text.includes("cannot load TypeScript")) {
        console.log("TypeScript unavailable; set INLAY_TYPESCRIPT to run the semantic-check fixtures.");
        process.exitCode = 77;
    } else {
        check(root, 0, /OK \(TypeScript/);
        const good = fs.readFileSync(edit, "utf8");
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
