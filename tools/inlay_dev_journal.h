// Development-only flight recorder. Write the input before entering app code.
// Records contain no pointers, clipboard bytes, file paths or application state.
// A missing commit/terminator means a partial recording; never report it as a pass.
struct DevJournal {
    SDL_IOStream* file = nullptr;
    uint64_t bytes = 0;
    bool text = false, failed = false;
    uint32_t frames = 0;
    bool recording_frame = false;
    const char* expected = nullptr;
};
constexpr size_t kJournalLimit = 32u * 1024u * 1024u;
static uint64_t journal_source(const DevHost& host) noexcept {
    uint64_t sum = host.watcher.entry_hash;
    for (uint32_t i = 0; i < host.watcher.module_count; ++i) {
        const auto& m = host.watcher.modules[i];
        sum ^= fnv1a_64(m.rel_path, std::strlen(m.rel_path)) * (m.content_hash | 1u);
    }
    return sum;
}
// Diagnostics include absolute or relative source locations. Hash the message,
// filename and coordinates so a copied project can reproduce the same error.
static uint64_t journal_fault(EtchStr error) noexcept {
    uint64_t hash=14695981039346656037ULL;
    for(uint32_t i=0;i<error.length;++i){
        const char ch=error.chars[i];
        hash=(hash ^ static_cast<unsigned char>(ch))*1099511628211ULL;
        if(ch!='(')continue;
        uint32_t base=i, end=i+1;
        for(;end<error.length && error.chars[end]!=')' && error.chars[end]!='\n';++end)
            if(error.chars[end]=='/' || error.chars[end]=='\\')base=end;
        if(end<error.length && error.chars[end]==')' && base>i && base+1<end &&
           std::memchr(error.chars+base+1,':',end-base-1))i=base;
    }
    return hash;
}
static uint64_t journal_shape(const DevHost& host) noexcept {
    uint64_t hash = 14695981039346656037ULL;
    for (const auto& n : etch::frame_a11y_nodes(host.ctx, host.window)) {
        // OS accessibility adds a window and layout-only group nodes.
        if(n.role==etch::A11yRole::Window || (n.role==etch::A11yRole::Group && !n.label.length && !n.actions_mask))continue;
        hash = (hash ^ n.id) * 1099511628211ULL;
        hash = (hash ^ uint32_t(n.role)) * 1099511628211ULL;
        hash = (hash ^ (n.state_flags & (etch::A11yState_Checked | etch::A11yState_Selected |
            etch::A11yState_Disabled | etch::A11yState_Expanded))) * 1099511628211ULL;
    }
    return hash;
}
static bool journal_write(DevJournal& j, const char* line, size_t size) noexcept {
    if (!j.file || j.failed) return false;
    if (size > kJournalLimit-j.bytes || SDL_WriteIO(j.file,line,size)!=size) {
        std::fprintf(stderr,"inlay-dev: recording stopped (size limit or write error); incomplete file\n");
        j.failed=true;return false;
    }
    j.bytes+=size;return true;
}
static void journal_cause(uint32_t cause,uint32_t source,uint32_t handler,void* data) {
    auto& j=*static_cast<DevJournal*>(data);
    if(!j.recording_frame || !(cause & (etch::RedrawCallback|etch::RedrawState|etch::RedrawSignal|
                                        etch::RedrawRefill|etch::RedrawLayout)))return;
    char line[96];SDL_snprintf(line,sizeof(line),"A %u %u %u\n",cause,source,handler);
    const auto length=std::strlen(line);
    if(j.expected){
        if(std::strncmp(j.expected,line,length))j.failed=true;
        else j.expected+=length;
    }else journal_write(j,line,length);
}
static void journal_flush(DevJournal& j) noexcept {
    if (j.file && !SDL_FlushIO(j.file)) j.failed=true;
}
static void journal_event(DevJournal& j,DevHost& host,const SDL_Event& ev) noexcept {
    if(!j.file||j.failed)return;
    char line[256]{};
    const float scale=SDL_GetWindowPixelDensity(host.window)/std::fmax(.01f,etch::dpi_scale(host.ctx));
    bool secret=false;
    if(j.text && (ev.type==SDL_EVENT_KEY_DOWN || ev.type==SDL_EVENT_KEY_UP ||
                  ev.type==SDL_EVENT_TEXT_INPUT || ev.type==SDL_EVENT_TEXT_EDITING)) {
        // A press can change focus before the next layout. Fail closed if any
        // password field is present or no semantic snapshot is available.
        const auto nodes=etch::frame_a11y_nodes(host.ctx,host.window);
        secret=nodes.empty();
        for(const auto& n:nodes)if(n.state_flags & etch::A11yState_Password){secret=true;break;}
    }
    switch(ev.type){
    case SDL_EVENT_MOUSE_MOTION:
        SDL_snprintf(line,sizeof(line),"M %.9g %.9g\n",ev.motion.x*scale,ev.motion.y*scale);break;
    case SDL_EVENT_MOUSE_BUTTON_UP:case SDL_EVENT_MOUSE_BUTTON_DOWN:
        SDL_snprintf(line,sizeof(line),"B %u %u %u %.9g %.9g\n",unsigned(ev.button.down),unsigned(ev.button.button),unsigned(ev.button.clicks),ev.button.x*scale,ev.button.y*scale);break;
    case SDL_EVENT_MOUSE_WHEEL:
        SDL_snprintf(line,sizeof(line),"W %.9g %.9g %.9g %.9g %u\n",ev.wheel.x,ev.wheel.y,ev.wheel.mouse_x*scale,ev.wheel.mouse_y*scale,unsigned(ev.wheel.direction));break;
    case SDL_EVENT_KEY_UP:case SDL_EVENT_KEY_DOWN:
        if(secret || (!j.text && ((ev.key.key>=32 && ev.key.key<SDLK_SCANCODE_MASK) ||
            (ev.key.scancode>=SDL_SCANCODE_KP_DIVIDE && ev.key.scancode<=SDL_SCANCODE_KP_PERIOD)) &&
            !(ev.key.mod & (SDL_KMOD_CTRL|SDL_KMOD_GUI)))) {
            journal_write(j,"X redacted-key\n",15);return;
        }
        if ((ev.key.mod & (SDL_KMOD_CTRL|SDL_KMOD_GUI)) && (ev.key.key==SDLK_V || ev.key.key==SDLK_X || ev.key.key==SDLK_C)) {
            journal_write(j,"X clipboard\n",12);return;
        }
        SDL_snprintf(line,sizeof(line),"K %u %u %u %u %u\n",unsigned(ev.key.down),unsigned(ev.key.key),unsigned(ev.key.scancode),unsigned(ev.key.mod),unsigned(ev.key.repeat));break;
    case SDL_EVENT_TEXT_INPUT:case SDL_EVENT_TEXT_EDITING: {
        if(!j.text||secret){journal_write(j,"X redacted-text\n",16);return;}
        const bool pre=ev.type==SDL_EVENT_TEXT_EDITING;
        const char* str=pre?ev.edit.text:ev.text.text;
        const size_t length=str?std::strlen(str):0;
        SDL_snprintf(line,sizeof(line),"T %u %d %d %zu ",unsigned(pre),pre?ev.edit.start:0,pre?ev.edit.length:0,length);
        journal_write(j,line,std::strlen(line));
        const char hex[]="0123456789abcdef";
        for(size_t i=0;i<length&&!j.failed;++i){
            const auto c=static_cast<unsigned char>(str[i]);const char pair[]={hex[c>>4],hex[c&15]};journal_write(j,pair,2);
        }
        journal_write(j,"\n",1);return;
    }
    case SDL_EVENT_FINGER_DOWN:case SDL_EVENT_FINGER_MOTION:case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_DROP_FILE:case SDL_EVENT_DROP_TEXT:case SDL_EVENT_PEN_DOWN:
        SDL_strlcpy(line,"X unsupported-device\n",sizeof(line));break;
    default:return;
    }
    journal_write(j,line,std::strlen(line));
}
static void journal_begin(DevJournal& j,DevHost& host,float dt,float dpi) noexcept {
    if(!j.file)return;
    j.recording_frame=true;
    int w=int(host.viewport_w),h=int(host.viewport_h);
    if(host.window){SDL_GetWindowSizeInPixels(host.window,&w,&h);dpi=SDL_GetWindowDisplayScale(host.window);}
    char line[256];SDL_snprintf(line,sizeof(line),"F %u %d %d %.9g %.9g %u %u %u %llu\n",++j.frames,w,h,dt,dpi,
        unsigned(host.light_mode),unsigned(host.show_toolbar),unsigned(inlay_surface_inspector_open(host.surface)),
        static_cast<unsigned long long>(journal_source(host)));
    journal_write(j,line,std::strlen(line));journal_flush(j);
}
static void journal_end(DevJournal& j,DevHost& host,bool rendered) noexcept {
    if(!j.file)return;
    j.recording_frame=false;
    const auto s=inlay_surface_stats(host.surface);const auto a=inlay_surface_activity(host.surface);
    etch::FrameTraceSample trace{};
    const auto count=etch::trace_sample_count(host.ctx);
    if(count)etch::trace_get_sample(host.ctx,count-1,&trace);
    if(host.headless)trace.focus_after=etch::focused_id();
    const auto err=inlay_surface_error(host.surface);
    char line[512];SDL_snprintf(line,sizeof(line),
        "C %u %u %llu %llu %llu %u %u %u %u %u %u %.2f %.2f %llu\n",j.frames,unsigned(!rendered||s.has_error),
        static_cast<unsigned long long>(journal_shape(host)),static_cast<unsigned long long>(a.event_callbacks),
        static_cast<unsigned long long>(a.list_refills),trace.reasons,trace.source,trace.handler,trace.focus_before,
        trace.focus_after,trace.pointer_target,trace.layout_us,trace.gpu_submit_us,
        static_cast<unsigned long long>(s.has_error?journal_fault(err):0u));
    journal_write(j,line,std::strlen(line));journal_flush(j);
}
static bool journal_close(DevJournal& j) noexcept {
    if(!j.file)return true;
    journal_write(j,"END\n",4);const bool ok=SDL_CloseIO(j.file);j.file=nullptr;return ok&&!j.failed;
}
static int journal_play(DevHost& host,const char* path,const char* png) noexcept {
    SDL_IOStream* stream=SDL_IOFromFile(path,"rb");if(!stream)return 2;
    const auto size=SDL_GetIOSize(stream);
    if(size<=0||size>int64_t(kJournalLimit)){SDL_CloseIO(stream);return 2;}
    auto* data=static_cast<char*>(SDL_malloc(size_t(size)+1u));
    const bool loaded=data && SDL_ReadIO(stream,data,size_t(size))==size_t(size);SDL_CloseIO(stream);
    if(!loaded){SDL_free(data);return 2;}
    data[size]=0;
    DevJournal replay{};
    etch::set_trace_enabled(host.ctx,true);
    etch::set_trace_cause_sink(host.ctx,journal_cause,&replay);
    uint32_t frame=0;bool events=false,pending=false,done=false,failed=false,fault=false;char* p=data;
    const auto err=[&](const char* why){std::fprintf(stderr,"inlay-dev replay: frame %u: %s\n",frame,why);failed=true;};
    if(std::memchr(data,0,size_t(size)) || std::strncmp(data,"INLAY1\n",7))err("invalid header");
    if(!failed)p+=7;
    while(!failed&&p<data+size){
        char* next=std::strchr(p,'\n');if(!next){err("partial line");break;}
        *next++=0;unsigned a=0,b=0,c=0,d=0,e=0;float x=0,y=0,z=0,w=0;unsigned long long fingerprint=0;
        SDL_Event ev{};
        if(!std::strcmp(p,"END")){done=next==data+size && !pending && !events;break;}
        if(pending&&*p!='C'){err("missing frame commit");break;}
        if(*p=='F'){
            unsigned light,tools,inspect;
            if(SDL_sscanf(p,"F %u %u %u %f %f %u %u %u %llu",&a,&b,&c,&x,&y,&light,&tools,&inspect,&fingerprint)!=9 ||
               a!=frame+1 || !b||!c||b>16384||c>16384||!(x>0&&x<=1&&y>0&&y<=16)){err("invalid frame");break;}
            if(fingerprint!=journal_source(host)){err("source changed; restore the recorded project");break;}
            ++frame;host.viewport_w=b;host.viewport_h=c;host.show_toolbar=tools!=0;
            if(host.light_mode!=(light!=0))apply_host_theme(&host,light!=0);
            inlay_surface_set_inspector_open(host.surface,inspect!=0);
            replay.expected=next;replay.recording_frame=true;
            etch::begin_frame(host.ctx,{.viewport_w=b,.viewport_h=c,.dpi_scale=y,.dt_seconds=x});
            build_dev_frame(&host);etch::end_frame(host.ctx);pending=true;events=false;
            replay.recording_frame=false;
            if(replay.failed || *replay.expected=='A'){err("callback, state slot or binding differs");break;}
            next=const_cast<char*>(replay.expected);
        }else if(*p=='C'){
            unsigned long long callbacks,refills,error_hash;
            unsigned old_focus,new_focus,hit;
            if(!pending||SDL_sscanf(p,"C %u %u %llu %llu %llu %u %u %u %u %u %u %f %f %llu",&a,&b,&fingerprint,&callbacks,&refills,&c,&d,&e,&old_focus,&new_focus,&hit,&x,&y,&error_hash)!=14 ||a!=frame){err("invalid commit");break;}
            const auto s=inlay_surface_stats(host.surface);const auto activity=inlay_surface_activity(host.surface);
            const auto why=inlay_surface_error(host.surface);
            if (new_focus != etch::focused_id()) err("focus differs");
            else if(bool(b)!=s.has_error || (b && journal_fault(why)!=error_hash))err("fault outcome differs");
            else if(activity.event_callbacks!=callbacks || activity.list_refills!=refills || journal_shape(host)!=fingerprint){SDL_Log("actual %llu %llu %llu expected %llu %llu %llu",(unsigned long long)journal_shape(host),(unsigned long long)activity.event_callbacks,(unsigned long long)activity.list_refills,fingerprint,callbacks,refills);err("semantic tree or callback count differs");}
            else if(b){fault=true;std::printf("Fault reproduced at frame %u (handler %u)\n",frame,e);}
            pending=false;
        }else if(*p=='X'){err("recording contains a redacted or unsupported action");}
        else if(*p=='M'&&SDL_sscanf(p,"M %f %f",&x,&y)==2){ev.type=SDL_EVENT_MOUSE_MOTION;ev.motion.x=x;ev.motion.y=y;}
        else if(*p=='B'&&SDL_sscanf(p,"B %u %u %u %f %f",&a,&b,&c,&x,&y)==5 && a<=1 && b>=1 && b<=5 && c<=255){
            ev.type=a?SDL_EVENT_MOUSE_BUTTON_DOWN:SDL_EVENT_MOUSE_BUTTON_UP;ev.button.down=a!=0;ev.button.button=Uint8(b);ev.button.clicks=Uint8(c);ev.button.x=x;ev.button.y=y;
        }else if(*p=='W'&&SDL_sscanf(p,"W %f %f %f %f %u",&x,&y,&z,&w,&a)==5){
            ev.type=SDL_EVENT_MOUSE_WHEEL;ev.wheel.x=x;ev.wheel.y=y;ev.wheel.mouse_x=z;ev.wheel.mouse_y=w;ev.wheel.direction=SDL_MouseWheelDirection(a);
        }else if(*p=='K'&&SDL_sscanf(p,"K %u %u %u %u %u",&a,&b,&c,&d,&e)==5&&c<SDL_SCANCODE_COUNT){
            ev.type=a?SDL_EVENT_KEY_DOWN:SDL_EVENT_KEY_UP;ev.key.down=a!=0;ev.key.key=b;ev.key.scancode=SDL_Scancode(c);ev.key.mod=SDL_Keymod(d);ev.key.repeat=e!=0;
        }else if(*p=='T'){
            int start,len;
            char* h=std::strrchr(p,' ');
            if(!h||SDL_sscanf(p,"T %u %d %d %u",&a,&start,&len,&b)!=4||a>1||b>kJournalLimit/2||size_t(b)*2!=std::strlen(++h)){err("invalid input");break;}
            auto digit=[](char v){return v>='0'&&v<='9'?v-'0':v>='a'&&v<='f'?v-'a'+10:-1;};
            for(unsigned i=0;i<b;i++){
                int hi=digit(h[i*2]),lo=digit(h[i*2+1]);if(hi<0||lo<0||!(hi||lo)){err("invalid text");break;}
                h[i]=char(hi*16+lo);
            }
            if(failed)break;
            h[b]=0;
            if(a){ev.type=SDL_EVENT_TEXT_EDITING;ev.edit.text=h;ev.edit.start=start;ev.edit.length=len;}
            else {ev.type=SDL_EVENT_TEXT_INPUT;ev.text.text=h;}
        }else err("invalid event");
        if(!failed&&ev.type){events=true;if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||!std::isfinite(w))err("invalid position");else etch::process_event(host.ctx,ev);}
        p=next;
    }
    etch::set_trace_cause_sink(host.ctx,nullptr,nullptr);
    if(!failed&&(!done||!frame))err("incomplete capture");
    if(frame&&png&&!etch::render_headless_png(host.ctx,host.viewport_w,host.viewport_h,png,etch::theme(host.ctx).bg_canvas))err("PNG export failed");
    SDL_free(data);
    std::printf("Replay %s: frames=%u reproduced_error=%u\n",failed?"DIVERGED":"PASS",frame,unsigned(fault));
    return failed?1:0;
}