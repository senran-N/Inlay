#include "inlay_portal_mobile.h"

#if defined(__ANDROID__) && INLAY_ENABLE_PORTAL_ANDROID
#include "inlay_internal.h"
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_system.h>
#include <jni.h>
#include <cstdlib>
#include <cstring>

namespace {
struct AndroidPortal {
  jobject host;
  jmethodID destroy, load_url, load_html, bounds, radius, eval, init, nav, can_nav, zoom, post, drain, set_handle;
  SDL_Mutex *hooks_mutex;
  InlayPortalHostHooks hooks;
  bool hooks_cleared;
  EtchRect last_rect, last_clip;
  float last_radius;
};

bool jni_ok(JNIEnv *env) {
  if (!env->ExceptionCheck()) return true;
  env->ExceptionClear();
  return false;
}

JNIEnv *android_env() { return static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv()); }

jbyteArray utf8_array(JNIEnv *env, EtchStr text) {
  if (text.length > INT32_MAX) return nullptr;
  auto bytes = env->NewByteArray(static_cast<jsize>(text.length));
  if (!jni_ok(env) || !bytes) return nullptr;
  if (text.length) env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(text.length),
                                          reinterpret_cast<const jbyte *>(text.chars));
  if (jni_ok(env)) return bytes;
  env->DeleteLocalRef(bytes);
  return nullptr;
}

void *android_create(void *user, uint32_t width, uint32_t height) {
  InlayPortalAndroidOptions opts = inlay_portal_android_options_default();
  if (user && !inlay_read_abi_struct(static_cast<const InlayPortalAndroidOptions *>(user), &opts)) return nullptr;
  JNIEnv *env = android_env();
  if (!env || env->PushLocalFrame(12) < 0) {
    if (env) jni_ok(env);
    return nullptr;
  }
  AndroidPortal methods = {};
  jobject activity = opts.android_activity_jobject ? static_cast<jobject>(opts.android_activity_jobject)
                                                     : static_cast<jobject>(SDL_GetAndroidActivity());
  const bool have_activity = jni_ok(env) && activity;
  const auto base_activity = have_activity ? env->FindClass("android/app/Activity") : nullptr;
  jclass host_class = nullptr;
  if (jni_ok(env) && base_activity && env->IsInstanceOf(activity, base_activity)) {
    // Resolve through the application's loader, including native-created SDL threads.
    jclass activity_class = env->GetObjectClass(activity);
    if (jni_ok(env) && activity_class) {
      const auto get_loader = env->GetMethodID(activity_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
      if (jni_ok(env) && get_loader) {
        const auto loader = env->CallObjectMethod(activity, get_loader);
        if (jni_ok(env) && loader) {
          const auto loader_class = env->GetObjectClass(loader);
          if (jni_ok(env) && loader_class) {
            const auto load_class = env->GetMethodID(loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
            if (jni_ok(env) && load_class) {
              const auto name = env->NewStringUTF("org.inlay.InlayPortalHost");
              if (jni_ok(env) && name) host_class = static_cast<jclass>(env->CallObjectMethod(loader, load_class, name));
              if (!jni_ok(env)) host_class = nullptr;
            }
          }
        }
      }
    }
  }
  if (!host_class) {
    env->PopLocalFrame(nullptr);
    return nullptr;
  }

  const auto method = [&](const char *name, const char *sig) -> jmethodID {
    const auto id = env->GetMethodID(host_class, name, sig);
    return jni_ok(env) ? id : nullptr;
  };
  const auto create = env->GetStaticMethodID(host_class, "createPortal",
      "(Landroid/app/Activity;[BZZII)Lorg/inlay/InlayPortalHost;");
  const bool found_create = jni_ok(env) && create;
  methods.destroy = method("destroyPortal", "()V");
  methods.load_url = method("loadUrl", "([B)Z");
  methods.load_html = method("loadHtml", "([B)Z");
  methods.bounds = method("setBounds", "(FFFFFFFF)V");
  methods.radius = method("setCornerRadius", "(F)V");
  methods.eval = method("evalScript", "([B)Z");
  methods.init = method("addInitScript", "([B)Z");
  methods.nav = method("navAction", "(I)Z");
  methods.can_nav = method("canNavigate", "(Z)Z");
  methods.zoom = method("setZoom", "(F)Z");
  methods.post = method("postMessage", "([B)Z");
  methods.drain = method("drainEvents", "(J)V");
  methods.set_handle = method("setNativeHandle", "(J)V");
  if (!found_create || !methods.destroy || !methods.load_url || !methods.load_html || !methods.bounds ||
      !methods.radius || !methods.eval || !methods.init || !methods.nav || !methods.can_nav ||
      !methods.zoom || !methods.post || !methods.drain || !methods.set_handle) {
    env->PopLocalFrame(nullptr);
    return nullptr;
  }
  auto *p = static_cast<AndroidPortal *>(std::malloc(sizeof(AndroidPortal)));
  if (!p) {
    env->PopLocalFrame(nullptr);
    return nullptr;
  }
  methods.hooks_mutex = SDL_CreateMutex();
  if (!methods.hooks_mutex) {
    std::free(p);
    env->PopLocalFrame(nullptr);
    return nullptr;
  }
  const char *profile = opts.user_data_path ? opts.user_data_path : "";
  const size_t profile_len = std::strlen(profile);
  const auto path = profile_len <= INT32_MAX
      ? utf8_array(env, {profile, static_cast<uint32_t>(profile_len), true}) : nullptr;
  jobject host = path ? env->CallStaticObjectMethod(host_class, create, activity, path,
      jboolean(opts.transparent_background), jboolean(opts.enable_dom_storage), jint(width), jint(height)) : nullptr;
  if (jni_ok(env) && host) {
    methods.host = env->NewGlobalRef(host);
    if (!jni_ok(env) || !methods.host) {
      env->CallVoidMethod(host, methods.destroy);
      jni_ok(env);
      methods.host = nullptr;
    }
  }
  env->PopLocalFrame(nullptr);
  if (!methods.host) {
    SDL_DestroyMutex(methods.hooks_mutex);
    std::free(p);
    return nullptr;
  }
  *p = methods;
  if (auto *cur_env = android_env()) {
    cur_env->CallVoidMethod(p->host, p->set_handle, static_cast<jlong>(reinterpret_cast<intptr_t>(p)));
    jni_ok(cur_env);
  }
  return p;
}

void android_destroy(void *backend) {
  auto *p = static_cast<AndroidPortal *>(backend);
  if (auto *env = android_env()) {
    env->CallVoidMethod(p->host, p->destroy);
    jni_ok(env);
    env->DeleteGlobalRef(p->host);
  }
  SDL_DestroyMutex(p->hooks_mutex);
  std::free(p);
}

bool android_text(void *backend, jmethodID AndroidPortal::*method, EtchStr text) {
  auto *p = static_cast<AndroidPortal *>(backend);
  auto *env = android_env();
  if (!env) return false;
  const auto bytes = utf8_array(env, text);
  if (!bytes) return false;
  const jboolean ok = env->CallBooleanMethod(p->host, p->*method, bytes);
  const bool clean = jni_ok(env);
  env->DeleteLocalRef(bytes);
  return clean && ok == JNI_TRUE;
}

bool android_load_url(void *p, EtchStr text) { return android_text(p, &AndroidPortal::load_url, text); }
bool android_load_html(void *p, EtchStr text) { return android_text(p, &AndroidPortal::load_html, text); }
void android_bounds(void *backend, EtchRect r, EtchRect clip) {
  auto *p = static_cast<AndroidPortal *>(backend);
  if (std::memcmp(&p->last_rect, &r, sizeof(r)) == 0 &&
      std::memcmp(&p->last_clip, &clip, sizeof(clip)) == 0) return;
  if (auto *env = android_env()) {
    env->CallVoidMethod(p->host, p->bounds, r.x, r.y, r.w, r.h, clip.x, clip.y, clip.w, clip.h);
    if (jni_ok(env)) {
      p->last_rect = r;
      p->last_clip = clip;
    }
  }
}
void android_radius(void *backend, float radius) {
  auto *p = static_cast<AndroidPortal *>(backend);
  if (p->last_radius == radius) return;
  if (auto *env = android_env()) {
    env->CallVoidMethod(p->host, p->radius, radius);
    if (jni_ok(env)) p->last_radius = radius;
  }
}
uint32_t android_poll(void *backend, InlayPortalDirtyRect *, uint32_t) {
  auto *p = static_cast<AndroidPortal *>(backend);
  if (auto *env = android_env()) {
    env->CallVoidMethod(p->host, p->drain, static_cast<jlong>(reinterpret_cast<intptr_t>(p)));
    jni_ok(env);
  }
  return 0u;
}

bool android_resize(void *, uint32_t, uint32_t) { return true; }
void android_ack(void *, bool) {}
const InlayPortalBackendVTable android_api = {
    android_create, android_destroy, android_load_url, android_load_html, android_resize, android_poll,
    nullptr, nullptr, nullptr, nullptr, nullptr, android_bounds, android_ack, android_radius};

template<typename Arg>
bool android_bool(void *backend, jmethodID AndroidPortal::*method, Arg arg) {
  auto *p = static_cast<AndroidPortal *>(backend);
  auto *env = android_env();
  if (!env) return false;
  const auto result = env->CallBooleanMethod(p->host, p->*method, arg);
  return jni_ok(env) && result == JNI_TRUE;
}

AndroidPortal *portal_from_handle(jlong handle) {
  return reinterpret_cast<AndroidPortal *>(static_cast<intptr_t>(handle));
}

template<typename Hook>
void with_utf8(JNIEnv *env, jbyteArray text, Hook hook) {
  if (!text) return;
  const jsize len = env->GetArrayLength(text);
  if (!jni_ok(env)) return;
  auto *bytes = env->GetByteArrayElements(text, nullptr);
  if (!jni_ok(env) || !bytes) return;
  hook(EtchStr{reinterpret_cast<const char *>(bytes), static_cast<uint32_t>(len), false});
  env->ReleaseByteArrayElements(text, bytes, JNI_ABORT);
  jni_ok(env);
}
}

bool inlay_portal_android_can_navigate(void *p, bool forward) noexcept {
  return android_bool(p, &AndroidPortal::can_nav, jboolean(forward));
}
bool inlay_portal_android_nav_action(void *p, int action) noexcept {
  return android_bool(p, &AndroidPortal::nav, jint(action));
}
bool inlay_portal_android_eval_script(void *p, EtchStr s) noexcept { return android_text(p, &AndroidPortal::eval, s); }
bool inlay_portal_android_add_init_script(void *p, EtchStr s) noexcept { return android_text(p, &AndroidPortal::init, s); }
bool inlay_portal_android_post_message(void *p, EtchStr s) noexcept { return android_text(p, &AndroidPortal::post, s); }
bool inlay_portal_android_set_zoom(void *p, float zoom) noexcept { return android_bool(p, &AndroidPortal::zoom, jfloat(zoom)); }
void inlay_portal_android_set_hooks(void *backend, const InlayPortalHostHooks *hooks) noexcept {
  auto *p = static_cast<AndroidPortal *>(backend);
  SDL_LockMutex(p->hooks_mutex);
  p->hooks = hooks ? *hooks : InlayPortalHostHooks{};
  p->hooks_cleared = (hooks == nullptr);
  SDL_UnlockMutex(p->hooks_mutex);
}

extern "C" JNIEXPORT jint JNICALL
Java_org_inlay_InlayPortalHost_nativeOnNavCheck(JNIEnv *env, jclass, jlong handle, jbyteArray url, jboolean popup) {
  auto *p = portal_from_handle(handle);
  if (!p) return static_cast<jint>(INLAY_PORTAL_NAV_BLOCK);
  SDL_LockMutex(p->hooks_mutex);
  InlayPortalNavDecision decision = p->hooks_cleared ? INLAY_PORTAL_NAV_BLOCK : INLAY_PORTAL_NAV_ALLOW;
  if (!p->hooks_cleared && p->hooks.on_nav_check) {
    decision = INLAY_PORTAL_NAV_BLOCK;
    with_utf8(env, url, [&](EtchStr value) {
      decision = p->hooks.on_nav_check(p->hooks.ctx, value, popup == JNI_TRUE);
    });
  }
  SDL_UnlockMutex(p->hooks_mutex);
  return static_cast<jint>(decision);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_inlay_InlayPortalHost_nativeOnPermCheck(JNIEnv *env, jclass, jlong handle, jbyteArray origin, jbyteArray kind) {
  auto *p = portal_from_handle(handle);
  if (!p) return JNI_FALSE;
  SDL_LockMutex(p->hooks_mutex);
  bool allow = false;
  if (!p->hooks_cleared && p->hooks.on_perm_check) {
    with_utf8(env, origin, [&](EtchStr orig_s) {
      with_utf8(env, kind, [&](EtchStr kind_s) {
        allow = p->hooks.on_perm_check(p->hooks.ctx, orig_s, kind_s);
      });
    });
  }
  SDL_UnlockMutex(p->hooks_mutex);
  return allow ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_inlay_InlayPortalHost_nativeOnWebMessage(JNIEnv *env, jclass, jlong handle, jbyteArray msg) {
  auto *p = portal_from_handle(handle);
  if (!p) return;
  SDL_LockMutex(p->hooks_mutex);
  const auto hooks = p->hooks_cleared ? InlayPortalHostHooks{} : p->hooks;
  SDL_UnlockMutex(p->hooks_mutex);
  if (hooks.on_web_message) with_utf8(env, msg, [&](EtchStr s) { hooks.on_web_message(hooks.ctx, s); });
}
extern "C" JNIEXPORT void JNICALL
Java_org_inlay_InlayPortalHost_nativeOnTitleChanged(JNIEnv *env, jclass, jlong handle, jbyteArray title) {
  auto *p = portal_from_handle(handle);
  if (!p) return;
  SDL_LockMutex(p->hooks_mutex);
  const auto hooks = p->hooks_cleared ? InlayPortalHostHooks{} : p->hooks;
  SDL_UnlockMutex(p->hooks_mutex);
  if (hooks.on_title_changed) with_utf8(env, title, [&](EtchStr s) { hooks.on_title_changed(hooks.ctx, s); });
}
extern "C" JNIEXPORT void JNICALL
Java_org_inlay_InlayPortalHost_nativeOnLoadingChanged(JNIEnv *, jclass, jlong handle, jboolean loading) {
  auto *p = portal_from_handle(handle);
  if (!p) return;
  SDL_LockMutex(p->hooks_mutex);
  const auto hooks = p->hooks_cleared ? InlayPortalHostHooks{} : p->hooks;
  SDL_UnlockMutex(p->hooks_mutex);
  if (hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, loading == JNI_TRUE);
}
extern "C" JNIEXPORT void JNICALL
Java_org_inlay_InlayPortalHost_nativeOnSourceChanged(JNIEnv *env, jclass, jlong handle, jbyteArray url) {
  auto *p = portal_from_handle(handle);
  if (!p) return;
  SDL_LockMutex(p->hooks_mutex);
  const auto hooks = p->hooks_cleared ? InlayPortalHostHooks{} : p->hooks;
  SDL_UnlockMutex(p->hooks_mutex);
  if (hooks.on_source_changed) with_utf8(env, url, [&](EtchStr s) { hooks.on_source_changed(hooks.ctx, s); });
}
extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_android_backend(void) { return &android_api; }

#else
bool inlay_portal_android_can_navigate(void *, bool) noexcept { return false; }
bool inlay_portal_android_nav_action(void *, int) noexcept { return false; }
bool inlay_portal_android_eval_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_android_add_init_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_android_post_message(void *, EtchStr) noexcept { return false; }
bool inlay_portal_android_set_zoom(void *, float) noexcept { return false; }
void inlay_portal_android_set_hooks(void *, const InlayPortalHostHooks *) noexcept {}
extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_android_backend(void) { return nullptr; }
#endif
