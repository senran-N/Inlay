// Native macOS WKWebView underlay portal backend (compiled with -fobjc-arc).
// Compiled as Objective-C++ when INLAY_ENABLE_PORTAL_MACOS=ON on Apple platforms;
// non-Apple builds compile src/inlay_portal_macos_stub.cpp instead.
#include "inlay_internal.h"
#if defined(__APPLE__) && defined(INLAY_ENABLE_PORTAL_MACOS) && INLAY_ENABLE_PORTAL_MACOS
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

struct InlayPortalHostHooks {
  InlayPortalNavDecision (*on_nav_check)(void *ctx, EtchStr url, bool is_new_window) noexcept;
  void (*on_web_message)(void *ctx, EtchStr msg) noexcept;
  bool (*on_perm_check)(void *ctx, EtchStr origin, EtchStr perm_kind) noexcept;
  void (*on_title_changed)(void *ctx, EtchStr title) noexcept;
  void (*on_loading_changed)(void *ctx, bool is_loading) noexcept;
  void (*on_source_changed)(void *ctx, EtchStr url) noexcept;
  void (*on_favicon_changed)(void *ctx, EtchStr favicon_url) noexcept;
  void *ctx;
};

namespace {
NSString *mac_text(EtchStr s) {
  return [[NSString alloc] initWithBytes:s.chars length:s.length encoding:NSUTF8StringEncoding];
}

EtchStr mac_utf8(NSString *text) {
  const char *bytes = text.UTF8String;
  return bytes ? EtchStr{bytes, static_cast<uint32_t>(std::strlen(bytes)), false} : EtchStr{};
}
} // namespace

@interface InlayMacPortal : NSObject <WKNavigationDelegate, WKUIDelegate, WKScriptMessageHandler> {
@public
  InlayPortalHostHooks hooks;
  float zoom_factor;
  float radius_logical;
  bool closed;
}
@property(nonatomic, weak) NSView *parentView;
@property(nonatomic, strong) WKWebView *webView;
@end

@implementation InlayMacPortal
- (void)webView:(WKWebView *)webView decidePolicyForNavigationAction:(WKNavigationAction *)action
decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
  (void)webView;
  if (closed || !hooks.on_nav_check) {
    decisionHandler(WKNavigationActionPolicyAllow);
    return;
  }
  NSString *urlStr = action.request.URL.absoluteString ?: @"";
  const bool isNew = (action.targetFrame == nil);
  const InlayPortalNavDecision d = hooks.on_nav_check(hooks.ctx, mac_utf8(urlStr), isNew);
  decisionHandler(d == INLAY_PORTAL_NAV_ALLOW ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}

- (void)webView:(WKWebView *)webView didStartProvisionalNavigation:(WKNavigation *)nav {
  (void)webView; (void)nav;
  if (!closed && hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, true);
}

- (void)webView:(WKWebView *)webView didCommitNavigation:(WKNavigation *)nav {
  (void)nav;
  if (closed) return;
  if (hooks.on_source_changed && webView.URL.absoluteString) {
    hooks.on_source_changed(hooks.ctx, mac_utf8(webView.URL.absoluteString));
  }
}

- (void)webView:(WKWebView *)webView didFinishNavigation:(WKNavigation *)nav {
  (void)nav;
  if (closed) return;
  if (hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, false);
  if (hooks.on_title_changed && webView.title) {
    hooks.on_title_changed(hooks.ctx, mac_utf8(webView.title));
  }
  if (hooks.on_source_changed && webView.URL.absoluteString) {
    hooks.on_source_changed(hooks.ctx, mac_utf8(webView.URL.absoluteString));
  }
  if (hooks.on_favicon_changed) {
    __weak InlayMacPortal *weakSelf = self;
    [webView evaluateJavaScript:@"(function(){var l=document.querySelector('link[rel*=\"icon\"]');return l&&l.href?l.href:'';})()"
              completionHandler:^(id res, NSError *err) {
                (void)err;
                InlayMacPortal *strongSelf = weakSelf;
                if (!strongSelf || strongSelf->closed || !strongSelf->hooks.on_favicon_changed) return;
                if ([res isKindOfClass:[NSString class]] && ((NSString *)res).length > 0) {
                  strongSelf->hooks.on_favicon_changed(strongSelf->hooks.ctx, mac_utf8((NSString *)res));
                }
              }];
  }
}

- (void)webView:(WKWebView *)webView didFailNavigation:(WKNavigation *)nav withError:(NSError *)error {
  (void)webView; (void)nav; (void)error;
  if (!closed && hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, false);
}

- (void)webView:(WKWebView *)webView didFailProvisionalNavigation:(WKNavigation *)nav withError:(NSError *)error {
  [self webView:webView didFailNavigation:nav withError:error];
}

- (void)webView:(WKWebView *)webView requestMediaCapturePermissionForOrigin:(WKSecurityOrigin *)origin
initiatedByFrame:(WKFrameInfo *)frame type:(WKMediaCaptureType)type
decisionHandler:(void (^)(WKPermissionDecision))decisionHandler API_AVAILABLE(macos(12.0)) {
  (void)webView; (void)frame;
  if (closed || !hooks.on_perm_check) {
    decisionHandler(WKPermissionDecisionPrompt);
    return;
  }
  NSString *origStr = origin.port > 0
      ? [NSString stringWithFormat:@"%@://%@:%ld", origin.protocol ?: @"", origin.host ?: @"", static_cast<long>(origin.port)]
      : [NSString stringWithFormat:@"%@://%@", origin.protocol ?: @"", origin.host ?: @""];
  const char *kind = (type == WKMediaCaptureTypeCamera) ? "camera"
                   : (type == WKMediaCaptureTypeMicrophone) ? "microphone" : "camera+microphone";
  const bool allow = hooks.on_perm_check(hooks.ctx, mac_utf8(origStr),
                                         {kind, static_cast<uint32_t>(std::strlen(kind)), true});
  decisionHandler(allow ? WKPermissionDecisionGrant : WKPermissionDecisionDeny);
}

- (void)userContentController:(WKUserContentController *)ctrl didReceiveScriptMessage:(WKScriptMessage *)message {
  (void)ctrl;
  if (closed || !hooks.on_web_message) return;
  NSString *text = nil;
  if ([message.body isKindOfClass:[NSString class]]) {
    text = (NSString *)message.body;
  } else if (@available(macOS 10.15, *)) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:message.body options:NSJSONWritingFragmentsAllowed error:nullptr];
    if (data) text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
  } else {
    text = [message.body description];
  }
  if (text) hooks.on_web_message(hooks.ctx, mac_utf8(text));
}
@end

namespace {
InlayMacPortal *mac_portal(void *b) { return (__bridge InlayMacPortal *)b; }

void *mac_create(void *ud, uint32_t w, uint32_t h) {
  if (!ud) return nullptr;
  InlayPortalMacOSOptions opts = inlay_portal_macos_options_default();
  if (!inlay_read_abi_struct(static_cast<const InlayPortalMacOSOptions *>(ud), &opts) || !opts.parent_nsview)
    return nullptr;
  NSView *parent = (__bridge NSView *)opts.parent_nsview;
  InlayMacPortal *p = [[InlayMacPortal alloc] init];
  if (!p) return nullptr;
  p.parentView = parent;
  p->zoom_factor = 1.0f;
  p->radius_logical = 0.0f;
  p->closed = false;

  WKWebViewConfiguration *cfg = [[WKWebViewConfiguration alloc] init];
  [cfg.userContentController addScriptMessageHandler:p name:@"inlay"];
  WKUserScript *bridge = [[WKUserScript alloc]
      initWithSource:@"window.__inlayPostMessage=function(m){var s=typeof m==='string'?m:JSON.stringify(m);window.webkit.messageHandlers.inlay.postMessage(s);};"
       injectionTime:WKUserScriptInjectionTimeAtDocumentStart
    forMainFrameOnly:NO];
  [cfg.userContentController addUserScript:bridge];
  if (@available(macOS 10.11, *)) {
    [cfg.preferences setValue:@YES forKey:@"developerExtrasEnabled"];
  }
  p.webView = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, w, h) configuration:cfg];
  p.webView.navigationDelegate = p;
  p.webView.UIDelegate = p;
  p.webView.wantsLayer = YES;
  if (opts.transparent_background) [p.webView setValue:@NO forKey:@"drawsBackground"];
  [parent addSubview:p.webView positioned:NSWindowBelow relativeTo:nil];
  return (__bridge_retained void *)p;
}

void mac_destroy(void *b) {
  if (!b) return;
  InlayMacPortal *p = (__bridge_transfer InlayMacPortal *)b;
  p->closed = true;
  if (p.webView) {
    [p.webView.configuration.userContentController removeScriptMessageHandlerForName:@"inlay"];
    p.webView.navigationDelegate = nil;
    p.webView.UIDelegate = nil;
    [p.webView stopLoading];
    [p.webView removeFromSuperview];
    p.webView = nil;
  }
}

bool mac_load_url(void *b, EtchStr s) {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView || !s.chars || !s.length) return false;
  NSString *ns = mac_text(s);
  NSURL *url = ns ? [NSURL URLWithString:ns] : nil;
  if (!url) return false;
  [p.webView loadRequest:[NSURLRequest requestWithURL:url]];
  return true;
}

bool mac_load_html(void *b, EtchStr s) {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView || !s.chars) return false;
  NSString *ns = mac_text(s);
  if (!ns) return false;
  [p.webView loadHTMLString:ns baseURL:nil];
  return true;
}

bool mac_resize(void *, uint32_t, uint32_t) { return true; }
uint32_t mac_poll(void *, InlayPortalDirtyRect *, uint32_t) { return 0u; }
void mac_ack(void *, bool) {}

void mac_bounds(void *b, EtchRect r, EtchRect clip) {
  InlayMacPortal *p = mac_portal(b);
  NSView *parent = p ? p.parentView : nil;
  if (!p || !p.webView || !parent) return;
  const BOOL vis = (clip.w > 0.f && clip.h > 0.f && r.w > 0.f && r.h > 0.f);
  p.webView.hidden = !vis;
  if (!vis) return;
  const CGFloat ph = parent.bounds.size.height;
  const CGFloat y = parent.isFlipped ? r.y : (ph - r.y - r.h);
  p.webView.frame = NSMakeRect(r.x, y, r.w, r.h);
  if (p.webView.layer) {
    p.webView.layer.cornerRadius = p->radius_logical;
    p.webView.layer.masksToBounds = (p->radius_logical > 0.f);
  }
}

void mac_radius(void *b, float rad) {
  InlayMacPortal *p = mac_portal(b);
  if (p) p->radius_logical = (std::isfinite(rad) && rad > 0.f) ? rad : 0.f;
}

const InlayPortalBackendVTable mac_api = {
    mac_create, mac_destroy, mac_load_url, mac_load_html, mac_resize,
    mac_poll, nullptr, nullptr, nullptr, nullptr,
    nullptr, mac_bounds, mac_ack, mac_radius};
} // namespace

bool inlay_portal_macos_can_navigate(void *b, bool forward) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView) return false;
  return forward ? p.webView.canGoForward : p.webView.canGoBack;
}

bool inlay_portal_macos_nav_action(void *b, int action) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView) return false;
  if (action == 0) return [p.webView goBack] != nil;
  if (action == 1) return [p.webView goForward] != nil;
  if (action == 2) return [p.webView reload] != nil;
  return false;
}

bool inlay_portal_macos_post_message(void *b, EtchStr msg) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView || !msg.chars || !msg.length) return false;
  NSString *text = mac_text(msg);
  if (!text) return false;
  NSData *array = [NSJSONSerialization dataWithJSONObject:@[text] options:0 error:nullptr];
  if (!array) return false;
  NSString *argument = [[NSString alloc] initWithData:array encoding:NSUTF8StringEncoding];
  NSString *script = [NSString stringWithFormat:
      @"window.dispatchEvent(new MessageEvent('message',{data:JSON.parse(%@[0])}))", argument];
  [p.webView evaluateJavaScript:script completionHandler:nil];
  return true;
}

bool inlay_portal_macos_eval_script(void *b, EtchStr s) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView || !s.chars || !s.length) return false;
  NSString *ns = mac_text(s);
  if (!ns) return false;
  [p.webView evaluateJavaScript:ns completionHandler:nil];
  return true;
}

bool inlay_portal_macos_add_init_script(void *b, EtchStr s) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView || !s.chars || !s.length) return false;
  NSString *ns = mac_text(s);
  if (!ns) return false;
  WKUserScript *us = [[WKUserScript alloc] initWithSource:ns
                                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                         forMainFrameOnly:NO];
  [p.webView.configuration.userContentController addUserScript:us];
  return true;
}

bool inlay_portal_macos_set_zoom(void *b, float z) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView || !std::isfinite(z) || z <= 0.f) return false;
  p->zoom_factor = z;
  if (@available(macOS 11.0, *)) {
    p.webView.pageZoom = z;
    return true;
  }
  return false;
}

bool inlay_portal_macos_open_devtools(void *b) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (!p || p->closed || !p.webView) return false;
  if (@available(macOS 13.3, *)) {
    p.webView.inspectable = YES;
  }
  [p.webView.configuration.preferences setValue:@YES forKey:@"developerExtrasEnabled"];
  return true;
}

void inlay_portal_macos_set_hooks(void *b, const InlayPortalHostHooks *hooks) noexcept {
  InlayMacPortal *p = mac_portal(b);
  if (p) p->hooks = hooks ? *hooks : InlayPortalHostHooks{};
}

extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_macos_backend(void) {
  return &mac_api;
}
#else
struct InlayPortalHostHooks;
bool inlay_portal_macos_can_navigate(void *, bool) noexcept { return false; }
bool inlay_portal_macos_nav_action(void *, int) noexcept { return false; }
bool inlay_portal_macos_post_message(void *, EtchStr) noexcept { return false; }
bool inlay_portal_macos_eval_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_macos_add_init_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_macos_set_zoom(void *, float) noexcept { return false; }
bool inlay_portal_macos_open_devtools(void *) noexcept { return false; }
void inlay_portal_macos_set_hooks(void *, const InlayPortalHostHooks *) noexcept {}
extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_macos_backend(void) {
  return nullptr;
}
#endif
