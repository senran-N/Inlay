#include "inlay_portal_mobile.h"

bool inlay_portal_ios_nav_action(void *, int) noexcept { return false; }
bool inlay_portal_ios_can_navigate(void *, bool) noexcept { return false; }
bool inlay_portal_ios_eval_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_ios_add_init_script(void *, EtchStr) noexcept { return false; }
bool inlay_portal_ios_post_message(void *, EtchStr) noexcept { return false; }
bool inlay_portal_ios_set_zoom(void *, float) noexcept { return false; }
void inlay_portal_ios_set_hooks(void *, const InlayPortalHostHooks *) noexcept {}
extern "C" INLAY_API const InlayPortalBackendVTable *inlay_portal_ios_backend(void) {
  return nullptr;
}
