// Native Linux WebKitGTK underlay portal backend.
// Enabled via INLAY_ENABLE_PORTAL_GTK=ON on Linux; provides clean nullptr stub elsewhere.
#include "inlay_internal.h"
#include "inlay_portal_mobile.h"
#if defined(__linux__) && defined(INLAY_ENABLE_PORTAL_GTK) && INLAY_ENABLE_PORTAL_GTK
#include <gtk/gtk.h>
#include <webkit/webkit.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

struct GtkPortal {
  GtkWidget *parent;
  GtkWidget *clip_box;
  WebKitWebView *webview;
  InlayPortalHostHooks hooks;
  bool closed;
};

namespace {
constexpr char kGtkBridgeInitScript[] =
    "window.__inlayPostMessage=function(m){"
    "var s=typeof m==='string'?m:JSON.stringify(m);"
    "window.webkit.messageHandlers.inlay.postMessage(s);};";

gboolean on_decide_policy(WebKitWebView *, WebKitPolicyDecision *decision,
                          WebKitPolicyDecisionType type, gpointer ud) {
  auto *p = static_cast<GtkPortal *>(ud);
  if (!p || p->closed || !p->hooks.on_nav_check) return FALSE;
  if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
      type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
    return FALSE;
  }
  auto *nav_dec = WEBKIT_NAVIGATION_POLICY_DECISION(decision);
  WebKitNavigationAction *action = nav_dec ? webkit_navigation_policy_decision_get_navigation_action(nav_dec) : nullptr;
  WebKitURIRequest *req = action ? webkit_navigation_action_get_request(action) : nullptr;
  const char *uri = req ? webkit_uri_request_get_uri(req) : nullptr;
  const EtchStr s = {uri ? uri : "", uri ? static_cast<uint32_t>(std::strlen(uri)) : 0u, false};
  const bool is_new = (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION);
  const InlayPortalNavDecision d = p->hooks.on_nav_check(p->hooks.ctx, s, is_new);
  if (d == INLAY_PORTAL_NAV_ALLOW) {
    webkit_policy_decision_use(decision);
  } else {
    if (d == INLAY_PORTAL_NAV_OPEN_EXTERNAL && uri && inlay_portal_is_external_url_allowed(s)) {
      (void)g_app_info_launch_default_for_uri(uri, nullptr, nullptr);
    }
    webkit_policy_decision_ignore(decision);
  }
  return TRUE;
}

void on_script_message(WebKitUserContentManager *, JSCValue *val, gpointer ud) {
  auto *p = static_cast<GtkPortal *>(ud);
  if (!p || p->closed || !p->hooks.on_web_message || !val) return;
  char *text = jsc_value_is_string(val) ? jsc_value_to_string(val) : jsc_value_to_json(val, 0u);
  if (!text) return;
  p->hooks.on_web_message(p->hooks.ctx, {text, static_cast<uint32_t>(std::strlen(text)), false});
  g_free(text);
}

void on_load_changed(WebKitWebView *view, WebKitLoadEvent ev, gpointer ud) {
  auto *p = static_cast<GtkPortal *>(ud);
  if (!p || p->closed) return;
  if (p->hooks.on_loading_changed) {
    p->hooks.on_loading_changed(p->hooks.ctx, ev != WEBKIT_LOAD_FINISHED);
  }
  if (ev == WEBKIT_LOAD_COMMITTED || ev == WEBKIT_LOAD_FINISHED) {
    const char *uri = webkit_web_view_get_uri(view);
    if (uri && p->hooks.on_source_changed) {
      p->hooks.on_source_changed(p->hooks.ctx, {uri, static_cast<uint32_t>(std::strlen(uri)), false});
    }
    const char *title = webkit_web_view_get_title(view);
    if (title && p->hooks.on_title_changed) {
      p->hooks.on_title_changed(p->hooks.ctx, {title, static_cast<uint32_t>(std::strlen(title)), false});
    }
  }
}
gboolean on_permission_request(WebKitWebView *view, WebKitPermissionRequest *req, gpointer ud) {
  auto *p = static_cast<GtkPortal *>(ud);
  if (!p || p->closed || !p->hooks.on_perm_check) return FALSE;
  const char *uri = webkit_web_view_get_uri(view);
  const EtchStr orig = {uri ? uri : "", uri ? static_cast<uint32_t>(std::strlen(uri)) : 0u, false};
  const char *kind = WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(req) ? "media"
                   : WEBKIT_IS_NOTIFICATION_PERMISSION_REQUEST(req) ? "notifications"
                   : WEBKIT_IS_GEOLOCATION_PERMISSION_REQUEST(req) ? "geolocation" : "unknown";
  const bool allow = p->hooks.on_perm_check(p->hooks.ctx, orig, {kind, static_cast<uint32_t>(std::strlen(kind)), true});
  if (allow) webkit_permission_request_allow(req);
  else webkit_permission_request_deny(req);
  return TRUE;
}
void *gtk_create(void *ud, uint32_t w, uint32_t h) {
  if (!ud) return nullptr;
  InlayPortalGtkOptions opts = inlay_portal_gtk_options_default();
  if (!inlay_read_abi_struct(static_cast<const InlayPortalGtkOptions *>(ud), &opts) || !opts.parent_gtk_widget)
    return nullptr;
  auto *p = static_cast<GtkPortal *>(std::calloc(1u, sizeof(GtkPortal)));
  if (!p) return nullptr;
  p->parent = static_cast<GtkWidget *>(opts.parent_gtk_widget);
  if (opts.user_data_path.chars && opts.user_data_path.length > 0u) {
    char *base = static_cast<char *>(std::malloc(size_t(opts.user_data_path.length) + 1u));
    char *cache = static_cast<char *>(std::malloc(size_t(opts.user_data_path.length) + 8u));
    if (base && cache) {
      std::memcpy(base, opts.user_data_path.chars, opts.user_data_path.length);
      base[opts.user_data_path.length] = '\0';
      std::memcpy(cache, opts.user_data_path.chars, opts.user_data_path.length);
      std::memcpy(cache + opts.user_data_path.length, "/cache", 7u);
      WebKitNetworkSession *sess = webkit_network_session_new(base, cache);
      if (sess) {
        p->webview = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "network-session", sess, nullptr));
        g_object_unref(sess);
      }
    }
    std::free(base);
    std::free(cache);
  }
  if (!p->webview) p->webview = WEBKIT_WEB_VIEW(webkit_web_view_new());
  if (!p->webview) { std::free(p); return nullptr; }
  g_object_ref_sink(p->webview);
  if (opts.transparent_background) {
    const GdkRGBA clear = {0.0, 0.0, 0.0, 0.0};
    webkit_web_view_set_background_color(p->webview, &clear);
  }
  gtk_widget_set_size_request(GTK_WIDGET(p->webview), static_cast<int>(w), static_cast<int>(h));
  g_signal_connect(p->webview, "decide-policy", G_CALLBACK(on_decide_policy), p);
  g_signal_connect(p->webview, "load-changed", G_CALLBACK(on_load_changed), p);
  g_signal_connect(p->webview, "permission-request", G_CALLBACK(on_permission_request), p);
  if (WebKitUserContentManager *ucm = webkit_web_view_get_user_content_manager(p->webview)) {
    webkit_user_content_manager_register_script_message_handler(ucm, "inlay", nullptr);
    g_signal_connect(ucm, "script-message-received::inlay", G_CALLBACK(on_script_message), p);
    if (WebKitUserScript *bridge = webkit_user_script_new(
            kGtkBridgeInitScript, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
            WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr)) {
      webkit_user_content_manager_add_script(ucm, bridge);
      webkit_user_script_unref(bridge);
    }
  }
  if (GTK_IS_FIXED(p->parent)) {
    p->clip_box = gtk_fixed_new();
    g_object_ref_sink(p->clip_box);
    gtk_widget_set_overflow(p->clip_box, GTK_OVERFLOW_HIDDEN);
    gtk_fixed_put(GTK_FIXED(p->clip_box), GTK_WIDGET(p->webview), 0.0, 0.0);
    gtk_fixed_put(GTK_FIXED(p->parent), p->clip_box, 0.0, 0.0);
  }
  return p;
}
void gtk_destroy(void *b) {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p) return;
  p->closed = true;
  if (p->webview) {
    if (WebKitUserContentManager *ucm = webkit_web_view_get_user_content_manager(p->webview)) {
      g_signal_handlers_disconnect_by_data(ucm, p);
      webkit_user_content_manager_unregister_script_message_handler(ucm, "inlay", nullptr);
    }
    g_signal_handlers_disconnect_by_data(p->webview, p);
    if (p->clip_box) {
      gtk_fixed_remove(GTK_FIXED(p->clip_box), GTK_WIDGET(p->webview));
      if (p->parent && GTK_IS_FIXED(p->parent)) {
        gtk_fixed_remove(GTK_FIXED(p->parent), p->clip_box);
      }
      g_object_unref(p->clip_box);
      p->clip_box = nullptr;
    } else if (p->parent && GTK_IS_FIXED(p->parent)) {
      gtk_fixed_remove(GTK_FIXED(p->parent), GTK_WIDGET(p->webview));
    }
    g_object_unref(p->webview);
    p->webview = nullptr;
  }
  std::free(p);
}
bool gtk_load_url(void *b, EtchStr s) {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || !p->webview || !s.chars || !s.length) return false;
  char *z = static_cast<char *>(std::malloc(size_t(s.length) + 1u));
  if (!z) return false;
  std::memcpy(z, s.chars, s.length); z[s.length] = '\0';
  webkit_web_view_load_uri(p->webview, z);
  std::free(z);
  return true;
}
bool gtk_load_html(void *b, EtchStr s) {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || !p->webview || !s.chars) return false;
  char *z = static_cast<char *>(std::malloc(size_t(s.length) + 1u));
  if (!z) return false;
  std::memcpy(z, s.chars, s.length); z[s.length] = '\0';
  webkit_web_view_load_html(p->webview, z, nullptr);
  std::free(z);
  return true;
}
bool gtk_resize(void *, uint32_t, uint32_t) { return true; }
uint32_t gtk_poll(void *, InlayPortalDirtyRect *, uint32_t) { return 0u; }
void gtk_ack(void *, bool) {}
void gtk_bounds(void *b, EtchRect r, EtchRect clip) {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || !p->webview) return;
  const float ix0 = r.x > clip.x ? r.x : clip.x;
  const float iy0 = r.y > clip.y ? r.y : clip.y;
  const float ix1 = (r.x + r.w) < (clip.x + clip.w) ? (r.x + r.w) : (clip.x + clip.w);
  const float iy1 = (r.y + r.h) < (clip.y + clip.h) ? (r.y + r.h) : (clip.y + clip.h);
  const float iw = ix1 - ix0;
  const float ih = iy1 - iy0;
  const bool vis = iw > 0.f && ih > 0.f && r.w > 0.f && r.h > 0.f;
  if (p->clip_box) {
    gtk_widget_set_visible(p->clip_box, vis ? TRUE : FALSE);
    if (vis && p->parent && GTK_IS_FIXED(p->parent)) {
      gtk_fixed_move(GTK_FIXED(p->parent), p->clip_box, ix0, iy0);
      gtk_widget_set_size_request(p->clip_box, static_cast<int>(iw), static_cast<int>(ih));
      gtk_fixed_move(GTK_FIXED(p->clip_box), GTK_WIDGET(p->webview), r.x - ix0, r.y - iy0);
      gtk_widget_set_size_request(GTK_WIDGET(p->webview), static_cast<int>(r.w), static_cast<int>(r.h));
    }
  } else {
    gtk_widget_set_visible(GTK_WIDGET(p->webview), vis ? TRUE : FALSE);
  }
}
const InlayPortalBackendVTable gtk_api = {
    gtk_create, gtk_destroy, gtk_load_url, gtk_load_html, gtk_resize,
    gtk_poll, nullptr, nullptr, nullptr, nullptr,
    nullptr, gtk_bounds, gtk_ack, nullptr};
} // namespace

bool inlay_portal_gtk_can_navigate(void *b, bool forward) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview) return false;
  return forward ? (webkit_web_view_can_go_forward(p->webview) != FALSE)
                 : (webkit_web_view_can_go_back(p->webview) != FALSE);
}
bool inlay_portal_gtk_nav_action(void *b, int action) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview) return false;
  if (action == 0) { webkit_web_view_go_back(p->webview); return true; }
  if (action == 1) { webkit_web_view_go_forward(p->webview); return true; }
  if (action == 2) { webkit_web_view_reload(p->webview); return true; }
  return false;
}
bool inlay_portal_gtk_post_message(void *b, EtchStr msg) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview || !msg.chars || !msg.length) return false;
  static constexpr char kPrefix[] = "window.dispatchEvent(new MessageEvent('message',{data:JSON.parse(\"";
  static constexpr char kSuffix[] = "\")}));";
  const size_t cap = (sizeof(kPrefix) - 1u) + size_t(msg.length) * 6u + (sizeof(kSuffix) - 1u) + 1u;
  char *buf = static_cast<char *>(std::malloc(cap));
  if (!buf) return false;
  size_t pos = 0u;
  std::memcpy(buf + pos, kPrefix, sizeof(kPrefix) - 1u);
  pos += sizeof(kPrefix) - 1u;
  static constexpr char kHex[] = "0123456789abcdef";
  for (uint32_t i = 0u; i < msg.length; ++i) {
    const unsigned char c = static_cast<unsigned char>(msg.chars[i]);
    if (c == '"' || c == '\\') { buf[pos++] = '\\'; buf[pos++] = static_cast<char>(c); }
    else if (c == '\b') { buf[pos++] = '\\'; buf[pos++] = 'b'; }
    else if (c == '\f') { buf[pos++] = '\\'; buf[pos++] = 'f'; }
    else if (c == '\n') { buf[pos++] = '\\'; buf[pos++] = 'n'; }
    else if (c == '\r') { buf[pos++] = '\\'; buf[pos++] = 'r'; }
    else if (c == '\t') { buf[pos++] = '\\'; buf[pos++] = 't'; }
    else if (c < 0x20u) {
      buf[pos++] = '\\'; buf[pos++] = 'u'; buf[pos++] = '0'; buf[pos++] = '0';
      buf[pos++] = kHex[(c >> 4u) & 0xFu]; buf[pos++] = kHex[c & 0xFu];
    } else if (c == 0xE2u && i + 2u < msg.length &&
               static_cast<unsigned char>(msg.chars[i + 1u]) == 0x80u &&
               (static_cast<unsigned char>(msg.chars[i + 2u]) == 0xA8u ||
                static_cast<unsigned char>(msg.chars[i + 2u]) == 0xA9u)) {
      buf[pos++] = '\\'; buf[pos++] = 'u'; buf[pos++] = '2'; buf[pos++] = '0'; buf[pos++] = '2';
      buf[pos++] = (static_cast<unsigned char>(msg.chars[i + 2u]) == 0xA8u) ? '8' : '9';
      i += 2u;
    } else {
      buf[pos++] = static_cast<char>(c);
    }
  }
  std::memcpy(buf + pos, kSuffix, sizeof(kSuffix) - 1u);
  pos += sizeof(kSuffix) - 1u;
  buf[pos] = '\0';
  webkit_web_view_evaluate_javascript(p->webview, buf, static_cast<gssize>(pos),
                                      nullptr, nullptr, nullptr, nullptr, nullptr);
  std::free(buf);
  return true;
}
bool inlay_portal_gtk_eval_script(void *b, EtchStr s) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview || !s.chars || !s.length) return false;
  webkit_web_view_evaluate_javascript(p->webview, s.chars, static_cast<gssize>(s.length), nullptr, nullptr, nullptr, nullptr, nullptr);
  return true;
}
bool inlay_portal_gtk_add_init_script(void *b, EtchStr s) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview || !s.chars || !s.length) return false;
  char *z = static_cast<char *>(std::malloc(size_t(s.length) + 1u));
  if (!z) return false;
  std::memcpy(z, s.chars, s.length); z[s.length] = '\0';
  WebKitUserScript *us = webkit_user_script_new(z, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
      WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr);
  WebKitUserContentManager *ucm = webkit_web_view_get_user_content_manager(p->webview);
  if (ucm && us) webkit_user_content_manager_add_script(ucm, us);
  if (us) webkit_user_script_unref(us);
  std::free(z);
  return true;
}
bool inlay_portal_gtk_set_zoom(void *b, float z) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview || !std::isfinite(z) || z <= 0.f) return false;
  webkit_web_view_set_zoom_level(p->webview, static_cast<gdouble>(z));
  return true;
}
bool inlay_portal_gtk_open_devtools(void *b) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (!p || p->closed || !p->webview) return false;
  WebKitSettings *st = webkit_web_view_get_settings(p->webview);
  if (st) webkit_settings_set_enable_developer_extras(st, TRUE);
  WebKitWebInspector *insp = webkit_web_view_get_inspector(p->webview);
  if (insp) webkit_web_inspector_show(insp);
  return insp != nullptr;
}
void inlay_portal_gtk_set_hooks(void *b, const InlayPortalHostHooks *hooks) noexcept {
  auto *p = static_cast<GtkPortal *>(b);
  if (p) p->hooks = hooks ? *hooks : InlayPortalHostHooks{};
}
extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_gtk_backend(void) {
  return &gtk_api;
}
#else
struct InlayPortalHostHooks;
bool inlay_portal_gtk_can_navigate(void *, bool) noexcept { return false; }
bool inlay_portal_gtk_nav_action(void *, int) noexcept { return false; }
bool inlay_portal_gtk_post_message(void *, EtchStr) noexcept { return false; }
bool inlay_portal_gtk_eval_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_gtk_add_init_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_gtk_set_zoom(void *, float) noexcept { return false; }
bool inlay_portal_gtk_open_devtools(void *) noexcept { return false; }
void inlay_portal_gtk_set_hooks(void *, const InlayPortalHostHooks *) noexcept {}
extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_gtk_backend(void) {
  return nullptr;
}
#endif
