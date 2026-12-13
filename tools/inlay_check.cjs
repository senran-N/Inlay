// The CLI supplies its canonical project/entry, default tsconfig and live SDK declarations.
const fs = require("node:fs");
const path = require("node:path");
const [rootArg, entryArg, defaultJson, mode] = process.argv.slice(1);
const defaults = JSON.parse(defaultJson);
const [envTypes, testTypes] = fs.readFileSync(0, "utf8").split("\0");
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
const declarations = new Map([[envKey, envTypes], [key(path.join(root, ".inlay", "inlay-test.d.ts")), testTypes]]);
const sys = {
    ...ts.sys,
    directoryExists: dir => key(dir) === key(path.dirname(envPath)) || ts.sys.directoryExists(dir),
    fileExists: file => declarations.has(key(file)) || ts.sys.fileExists(file),
    readFile: file => declarations.get(key(file)) ?? ts.sys.readFile(file)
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
// The TypeScript host owns source locations; the native renderer owns utility
// syntax. Send literal tokens only, never execute the application or guess the
// result of a computed string. The parent consumes UTF-8 NUL-delimited pairs.
const checker = program.getTypeChecker();
const records = [ts.version];
function literal(file, expr) {
    if (ts.isParenthesizedExpression(expr)) return literal(file, expr.expression);
    if (ts.isConditionalExpression(expr)) {
        literal(file, expr.whenTrue);
        literal(file, expr.whenFalse);
    } else if (ts.isStringLiteralLike(expr)) {
        const start = expr.getStart(file) + 1;
        for (const m of expr.text.matchAll(/\S+/g)) {
            const pos = file.getLineAndCharacterOfPosition(start + m.index);
            const where = path.relative(root, file.fileName) + ":" + (pos.line + 1) + ":" + (pos.character + 1);
            records.push(where, m[0].replace(/[\x00-\x1f\x7f]/g, "\uFFFD"));
        }
    }
}
// Only built-in tags participate. No code evaluation, guesses about custom
// wrappers or file writes through imported packages, symlinks or path aliases.
const design = mode === 'design' || mode === 'fix';
const fixing = mode === 'fix';
const proposals = [];
let issues = 0;
// Track the visual boundary through unpainted layout, fragments and mapped
// rows. A popup starts a new surface; custom components own their composition.
const layoutTags = new Set(['Row', 'Col', 'Box', 'Form', 'Scroll', 'Card']);
const framed = new WeakSet();
function enclosingPanel(node) {
    const element = ts.isJsxOpeningElement(node) ? node.parent : node;
    for (let p = element.parent; p; p = p.parent) {
        if (ts.isJsxAttribute(p)) break;
        if (!ts.isJsxElement(p)) continue;
        const parent = p.openingElement;
        if (framed.has(parent)) return parent;
        if (!layoutTags.has(parent.tagName.getText()) || !builtIn(parent.tagName)) break;
    }
}
function builtIn(tag) {
    return checker.getSymbolAtLocation(tag)?.declarations?.some(d => key(d.getSourceFile().fileName) === envKey);
}
function review(file, node) {
    const tag = node.tagName.getText(file);
    if (!builtIn(node.tagName)) return;
    if (node.attributes.properties.some(ts.isJsxSpreadAttribute)) return;
    const attrs = new Map(node.attributes.properties.map(a => [a.name.getText(file), a.initializer]));
    const read = k => {
        let v = attrs.get(k);
        if (v && ts.isJsxExpression(v)) v = v.expression;
        return v && (ts.isStringLiteralLike(v) || ts.isNumericLiteral(v)) ? v.text : undefined;
    };
    const where = pos => {
        const p = file.getLineAndCharacterOfPosition(pos);
        return `${path.relative(root, file.fileName)}:${p.line + 1}:${p.character + 1}`;
    };
    const report = (id, msg, at = node.tagName) => {
        if (fixing) return;
        ++issues;
        console.error(`${where(at.getStart(file))}: error INLAY${id}: ${msg}`);
    };
    const insert = text => proposals.push({file, offset: node.tagName.end, text});
    const children = ts.isJsxOpeningElement(node) ? node.parent.children.filter(c => {
        if (ts.isJsxText(c)) return c.text.trim().length !== 0;
        if (!ts.isJsxExpression(c)) return true;
        return c.expression && (!ts.isStringLiteralLike(c.expression) || c.expression.text.trim().length !== 0);
    }) : [];
    const named = ['ariaLabel', 'aria-label', 'label', 'text'].some(k => attrs.has(k) && read(k)?.trim() !== '');
    const iconOnly = tag === 'Button' && !attrs.has('children') &&
        children.every(c => ts.isJsxSelfClosingElement(c) && c.tagName.getText(file) === 'Icon');
    if (!named && (iconOnly || tag === 'Input' || tag === 'Select' || tag === 'Combobox')) {
        const hint = read('tooltip');
        if (fixing && iconOnly && hint?.trim() && !attrs.has('ariaLabel') && !attrs.has('aria-label')) {
            insert(' ariaLabel=' + attrs.get('tooltip').getText(file));
        } else report(101, `give ${tag} an ariaLabel describing its action or field`);
    }
    const cls = read('cls') ?? read('className') ?? '';
    const tokens = cls.split(/\s+/).filter(Boolean);
    if (layoutTags.has(tag)) {
        const material = read('material');
        const radius = read('radius') ?? read('cornerRadius');
        const rounded = radius !== undefined ? Number(radius) > 0 :
            tokens.some(t => /^rounded(?:-(?:sm|md|lg|xl|2xl|3xl|\[[\d.]+px\]))?$/.test(t));
        const border = attrs.has('borderWidth') ? Number(read('borderWidth')) > 0 :
            tokens.some(t => /^border(?:-[1-9]\d*)?$/.test(t));
        const raised = tokens.some(t => /^shadow(?:-(?:sm|md|lg|xl))?$/.test(t));
        const filledGroup = children.length > 0 && tokens.some(t => /^bg-(?:surface|elevated|canvas|popup)$/.test(t));
        if (tag === 'Card' || material === 'raised' || material === 'panel' || (rounded && (border || raised || filledGroup))) {
            framed.add(node);
            const outer = enclosingPanel(node);
            if (outer) report(107, `nested panel inside ${where(outer.getStart(file))}; group the inner section with spacing, a heading or a single divider`);
        }
    }
    if (tag === 'Text') {
        const roles = tokens.filter(t => t.startsWith('type-'));
        if (new Set(roles).size > 1) report(102, 'choose one base type role; use a breakpoint for a responsive override');
        for (const token of tokens) {
            if (token === 'text-2xs') report(103, 'small text: prefer type-caption or a larger role');
            const size = token.match(/(?:^|:)text-\[([\d.]+)px\]$/);
            if (size && Number(size[1]) < 11) report(103, 'small text: prefer type-caption or a larger role');
        }
        if (Number(read('fontSize')) < 11) report(103, 'small text: prefer type-caption or a larger role');
        if (['color', 'bg', 'background', 'fontSize', 'cls', 'className'].some(k => attrs.has(k) && read(k) === undefined) ||
            ['style', 'bindCls', 'bindStyle', 'bindBg', 'bindColor'].some(k => attrs.has(k))) return;
        // Route explicit font sizes through the same literal utility parser too.
        const size = Number(read('fontSize'));
        if (Number.isFinite(size) && size > 0) tokens.push('text-[' + size + 'px]');
        const fields = [tokens.filter(t => /^(?:dark:)?(?:bg|text|type)-/.test(t)).join(' '),
                        read('color') || '', read('bg') || read('background') || ''];
        if (!fixing && !fields.some(s => /[\x00-\x1f]/.test(s)) && (fields[2] || fields[0].includes('bg-')))
            records.push(where(node.tagName.getStart(file)), '\x01' + fields.join('\x1f'));
    }
    if ((attrs.has('revealKey') || attrs.has('animateLayout')) && !attrs.has('id') && !attrs.has('key'))
        report(104, 'give a moving slot a stable id or key independent of its revision');
    if ((tag === 'Row' || tag === 'Col' || tag === 'Box') && tokens.includes('flex-1') &&
        children.some(c => ts.isJsxElement(c) && c.openingElement.tagName.getText(file) === 'Text') &&
        !tokens.some(t => t.startsWith('min-w-')) && !attrs.has('minWidth') &&
        ts.isJsxOpeningElement(node) && ts.isJsxElement(node.parent.parent) &&
        node.parent.parent.openingElement.tagName.getText(file) === 'Row') {
        const attr = attrs.get('cls') || attrs.get('className');
        if (fixing && attr && ts.isStringLiteral(attr)) proposals.push({file, offset: attr.end - 1, text: ' min-w-0'});
        else report(106, 'text in a flexible row can push actions outside the viewport; set min-w-0 and test narrow widths');
    }
}
function applyFixes() {
    const groups = new Map();
    for (const {file, offset, text} of proposals) {
        const dest = fs.realpathSync(file.fileName);
        const rel = path.relative(fs.realpathSync(root), dest);
        if (rel.startsWith('..' + path.sep) || path.isAbsolute(rel) || /(^|[\\/])(?:node_modules|\.inlay|\.git)[\\/]/i.test(rel)) continue;
        if (!groups.has(dest)) groups.set(dest, {file, edits: []});
        groups.get(dest).edits.push({offset, text});
    }
    for (const [dest, {file, edits}] of groups) {
        const original = fs.readFileSync(dest, 'utf8');
        const bom = original.startsWith('\uFEFF') ? '\uFEFF' : '';
        let source = original.slice(bom.length);
        if (file.text !== source || fs.statSync(dest).nlink !== 1) fail('file changed or linked: ' + dest);
        for (const {offset, text} of edits.sort((a,b) => b.offset - a.offset))
            source = source.slice(0, offset) + text + source.slice(offset);
        fs.writeFileSync(dest, bom + source);
        console.error(`fixed ${edits.length} issue(s) in ${path.relative(root, dest)}`);
    }
}
for (const file of program.getSourceFiles()) {
    if (file.isDeclarationFile || program.isSourceFileFromExternalLibrary(file)) continue;
    function visit(node) {
        if (design && (ts.isJsxOpeningElement(node) || ts.isJsxSelfClosingElement(node))) review(file, node);
        if (ts.isJsxAttribute(node) && node.initializer &&
            ["cls", "className", "bindCls"].includes(node.name.getText(file))) {
            // Capitalized built-ins are declared as literal wire tags. Local
            // components may have their own class language; don't lint those.
            const tag = node.parent.parent.tagName;
            if (builtIn(tag)) {
                const init = node.initializer;
                const value = ts.isJsxExpression(init) ? init.expression : init;
                if (value) literal(file, value);
            }
        }
        ts.forEachChild(node, visit);
    }
    visit(file);
}
if (fixing) {
    applyFixes();
    records.length = 1;
}
if (issues) records.push("", "\x02");
process.stdout.write(records.join("\0") + "\0");
