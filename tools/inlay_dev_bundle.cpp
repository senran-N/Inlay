#include <inlay/inlay_c.h>
#include "../src/inlay_bundle_format.h"
#include "../src/inlay_internal.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>

bool inlay_ui_apply_dev_bundle(InlaySurface*, EtchStr code, EtchStr map, bool test);
void inlay_ui_record_reload_error(InlaySurface*, const char* message);

namespace {
// stdout is exclusively length-prefixed build output. Package diagnostics inherit stderr.
constexpr char worker[] = R"JS(
import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
const [rootArg,entryArg,mode]=process.argv.slice(1);
const root=path.resolve(rootArg), input=path.resolve(entryArg);
const test=mode==='test', watchMode=mode==='watch';
process.chdir(root);
let writing=false, latest;
function publish(packet){
  if(writing){latest=packet;return;}
  writing=true;
  process.stdout.write(packet,()=>{
    writing=false;
    if(latest){const next=latest;latest=undefined;publish(next);}
  });
}
function send(code,map,error=''){
  const a=Buffer.from(error||code), b=Buffer.from(map);
  const header=Buffer.alloc(12);
  header.writeUInt32LE(error?1:0); header.writeUInt32LE(a.length,4); header.writeUInt32LE(b.length,8);
  publish(Buffer.concat([header,a,b]));
}
function report(e){send('','',String(e?.message??e));}
try{
 const req=createRequire(path.join(root,'package.json'));
 const {rolldown,watch}=await import(pathToFileURL(req.resolve('rolldown')).href);
 const output={file:path.join(root,'.inlay','app.js'),format:'es',codeSplitting:false,
   banner:'export {};',sourcemap:true,sourcemapExcludeSources:true,
   minify:{compress:false,mangle:true,codegen:false}};
 const plugin={
   name:'inlay-native',
   generateBundle(_,files){
     const chunks=Object.values(files).filter(f=>f.type==='chunk');
     if(chunks.length!==1) this.error('Inlay requires a single JavaScript chunk');
     const chunk=chunks[0], map=JSON.parse(chunk.map.toString());
     map.file=test?'inlay:test-entry':'inlay:app';
     map.sources=map.sources.map(s=>path.relative(root,path.resolve(path.dirname(output.file),s)).split(path.sep).join('/'));
     send(chunk.code,JSON.stringify(map));
     for(const name of Object.keys(files))delete files[name];
   }
 };
 const config={input,cwd:root,platform:'neutral',external:id=>id.startsWith('inlay:'),
   transform:{jsx:{runtime:'classic',pragma:'h',pragmaFrag:'__frag'}},
   experimental:{incrementalBuild:true},plugins:[plugin],
   onLog(level,msg,forward){if(msg.code==='UNRESOLVED_IMPORT') throw Error(msg.message); forward(level,msg);}};
 if(watchMode){
   process.stdin.on('end',()=>process.exit(0));
   process.stdin.resume();
   function start(){
     const w=watch({...config,output,watch:{buildDelay:0}});
     w.on('event',e=>{if(e.code==='ERROR')report(e.error);});
     return w;
   }
   let w=start(), timer, restarting=Promise.resolve();
   function restart(){
     clearTimeout(timer);
     timer=setTimeout(()=>{
       restarting=restarting.then(async()=>{await w.close();w=start();}).catch(report);
     },20);
   }
   process.stdin.on('data',restart);
   const manifests=new Set(['package.json','inlay.json','tsconfig.json','package-lock.json','pnpm-lock.yaml','yarn.lock','bun.lock','bun.lockb']);
   fs.watch(root,(_,name)=>{
     if(!manifests.has(name))return;
     restart();
   });
 }else{
   const b=await rolldown(config);
   try{await b.generate(output);}finally{await b.close();}
 }
}catch(e){report(e);process.exitCode=1;}
)JS";
constexpr uint32_t max_asset = inlay_bundle::max_source_bytes;
constexpr size_t max_packet = size_t(max_asset) * 2u + 12u;
} // namespace

struct DevBundler {
    SDL_Process* process;
    uint8_t* buffer;
    size_t used, cap;
    bool test, stopped;
};

int dev_bundler_manifest(const char* config, bool package, const char* release_permissions) {
    size_t len = 0;
    auto* raw = static_cast<char*>(SDL_LoadFile(config, &len));
    if (!raw || len > max_asset) {
        SDL_free(raw);
        SDL_SetError("Cannot read %s", config);
        return -1;
    }
    InlayJsonScanner sc{raw, static_cast<uint32_t>(len)};
    char ch = 0;
    int mode = package ? 1 : 0;
    EtchStr net{};
    bool ok = sc.consume('{');
    if (ok && sc.peek(&ch) && ch != '}') {
        for (;;) {
            char key[16] = {};
            bool truncated = false;
            ok = sc.parse_string_buf(key, sizeof key, nullptr, &truncated) && sc.consume(':');
            if (!ok) break;
            if (!truncated && !std::strcmp(key, "bundler")) {
                char option[16] = {};
                ok = sc.parse_string_buf(option, sizeof option, nullptr, &truncated) && !truncated;
                if (ok && !std::strcmp(option, "rolldown"))
                    mode = 1;
                else if (ok && !std::strcmp(option, "builtin"))
                    mode = 0;
                else
                    ok = false;
            } else if (release_permissions && !truncated && !std::strcmp(key, "permissions")) {
                net = {};
                ok = sc.consume('{');
                while (ok && sc.peek(&ch) && ch != '}') {
                    ok = sc.parse_string_buf(key, sizeof key, nullptr, &truncated) && sc.consume(':') && sc.peek(&ch);
                    if (!ok) break;
                    if (!truncated && !std::strcmp(key, "net")) {
                        const uint32_t start = sc.pos;
                        ok = sc.consume('[') && sc.peek(&ch);
                        const bool any = ok && ch != ']';
                        if (any) {
                            do {
                                ok = sc.parse_string_buf(nullptr, 0, nullptr, nullptr);
                            } while (ok && sc.consume(','));
                        }
                        ok = ok && sc.consume(']');
                        net = any && ok ? EtchStr{raw + start, sc.pos - start, false} : EtchStr{};
                    } else ok = sc.skip_value_bounded(0, 64);
                    if (!ok || !sc.consume(',')) break;
                    ok = sc.peek(&ch) && ch != '}';
                }
                ok = ok && sc.consume('}');
            } else
                ok = sc.skip_value_bounded(0, 64);
            if (!ok || !sc.consume(',')) break;
        }
    }
    ok = ok && sc.consume('}');
    sc.skip_ws();
    ok = ok && sc.pos == sc.len;
    if (!ok) {
        SDL_free(raw);
        SDL_SetError("Invalid %s or unsupported bundler (expected rolldown or builtin)", config);
        return -1;
    }
    if (net.length) {
#if defined(INLAY_ENABLE_NET)
        char* policy = nullptr;
        const int size = SDL_asprintf(&policy, "{\"permissions\":{\"net\":%.*s}}", int(net.length), net.chars);
        ok = size >= 0 && SDL_SaveFile(release_permissions, policy, size_t(size));
        SDL_free(policy);
#else
        ok = SDL_SetError("The project declares network permissions; package it with an INLAY_ENABLE_NET SDK");
#endif
    }
    SDL_free(raw);
    if (!ok) return -1;
    return mode;
}

DevBundler* dev_bundler_open(const char* root, const char* entry, bool test, bool watch) {
    const char* command[] = {"node", "--input-type=module",
                             "-e",   worker,
                             "--",   root,
                             entry,  test ? "test" : watch ? "watch" : "once",
                             nullptr};
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, command);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!process) return nullptr;
    auto* b = static_cast<DevBundler*>(SDL_calloc(1, sizeof(DevBundler)));
    if (!b) {
        SDL_KillProcess(process, true);
        SDL_DestroyProcess(process);
        return nullptr;
    }
    b->process = process;
    b->test = test;
    return b;
}

void dev_bundler_close(DevBundler* b) {
    if (!b) return;
    if (!SDL_WaitProcess(b->process, false, nullptr)) SDL_KillProcess(b->process, true);
    SDL_WaitProcess(b->process, true, nullptr);
    SDL_DestroyProcess(b->process);
    SDL_free(b->buffer);
    SDL_free(b);
}

bool dev_bundler_force(DevBundler* b) { return !b->stopped && SDL_WriteU8(SDL_GetProcessInput(b->process), 1); }

// Returns 1 for an applied generation, -1 for a failed generation and 0 when idle.
int dev_bundler_output(DevBundler* b, bool wait, EtchStr& source, EtchStr& map) {
    if (b->stopped) return 0;
    SDL_IOStream* stream = SDL_GetProcessOutput(b->process);
    const uint64_t deadline = SDL_GetTicks() + 60000;
    for (;;) {
        size_t needed = 12;
        uint32_t kind = 0, bytes = 0, map_bytes = 0;
        if (b->used >= 12) {
            uint32_t words[3];
            SDL_memcpy(words, b->buffer, 12);
            kind = SDL_Swap32LE(words[0]);
            bytes = SDL_Swap32LE(words[1]);
            map_bytes = SDL_Swap32LE(words[2]);
            if (kind > 1 || !bytes || bytes > max_asset || map_bytes > max_asset || (kind == 1 && map_bytes)) {
                SDL_SetError("Rolldown returned an invalid or oversized build");
                break;
            }
            needed += bytes + map_bytes;
            if (b->used == needed) {
                b->used = 0;
                b->buffer[needed] = 0;
                if (kind == 1) {
                    SDL_SetError("%s", reinterpret_cast<char*>(b->buffer) + 12);
                    return -1;
                }
                const char* code = reinterpret_cast<const char*>(b->buffer) + 12;
                source = {code, bytes, false};
                map = {code + bytes, map_bytes, false};
                return 1;
            }
        }
        if (needed + 1 > b->cap) {
            size_t cap = SDL_max(needed + 1, SDL_min(max_packet + 1, b->cap * 2));
            auto* next = static_cast<uint8_t*>(SDL_realloc(b->buffer, cap));
            if (!next) break;
            b->buffer = next;
            b->cap = cap;
        }
        const size_t n = SDL_ReadIO(stream, b->buffer + b->used, needed - b->used);
        b->used += n;
        if (n) continue;
        if (SDL_GetIOStatus(stream) != SDL_IO_STATUS_NOT_READY) {
            SDL_SetError("Rolldown worker exited before producing a build");
            break;
        }
        if (!wait) return 0;
        if (SDL_GetTicks() >= deadline) {
            SDL_SetError("Timed out waiting for Rolldown");
            break;
        }
        SDL_Delay(1);
    }
    b->stopped = true;
    return -1;
}

int dev_bundler_poll(DevBundler* b, InlaySurface* surface, bool wait) {
    EtchStr code = {}, map = {};
    const int state = dev_bundler_output(b, wait, code, map);
    if (state < 0) inlay_ui_record_reload_error(surface, SDL_GetError());
    if (state <= 0) return state;
    if (inlay_ui_apply_dev_bundle(surface, code, map, b->test)) return 1;
    if (!inlay_surface_error(surface).length) SDL_SetError("Unable to install Rolldown output");
    return -1;
}
