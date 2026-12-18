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
let issues = 0, skippedSpreads = 0, skippedContrast = 0;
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
// Only repair explicit, opaque sRGB pairs. Preserve hue as far as possible
// by moving the ink the shortest distance towards black or white.
function readableInk(ink, paper) {
    const rgb = s => /^#[0-9a-f]{6}$/i.test(s) ? s.slice(1).match(/../g).map(v => parseInt(v,16)) : null;
    const fg = rgb(ink), bg = rgb(paper);
    if (!fg || !bg) return;
    const linear = v => v <= 10 ? v/3294.6 : ((v/255 + .055)/1.055)**2.4;
    const luma = c => .05 + .2126*linear(c[0]) + .7152*linear(c[1]) + .0722*linear(c[2]);
    const base = luma(bg);
    const ratio = c => Math.max(luma(c)/base, base/luma(c));
    if (ratio(fg) >= 3) return; // Size and weight can change the threshold above this.
    for (let amount=1; amount<=255; ++amount) for (const toward of [0,255]) {
        const next = fg.map(c => Math.round(c + (toward-c)*amount/255));
        if (ratio(next) >= 4.5) return '#' + next.map(c=>c.toString(16).padStart(2,'0')).join('');
    }
}
// Resolve finite branches and JSX slot call sites without executing application code.
const symbolOf = node => {
    const sym = node && checker.getSymbolAtLocation(node);
    return sym && sym.flags & ts.SymbolFlags.Alias ? checker.getAliasedSymbol(sym) : sym;
};
const uses = new Map(), refs = new Map();
function indexUse(node) {
    if (ts.isJsxOpeningElement(node) || ts.isJsxSelfClosingElement(node)) {
        const s = symbolOf(node.tagName);
        if (s && !builtIn(node.tagName)) {
            if (!uses.has(s)) uses.set(s, []);
            uses.get(s).push(node);
        }
    } else if (ts.isIdentifier(node)) {
        const s = symbolOf(node);
        if (s?.valueDeclaration && ts.isVariableDeclaration(s.valueDeclaration) && s.valueDeclaration.name !== node) {
            if (!refs.has(s)) refs.set(s, []);
            refs.get(s).push(node);
        }
    }
    ts.forEachChild(node,indexUse);
}
if (design && !fixing) for (const f of program.getSourceFiles())
    if (!f.isDeclarationFile && !program.isSourceFileFromExternalLibrary(f)) indexUse(f);
function alternatives(e, depth=0) {
    if (!e || depth>20) return;
    const alt = n => alternatives(n,depth+1);
    if (ts.isJsxExpression(e) || ts.isParenthesizedExpression(e) || ts.isAsExpression(e)) return alt(e.expression);
    if (ts.isStringLiteralLike(e) || ts.isNumericLiteral(e)) return [e.text];
    if (ts.isIdentifier(e)) {
        const d=symbolOf(e)?.valueDeclaration;
        if (d && ts.isVariableDeclaration(d) && d.parent.flags & ts.NodeFlags.Const) return alt(d.initializer);
    }
    if (ts.isConditionalExpression(e)) {
        const a=alt(e.whenTrue), b=alt(e.whenFalse);
        if (a && b && a.length+b.length<=64) return [...new Set([...a,...b])];
    }
    const combine=(a,b)=>a && b && a.length*b.length<=64 ? a.flatMap(x=>b.map(y=>x+y)) : undefined;
    if (ts.isBinaryExpression(e)) {
        if (e.operatorToken.kind===ts.SyntaxKind.PlusToken) return combine(alt(e.left),alt(e.right));
        if (e.operatorToken.kind===ts.SyntaxKind.AmpersandAmpersandToken) {
            const b=alt(e.right); if(b)return ['',...b];
        }
    }
    if (ts.isTemplateExpression(e)) {
        let out=[e.head.text];
        for (const part of e.templateSpans) out=combine(out,alt(part.expression)?.map(x=>x+part.literal.text));
        return out;
    }
}
function mergeContexts(nodes, visit) {
    if (!nodes?.length) return;
    const all = new Map();
    for (const n of nodes) {
        const colors=visit(n); if(!colors)return;
        for (const c of colors) all.set(JSON.stringify(c),c);
        if(all.size>64)return;
    }
    return [...all.values()];
}
function parentPaint(node, depth=0) {
    if(depth>24)return;
    const next=n=>parentPaint(n,depth+1);
    const element=ts.isJsxOpeningElement(node)?node.parent:node;
    for(let p=element.parent;p;p=p.parent){
        if(ts.isVariableDeclaration(p) && ts.isIdentifier(p.name))
            return mergeContexts(refs.get(symbolOf(p.name)),next);
        if(ts.isFunctionDeclaration(p))return mergeContexts(uses.get(symbolOf(p.name)),next);
        if(!ts.isJsxElement(p) && !ts.isJsxAttribute(p))continue;
        const attr=ts.isJsxAttribute(p), parent=attr?p.parent.parent:p.openingElement;
        if(!builtIn(parent.tagName)){
            const decl=symbolOf(parent.tagName)?.valueDeclaration;
            if(!decl || !ts.isFunctionDeclaration(decl) || !decl.body || !decl.parameters.length)return;
            const param=decl.parameters[0].name;
            if(!ts.isIdentifier(param))return;
            const slot=attr?p.name.getText():'children', sites=[];
            function find(n){
                if(ts.isPropertyAccessExpression(n) && n.name.text===slot && symbolOf(n.expression)===symbolOf(param) &&
                   (ts.isJsxExpression(n.parent) || ts.isBinaryExpression(n.parent) && n===n.parent.right && ts.isJsxExpression(n.parent.parent))) sites.push(n);
                ts.forEachChild(n,find);
            }
            find(decl.body);return mergeContexts(sites,next);
        }
        const tag=parent.tagName.getText();
        if(attr && !(tag==='VirtualList' && p.name.getText()==='renderItem'))return;
        const ghost=tag==='Button' && parent.attributes.properties.some(a=>ts.isJsxAttribute(a) && a.name.getText()==='variant' && alternatives(a.initializer)?.every(x=>x==='ghost'));
        if(!ghost && !['Row','Col','Box','Scroll','Modal','VirtualList'].includes(tag))return;
        let fills;
        for(const a of parent.attributes.properties){
            if(!ts.isJsxAttribute(a))return;
            const name=a.name.getText();
            if(['style','bindCls','bindStyle','bindBg','material','opacity','gradient','backgroundImage'].includes(name))return;
            if(!['cls','className','bg','background'].includes(name))continue;
            const opts=alternatives(a.initializer);if(!opts)return;
            const choices=[];
            for(const value of opts){
                if(name==='cls'||name==='className'){
                    const paints=value.split(/\s+/).filter(t=>/(?:^|:)(?:bg-|opacity-|material-)/.test(t));
                    if(paints.some(t=>!/^(?:dark:)?bg-/.test(t)))return;
                    if(paints.length)choices.push([paints.join(' '),'']);
                }else choices.push(['',value]);
            }
            if(choices.length){
                if(fills)return;
                if(choices.length!==opts.length){
                    const inherited=tag==='Modal'?[['bg-elevated','']]:next(parent);
                    if(!inherited)return;
                    choices.push(...inherited);
                }
                fills=choices;
            }
        }
        if(fills)return fills;
        if(tag==='Modal')return [['bg-elevated','']];
    }
}

function review(file, node) {
    const tag = node.tagName.getText(file);
    if (!builtIn(node.tagName)) return;
    const attrs = new Map();
    for (const a of node.attributes.properties) {
        if (!ts.isJsxSpreadAttribute(a)) { attrs.set(a.name.getText(file), a.initializer); continue; }
        // Resolve literal spreads only. Dynamic names need a runtime audit.
        if (!ts.isObjectLiteralExpression(a.expression)) { ++skippedSpreads; return; }
        for (const p of a.expression.properties) {
            if (!ts.isPropertyAssignment(p) || ts.isComputedPropertyName(p.name)) { ++skippedSpreads; return; }
            attrs.set(p.name.text, p.initializer);
        }
    }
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
        const advisory = id === 102 || id === 103 || id === 107;
        if (!advisory) ++issues;
        console.error(`${where(at.getStart(file))}: ${advisory ? 'warning' : 'error'} INLAY${id}: ${msg}`);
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
    const unnamedControl = ['Slider', 'Checkbox', 'Toggle', 'Switch'].includes(tag) &&
        !attrs.has('children') && children.length === 0;
    if (!named && (iconOnly || unnamedControl || tag === 'Input' || tag === 'Select' || tag === 'Combobox')) {
        const hint = read('tooltip');
        if (fixing && iconOnly && hint?.trim() && ts.isJsxAttribute(attrs.get('tooltip').parent) && !attrs.has('ariaLabel') && !attrs.has('aria-label')) {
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
        if (fixing && !attrs.has('cls') && !attrs.has('className') &&
            node.attributes.properties.every(a => ts.isJsxAttribute(a) && ['id','color','bg','background','fontSize'].includes(a.name.getText(file))) &&
            attrs.has('color') && !(attrs.has('bg') && attrs.has('background'))) {
            const color = attrs.get('color');
            const next = readableInk(read('color'), read('bg') || read('background'));
            if (next && color && ts.isStringLiteral(color) && /^.[#][a-f0-9]{6}.$/i.test(color.getText(file)))
                proposals.push({file, offset: color.getStart(file)+1, remove: 7, text: next});
        }
        if(fixing)return;
        const pos=where(node.tagName.getStart(file));
        function skip(){++skippedContrast;console.error(pos+': unchecked contrast: resolve dynamic paint or add a pixel assertion');}
        if (['style','bindCls','bindStyle','bindBg','bindColor','opacity','bindOpacity','gradient'].some(k=>attrs.has(k)))return skip();
        const values=(k,alt)=>attrs.has(k)?alternatives(attrs.get(k)):alt&&attrs.has(alt)?alternatives(attrs.get(alt)):[''];
        const classes=values('cls','className'), inks=values('color'), fills=values('bg','background'), sizes=values('fontSize');
        if(!classes||!inks||!fills||!sizes||classes.length*inks.length*fills.length*sizes.length>64)return skip();
        const results=new Set();let missing=false;
        for(const cls of classes) for(const ink of inks) for(const bg of fills) for(const size of sizes){
            const tokens=cls.split(/\s+/);
            if(size && Number(size)>0)tokens.push('text-['+size+'px]');
            const paint=tokens.filter(t=>/^(?:dark:)?(?:bg|text|type)-/.test(t)).join(' ');
            const own=bg||/(?:^|[ :])bg-/.test(paint);
            if(!own&&!ink&&!/(?:^|[ :])text-/.test(paint))continue;
            const surfaces=own?[['',bg]]:parentPaint(node);
            if(!surfaces){missing=true;continue;}
            for(const [parent,color] of surfaces){
                const fields=[(parent+' '+paint).trim(),ink,color];
                if(fields.some(s=>/[\x00-\x1f]/.test(s)))missing=true;
                else results.add(fields.join('\x1f'));
            }
        }
        if(missing)skip();
        for(const fields of results)records.push(pos,'\x01'+fields);

    }
    if ((attrs.has('revealKey') || attrs.has('animateLayout')) && !attrs.has('id') && !attrs.has('key'))
        report(104, 'give a moving slot a stable id or key independent of its revision');
    if ((tag === 'Row' || tag === 'Col' || tag === 'Box') && tokens.includes('flex-1') &&
        children.some(c => ts.isJsxElement(c) && c.openingElement.tagName.getText(file) === 'Text') &&
        !tokens.some(t => t.startsWith('min-w-')) && !attrs.has('minWidth') &&
        ts.isJsxOpeningElement(node) && ts.isJsxElement(node.parent.parent) &&
        node.parent.parent.openingElement.tagName.getText(file) === 'Row') {
        const attr = attrs.get('cls') || attrs.get('className');
        if (fixing && attr && ts.isStringLiteral(attr) && ts.isJsxAttribute(attr.parent)) proposals.push({file, offset: attr.end - 1, text: ' min-w-0'});
        else report(106, 'text in a flexible row can push actions outside the viewport; set min-w-0 and test narrow widths');
    }
}
function applyFixes() {
    const groups = new Map();
    for (const {file, offset, text, remove = 0} of proposals) {
        const dest = fs.realpathSync(file.fileName);
        const rel = path.relative(fs.realpathSync(root), dest);
        if (rel.startsWith('..' + path.sep) || path.isAbsolute(rel) || /(^|[\\/])(?:node_modules|\.inlay|\.git)[\\/]/i.test(rel)) continue;
        if (!groups.has(dest)) groups.set(dest, {file, edits: []});
        groups.get(dest).edits.push({offset, text, remove});
    }
    for (const [dest, {file, edits}] of groups) {
        const original = fs.readFileSync(dest, 'utf8');
        const bom = original.startsWith('\uFEFF') ? '\uFEFF' : '';
        let source = original.slice(bom.length);
        if (file.text !== source || fs.statSync(dest).nlink !== 1) fail('file changed or linked: ' + dest);
        for (const {offset, text, remove} of edits.sort((a,b) => b.offset - a.offset))
            source = source.slice(0, offset) + text + source.slice(offset + remove);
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
if (!fixing && (skippedSpreads || skippedContrast)) {
    console.error('inlay-dev check: unchecked: ' + skippedSpreads + ' dynamic spread(s), ' +
        skippedContrast + ' text contrast case(s) with dynamic styles or inherited backgrounds; inspect rendered views');
}
if (issues) records.push("", "\x02");
process.stdout.write(records.join("\0") + "\0");
