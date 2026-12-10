#include "inlay_extra_c.h"
#include <SDL3/SDL.h>
#include <cstring>

#ifdef __APPLE__
#import <Cocoa/Cocoa.h>
#if INLAY_EXTRA_ENABLE_BIOMETRIC
void inlay_extra_apple_auth(InlayExtraTicket*);
void inlay_extra_apple_cancel_auth(InlayExtraTicket*);
#endif
#import <objc/runtime.h>

@interface InlayExtraMacShare : NSObject <NSSharingServicePickerDelegate>
@property(nonatomic,assign) InlayExtraTicket* ticket;
@end
@implementation InlayExtraMacShare
- (void)sharingServicePicker:(NSSharingServicePicker*)picker didChooseSharingService:(NSSharingService*)service {
    (void)picker;
    if(_ticket) {
        auto* t=_ticket;_ticket=nullptr;
        if(service)inlay_extra_finish_share(t,INLAY_EXTRA_SHARE_TARGET_SELECTED);
        else inlay_extra_finish(t,INLAY_EXTRA_CANCELLED,nullptr,0);
    }
}
- (void)dealloc { if(_ticket)inlay_extra_finish(_ticket,INLAY_EXTRA_CANCELLED,nullptr,0); }
@end
namespace {
void mac_request(InlayExtraCapability cap,InlayExtraTicket* t,const char* payload,size_t n) {
#if INLAY_EXTRA_ENABLE_BIOMETRIC
    if(cap==INLAY_EXTRA_BIOMETRIC){inlay_extra_apple_auth(t);return;}
#endif
    (void)cap;
    NSData* data=[NSData dataWithBytes:payload length:n];
    dispatch_async(dispatch_get_main_queue(),^{
        if(inlay_extra_cancelled(t)){inlay_extra_finish(t,INLAY_EXTRA_CANCELLED,nullptr,0);return;}
        NSView* v=NSApp.keyWindow.contentView;
        if(!v){inlay_extra_finish(t,INLAY_EXTRA_BUSY,nullptr,0);return;}
        id item=[NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingFragmentsAllowed error:nullptr];
        if(![item isKindOfClass:NSString.class] || ![(NSString*)item length]){inlay_extra_finish(t,INLAY_EXTRA_INVALID,nullptr,0);return;}
        NSSharingServicePicker* picker=[[NSSharingServicePicker alloc] initWithItems:@[item]];
        InlayExtraMacShare* delegate=[InlayExtraMacShare new];delegate.ticket=t;picker.delegate=delegate;
        static char key;
        objc_setAssociatedObject(picker,&key,delegate,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [picker showRelativeToRect:v.bounds ofView:v preferredEdge:NSMinYEdge];
    });
}
}
#endif
#if defined(_WIN32) && INLAY_EXTRA_ENABLE_SHARE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <roapi.h>
#include <ShObjIdl.h>
#include <windows.applicationmodel.datatransfer.h>
#include <windows.data.json.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#include <cstdlib>
namespace {
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
namespace dt=ABI::Windows::ApplicationModel::DataTransfer;
namespace wjson=ABI::Windows::Data::Json;
using Requested=__FITypedEventHandler_2_Windows__CApplicationModel__CDataTransfer__CDataTransferManager_Windows__CApplicationModel__CDataTransfer__CDataRequestedEventArgs;
struct ShareState {
    ComPtr<dt::IDataTransferManager> manager;
    EventRegistrationToken token{};
    InlayExtraTicket* ticket=nullptr;
    HSTRING message=nullptr;
    bool registered=false;
    uint64_t generation=0;
};
// Native share events and cancellation are serialized on the requesting UI STA.
thread_local ShareState share;
void end_share(InlayExtraStatus status) {
    auto* t=share.ticket;
    share.ticket=nullptr;
    if(share.registered){share.manager->remove_DataRequested(share.token);share.registered=false;}
    share.manager.Reset();
    WindowsDeleteString(share.message);share.message=nullptr;
    if(status==INLAY_EXTRA_OK)inlay_extra_finish_share(t,INLAY_EXTRA_SHARE_PRESENTATION_REQUESTED);
    else inlay_extra_finish(t,status,nullptr,0);
}
void cancel_share(void*,InlayExtraTicket* t) {
    if(share.ticket==t)end_share(INLAY_EXTRA_CANCELLED);
}
void open_share(InlayExtraTicket* t,const char* json,size_t n) {
    if(share.ticket){inlay_extra_finish(t,INLAY_EXTRA_BUSY,nullptr,0);return;}
    if(!json || !n || n>65536){inlay_extra_finish(t,INLAY_EXTRA_INVALID,nullptr,0);return;}
    SDL_Window* win=SDL_GetKeyboardFocus();
    HWND hwnd=win?static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(win),SDL_PROP_WINDOW_WIN32_HWND_POINTER,nullptr)):nullptr;
    APTTYPE apt{};APTTYPEQUALIFIER qualifier{};
    // Host owns apartment initialization and its message loop.
    if(!hwnd || FAILED(CoGetApartmentType(&apt,&qualifier)) || (apt!=APTTYPE_STA && apt!=APTTYPE_MAINSTA)){
        inlay_extra_finish(t,INLAY_EXTRA_UNSUPPORTED,nullptr,0);return;
    }
    int len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,json,static_cast<int>(n),nullptr,0);
    auto* wide=static_cast<wchar_t*>(std::malloc((size_t(len)+1)*sizeof(wchar_t)));
    if(!wide || !len){std::free(wide);inlay_extra_finish(t,INLAY_EXTRA_INVALID,nullptr,0);return;}
    len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,json,static_cast<int>(n),wide,len);
    HSTRING raw=nullptr;
    HRESULT hr=len?WindowsCreateString(wide,static_cast<UINT32>(len),&raw):E_INVALIDARG;
    std::free(wide);
    ComPtr<wjson::IJsonValueStatics> parser;ComPtr<wjson::IJsonValue> parsed;
    if(SUCCEEDED(hr))hr=RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Data_Json_JsonValue).Get(),IID_PPV_ARGS(&parser));
    if(SUCCEEDED(hr))hr=parser->Parse(raw,&parsed);
    if(SUCCEEDED(hr))hr=parsed->GetString(&share.message);
    WindowsDeleteString(raw);
    if(FAILED(hr) || !WindowsGetStringLen(share.message)){WindowsDeleteString(share.message);share.message=nullptr;inlay_extra_finish(t,INLAY_EXTRA_INVALID,nullptr,0);return;}
    share.ticket=t;const uint64_t gen=++share.generation;
    ComPtr<IDataTransferManagerInterop> interop;
    hr=RoGetActivationFactory(HStringReference(RuntimeClass_Windows_ApplicationModel_DataTransfer_DataTransferManager).Get(),IID_PPV_ARGS(&interop));
    if(SUCCEEDED(hr))hr=interop->GetForWindow(hwnd,IID_PPV_ARGS(&share.manager));
    auto callback=Microsoft::WRL::Callback<Requested>([gen](dt::IDataTransferManager*,dt::IDataRequestedEventArgs* args)->HRESULT {
        if(!share.ticket || share.generation!=gen)return S_OK;
        ComPtr<dt::IDataRequest> request;ComPtr<dt::IDataPackage> package;ComPtr<dt::IDataPackagePropertySet> props;
        HRESULT result=args->get_Request(&request);
        if(SUCCEEDED(result))result=request->get_Data(&package);
        if(SUCCEEDED(result))result=package->get_Properties(&props);
        if(SUCCEEDED(result))result=props->put_Title(HStringReference(L"Shared text").Get());
        if(SUCCEEDED(result))result=package->SetText(share.message);
        end_share(SUCCEEDED(result)?INLAY_EXTRA_OK:INLAY_EXTRA_FAILED);
        return result;
    });
    if(SUCCEEDED(hr))hr=callback?share.manager->add_DataRequested(callback.Get(),&share.token):E_OUTOFMEMORY;
    if(SUCCEEDED(hr)){share.registered=true;hr=interop->ShowShareUIForWindow(hwnd);}
    if(FAILED(hr) && share.ticket==t)end_share(INLAY_EXTRA_FAILED);
}
} // namespace
#endif
namespace {
void SDLCALL picked(void* data,const char* const* files,int) {
    auto* ticket=static_cast<InlayExtraTicket*>(data);
    const char* item=files?files[0]:nullptr;
    inlay_extra_finish(ticket,!files?INLAY_EXTRA_FAILED:(!item?INLAY_EXTRA_CANCELLED:INLAY_EXTRA_OK),
                       item,item?std::strlen(item):0);
}
void open_picker(void*,InlayExtraCapability cap,InlayExtraTicket* ticket,const char* payload,size_t n) {
#if defined(_WIN32) && INLAY_EXTRA_ENABLE_SHARE
    if(cap==INLAY_EXTRA_SHARE){open_share(ticket,payload,n);return;}
#elif defined(__APPLE__)
    if(cap==INLAY_EXTRA_SHARE || cap==INLAY_EXTRA_BIOMETRIC){mac_request(cap,ticket,payload,n);return;}
#else
    (void)payload;(void)n;
#endif
    static const SDL_DialogFileFilter image={"Photos","jpg;jpeg;png;gif;webp;heic;avif;tif;tiff;bmp"};
    const bool photo=cap==INLAY_EXTRA_PICK_PHOTO;
    if(!photo && cap!=INLAY_EXTRA_PICK_FILE){inlay_extra_finish(ticket,INLAY_EXTRA_UNSUPPORTED,nullptr,0);return;}
    // SDL returns only the user-selected path/URI; never enumerate or read the library.
    SDL_ShowOpenFileDialog(picked,ticket,SDL_GetKeyboardFocus(),photo?&image:nullptr,photo?1:0,nullptr,false);
}
}
InlayExtraHost inlay_extra_native_host(void) {
    InlayExtraHost host={sizeof(InlayExtraHost),INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_PHOTO)|INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_FILE),
        nullptr,open_picker,nullptr,nullptr,nullptr,0};
#if defined(_WIN32) && INLAY_EXTRA_ENABLE_SHARE
    host.capabilities|=INLAY_EXTRA_BIT(INLAY_EXTRA_SHARE);
    host.cancel=cancel_share;
#elif defined(__APPLE__)
    host.capabilities|=INLAY_EXTRA_BIT(INLAY_EXTRA_SHARE)|INLAY_EXTRA_BIT(INLAY_EXTRA_BIOMETRIC);
#if INLAY_EXTRA_ENABLE_BIOMETRIC
    host.cancel=[](void*,InlayExtraTicket* t){inlay_extra_apple_cancel_auth(t);};
#endif
#endif
    host.capabilities &= inlay_extra_compiled_capabilities();
    return host;
}
