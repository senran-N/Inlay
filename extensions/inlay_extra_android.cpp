#include "inlay_extra_c.h"
#include <SDL3/SDL.h>
#include <jni.h>
#include <cstring>
#include <cstdint>

namespace {
void SDLCALL picked(void* opaque,const char* const* files,int) {
    auto* t=static_cast<InlayExtraTicket*>(opaque);
    const char* p=files?files[0]:nullptr;
    inlay_extra_finish(t,!files?INLAY_EXTRA_FAILED:p?INLAY_EXTRA_OK:INLAY_EXTRA_CANCELLED,p,p?std::strlen(p):0);
}
// The SDL native thread may use the bootstrap JNI loader. Resolve this opt-in
// application class with the Activity's own loader; keep only local JNI refs.
jclass bridge(JNIEnv* env,jobject activity) {
    if(!activity || env->PushLocalFrame(8)<0)return nullptr;
    jclass object=env->GetObjectClass(activity);
    jclass clazz=env->FindClass("java/lang/Class");
    jmethodID get_loader=clazz?env->GetMethodID(clazz,"getClassLoader","()Ljava/lang/ClassLoader;"):nullptr;
    jobject loader=object && get_loader?env->CallObjectMethod(object,get_loader):nullptr;
    jclass loader_class=loader?env->GetObjectClass(loader):nullptr;
    jmethodID load=loader_class?env->GetMethodID(loader_class,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;"):nullptr;
    jstring name=load?env->NewStringUTF("org.inlay.mobile.InlayExtraBridge"):nullptr;
    jobject result=name?env->CallObjectMethod(loader,load,name):nullptr;
    return static_cast<jclass>(env->PopLocalFrame(result));
}
void start(void*,InlayExtraCapability cap,InlayExtraTicket* t,const char* json,size_t n) {
    if(cap==INLAY_EXTRA_PICK_FILE || cap==INLAY_EXTRA_PICK_PHOTO) {
        static const SDL_DialogFileFilter photo={"Photos","png;jpg;jpeg;gif;webp;heic"};
        bool filter=cap==INLAY_EXTRA_PICK_PHOTO;
        SDL_ShowOpenFileDialog(picked,t,SDL_GetKeyboardFocus(),filter?&photo:nullptr,filter?1:0,nullptr,false);
        return;
    }
    JNIEnv* env=static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    const char* name=cap==INLAY_EXTRA_SHARE?"inlayExtraShare":cap==INLAY_EXTRA_BIOMETRIC?"inlayExtraBiometric":
                     cap==INLAY_EXTRA_LOCAL_NOTIFICATION?"inlayExtraNotify":nullptr;
    if(!env || !name || n>65536) {
        inlay_extra_finish(t,n>65536?INLAY_EXTRA_INVALID:INLAY_EXTRA_UNSUPPORTED,nullptr,0);return;
    }
    jobject a=static_cast<jobject>(SDL_GetAndroidActivity());
    jclass klass=bridge(env,a);
    jmethodID method=klass?env->GetStaticMethodID(klass,name,"(Landroid/app/Activity;[BJ)V"):nullptr;
    jbyteArray bytes=method?env->NewByteArray(static_cast<jsize>(n)):nullptr;
    if(bytes) {
        env->SetByteArrayRegion(bytes,0,static_cast<jsize>(n),reinterpret_cast<const jbyte*>(json));
        if(!env->ExceptionCheck()) env->CallStaticVoidMethod(klass,method,a,bytes,static_cast<jlong>(reinterpret_cast<intptr_t>(t)));
    }
    bool failed=!bytes || env->ExceptionCheck();
    if(env->ExceptionCheck())env->ExceptionClear();
    if(bytes)env->DeleteLocalRef(bytes);
    if(klass)env->DeleteLocalRef(klass);
    if(a)env->DeleteLocalRef(a);
    if(failed)inlay_extra_finish(t,INLAY_EXTRA_UNSUPPORTED,nullptr,0);
}
}
static void cancel_native(void*,InlayExtraTicket* t) {
    JNIEnv* e=static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    if(!e)return;
    jobject a=static_cast<jobject>(SDL_GetAndroidActivity());
    jclass k=bridge(e,a);
    jmethodID m=k?e->GetStaticMethodID(k,"inlayExtraCancel","(J)V"):nullptr;
    if(m)e->CallStaticVoidMethod(k,m,static_cast<jlong>(reinterpret_cast<intptr_t>(t)));
    if(e->ExceptionCheck())e->ExceptionClear();
    if(k)e->DeleteLocalRef(k);
    if(a)e->DeleteLocalRef(a);
}
extern "C" JNIEXPORT jboolean JNICALL Java_org_inlay_mobile_InlayExtraBridge_inlayExtraWasCancelled(
    JNIEnv*,jclass,jlong id) {
    return inlay_extra_cancelled(reinterpret_cast<InlayExtraTicket*>(static_cast<intptr_t>(id)))?JNI_TRUE:JNI_FALSE;
}
extern "C" JNIEXPORT void JNICALL Java_org_inlay_mobile_InlayExtraBridge_finishRequest(
    JNIEnv*,jclass,jlong id,jint result) {
    auto* ticket=reinterpret_cast<InlayExtraTicket*>(static_cast<intptr_t>(id));
    if(result==0){inlay_extra_finish_share(ticket,INLAY_EXTRA_SHARE_PRESENTATION_REQUESTED);return;}
    const auto status=(result==7 || result==8)?INLAY_EXTRA_OK:result==1?INLAY_EXTRA_CANCELLED:result==2?INLAY_EXTRA_INVALID:result==5?INLAY_EXTRA_DENIED:result==6?INLAY_EXTRA_UNSUPPORTED:INLAY_EXTRA_FAILED;
    inlay_extra_finish(ticket,status,
                       result==7?"verified":nullptr,result==7?8u:0u);
}
InlayExtraHost inlay_extra_native_host(void) {
    InlayExtraHost host={sizeof(InlayExtraHost),INLAY_EXTRA_BIT(INLAY_EXTRA_SHARE)|INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_PHOTO)|
        INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_FILE)|INLAY_EXTRA_BIT(INLAY_EXTRA_BIOMETRIC)|INLAY_EXTRA_BIT(INLAY_EXTRA_LOCAL_NOTIFICATION),nullptr,start,cancel_native,nullptr,nullptr,0};
    host.capabilities &= inlay_extra_compiled_capabilities();
    return host;
}
