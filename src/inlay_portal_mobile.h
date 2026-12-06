#pragma once
#include <inlay/inlay_c.h>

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

bool inlay_portal_ios_nav_action(void *, int) noexcept;
bool inlay_portal_ios_can_navigate(void *, bool) noexcept;
bool inlay_portal_ios_eval_script(void *, EtchStr) noexcept;
bool inlay_portal_ios_add_init_script(void *, EtchStr) noexcept;
bool inlay_portal_ios_post_message(void *, EtchStr) noexcept;
bool inlay_portal_ios_set_zoom(void *, float) noexcept;
void inlay_portal_ios_set_hooks(void *, const InlayPortalHostHooks *) noexcept;

bool inlay_portal_android_nav_action(void *, int) noexcept;
bool inlay_portal_android_can_navigate(void *, bool) noexcept;
bool inlay_portal_android_eval_script(void *, EtchStr) noexcept;
bool inlay_portal_android_add_init_script(void *, EtchStr) noexcept;
bool inlay_portal_android_post_message(void *, EtchStr) noexcept;
bool inlay_portal_android_set_zoom(void *, float) noexcept;
void inlay_portal_android_set_hooks(void *, const InlayPortalHostHooks *) noexcept;

bool inlay_portal_is_external_url_allowed(EtchStr url) noexcept;
bool inlay_portal_open_external_url(EtchStr url) noexcept;
