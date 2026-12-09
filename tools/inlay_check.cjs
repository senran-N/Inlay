// The CLI supplies its canonical project/entry, default tsconfig and live SDK declarations.
const fs = require("node:fs");
const path = require("node:path");
const [rootArg, entryArg, defaultJson] = process.argv.slice(1);
const defaults = JSON.parse(defaultJson);
const envTypes = fs.readFileSync(0, "utf8");
const root = path.resolve(rootArg);
const entry = path.resolve(entryArg);
const configPath = path.join(root, "tsconfig.json");
const envPath = path.join(root, ".inlay", "inlay-env.d.ts");
const fail = message => { console.error("inlay-dev check: " + message); process.exit(2); };

let ts;
try {
    const modulePath = process.env.INLAY_TYPESCRIPT;
    ts = require(modulePath ? path.resolve(modulePath) : require.resolve("typescript", {paths: [root]}));
} catch (error) {
    fail("cannot load TypeScript. Add TypeScript 5.1+ to this project, or set INLAY_TYPESCRIPT to an installed TypeScript package. " + error.message.split("\n")[0]);
}
const [major, minor] = String(ts.version).split(".").map(Number);
if (!(major > 5 || (major === 5 && minor >= 1))) fail("TypeScript 5.1 or newer required (found " + ts.version + ").");

const key = file => ts.sys.useCaseSensitiveFileNames ? path.resolve(file) : path.resolve(file).toLowerCase();
const envKey = key(envPath);
const sys = {
    ...ts.sys,
    directoryExists: dir => key(dir) === key(path.dirname(envPath)) || ts.sys.directoryExists(dir),
    fileExists: file => key(file) === envKey || ts.sys.fileExists(file),
    readFile: file => key(file) === envKey ? envTypes : ts.sys.readFile(file)
};
function report(diagnostics) {
    for (const d of diagnostics) {
        let location = "";
        if (d.file && d.start !== undefined) {
            const p = d.file.getLineAndCharacterOfPosition(d.start);
            location = path.relative(root, d.file.fileName) + ":" + (p.line + 1) + ":" + (p.character + 1) + ": ";
        }
        console.error(location + ts.DiagnosticCategory[d.category].toLowerCase() + " TS" + d.code + ": " + ts.flattenDiagnosticMessageText(d.messageText, "\n"));
    }
}
const configured = sys.fileExists(configPath) ? ts.readConfigFile(configPath, sys.readFile) : {config: defaults};
if (configured.error) { report([configured.error]); process.exit(1); }
const parsed = ts.parseJsonConfigFileContent(configured.config, sys, root, {noEmit: true}, configPath);
if (parsed.errors.length) { report(parsed.errors); process.exit(1); }
if (!parsed.fileNames.some(file => key(file) === key(entry)))
    fail("the selected entry is not included by the project's tsconfig: " + path.relative(root, entry));
// A custom config may extend a shared config. Apply host defaults only for options
// neither file supplied; never replace an inherited strictness or resolution policy.
const base = ts.convertCompilerOptionsFromJson(defaults.compilerOptions, root);
const options = {...base.options, ...parsed.options, noEmit: true};
// Keep original file name case in diagnostics on case-insensitive file systems.
const roots = new Map(parsed.fileNames.map(file => [key(file), file]));
roots.set(envKey, envPath);
const host = ts.createCompilerHost(options);
host.directoryExists = sys.directoryExists;
host.fileExists = sys.fileExists;
host.readFile = sys.readFile;
const program = ts.createProgram({rootNames: [...roots.values()], options, host, projectReferences: parsed.projectReferences});
const diagnostics = ts.getPreEmitDiagnostics(program);
report(diagnostics);
if (diagnostics.length) process.exit(1);
console.log("inlay-dev check: OK (TypeScript " + ts.version + ")");
