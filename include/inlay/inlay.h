#pragma once
#ifdef __cplusplus
#include <etch/etch.h>
#endif
#include "inlay_c.h"
namespace inlay {
using Portal=InlayPortal;
using PortalDesc=InlayPortalDesc;
using PortalViewDesc=InlayPortalViewDesc;
using PortalMode=InlayPortalMode;
using PortalDirtyRect=InlayPortalDirtyRect;
using PortalBackendVTable=InlayPortalBackendVTable;
using PortalStats=InlayPortalStats;
using PortalWebView2Options=InlayPortalWebView2Options;
using PortalMacOSOptions=InlayPortalMacOSOptions;
using PortalIosOptions=InlayPortalIosOptions;
using PortalAndroidOptions=InlayPortalAndroidOptions;
using PortalGtkOptions=InlayPortalGtkOptions;
using PortalFindResult=InlayPortalFindResult;
using Surface=InlaySurface;
using SurfaceDesc=InlaySurfaceDesc;
using SurfaceViewDesc=InlaySurfaceViewDesc;
using SurfaceStats=InlaySurfaceStats;
using UiKind=InlayUiKind;
using UiNode=InlayUiNode;
using ActionFn=InlayActionFn;
using AsyncActionEvent=InlayAsyncActionEvent;
using Inbox=InlayInbox;
using InboxDesc=InlayInboxDesc;
using InboxMessage=InlayInboxMessage;
using InboxStatus=InlayInboxStatus;
using SlotRenderFn=InlaySlotRenderFn;
using DiagramDesc=InlayDiagramDesc;
using DiagramNode=InlayDiagramNode;
using DiagramEdge=InlayDiagramEdge;
using DiagramResult=InlayDiagramResult;
using DiagramDiagnosticKind=InlayDiagramDiagnosticKind;
using DiagramDiagnosticFn=InlayDiagramDiagnosticFn;
using MathDesc=InlayMathDesc;
using MathResult=InlayMathResult;
using MathError=InlayMathError;
using Doc=InlayDoc;
using DocAnchor=InlayDocAnchor;
using DocStreamStatus=InlayDocStreamStatus;
using BlockKind=InlayBlockKind;
using AlertKind=InlayAlertKind;
using BlockFlags=InlayBlockFlags;
using Block=InlayBlock;
using DocConfig=InlayDocConfig;
using DocStyle=InlayDocStyle;
using DocViewDesc=InlayDocViewDesc;
using DocResult=InlayDocResult;
using DocSelection=InlayDocSelection;
using InlineKind=InlayInlineKind;
using InlineDecoratorFn=InlayInlineDecoratorFn;
using ImageResult=InlayImageResult;
using ImageResolverFn=InlayImageResolverFn;
using TaskToggleFn=InlayTaskToggleFn;
using CustomFenceEstimateFn=InlayCustomFenceEstimateFn;
using CustomFenceRenderFn=InlayCustomFenceRenderFn;
using CodeHeaderFn=InlayCodeHeaderFn;
using CodeHighlightToken=InlayCodeHighlightToken;
using CodeHighlightFn=InlayCodeHighlightFn;
using TerminalSnapshot=InlayTerminalSnapshot;
using TerminalReadFn=InlayTerminalReadFn;
using SlotMeasureFn=InlaySlotMeasureFn;
using ActionPermission=InlayActionPermission;
using ActionPolicy=InlayActionPolicy;
using ActionAuditFn=InlayActionAuditFn;
using Model=InlayModel;
using ModelRow=InlayModelRow;
using ModelReadFn=InlayModelReadFn;
using ModelChangeKind=InlayModelChangeKind;
using ModelChange=InlayModelChange;
using DocOutlineEntry=InlayDocOutlineEntry;
using ImageLoader=InlayImageLoader;
using ImageLoadStatus=InlayImageLoadStatus;
using ImageLoaderDesc=InlayImageLoaderDesc;
using PortalNavDecision=InlayPortalNavDecision;
using PortalNavFn=InlayPortalNavFn;
using PortalMessageFn=InlayPortalMessageFn;
using PortalPermissionFn=InlayPortalPermissionFn;
using PortalState=InlayPortalState;
using PortalStateChangeFn=InlayPortalStateChangeFn;
using PortalPolicy=InlayPortalPolicy;
using ConsoleLevel=InlayConsoleLevel;
using ConsoleFn=InlayConsoleFn;
using StorageGetFn=InlayStorageGetFn;
using StorageSetFn=InlayStorageSetFn;
using StorageRemoveFn=InlayStorageRemoveFn;
using I18n=InlayI18n;
using PluralCategory=InlayPluralCategory;
using I18nVar=InlayI18nVar;
using NumberStyle=InlayNumberStyle;
using NumberFormatDesc=InlayNumberFormatDesc;
using DateStyle=InlayDateStyle;
using DateFormatDesc=InlayDateFormatDesc;
using UiStringsDesc=InlayUiStringsDesc;

inline uint32_t abi_version() noexcept { return inlay_abi_version(); }
inline EtchContext* to_c_context(etch::Context* ctx) noexcept {
 return reinterpret_cast<EtchContext*>(ctx);
}
inline const EtchContext* to_c_context(const etch::Context* ctx) noexcept {
 return reinterpret_cast<const EtchContext*>(ctx);
}
inline DocConfig doc_config_default() noexcept { return inlay_doc_config_default(); }
inline DocStyle doc_style_default() noexcept { return inlay_doc_style_default(); }
inline DocViewDesc doc_view_desc_default() noexcept { return inlay_doc_view_desc_default(); }
inline SurfaceDesc surface_desc_default() noexcept { return inlay_surface_desc_default(); }
inline SurfaceViewDesc surface_view_desc_default() noexcept { return inlay_surface_view_desc_default(); }
inline PortalDesc portal_desc_default() noexcept { return inlay_portal_desc_default(); }
inline PortalViewDesc portal_view_desc_default() noexcept { return inlay_portal_view_desc_default(); }
inline PortalWebView2Options portal_webview2_options_default() noexcept { return inlay_portal_webview2_options_default(); }
inline InboxDesc inbox_desc_default() noexcept { return inlay_inbox_desc_default(); }
inline Inbox* create_inbox(const InboxDesc* desc=nullptr) noexcept { return inlay_inbox_create(desc); }
inline InboxStatus inbox_post(Inbox* inbox,uint32_t kind,uint32_t id,const void* payload,uint32_t size) noexcept {
 return inlay_inbox_post(inbox,kind,id,payload,size);
}
inline InboxStatus inbox_take(Inbox* inbox,InboxMessage* message,void* payload,uint32_t capacity) noexcept {
 return inlay_inbox_take(inbox,message,payload,capacity);
}
inline uint32_t inbox_pending(Inbox* inbox) noexcept { return inlay_inbox_pending(inbox); }
inline void inbox_close(Inbox* inbox) noexcept { inlay_inbox_close(inbox); }
inline void destroy_inbox(Inbox* inbox) noexcept { inlay_inbox_destroy(inbox); }
inline MathDesc math_desc_default() noexcept { return inlay_math_desc_default(); }
inline DiagramDesc diagram_desc_default() noexcept { return inlay_diagram_desc_default(); }
inline DiagramResult diagram_layout(EtchStr source,const DiagramDesc* desc) noexcept {
 return inlay_diagram_layout(source,desc);
}
inline DiagramResult diagram_view(EtchStr source,const DiagramDesc* desc) noexcept {
 return inlay_diagram_view(source,desc);
}
inline DocResult doc_view(Doc* doc,const DocViewDesc* desc) noexcept {
 return inlay_doc_view(doc,desc);
}
inline Doc* create_doc(etch::Context* ctx,const DocConfig* cfg=nullptr) noexcept {
 return inlay_doc_create(to_c_context(ctx),cfg);
}
inline Surface* create_surface(etch::Context* ctx,const SurfaceDesc* desc=nullptr) noexcept {
 return inlay_surface_create(to_c_context(ctx),desc);
}
inline Portal* create_portal(etch::Context* ctx,const PortalDesc* desc=nullptr) noexcept {
 return inlay_portal_create(to_c_context(ctx),desc);
}
inline DocStreamStatus doc_stream_status(const Doc* doc) noexcept {
 return inlay_doc_stream_status(doc);
}
inline bool doc_replace_utf8(Doc* doc,uint32_t begin,uint32_t end,EtchStr text) noexcept {
 return inlay_doc_replace_utf8(doc,begin,end,text);
}
inline uint32_t doc_revision(const Doc* doc) noexcept {
 return inlay_doc_revision(doc);
}
inline bool doc_set_anchor(Doc* doc,DocAnchor anchor) noexcept { return inlay_doc_set_anchor(doc,anchor); }
inline bool doc_get_anchor(const Doc* doc,uint64_t id,DocAnchor* out) noexcept { return inlay_doc_get_anchor(doc,id,out); }
inline bool doc_remove_anchor(Doc* doc,uint64_t id) noexcept { return inlay_doc_remove_anchor(doc,id); }
inline uint32_t doc_anchor_count(const Doc* doc) noexcept { return inlay_doc_anchor_count(doc); }
inline bool doc_anchor_at(const Doc* doc,uint32_t i,DocAnchor* out) noexcept { return inlay_doc_anchor_at(doc,i,out); }
inline bool doc_view_is_at_bottom(uint32_t view_id) noexcept {
 return inlay_doc_view_is_at_bottom(view_id);
}
inline void doc_view_scroll_to_bottom(uint32_t view_id,bool stop_momentum=true) noexcept {
 inlay_doc_view_scroll_to_bottom(view_id,stop_momentum);
}
inline DocSelection doc_view_selection(const Doc* doc,uint32_t view_id) noexcept {
 return inlay_doc_view_selection(doc,view_id);
}
inline bool doc_view_selection_rect(const Doc* doc,uint32_t view_id,EtchRect* out_rect) noexcept {
 return inlay_doc_view_selection_rect(doc,view_id,out_rect);
}
inline DocSelection doc_view_find_text(const Doc* doc,uint32_t view_id,EtchStr query,uint32_t from_byte=0u) noexcept {
 return inlay_doc_view_find_text(doc,view_id,query,from_byte);
}
inline bool doc_view_reveal_text(Doc* doc,uint32_t view_id,uint32_t byte_offset,EtchAlignY align=ETCH_ALIGN_Y_TOP) noexcept {
 return inlay_doc_view_reveal_text(doc,view_id,byte_offset,align);
}
inline void doc_view_set_selection(Doc* doc,uint32_t view_id,uint32_t anchor,uint32_t focus) noexcept {
 inlay_doc_view_set_selection(doc,view_id,anchor,focus);
}
inline void doc_view_select_all(Doc* doc,uint32_t view_id) noexcept {
 inlay_doc_view_select_all(doc,view_id);
}
inline void doc_view_clear_selection(Doc* doc,uint32_t view_id) noexcept {
 inlay_doc_view_clear_selection(doc,view_id);
}
inline uint32_t doc_view_copy_plain_text(const Doc* doc,uint32_t view_id,char* out_buf,uint32_t cap) noexcept {
 return inlay_doc_view_copy_plain_text(doc,view_id,out_buf,cap);
}
inline uint32_t doc_view_copy_markdown(const Doc* doc,uint32_t view_id,char* out_buf,uint32_t cap) noexcept {
 return inlay_doc_view_copy_markdown(doc,view_id,out_buf,cap);
}
inline int32_t surface_next_timer_ms(const Surface* s) noexcept {
 return inlay_surface_next_timer_ms(s);
}
inline bool surface_allow_async_action(Surface* s, EtchStr name) noexcept {
 return inlay_surface_allow_async_action(s, name);
}
inline AsyncActionEvent surface_poll_async_action(Surface* s) noexcept {
 return inlay_surface_poll_async_action(s);
}
inline bool surface_complete_async_action(Surface* s, uint32_t request_id, bool success, EtchStr result_json) noexcept {
 return inlay_surface_complete_async_action(s, request_id, success, result_json);
}
inline void surface_close_async_actions(Surface* s) noexcept {
 inlay_surface_close_async_actions(s);
}
inline bool surface_bind_slot(Surface* s, EtchStr name, SlotRenderFn fn, void* user_data=nullptr) noexcept {
 return inlay_surface_bind_slot(s, name, fn, user_data);
}
inline bool surface_bind_document(Surface* s, EtchStr name, Doc* doc) noexcept {
 return inlay_surface_bind_document(s, name, doc);
}
inline bool surface_bind_text_buffer(Surface* s, EtchStr name, EtchTextBuffer* buffer) noexcept {
 return inlay_surface_bind_text_buffer(s, name, buffer);
}
inline TerminalSnapshot terminal_snapshot_default() noexcept { return inlay_terminal_snapshot_default(); }
inline bool surface_bind_terminal(Surface* s, EtchStr name, TerminalReadFn read_fn, void* user_data=nullptr) noexcept {
 return inlay_surface_bind_terminal(s, name, read_fn, user_data);
}
inline bool surface_bind_portal(Surface* s, EtchStr name, Portal* portal) noexcept {
 return inlay_surface_bind_portal(s, name, portal);
}
inline void surface_set_console_callback(Surface* s, ConsoleFn fn, void* user_data=nullptr) noexcept {
 inlay_surface_set_console_callback(s, fn, user_data);
}
inline void surface_set_storage_hooks(Surface* s, StorageGetFn get_fn, StorageSetFn set_fn,
 StorageRemoveFn remove_fn, void* user_data=nullptr) noexcept {
 inlay_surface_set_storage_hooks(s, get_fn, set_fn, remove_fn, user_data);
}
inline void surface_set_code_tokenizer(Surface* s, EtchSyntaxTokenizeFn fn, void* user_data=nullptr) noexcept {
 inlay_surface_set_code_tokenizer(s, fn, user_data);
}
inline void surface_set_doc_hooks(Surface* s, CodeHighlightFn hl_fn, void* hl_user=nullptr,
 CustomFenceEstimateFn fence_est=nullptr, CustomFenceRenderFn fence_ren=nullptr, void* fence_user=nullptr) noexcept {
 inlay_surface_set_doc_hooks(s, hl_fn, hl_user, fence_est, fence_ren, fence_user);
}
inline bool surface_register_module(Surface* s, EtchStr module_name, EtchStr source_utf8) noexcept {
 return inlay_surface_register_module(s, module_name, source_utf8);
}
inline bool surface_unregister_module(Surface* s, EtchStr module_name) noexcept {
 return inlay_surface_unregister_module(s, module_name);
}
inline bool portal_eval_script(Portal* p, EtchStr script_utf8) noexcept {
 return inlay_portal_eval_script(p, script_utf8);
}
inline bool portal_add_init_script(Portal* p, EtchStr script_utf8) noexcept {
 return inlay_portal_add_init_script(p, script_utf8);
}
inline bool portal_open_devtools(Portal* p) noexcept {
 return inlay_portal_open_devtools(p);
}
inline bool portal_capture_preview_rgba(Portal* p, uint8_t* out_rgba, uint32_t width, uint32_t height) noexcept {
 return inlay_portal_capture_preview_rgba(p, out_rgba, width, height);
}
inline PortalState portal_state_default() noexcept { return inlay_portal_state_default(); }
inline bool portal_state(const Portal* p,PortalState* out_state) noexcept {
 return inlay_portal_state(p,out_state);
}
inline bool portal_set_zoom(Portal* p,float zoom_factor) noexcept {
 return inlay_portal_set_zoom(p,zoom_factor);
}
inline bool portal_find_in_page(Portal* p,EtchStr query,bool forward=true,bool match_case=false) noexcept {
 return inlay_portal_find_in_page(p,query,forward,match_case);
}
inline bool portal_stop_find(Portal* p) noexcept {
 return inlay_portal_stop_find(p);
}
inline PortalFindResult portal_find_result_default() noexcept { return inlay_portal_find_result_default(); }
inline bool portal_find_status(const Portal* p,PortalFindResult* out_result) noexcept {
 return inlay_portal_find_status(p,out_result);
}
inline bool portal_inject_mouse_button(Portal* p,EtchVec2 screen_pos,uint8_t button,bool down) noexcept {
 return inlay_portal_inject_mouse_button(p,screen_pos,button,down);
}
inline PortalMacOSOptions portal_macos_options_default() noexcept { return inlay_portal_macos_options_default(); }
inline PortalGtkOptions portal_gtk_options_default() noexcept { return inlay_portal_gtk_options_default(); }
inline PortalIosOptions portal_ios_options_default() noexcept { return inlay_portal_ios_options_default(); }
inline PortalAndroidOptions portal_android_options_default() noexcept { return inlay_portal_android_options_default(); }
inline const PortalBackendVTable* portal_ios_backend() noexcept { return inlay_portal_ios_backend(); }
inline const PortalBackendVTable* portal_android_backend() noexcept { return inlay_portal_android_backend(); }
inline const PortalBackendVTable* portal_native_backend() noexcept { return inlay_portal_native_backend(); }
inline bool surface_load_bundle(Surface* s, const void* bytes, size_t size_bytes) noexcept {
 return inlay_surface_load_bundle(s, bytes, size_bytes);
}
inline bool surface_load_bundle_file(Surface* s, const char* path) noexcept {
 return inlay_surface_load_bundle_file(s, path);
}
inline void surface_trim_memory(Surface* s, bool aggressive=false) noexcept {
 inlay_surface_trim_memory(s, aggressive);
}
inline uint32_t transpile_tsx(EtchStr source, EtchStr filename, char* out_buf, uint32_t cap,
                              char* err_buf=nullptr, uint32_t err_cap=0) noexcept {
 return inlay_transpile_tsx(source, filename, out_buf, cap, err_buf, err_cap);
}
inline bool surface_set_image_resolver(Surface* s, ImageResolverFn fn, void* user_data=nullptr) noexcept {
 return inlay_surface_set_image_resolver(s, fn, user_data);
}
/* width_px <= 0 or height_px <= 0 grows to fill the parent container (etch_sizing_grow). */
inline void surface_view(Surface* s, const SurfaceViewDesc* desc) noexcept {
 inlay_surface_view(s, desc);
}
inline void surface_set_inspector_open(Surface* s, bool open) noexcept {
 inlay_surface_set_inspector_open(s, open);
}
inline bool surface_inspector_open(const Surface* s) noexcept {
 return inlay_surface_inspector_open(s);
}
inline void surface_set_inspector_pick_mode(Surface* s, bool active) noexcept {
 inlay_surface_set_inspector_pick_mode(s, active);
}
inline bool surface_inspector_pick_mode(const Surface* s) noexcept {
 return inlay_surface_inspector_pick_mode(s);
}
inline void surface_inspector_select_node(Surface* s, uint32_t node_index) noexcept {
 inlay_surface_inspector_select_node(s, node_index);
}
inline uint32_t surface_inspector_selected_node(const Surface* s) noexcept {
 return inlay_surface_inspector_selected_node(s);
}
inline void surface_inspector_overlay(Surface* s, float panel_width_px=340.f) noexcept {
 inlay_surface_inspector_overlay(s, panel_width_px);
}
inline ActionPolicy action_policy_default() noexcept { return inlay_action_policy_default(); }
inline PortalPolicy portal_policy_default() noexcept { return inlay_portal_policy_default(); }
inline ImageLoaderDesc image_loader_desc_default() noexcept { return inlay_image_loader_desc_default(); }
inline void image_loader_trim_memory(ImageLoader* loader, size_t target_vram_bytes) noexcept {
 inlay_image_loader_trim_memory(loader, target_vram_bytes);
}
inline ImageLoader* create_image_loader(etch::Context* ctx, const ImageLoaderDesc* desc=nullptr) noexcept {
 return inlay_image_loader_create(to_c_context(ctx), desc);
}
inline I18n* create_i18n() noexcept { return inlay_i18n_create(); }
inline void destroy_i18n(I18n* i18n) noexcept { inlay_i18n_destroy(i18n); }
inline bool i18n_load_json(I18n* i18n, EtchStr locale, EtchStr json_utf8) noexcept {
 return inlay_i18n_load_json(i18n, locale, json_utf8);
}
inline void i18n_clear_locale(I18n* i18n, EtchStr locale) noexcept {
 inlay_i18n_clear_locale(i18n, locale);
}
inline bool i18n_set_locale(I18n* i18n, EtchStr locale) noexcept {
 return inlay_i18n_set_locale(i18n, locale);
}
inline EtchStr i18n_locale(const I18n* i18n) noexcept { return inlay_i18n_locale(i18n); }
inline bool i18n_set_fallback_locale(I18n* i18n, EtchStr locale) noexcept {
 return inlay_i18n_set_fallback_locale(i18n, locale);
}
inline EtchStr i18n_fallback_locale(const I18n* i18n) noexcept { return inlay_i18n_fallback_locale(i18n); }
inline PluralCategory i18n_plural_category(EtchStr locale, double count) noexcept {
 return inlay_i18n_plural_category(locale, count);
}
inline uint32_t i18n_translate(const I18n* i18n, EtchStr key, const I18nVar* vars, uint32_t var_count,
                               bool has_count, double count, char* out_buf, uint32_t cap) noexcept {
 return inlay_i18n_translate(i18n, key, vars, var_count, has_count, count, out_buf, cap);
}
inline NumberFormatDesc number_format_desc_default() noexcept { return inlay_number_format_desc_default(); }
inline uint32_t format_number(EtchStr locale, double value, const NumberFormatDesc* desc,
                              char* out_buf, uint32_t cap) noexcept {
 return inlay_format_number(locale, value, desc, out_buf, cap);
}
inline DateFormatDesc date_format_desc_default() noexcept { return inlay_date_format_desc_default(); }
inline uint32_t format_date(EtchStr locale, int64_t unix_ms, const DateFormatDesc* desc,
                            char* out_buf, uint32_t cap) noexcept {
 return inlay_format_date(locale, unix_ms, desc, out_buf, cap);
}
inline UiStringsDesc ui_strings_desc_default() noexcept { return inlay_ui_strings_desc_default(); }
inline void doc_set_ui_strings(Doc* doc, const UiStringsDesc* desc) noexcept {
 inlay_doc_set_ui_strings(doc, desc);
}
inline void surface_set_ui_strings(Surface* surface, const UiStringsDesc* desc) noexcept {
 inlay_surface_set_ui_strings(surface, desc);
}
inline bool surface_load_locale_json(Surface* surface, EtchStr locale, EtchStr json_utf8) noexcept {
 return inlay_surface_load_locale_json(surface, locale, json_utf8);
}
inline bool surface_set_locale(Surface* surface, EtchStr locale) noexcept {
 return inlay_surface_set_locale(surface, locale);
}
inline EtchStr surface_locale(const Surface* surface) noexcept {
 return inlay_surface_locale(surface);
}
inline bool surface_register_font(Surface* surface, EtchStr family, uint16_t etch_font_id) noexcept {
 return inlay_surface_register_font(surface, family, etch_font_id);
}
inline uint16_t surface_load_font_file(Surface* surface, EtchStr family, const char* path) noexcept {
 return inlay_surface_load_font_file(surface, family, path);
}
}
