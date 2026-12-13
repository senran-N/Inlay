// Exercise the code readers actually copy. No separate fixture to drift from the docs.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const {spawnSync} = require("node:child_process");

const root = fs.mkdtempSync(path.join(os.tmpdir(), "inlay-authoring-"));
const cli = process.argv[2];
try {
    for (const file of ["skills/inlay/SKILL.md", "llms.txt"]) {
        const doc = fs.readFileSync(path.join(__dirname, "..", file), "utf8").replaceAll("\r\n", "\n");
        const app = path.join(root, path.basename(file));
        fs.mkdirSync(app);
        for (const [language, target] of [["tsx", "app.tsx"], ["js", "app.test.js"]]) {
            const source = doc.split("```" + language + "\n")[1]?.split("\n```")[0];
            assert.ok(source, `${file} is missing its ${language} example`);
            fs.writeFileSync(path.join(app, target), source + "\n");
        }
        for (const args of [["check", app], ["test", app, "--width", "390", "--height", "640", "--json"]]) {
            const r = spawnSync(cli, args, {encoding: "utf8", timeout: 30000});
            if (r.error) throw r.error;
            if (args[0] === "check" && r.status === 2 && r.stderr.includes("cannot load TypeScript")) {
                console.log("TypeScript unavailable; exercising the interactive example only.");
                continue;
            }
            assert.equal(r.status, 0, `${file}: ${r.stderr}${r.stdout}`);
            if (args[0] === "test") assert.ok(JSON.parse(r.stdout).passed > 0, file);
        }
    }
} finally {
    fs.rmSync(root, {recursive: true, force: true});
}
