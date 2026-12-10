#include "inlay_extra_c.h"
#include <SDL3/SDL.h>
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>
#if INLAY_EXTRA_ENABLE_BIOMETRIC
#import <LocalAuthentication/LocalAuthentication.h>
// Only the main queue touches this table. A separately retained ticket keeps a
// cancellation queued from the owner thread from matching a reused address.
static NSMutableDictionary<NSValue*,LAContext*>* activeAuth;
void inlay_extra_apple_cancel_auth(InlayExtraTicket* t) {
    inlay_extra_ticket_retain(t);
    dispatch_async(dispatch_get_main_queue(),^{
        [activeAuth[[NSValue valueWithPointer:t]] invalidate];
        inlay_extra_ticket_release(t);
    });
}
void inlay_extra_apple_auth(InlayExtraTicket* t) {
    dispatch_async(dispatch_get_main_queue(),^{
        if(inlay_extra_cancelled(t)){inlay_extra_finish(t,INLAY_EXTRA_CANCELLED,nullptr,0);return;}
        NSString* reason=[NSBundle.mainBundle localizedStringForKey:@"InlayBiometricReason" value:@"" table:nil];
        bool provisioned=reason.length && ![reason isEqualToString:@"InlayBiometricReason"];
#if TARGET_OS_IOS
        provisioned=provisioned && [NSBundle.mainBundle objectForInfoDictionaryKey:@"NSFaceIDUsageDescription"];
#endif
        if(!provisioned){inlay_extra_finish(t,INLAY_EXTRA_DENIED,nullptr,0);return;}
        LAContext* context=[LAContext new];
        NSError* error=nil;
        if(![context canEvaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics error:&error]){
            inlay_extra_finish(t,INLAY_EXTRA_UNSUPPORTED,nullptr,0);return;
        }
        if(!activeAuth)activeAuth=[NSMutableDictionary new];
        NSValue* key=[NSValue valueWithPointer:t];
        activeAuth[key]=context;
        [context evaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics localizedReason:reason reply:^(BOOL ok,NSError* err){
            dispatch_async(dispatch_get_main_queue(),^{
                [activeAuth removeObjectForKey:key];
                if(!activeAuth.count)activeAuth=nil;
                bool abort=inlay_extra_cancelled(t) || err.code==LAErrorUserCancel ||
                    err.code==LAErrorAppCancel || err.code==LAErrorSystemCancel;
                inlay_extra_finish(t,abort?INLAY_EXTRA_CANCELLED:ok?INLAY_EXTRA_OK:INLAY_EXTRA_DENIED,
                                   ok&&!abort?"verified":nullptr,ok&&!abort?8u:0u);
            });
        }];
    });
}
#endif

#if TARGET_OS_IOS
#import <UIKit/UIKit.h>
#if INLAY_EXTRA_ENABLE_PICKER
#import <PhotosUI/PhotosUI.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <objc/runtime.h>
#endif
#if INLAY_EXTRA_ENABLE_NOTIFICATIONS
#import <UserNotifications/UserNotifications.h>
#endif
namespace {
void finish(InlayExtraTicket* t,InlayExtraStatus status,NSString* value) {
    NSData* d=[value dataUsingEncoding:NSUTF8StringEncoding];
    inlay_extra_finish(t,status,value?(const char*)(d.length?d.bytes:""):nullptr,d.length);
}
UIViewController* presenter() {
    SDL_Window* window=SDL_GetKeyboardFocus();
    if(!window)window=SDL_GetMouseFocus();
    UIWindow* ui=window?(__bridge UIWindow*)SDL_GetPointerProperty(SDL_GetWindowProperties(window),SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER,nullptr):nil;
    if(!ui) {
        for(UIScene* scene in UIApplication.sharedApplication.connectedScenes){
            if(scene.activationState!=UISceneActivationStateForegroundActive || ![scene isKindOfClass:UIWindowScene.class])continue;
            for(UIWindow* candidate in ((UIWindowScene*)scene).windows)if(candidate.isKeyWindow){
                if(ui && ui!=candidate)return nil; // Multiple eligible scenes: do not guess.
                ui=candidate;
            }
        }
    }
    return ui.rootViewController;
}
}
#if INLAY_EXTRA_ENABLE_PICKER
namespace {
void remove_import(void* opaque) {
    @autoreleasepool {
        NSURL* dir=(__bridge_transfer NSURL*)opaque;
        [NSFileManager.defaultManager removeItemAtURL:dir error:nullptr];
    }
}
// Owned temporary storage contains only the single item the user selected.
// The provider URL is valid only inside its callback. Do not persist an asset ID.
void release_scope(void* opaque) {
    @autoreleasepool {
        NSURL* url=(__bridge_transfer NSURL*)opaque;
        [url stopAccessingSecurityScopedResource];
    }
}
void import_photo(InlayExtraTicket* t,NSURL* source) {
    if(!source || inlay_extra_cancelled(t)){finish(t,source?INLAY_EXTRA_CANCELLED:INLAY_EXTRA_FAILED,nil);return;}
    NSFileManager* fs=NSFileManager.defaultManager;
    NSURL* dir=[fs.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    if(![fs createDirectoryAtURL:dir withIntermediateDirectories:NO attributes:nil error:nullptr]){
        finish(t,INLAY_EXTRA_FAILED,nil);return;
    }
    NSURL* dst=[dir URLByAppendingPathComponent:@"selected-photo"];
    NSString* ext=source.pathExtension;
    if(ext.length && ext.length<=12 && [ext rangeOfCharacterFromSet:NSCharacterSet.alphanumericCharacterSet.invertedSet].location==NSNotFound)
        dst=[dst URLByAppendingPathExtension:ext];
    if(![fs copyItemAtURL:source toURL:dst error:nullptr]){[fs removeItemAtURL:dir error:nullptr];finish(t,INLAY_EXTRA_FAILED,nil);return;}
    NSData* path=[dst.path dataUsingEncoding:NSUTF8StringEncoding];
    inlay_extra_finish_pick(t,(const char*)path.bytes,path.length,remove_import,(__bridge_retained void*)dir);
}
}
@interface InlayExtraPickDelegate : NSObject <UIDocumentPickerDelegate,PHPickerViewControllerDelegate,UIAdaptivePresentationControllerDelegate>
@property(nonatomic,assign) InlayExtraTicket* ticket;
@end
@implementation InlayExtraPickDelegate
- (void)settle:(InlayExtraStatus)status value:(NSString*)value {
    if(self.ticket){auto* t=self.ticket;self.ticket=nullptr;finish(t,status,value);}
}
- (void)picker:(PHPickerViewController*)picker didFinishPicking:(NSArray<PHPickerResult*>*)results API_AVAILABLE(ios(14)) {
    [picker dismissViewControllerAnimated:YES completion:nil];
    auto* t=self.ticket;
    if(!t)return;
    self.ticket=nullptr;
    if(!results.count){finish(t,INLAY_EXTRA_CANCELLED,nil);return;}
    NSItemProvider* provider=results.firstObject.itemProvider;
    NSString* type=UTTypeImage.identifier;
    if(![provider hasItemConformingToTypeIdentifier:type]){finish(t,INLAY_EXTRA_UNSUPPORTED,nil);return;}
    [provider loadFileRepresentationForTypeIdentifier:type completionHandler:^(NSURL* url,NSError* err){
        if(err){finish(t,INLAY_EXTRA_FAILED,nil);return;} import_photo(t,url);
    }];
}
- (void)documentPicker:(UIDocumentPickerViewController*)picker didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    (void)picker;
    auto* t=self.ticket; if(!t)return;self.ticket=nullptr;
    if(!urls.count){finish(t,INLAY_EXTRA_CANCELLED,nil);return;}
    // The file remains owned by its provider. Balance its access scope, never delete it.
    NSURL* file=urls.firstObject;
    if(![file startAccessingSecurityScopedResource]){finish(t,INLAY_EXTRA_DENIED,nil);return;}
    NSData* path=[file.path dataUsingEncoding:NSUTF8StringEncoding];
    inlay_extra_finish_pick(t,(const char*)path.bytes,path.length,release_scope,(__bridge_retained void*)file);
}
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)picker {
    (void)picker;[self settle:INLAY_EXTRA_CANCELLED value:nil];
}
- (void)presentationControllerDidDismiss:(UIPresentationController*)controller {
    (void)controller;[self settle:INLAY_EXTRA_CANCELLED value:nil];
}
- (void)dealloc { if(_ticket) finish(_ticket,INLAY_EXTRA_CANCELLED,nil); }
@end
#endif

namespace {
void start(void*,InlayExtraCapability cap,InlayExtraTicket* t,const char* json,size_t n) {
#if INLAY_EXTRA_ENABLE_BIOMETRIC
    if(cap==INLAY_EXTRA_BIOMETRIC){inlay_extra_apple_auth(t);return;}
#endif
    NSData* data=[NSData dataWithBytes:json length:n];
    id input=[NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingFragmentsAllowed error:nullptr];
    dispatch_async(dispatch_get_main_queue(),^{
        if(inlay_extra_cancelled(t)){finish(t,INLAY_EXTRA_CANCELLED,nil);return;}
        (void)input;(void)cap;
#if INLAY_EXTRA_ENABLE_NOTIFICATIONS
        if(cap==INLAY_EXTRA_LOCAL_NOTIFICATION) {
            if(![input isKindOfClass:NSString.class] || ![(NSString*)input length]){finish(t,INLAY_EXTRA_INVALID,nil);return;}
            UNUserNotificationCenter* center=UNUserNotificationCenter.currentNotificationCenter;
            [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
                if(inlay_extra_cancelled(t)){finish(t,INLAY_EXTRA_CANCELLED,nil);return;}
                if(settings.authorizationStatus!=UNAuthorizationStatusAuthorized &&
                   settings.authorizationStatus!=UNAuthorizationStatusProvisional){finish(t,INLAY_EXTRA_DENIED,nil);return;}
                UNMutableNotificationContent* note=[UNMutableNotificationContent new];note.body=input;
                [center addNotificationRequest:[UNNotificationRequest requestWithIdentifier:NSUUID.UUID.UUIDString
                    content:note trigger:nil] withCompletionHandler:^(NSError* error){finish(t,error?INLAY_EXTRA_FAILED:INLAY_EXTRA_OK,nil);}];
            }];return;
        }
#endif
        UIViewController* vc=presenter();
        if(!vc || vc.presentedViewController){finish(t,INLAY_EXTRA_BUSY,nil);return;}
#if INLAY_EXTRA_ENABLE_SHARE
        if(cap==INLAY_EXTRA_SHARE) {
            if(![input isKindOfClass:NSString.class] || ![(NSString*)input length]){finish(t,INLAY_EXTRA_INVALID,nil);return;}
            UIActivityViewController* sheet=[[UIActivityViewController alloc] initWithActivityItems:@[input] applicationActivities:nil];
            sheet.popoverPresentationController.sourceView=vc.view;
            sheet.popoverPresentationController.sourceRect=CGRectMake(CGRectGetMidX(vc.view.bounds),CGRectGetMidY(vc.view.bounds),1,1);
            sheet.completionWithItemsHandler=^(UIActivityType type,BOOL completed,NSArray* items,NSError* error){
                (void)type;(void)items;
                if(completed && !error)inlay_extra_finish_share(t,INLAY_EXTRA_SHARE_COMPLETED);
                else finish(t,error?INLAY_EXTRA_FAILED:INLAY_EXTRA_CANCELLED,nil);
            };
            [vc presentViewController:sheet animated:YES completion:nil];return;
        }
#endif
#if INLAY_EXTRA_ENABLE_PICKER
        if(cap==INLAY_EXTRA_PICK_PHOTO || cap==INLAY_EXTRA_PICK_FILE) {
            if(@available(iOS 14.0,*)) {
                UIViewController* pick;
                InlayExtraPickDelegate* delegate=[InlayExtraPickDelegate new];delegate.ticket=t;
                if(cap==INLAY_EXTRA_PICK_PHOTO) {
                    // Default configuration: no PhotoKit library access or identifiers.
                    PHPickerConfiguration* config=[PHPickerConfiguration new];
                    config.filter=PHPickerFilter.imagesFilter;config.selectionLimit=1;
                    PHPickerViewController* photos=[[PHPickerViewController alloc] initWithConfiguration:config];
                    photos.delegate=delegate;pick=photos;
                }else{
                    UIDocumentPickerViewController* files=[[UIDocumentPickerViewController alloc]
                        initForOpeningContentTypes:@[UTTypeData] asCopy:NO];
                    files.delegate=delegate;pick=files;
                }
                static char key;
                objc_setAssociatedObject(pick,&key,delegate,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
                pick.presentationController.delegate=delegate;
                [vc presentViewController:pick animated:YES completion:nil];
            }else finish(t,INLAY_EXTRA_UNSUPPORTED,nil);
            return;
        }
#endif
        finish(t,INLAY_EXTRA_UNSUPPORTED,nil);
    });
}
}
InlayExtraHost inlay_extra_native_host(void) {
    InlayExtraHost host={sizeof(InlayExtraHost),INLAY_EXTRA_BIT(INLAY_EXTRA_SHARE)|INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_PHOTO)|
        INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_FILE)|INLAY_EXTRA_BIT(INLAY_EXTRA_LOCAL_NOTIFICATION)|
        INLAY_EXTRA_BIT(INLAY_EXTRA_BIOMETRIC),nullptr,start,nullptr,nullptr,nullptr,0};
#if INLAY_EXTRA_ENABLE_BIOMETRIC
    host.cancel=[](void*,InlayExtraTicket* t){inlay_extra_apple_cancel_auth(t);};
#endif
    host.capabilities &= inlay_extra_compiled_capabilities();
    return host;
}
#endif
