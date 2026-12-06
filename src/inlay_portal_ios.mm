#include "inlay_internal.h"
#include "inlay_portal_mobile.h"
#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>
#import <QuartzCore/QuartzCore.h>
#include <cstring>

namespace {
NSString *ios_text(EtchStr s) {
  return [[NSString alloc] initWithBytes:s.chars length:s.length encoding:NSUTF8StringEncoding];
}

EtchStr ios_utf8(NSString *text) {
  const char *bytes = text.UTF8String;
  return bytes ? EtchStr{bytes, static_cast<uint32_t>(std::strlen(bytes)), false} : EtchStr{};
}

UIView *portal_parent(void *opaque) {
  UIView *view = (__bridge UIView *)opaque;
  if (view) {
    if ([view isKindOfClass:[UIWindow class]]) return ((UIWindow *)view).rootViewController.view;
    return view;
  }
  if (@available(iOS 13.0, *)) {
    for (UIScene *scene in UIApplication.sharedApplication.connectedScenes) {
      if (![scene isKindOfClass:[UIWindowScene class]] ||
          scene.activationState == UISceneActivationStateUnattached ||
          scene.activationState == UISceneActivationStateBackground) continue;
      for (UIWindow *window in ((UIWindowScene *)scene).windows) {
        if (window.isKeyWindow) return window.rootViewController.view;
      }
    }
  } else {
    return UIApplication.sharedApplication.keyWindow.rootViewController.view;
  }
  return nil;
}
}

@interface InlayIosPortal : NSObject <WKNavigationDelegate, WKUIDelegate, WKScriptMessageHandler> {
@public
  InlayPortalHostHooks hooks;
}
@property(nonatomic, strong) UIView *clipView;
@property(nonatomic, strong) WKWebView *webView;
@end

@implementation InlayIosPortal
- (void)webView:(WKWebView *)webView decidePolicyForNavigationAction:(WKNavigationAction *)action
decisionHandler:(void (^)(WKNavigationActionPolicy))handler {
  (void)webView;
  NSString *url = action.request.URL.absoluteString;
  const EtchStr urlUtf8 = ios_utf8(url);
  const auto decision = hooks.on_nav_check
      ? hooks.on_nav_check(hooks.ctx, urlUtf8, action.targetFrame == nil)
      : INLAY_PORTAL_NAV_ALLOW;
  if (decision == INLAY_PORTAL_NAV_OPEN_EXTERNAL && inlay_portal_is_external_url_allowed(urlUtf8)) {
    NSURL *extUrl = url ? [NSURL URLWithString:url] : nil;
    if (extUrl) [UIApplication.sharedApplication openURL:extUrl options:@{} completionHandler:nil];
  }
  handler(decision == INLAY_PORTAL_NAV_ALLOW ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}
- (WKWebView *)webView:(WKWebView *)webView createWebViewWithConfiguration:(WKWebViewConfiguration *)config
  forNavigationAction:(WKNavigationAction *)action windowFeatures:(WKWindowFeatures *)features {
  (void)config; (void)features;
  if (!action.targetFrame) [webView loadRequest:action.request];
  return nil;
}
- (void)webView:(WKWebView *)webView didStartProvisionalNavigation:(WKNavigation *)nav {
  (void)webView; (void)nav;
  if (hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, true);
}
- (void)webView:(WKWebView *)webView didCommitNavigation:(WKNavigation *)nav {
  (void)nav;
  NSString *url = webView.URL.absoluteString;
  if (hooks.on_source_changed) hooks.on_source_changed(hooks.ctx, ios_utf8(url));
}
- (void)webView:(WKWebView *)webView didFinishNavigation:(WKNavigation *)nav {
  (void)nav;
  NSString *title = webView.title;
  if (hooks.on_title_changed) hooks.on_title_changed(hooks.ctx, ios_utf8(title));
  if (hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, false);
}
- (void)webView:(WKWebView *)webView didFailNavigation:(WKNavigation *)nav withError:(NSError *)error {
  (void)webView; (void)nav; (void)error;
  if (hooks.on_loading_changed) hooks.on_loading_changed(hooks.ctx, false);
}
- (void)webView:(WKWebView *)webView didFailProvisionalNavigation:(WKNavigation *)nav withError:(NSError *)error {
  [self webView:webView didFailNavigation:nav withError:error];
}
- (void)webView:(WKWebView *)webView requestMediaCapturePermissionForOrigin:(WKSecurityOrigin *)origin
initiatedByFrame:(WKFrameInfo *)frame type:(WKMediaCaptureType)type
decisionHandler:(void (^)(WKPermissionDecision))handler API_AVAILABLE(ios(15.0)) {
  (void)webView; (void)frame;
  NSString *url = origin.port > 0
      ? [NSString stringWithFormat:@"%@://%@:%ld", origin.protocol, origin.host, static_cast<long>(origin.port)]
      : [NSString stringWithFormat:@"%@://%@", origin.protocol, origin.host];
  const EtchStr kind = type == WKMediaCaptureTypeCamera ? ETCH_STR_LIT("camera") :
                       type == WKMediaCaptureTypeMicrophone ? ETCH_STR_LIT("microphone") :
                       ETCH_STR_LIT("camera+microphone");
  const bool allow = hooks.on_perm_check && hooks.on_perm_check(hooks.ctx, ios_utf8(url), kind);
  handler(allow ? WKPermissionDecisionGrant : WKPermissionDecisionDeny);
}
- (void)userContentController:(WKUserContentController *)controller didReceiveScriptMessage:(WKScriptMessage *)message {
  (void)controller;
  if (!hooks.on_web_message) return;
  NSString *text = nil;
  if ([message.body isKindOfClass:[NSString class]]) {
    text = (NSString *)message.body;
  } else if (@available(iOS 13.0, *)) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:message.body options:NSJSONWritingFragmentsAllowed error:nullptr];
    if (data) text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
  } else {
    text = [message.body description];
  }
  if (text) hooks.on_web_message(hooks.ctx, ios_utf8(text));
}
@end

namespace {
InlayIosPortal *ios_portal(void *p) { return (__bridge InlayIosPortal *)p; }

void *ios_create(void *user, uint32_t width, uint32_t height) {
  if (!NSThread.isMainThread) return nullptr;
  InlayPortalIosOptions opts = inlay_portal_ios_options_default();
  if (user && !inlay_read_abi_struct(static_cast<const InlayPortalIosOptions *>(user), &opts)) return nullptr;
  UIView *parent = portal_parent(opts.parent_uiview);
  if (!parent) return nullptr;

  InlayIosPortal *p = [[InlayIosPortal alloc] init];
  WKWebViewConfiguration *config = [[WKWebViewConfiguration alloc] init];
  config.allowsInlineMediaPlayback = opts.allows_inline_media_playback;
  [config.userContentController addScriptMessageHandler:p name:@"inlay"];
  WKUserScript *bridge = [[WKUserScript alloc]
      initWithSource:@"window.__inlayPostMessage=function(m){var s=typeof m==='string'?m:JSON.stringify(m);window.webkit.messageHandlers.inlay.postMessage(s);};"
       injectionTime:WKUserScriptInjectionTimeAtDocumentStart
    forMainFrameOnly:NO];
  [config.userContentController addUserScript:bridge];
  p.clipView = [[UIView alloc] initWithFrame:CGRectZero];
  p.clipView.clipsToBounds = YES;
  p.clipView.hidden = YES;
  p.webView = [[WKWebView alloc] initWithFrame:CGRectMake(0, 0, width, height) configuration:config];
  p.webView.navigationDelegate = p;
  p.webView.UIDelegate = p;
  if (opts.transparent_background) {
    p.webView.opaque = NO;
    p.webView.backgroundColor = UIColor.clearColor;
    p.webView.scrollView.backgroundColor = UIColor.clearColor;
  }
  [p.clipView addSubview:p.webView];
  [parent insertSubview:p.clipView atIndex:0];
  return (__bridge_retained void *)p;
}

void ios_destroy(void *backend) {
  InlayIosPortal *p = (__bridge_transfer InlayIosPortal *)backend;
  [p.webView.configuration.userContentController removeScriptMessageHandlerForName:@"inlay"];
  p.webView.navigationDelegate = nil;
  p.webView.UIDelegate = nil;
  [p.webView stopLoading];
  [p.clipView removeFromSuperview];
}

bool ios_load_url(void *backend, EtchStr url) {
  NSString *text = ios_text(url);
  NSURL *target = text ? [NSURL URLWithString:text] : nil;
  return target && [ios_portal(backend).webView loadRequest:[NSURLRequest requestWithURL:target]];
}

bool ios_load_html(void *backend, EtchStr html) {
  NSString *text = ios_text(html);
  return text && [ios_portal(backend).webView loadHTMLString:text baseURL:nil];
}

void ios_bounds(void *backend, EtchRect r, EtchRect clip) {
  InlayIosPortal *p = ios_portal(backend);
  const bool visible = clip.w > 0.f && clip.h > 0.f && r.w > 0.f && r.h > 0.f;
  p.clipView.hidden = !visible;
  if (!visible) return;
  p.clipView.frame = CGRectMake(clip.x, clip.y, clip.w, clip.h);
  p.webView.frame = CGRectMake(r.x - clip.x, r.y - clip.y, r.w, r.h);
}

void ios_radius(void *backend, float radius) {
  CALayer *layer = ios_portal(backend).webView.layer;
  layer.cornerRadius = radius;
  layer.masksToBounds = YES;
}

bool ios_resize(void *, uint32_t, uint32_t) { return true; }
uint32_t ios_poll(void *, InlayPortalDirtyRect *, uint32_t) { return 0u; }
void ios_ack(void *, bool) {}
const InlayPortalBackendVTable ios_api = {
    ios_create, ios_destroy, ios_load_url, ios_load_html, ios_resize, ios_poll,
    nullptr, nullptr, nullptr, nullptr, nullptr, ios_bounds, ios_ack, ios_radius};
}

bool inlay_portal_ios_can_navigate(void *backend, bool forward) noexcept {
  WKWebView *web = ios_portal(backend).webView;
  return forward ? web.canGoForward : web.canGoBack;
}

bool inlay_portal_ios_nav_action(void *backend, int action) noexcept {
  WKWebView *web = ios_portal(backend).webView;
  switch (action) {
  case 0: return [web goBack] != nil;
  case 1: return [web goForward] != nil;
  case 2: return [web reload] != nil;
  default: return false;
  }
}

bool inlay_portal_ios_eval_script(void *backend, EtchStr script) noexcept {
  NSString *text = ios_text(script);
  if (!text) return false;
  [ios_portal(backend).webView evaluateJavaScript:text completionHandler:nil];
  return true;
}

bool inlay_portal_ios_add_init_script(void *backend, EtchStr script) noexcept {
  NSString *text = ios_text(script);
  if (!text) return false;
  WKUserScript *init = [[WKUserScript alloc] initWithSource:text
      injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:NO];
  [ios_portal(backend).webView.configuration.userContentController addUserScript:init];
  return true;
}

bool inlay_portal_ios_post_message(void *backend, EtchStr message) noexcept {
  NSString *text = ios_text(message);
  if (!text) return false;
  NSData *array = [NSJSONSerialization dataWithJSONObject:@[text] options:0 error:nullptr];
  if (!array) return false;
  NSString *argument = [[NSString alloc] initWithData:array encoding:NSUTF8StringEncoding];
  NSString *script = [NSString stringWithFormat:
      @"window.dispatchEvent(new MessageEvent('message',{data:JSON.parse(%@[0])}))", argument];
  [ios_portal(backend).webView evaluateJavaScript:script completionHandler:nil];
  return true;
}

bool inlay_portal_ios_set_zoom(void *backend, float zoom) noexcept {
  if (@available(iOS 14.0, *)) {
    ios_portal(backend).webView.pageZoom = zoom;
    return true;
  }
  return false;
}

void inlay_portal_ios_set_hooks(void *backend, const InlayPortalHostHooks *hooks) noexcept {
  ios_portal(backend)->hooks = hooks ? *hooks : InlayPortalHostHooks{};
}

extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_ios_backend(void) {
  return &ios_api;
}
