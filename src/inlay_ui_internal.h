#pragma once
#include "inlay/inlay_plugin_c.h"
#include "inlay_bundle_format.h"
#include "inlay_internal.h"
#include <SDL3/SDL_stdinc.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

// An output length of zero tells the caller to run the original source.
bool inlay_jsx_transpile(const char* src, size_t src_len,
                         const char* filename,
                         char** io_buf, size_t* io_cap, size_t* out_len,
                         char* err_buf, size_t err_cap);

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_timer.h>
#include <quickjs.h>
#include <type_traits>

inline constexpr uint32_t INLAY_UI_NONE = UINT32_MAX;
inline constexpr float INLAY_UI_DEG_TO_RAD = 3.14159265358979323846f / 180.0f;
inline constexpr double kSoftTickBudgetMs = 4.0;
inline constexpr float kMaxTickMsHardCap = 5000.0f;
inline constexpr uint32_t kDefaultMaxNodes = 32768u;
inline constexpr uint32_t kHardMaxNodes = 262144u;
inline constexpr uint32_t kMaxChoiceItems = 65536u;
inline constexpr uint32_t kDefaultMaxTextBytes = 1024u * 1024u;
inline constexpr uint32_t kHardMaxTextBytes = 16u * 1024u * 1024u;
inline constexpr uint32_t kInitTextBytes = 8192u;
inline constexpr uint32_t kDefaultMaxStateBytes = 256u * 1024u;
inline constexpr uint32_t kHardMaxStateBytes = 16u * 1024u * 1024u;
inline constexpr uint32_t kMaxScriptBytes = inlay_bundle::max_source_bytes;
inline constexpr uint32_t kInputBufInitCap = 512u;
inline constexpr uint32_t kInputBufHardCap = 1024u * 1024u;
inline constexpr double kHmrViewPollIntervalMs = 80.0;
inline constexpr uint32_t kAsyncActionInitCap = 16u;
inline constexpr uint32_t kAsyncActionHardCap = 1024u;
inline constexpr uint32_t kCommandNameInitCap = 16u;
inline constexpr uint32_t kCommandNameHardCap = 512u;
inline constexpr size_t kAsyncPayloadLimit = 16u * 1024u * 1024u;
inline constexpr uint32_t kSlotInitCap = 8u;
inline constexpr uint32_t kSlotHardCap = 512u;
inline constexpr uint32_t kTimerInitCap = 16u;
inline constexpr uint32_t kTimerHardCap = 1024u;
inline constexpr uint32_t kTimerInlineDue = 64u;
inline constexpr uint32_t kLocalStorageInitCap = 16u;
inline constexpr uint32_t kLocalStorageHardCap = 256u;
inline constexpr size_t kLocalStorageMaxKeyBytes = 256u;
inline constexpr uint32_t kLocalStorageMaxValueBytes = 65536u;
inline constexpr uint32_t kMemoCacheInitCap = 32u;
inline constexpr uint32_t kMemoCacheHardCap = 512u;
inline constexpr uint32_t kMaxMemoSubtreeNodes = 4096u;
inline constexpr uint32_t kMaxMemoSubtreeText = 256u * 1024u;
inline constexpr size_t kMaxMemoCacheTotalBytes = 8u * 1024u * 1024u;
inline constexpr uint32_t kFormStateInitCap = 8u;
inline constexpr uint32_t kFormStateHardCap = 256u;
inline constexpr uint16_t kNf2Container = uint16_t(1u << 13);
inline constexpr uint32_t kContainerWidthInitCap = 16u;
inline constexpr uint32_t kContainerWidthHardCap = 512u;
inline constexpr uint32_t kVListCacheMinRetained = 16u;
inline constexpr uint32_t kPresenceSnapInitCap = 8u;
inline constexpr uint32_t kPresenceSnapHardCap = 128u;
inline constexpr size_t kMaxPresenceSnapTotalBytes = 2u * 1024u * 1024u;
inline constexpr uint32_t kMaxBoundaryRoots = 64u;
inline constexpr uint32_t kMaxEventBoundaryTags = 32u;
inline constexpr uint32_t kInspectorConsoleCap = 64u;
inline constexpr uint32_t kInspectorCollapsedCap = 128u;

// ============================================================================
// Live Theme Tokens, ColorRef, Transitions & Hot/Cold Node Styling
// ============================================================================

enum ThemeToken : uint8_t {
    TokNone = 0, // Use literal ColorRef::rgba
    TokTransparent,
    TokBgCanvas,
    TokBgSurface,
    TokBgElevated,
    TokBgChrome,
    TokBgPopup,
    TokBgTooltip,
    TokBgInput,
    TokBgTable,
    TokBgNodeCanvas,
    TokSurfaceControl,
    TokSurfaceHover,
    TokSurfaceActive,
    TokSurfaceDisabled,
    TokSurfaceSubtle,
    TokSurfaceSubtleHover,
    TokSurfaceSubtleBody,
    TokSurfaceSelected,
    TokTextPrimary,
    TokTextSecondary,
    TokTextBody,
    TokTextCode,
    TokTextMuted,
    TokTextDisabled,
    TokAccent,
    TokAccentSecondary,
    TokAccentPrimary,
    TokAccentHover,
    TokFocusRing,
    TokDanger,
    TokWarning,
    TokSuccess,
    TokInfo,
    TokWashNeutral, TokInkNeutral,
    TokWashAccent, TokInkAccent,
    TokWashSuccess, TokInkSuccess,
    TokWashWarning, TokInkWarning,
    TokWashDanger, TokInkDanger,
    TokBorderSubtle,
    TokBorderLine,
    TokBorderInput,
    TokBorderNode,
    TokBorderControl,
    TokBorderTooltip,
    TokSelection,
    TokSelectionHover,
    TokZebraRow,
    TokActiveLine,
    TokBackdrop,
    TokShadow,
    TokOnPrimary,
    TokOnAccent,
    TokOnError,
    TokSyntaxComment,
    TokSyntaxString,
    TokSyntaxNumber,
    TokSyntaxKeyword
};

struct ColorRef {
    EtchColor rgba;    // Literal RGBA when token == TokNone
    uint8_t token;     // ThemeToken (0 = literal rgba)
    uint8_t alpha_mul; // 255 = 100% alpha; 0..254 scales resolved alpha (e.g. bg-accent/15 -> 38)
    bool set;
    uint8_t pad;
};
static_assert(sizeof(ColorRef) == 8);

inline ColorRef inlay_color_ref_rgba(EtchColor c, uint8_t alpha_mul = 255u) noexcept {
    return {c, uint8_t(TokNone), alpha_mul, true, 0u};
}

inline ColorRef inlay_color_ref_token(ThemeToken tok, uint8_t alpha_mul = 255u) noexcept {
    return {{}, uint8_t(tok), alpha_mul, true, 0u};
}

enum RadiusToken : uint8_t {
    RadPx = 0,
    RadPanel = 1,
    RadControl = 2,
    RadInput = 3,
    RadSmall = 4,
    RadPill = 5
};

enum TransitionPropBits : uint16_t {
    TransNone      = 0u,
    TransBg        = 1u << 0,
    TransColor     = 1u << 1,
    TransBorder    = 1u << 2,
    TransOpacity   = 1u << 3,
    TransTransform = 1u << 4,
    TransLayout    = 1u << 5,
    TransAll       = 0x3Fu
};

enum TransitionEasing : uint8_t {
    TransEaseOut         = 0,
    TransEaseLinear      = 1,
    TransEaseIn          = 2,
    TransEaseInOut       = 3,
    TransEaseCubicBezier = 4,
    TransEaseSpring      = 5 // bezier[0]=response, bezier[1]=damping_ratio
};

struct TransitionSpec {
    uint16_t prop_mask;
    uint8_t easing;
    float duration_sec;
    float delay_sec;
    float bezier[4];
};

// Offset/length slice inside InlaySurface::text pool (keeps NodeStyle compact & 4B-aligned).
struct TextSlice {
    uint32_t off;
    uint32_t len;
};

struct ShadowSpec {
    float x, y, blur, spread;
    ColorRef color;
    bool inset;
    bool has_blur;
    bool has_y;
};

struct GradientSpec {
    EtchGradientKind kind;
    bool oklab;
    float dir_x, dir_y;
    float center_x, center_y;
    float angle_rad;
    uint8_t stop_count;
    ColorRef stop_colors[8];
    float stop_pos[8];
};

struct TransformSpec {
    float tx, ty;
    float sx, sy;
    float rotation_rad;
};

enum NodeFlags : uint32_t {
    NfNone            = 0u,
    NfColumn          = 1u << 0,
    NfHasPadding      = 1u << 1,
    NfHasGap          = 1u << 2,
    NfHasSize         = 1u << 3,
    NfHasBorderWidth  = 1u << 4,
    NfHasAlignX       = 1u << 5,
    NfHasAlignY       = 1u << 6,
    NfHasJustify      = 1u << 7,
    NfHasAlignSelf    = 1u << 8,
    NfHasFlexGrow     = 1u << 9,
    NfHasFlexShrink   = 1u << 10,
    NfHasWrap         = 1u << 11,
    NfWrapFlag        = 1u << 12,
    NfHasOpacity      = 1u << 13,
    NfHasFontId       = 1u << 14,
    NfHasScrollX      = 1u << 15,
    NfScrollX         = 1u << 16,
    NfHasScrollY      = 1u << 17,
    NfScrollY         = 1u << 18,
    NfHasClipChildren = 1u << 19,
    NfClipChildren    = 1u << 20,
    NfDisabled        = 1u << 21,
    NfChecked         = 1u << 22,
    NfIndeterminate   = 1u << 23,
    NfOpen            = 1u << 24,
    NfEllipsis        = 1u << 25,
    NfShrinkWidth     = 1u << 26,
    NfShrinkHeight    = 1u << 27,
    NfDisplayMath     = 1u << 28,
    NfAnimateLayout   = 1u << 29,
    NfRadiusSet       = 1u << 30,
    NfClickable       = 1u << 31
};

enum NodeFlags2 : uint16_t {
    Nf2None          = 0u,
    Nf2HasValue      = 1u << 0,
    Nf2HasMin        = 1u << 1,
    Nf2HasMax        = 1u << 2,
    Nf2HasStep       = 1u << 3,
    Nf2HasSpacerSize = 1u << 4,
    Nf2HasSprite     = 1u << 5,
    Nf2HasIcon       = 1u << 6,
    Nf2WExplicit     = 1u << 7,
    Nf2HExplicit     = 1u << 8,
    Nf2Selected      = 1u << 9,
    Nf2DefaultOpen   = 1u << 10,
    Nf2HasOpen       = 1u << 11,
    // Bit 13 is reserved by kNf2Container
    Nf2RichInline    = 1u << 14
};

enum NodeFlags3 : uint8_t {
    Nf3None            = 0u,
    Nf3AnimateChildren = 1u << 0,
    Nf3StaticCacheable = 1u << 1,
    Nf3StaticCacheHost = 1u << 2,
    Nf3BoundText       = 1u << 3,
    Nf3Hidden          = 1u << 4,
    Nf3HasSignalBind   = 1u << 5,
    Nf3ClassHidden     = 1u << 6 // Responsive display is independent of the visible/hidden bindings.
};

// Compact hot per-node style (128 B = 2 cache lines).
struct NodeStyle {
    float w_val, h_val;
    EtchPadding padding;
    float gap, font_size, border_width, opacity, radius_px;
    ColorRef bg, color, border_color;
    TextSlice action;
    uint32_t handler;
    uint32_t cold_idx;   // Index into InlaySurface::cold_visuals or INLAY_UI_NONE
    uint32_t ext_idx;    // Index into kind-specific cold widget spec pool or INLAY_UI_NONE
    int32_t int_value;   // Active tab / combobox / tree depth / generic integer state
    float value;         // Progress/slider value, split ratio, or spacer size
    float flex_grow;
    float flex_shrink;
    uint32_t flags;      // NodeFlags
    uint16_t flags2;     // NodeFlags2
    uint16_t font_id;
    uint16_t icon_id;
    uint16_t max_lines;
    uint8_t w_kind;      // EtchSizingKind
    uint8_t h_kind;      // EtchSizingKind
    uint8_t radius_tok;  // RadiusToken
    uint8_t align_x;     // EtchAlignX
    uint8_t align_y;     // EtchAlignY
    uint8_t justify;     // EtchJustify
    uint8_t align_self;  // EtchAlignSelf
    uint8_t button_variant; // EtchButtonVariant
    uint8_t image_fit;   // EtchImageFit
    uint8_t flags3;      // NodeFlags3
    uint8_t boundary_slot; // One-based index into the live tree's boundary keys.
    uint8_t control_size : 2; // EtchControlSize
    uint8_t type_role : 6;    // One-based EtchTypeRole, zero inherits line height.
};
static_assert(sizeof(NodeStyle) == 128);
static_assert(kMaxBoundaryRoots <= UINT8_MAX);

enum ColdFlags : uint32_t {
    CfNone                 = 0u,
    CfHasMargin            = 1u << 0,
    CfHasBorderSides       = 1u << 1,
    CfHasRowGap            = 1u << 2,
    CfHasAspectRatio       = 1u << 3,
    CfHasLineHeight        = 1u << 4,
    CfHasLetterSpacing     = 1u << 5,
    CfHasElevation         = 1u << 6,
    CfInsetShadowBool      = 1u << 7,
    CfPerCornerRadius      = 1u << 8,
    CfHasContinuousCorners = 1u << 9,
    CfContinuousCorners    = 1u << 10,
    CfHasBackdropSat       = 1u << 11,
    CfHasBackdropBright    = 1u << 12,
    CfHasTopRimAlpha       = 1u << 13,
    CfHasHoverScale        = 1u << 14,
    CfHasPressScale        = 1u << 15,
    CfHasHoverOpacity      = 1u << 16,
    CfHasTransform         = 1u << 17,
    CfHasAttachTo          = 1u << 18,
    CfHasAnchorElement     = 1u << 19,
    CfHasAnchorParent      = 1u << 20,
    CfHasFloatingOffset    = 1u << 21,
    CfHasZIndex            = 1u << 22,
    CfPointerPassthrough   = 1u << 23,
    CfHasClampToViewport   = 1u << 24,
    CfClampToViewport      = 1u << 25,
    CfFlipOnOverflow       = 1u << 26,
    CfHasBlendMode         = 1u << 27,
    CfHasAlphaMask         = 1u << 28,
    CfHasTransition        = 1u << 29,
    CfHasOpenType          = 1u << 30,
    CfHasCursor            = 1u << 31
};

enum ColdFlags2 : uint32_t {
    Cf2None               = 0u,
    Cf2HasInsets          = 1u << 0,
    Cf2HasHeroId          = 1u << 1,
    Cf2HasGridColTracks   = 1u << 2,
    Cf2HasGridRowTracks   = 1u << 3,
    Cf2Group              = 1u << 4,
    Cf2HasGroupHover      = 1u << 5,
    Cf2HasGroupActive     = 1u << 6,
    Cf2HasFocusWithin     = 1u << 7,
    Cf2GhOpacity          = 1u << 8,
    Cf2GhScale            = 1u << 9,
    Cf2GhTranslate        = 1u << 10,
    Cf2GaOpacity          = 1u << 11,
    Cf2GaScale            = 1u << 12,
    Cf2GaTranslate        = 1u << 13,
    Cf2FwRing             = 1u << 14,
    Cf2FwBorderWidth      = 1u << 15,
    Cf2HasLeadingIcon     = 1u << 16,
    Cf2HasTrailingIcon    = 1u << 17,
    Cf2HasIconName        = 1u << 18,
    Cf2HasSvgPath         = 1u << 19,
    Cf2SvgFilled          = 1u << 20,
    Cf2InlineBold         = 1u << 21,
    Cf2InlineItalic       = 1u << 22,
    Cf2InlineUnderline    = 1u << 23,
    Cf2InlineStrike       = 1u << 24,
    Cf2InlineCode         = 1u << 25,
    Cf2PresenceHasExit    = 1u << 26,
    Cf2HasValueStr        = 1u << 27,
    Cf2HasLabelStr        = 1u << 28,
    Cf2HoverHighlight     = 1u << 29,
    Cf2StaticRing         = 1u << 30,
    Cf2HasValueNum        = 1u << 31
};

enum ColdFlags3 : uint32_t {
    Cf3None               = 0u,
    Cf3HasPositionMode    = 1u << 0,
    Cf3ScrollWithParent   = 1u << 1,
    Cf3SelectionGroup     = 1u << 2,
    Cf3HasItemCount       = 1u << 3,
    Cf3SafePadTop         = 1u << 4,
    Cf3SafePadRight       = 1u << 5,
    Cf3SafePadBottom      = 1u << 6,
    Cf3SafePadLeft        = 1u << 7,
    Cf3KeyboardPadBottom  = 1u << 8,
    Cf3KeyboardMarginBottom = 1u << 9,
    Cf3TouchMinTarget     = 1u << 10,
    Cf3SafePadding = Cf3SafePadTop | Cf3SafePadRight | Cf3SafePadBottom | Cf3SafePadLeft,
    Cf3MobileLayout = Cf3SafePadding | Cf3KeyboardPadBottom | Cf3KeyboardMarginBottom | Cf3TouchMinTarget
};

enum GridAutoMode : uint8_t {
    GridAutoNone = 0,
    GridAutoFill = 1,
    GridAutoFit  = 2
};

// Cold visual/layout/compositing properties allocated lazily only when a node uses them.
enum class InlayDirMode : uint8_t { Unset = 0u, Ltr = 1u, Rtl = 2u, Auto = 3u };
enum class InlayDirOverride : uint8_t { Inherit = 0u, Ltr = 1u, Rtl = 2u };

// Only Video nodes consume an entry in the rebuild-owned extension pool. Event
// handler indices and text slices have exactly the same lifetime as this tree.
struct InlayVideoSpec {
    TextSlice src, media_time_action, media_end_action, media_error_action;
    uint32_t media_time_handler, media_end_handler, media_error_handler;
    float media_rate, media_seek, media_volume;
    bool media_play, media_loop, media_controls, media_has_seek, media_muted;
};

struct ColdVisualStyle {
    uint32_t cflags;
    uint32_t cflags2;
    uint32_t cflags3;
    uint32_t item_count;
    uint32_t selection_group_id;
    uint8_t position_mode;
    uint8_t grid_auto_mode;
    EtchGridTrack grid_auto_track;
    float w_min, w_max, h_min, h_max;
    EtchPadding margin;
    EtchPadding border_sides;
    EtchInsets insets;
    uint32_t hero_id;
    uint32_t reveal_key;
    uint8_t material, motion; // One-based Etch roles, zero preserves widget defaults.
    uint32_t grid_col_track_off;
    uint32_t grid_row_track_off;
    uint16_t grid_col_track_cnt;
    uint16_t grid_row_track_cnt;
    uint32_t group_name_hash;
    uint32_t target_group_hash;
    float row_gap;
    float aspect_ratio;
    float line_height;
    float letter_spacing;
    uint16_t grid_cols;
    uint16_t grid_rows;
    uint16_t col_span;
    uint16_t row_span;
    int16_t grid_col_start, grid_row_start;
    bool grid_auto_dense;
    int16_t z_index;
    EtchVec2 floating_offset;
    EtchAttachTo attach_to;
    EtchAnchor anchor_element;
    EtchAnchor anchor_parent;
    EtchCursor cursor;
    // Per-corner radii, shadows, gradients
    EtchCorners radius_vals;
    uint8_t radius_tok[4];
    EtchElevation elevation;
    uint32_t shadow_offset;
    uint8_t shadow_count;
    uint32_t gradient_idx;
    // Optical vibrancy & rim highlight
    float backdrop_blur;
    float backdrop_saturation;
    float backdrop_brightness;
    float backdrop_noise;
    float top_rim_alpha;
    // Hover / press / focus / dark-mode / group / focus-within state overrides
    ColorRef hover_bg;
    ColorRef hover_border_color;
    ColorRef hover_text_color;
    ColorRef press_bg;
    ColorRef press_border_color;
    ColorRef focus_border_color;
    ColorRef focus_ring_color;
    ColorRef static_ring_color;
    ColorRef dark_bg;
    ColorRef dark_border_color;
    ColorRef dark_text_color;
    ColorRef gh_bg;
    ColorRef gh_border;
    ColorRef gh_text;
    ColorRef ga_bg;
    ColorRef ga_border;
    ColorRef ga_text;
    ColorRef fw_bg;
    ColorRef fw_border;
    ColorRef fw_text;
    ColorRef fw_ring;
    float hover_scale;
    float press_scale;
    float hover_opacity;
    float gh_opacity;
    float gh_scale;
    float gh_tx;
    float gh_ty;
    float ga_opacity;
    float ga_scale;
    float ga_tx;
    float ga_ty;
    float fw_border_width;
    float fw_ring_width;
    float focus_ring_width;
    float static_ring_width;
    // 2D affine transform
    TransformSpec transform;
    // Compositing, motion & OpenType features
    EtchBlendMode blend_mode;
    EtchAlphaMaskDesc alpha_mask;
    TransitionSpec transition;
    uint32_t opentype_flags;
    // Icons, SVG, Presence, and compound widget string props
    TextSlice icon_name;
    TextSlice trailing_icon_name;
    TextSlice svg_path;
    float svg_vb[4];
    float svg_stroke_width;
    uint16_t leading_icon_id;
    uint16_t trailing_icon_id;
    TextSlice value_str;
    double value_num;
    TextSlice label_str;
    float exit_scale;
    float exit_y;
    bool media_paused;
    // Secondary widget properties
    TextSlice placeholder;
    TextSlice src;
    ColorRef track_color;
    double min_val, step;
    float max_val;
    uint32_t sprite_id;
    uint32_t item_offset;
    TextSlice on_hover_action;
    uint32_t on_hover_handler;
    TextSlice on_focus_action;
    uint32_t on_focus_handler;
    TextSlice on_key_action;
    uint32_t on_key_handler;
    bool global_keys;
    bool consume_keys;
    TextSlice on_text_action;
    uint32_t on_text_handler;
    uint32_t dnd_idx; // Index into InlaySurface::dnd_specs or INLAY_UI_NONE
    InlayDirOverride dir_override;
};

// ============================================================================
// Cold Extended Widget Specs (Per-Rebuild Pools) & Persistent Caches
// ============================================================================

struct NodeDndSpec {
    bool draggable;
    TextSlice drag_kind;
    TextSlice drag_label;
    TextSlice drag_data;
    TextSlice drop_accept;
    TextSlice on_drop_action;
    uint32_t on_drop_handler;
    TextSlice on_file_drop_action;
    uint32_t on_file_drop_handler;
    TextSlice on_drag_hover_action;
    uint32_t on_drag_hover_handler;
};

struct InputHighlightItem {
    uint32_t offset;
    uint32_t length;
    ColorRef color;
    ColorRef bg;
    ColorRef border_color;
    float radius;
    bool atomic;
    uint16_t style;
    int32_t marker;
};

struct InputRichSpec {
    bool can_undo, can_redo;
    TextSlice edit_action;
    uint32_t edit_handler;
    bool keep_focus_on_escape;
    TextSlice replace_action;
    uint32_t replace_handler;
    uint32_t hl_offset;
    uint32_t hl_count;
    TextSlice ghost_text;
    ColorRef ghost_color;
    bool accept_ghost_on_tab;
    TextSlice on_accept_ghost_action;
    uint32_t on_accept_ghost_handler;
    TextSlice on_paste_image_action;
    uint32_t on_paste_image_handler;
    TextSlice on_caret_action;
    uint32_t on_caret_handler;
};

struct EditorInlayHintItem {
    uint32_t line;
    uint32_t col;
    TextSlice text;
    ColorRef color;
    ColorRef bg;
    ColorRef border_color;
    float radius;
};

struct EditorInlineHlItem {
    uint32_t line;
    uint32_t start_col;
    uint32_t end_col;
    ColorRef bg;
    ColorRef border_color;
    float radius;
};

struct EditorOverviewItem {
    uint32_t line;
    ColorRef color;
    uint8_t lane;
};

struct EditorLineDecoItem {
    uint32_t line;
    ColorRef row_bg;
    ColorRef gutter_bar;
    ColorRef gutter_tag_color;
    TextSlice gutter_tag;
};

struct EditorFoldItem {
    uint32_t start;
    uint32_t end;
    bool collapsed;
};

struct EditorViewZoneItem {
    uint32_t id;
    uint32_t after_line;
    float height;
    bool above_line;
    ColorRef fill_color;
};

struct CodeEditorRichSpec {
    uint32_t reveal_line, on_visible_handler;
    TextSlice on_visible_action;
    bool auto_height;
    bool show_overview_ruler;
    bool has_show_line_numbers;
    bool show_line_numbers;
    bool has_scroll_x;
    bool has_scroll_y;
    float scroll_x;
    float scroll_y;
    float gutter_tag_width;
    TextSlice sticky_header;
    uint32_t hint_off, hint_cnt;
    uint32_t hl_off, hl_cnt;
    uint32_t marker_off, marker_cnt;
    uint32_t deco_off, deco_cnt;
    uint32_t fold_off, fold_cnt;
    uint32_t vz_off, vz_cnt;
    TextSlice on_scroll_action;
    uint32_t on_scroll_handler;
    TextSlice on_gutter_click_action;
    uint32_t on_gutter_click_handler;
    TextSlice on_gutter_range_action;
    uint32_t on_gutter_range_handler;
    TextSlice language;
    bool has_highlight_brackets;
    bool highlight_brackets;
    bool has_indent_guides;
    bool indent_guides;
    bool has_diag_tooltips;
    bool diag_tooltips;
    bool show_minimap;
    bool search_case_sensitive;
    TextSlice on_cursor_action;
    uint32_t on_cursor_handler;
    TextSlice on_completion_accept_action;
    uint32_t on_completion_accept_handler;
    TextSlice on_completion_dismiss_action;
    uint32_t on_completion_dismiss_handler;
};

struct DocWidgetSpec {
    uint64_t find_hash;
    uint32_t path_id, cache_index;
    TextSlice document_name;
    bool show_line_numbers;
    bool hide_copy_button;
    bool stick_to_bottom;
    bool auto_height;
    bool streaming_repair;
    float block_padding_px;
    float block_gap_px;
    TextSlice on_link_action;
    uint32_t on_link_handler;
    TextSlice find_query;
    TextSlice on_sel_action;
    uint32_t on_sel_handler;
    TextSlice on_find_action;
    uint32_t on_find_handler;
    TextSlice on_task_toggle_action;
    uint32_t on_task_toggle_handler;
    TextSlice on_diagram_node_action;
    uint32_t on_diagram_node_handler;
};

struct TermSearchMatchItem {
    uint32_t row;
    uint32_t start_col;
    uint32_t end_col;
    bool active;
};

struct TermWidgetSpec {
    uint32_t cols;
    uint32_t rows;
    int32_t cursor_col;
    int32_t cursor_row;
    bool has_cursor;
    bool auto_fit;
    bool focusable;
    bool interactive_selection;
    bool has_cursor_shape;
    uint8_t cursor_shape;
    bool cursor_visible;
    bool has_cursor_visible;
    int8_t show_chrome_mode; // 0=auto (show if title set), 1=show, -1=hide
    float cell_width_px;
    float line_height_px;
    ColorRef cursor_color;
    ColorRef search_color;
    ColorRef search_active_color;
    uint32_t search_off;
    uint32_t search_cnt;
    TextSlice buffer_name;
    TextSlice title;
    TextSlice on_cell_click_action;
    uint32_t on_cell_click_handler;
    TextSlice on_link_click_action;
    uint32_t on_link_click_handler;
    TextSlice on_resize_action;
    uint32_t on_resize_handler;
    TextSlice on_sel_action;
    uint32_t on_sel_handler;
    TextSlice on_wheel_action;
    uint32_t on_wheel_handler;
    bool capture_input;
    bool bracketed_paste;
    bool mouse_reporting;
    bool app_cursor;
    bool has_palette;
    EtchColor palette[16];
    TextSlice on_input_action;
    uint32_t on_input_handler;
    TextSlice on_paste_action;
    uint32_t on_paste_handler;
    TextSlice on_mouse_action;
    uint32_t on_mouse_handler;
};

enum VirtualListMode : uint8_t {
    VListChildren   = 0,
    VListRenderItem = 1,
    VListDataItems  = 2,
    VListModel      = 3
};

struct VirtualListRange {
    uint32_t first, end; // Half-open, in source row indices.
};

struct VirtualListSpec {
    uint32_t path_id;
    uint32_t cache_slot;
    uint32_t total_count;
    VirtualListRange window;
    float item_height_px;
    float row_gap_px;
    uint32_t overscan_rows;
    float scroll_fade_px;
    VirtualListMode mode;
    bool stick_to_bottom;
    bool show_scrollbar;
    bool variable_height;
    bool controlled_selection;
    int32_t selected_index;
    TextSlice model_name;
    uint32_t data_offset;
    uint32_t data_count;
    TextSlice on_range_action;
    uint32_t on_range_handler;
};

struct TableCellRange { uint32_t top, bottom, left, right; };
struct TableColSpec {
    int8_t pin;
    TextSlice title;
    TextSlice key;
    float width_px;
    float min_width_px;
    float max_width_px;
    uint8_t align_x; // EtchAlignX
    uint8_t sizing;  // EtchTableColumnSizing
    bool resizable;
    bool sortable;
    bool numeric;
};

struct TableSpanCellSpec {
    TextSlice text;
    uint16_t row, column, row_span, col_span;
    bool header;
};
struct TableSpec {
    uint32_t active_row, active_col, range_count, range_offset;
    uint32_t col_offset;
    uint32_t col_count;
    uint32_t cell_offset; // Row-major TextSlice array in table_cells (row_count * col_count)
    uint32_t row_count;
    float header_height_px;
    float row_height_px;
    float cell_padding_x;
    int32_t selected_row;
    int32_t sort_col;
    bool sort_desc;
    bool has_sort;
    bool zebra;
    bool show_column_lines;
    bool horizontal_scroll;
    bool sticky_header;
    ColorRef header_bg;
    ColorRef zebra_bg;
    ColorRef hover_row_bg;
    ColorRef selected_row_bg;
    TextSlice on_sort_action;
    uint32_t on_sort_handler;
    uint32_t frozen_columns;
    TextSlice on_cell_action;
    uint32_t on_cell_handler;
    TextSlice on_drag_action;
    uint32_t on_drag_handler;
    uint32_t span_offset;
    uint32_t span_count;
    TextSlice cell_id_prefix;
};

struct TreeSpec {
    TextSlice model_name;
    float row_height_px;
    float indent_px;
    int8_t show_indent_guide; // 0=default(true), 1=true, -1=false
    bool model_mode;
};

struct TreeItemSpec {
    float row_height_px;
    float indent_px;
    bool has_indent;
    bool controlled_open;
    bool open;
    bool default_open;
    bool selected;
    bool leaf_explicit;
    bool leaf;
    bool guide_explicit;
    bool show_indent_guide;
    TextSlice on_toggle_action;
    uint32_t on_toggle_handler;
};

struct MenuItemSpec {
    TextSlice label;
    TextSlice shortcut;
    TextSlice value;
    TextSlice action;
    uint32_t handler;
    uint16_t icon_id;
    bool has_icon;
    bool checked;
    bool disabled;
    bool separator;
    bool danger;
};

struct MenuSpec {
    uint32_t item_offset;
    uint32_t item_count;
    uint32_t target_id; // For INLAY_UI_CONTEXT_MENU (0 = wrapped child/parent)
    TextSlice label;
    bool open;
    bool has_open;
    TextSlice on_close_action;
    uint32_t on_close_handler;
    TextSlice on_open_change_action;
    uint32_t on_open_change_handler;
};

enum AvatarStatus : uint8_t {
    AvatarStatusNone    = 0,
    AvatarStatusOnline  = 1,
    AvatarStatusBusy    = 2,
    AvatarStatusAway    = 3,
    AvatarStatusOffline = 4
};

struct AvatarSpec {
    TextSlice initials;
    TextSlice src;
    uint32_t sprite_id;
    float size_px;
    uint8_t status; // AvatarStatus
    ColorRef status_color;
    ColorRef ring_color;
    bool has_sprite;
    bool has_ring;
    bool squircle;
};

enum ToastVariant : uint8_t {
    ToastInfo    = 0,
    ToastSuccess = 1,
    ToastWarning = 2,
    ToastDanger  = 3
};

enum ToastPosition : uint8_t {
    ToastBottomRight  = 0,
    ToastBottomLeft   = 1,
    ToastBottomCenter = 2,
    ToastTopRight     = 3,
    ToastTopLeft      = 4,
    ToastTopCenter    = 5
};

struct ToastSpec {
    TextSlice title;
    TextSlice description;
    TextSlice action_label;
    uint8_t variant;  // ToastVariant
    uint8_t position; // ToastPosition
    bool open;
    bool dismissible;
    uint32_t stack_index;
    uint32_t duration_ms;
    TextSlice action_name;
    uint32_t action_handler;
    TextSlice dismiss_action;
    uint32_t dismiss_handler;
};

struct DockSpaceSpec {
    float tab_bar_height;
    float divider_size;
    float default_split_ratio;
    bool default_split_vertical;
    bool has_default_split;
    TextSlice on_active_action;
    uint32_t on_active_handler;
    TextSlice layout_json;
    TextSlice on_layout_action;
    uint32_t on_layout_handler;
    TextSlice on_tear_off_action;
    uint32_t on_tear_off_handler;
};

struct DockPaneSpec {
    uint32_t pane_id;
    TextSlice title;
    uint16_t icon_id;
    bool has_icon;
    bool closable;
    bool pinned;
    bool dirty;
    bool split_second;
    ColorRef badge_color;
    TextSlice on_close_action;
    uint32_t on_close_handler;
    TextSlice on_rclick_action;
    uint32_t on_rclick_handler;
};

struct SheetSpec {
    bool open;
    bool dismiss_on_backdrop;
    bool dismiss_on_escape;
    bool show_handle;
    uint8_t edge; // EtchSheetEdge
    float extent_px;
    float snap_points[8];
    uint32_t snap_count;
    uint32_t snap_index;
    bool has_snap_index;
    float corner_radius_px;
    bool has_corner_radius;
    float inset_px;
    float top_inset_px;
    float backdrop_blur;
    bool has_backdrop_blur;
    int16_t z_index;
    bool has_z_index;
    ColorRef backdrop_color;
    TextSlice on_close_action;
    uint32_t on_close_handler;
    TextSlice on_snap_action;
    uint32_t on_snap_handler;
};

struct SheetStateSlot {
    uint32_t element_id;
    uint32_t snap_index;
    uint32_t last_prop_snap;
    bool has_prop_snap;
    bool initialized;
    uint64_t last_used_frame;
};

enum CanvasCmdKind : uint8_t {
    CanvasCmdLine     = 0,
    CanvasCmdPolyline = 1,
    CanvasCmdArea     = 2,
    CanvasCmdBezier   = 3,
    CanvasCmdPath     = 4,
    CanvasCmdPolygon  = 5,
    CanvasCmdRing     = 6,
    CanvasCmdRect     = 7,
    CanvasCmdCircle   = 8,
    CanvasCmdText     = 9,
    CanvasCmdIcon     = 10
};

enum CanvasCmdFlags : uint8_t {
    CcfNone         = 0u,
    CcfClosed       = 1u << 0,
    CcfSmooth       = 1u << 1,
    CcfCubic        = 1u << 2,
    CcfRadial       = 1u << 3,
    CcfRoundCaps    = 1u << 4,
    CcfContinuous   = 1u << 5,
    CcfHasSweep     = 1u << 6,
    CcfForeground   = 1u << 7
};

struct CanvasCmd {
    uint8_t kind;        // CanvasCmdKind
    uint8_t flags;       // CanvasCmdFlags
    uint8_t align_x;     // EtchAlignX
    uint8_t align_y;     // EtchAlignY
    uint8_t fill_rule;   // 0=nonzero, 1=evenodd
    uint8_t stroke_cap;  // 0=default, 1=round, 2=butt, 3=square
    uint8_t stroke_join; // 0=default, 1=round, 2=miter, 3=bevel
    uint16_t font_id;
    uint16_t icon_id;
    uint32_t pt_off;
    uint32_t pt_cnt;
    EtchVec2 p[4];
    float f0, f1, f2, f3;
    float dash_on, dash_off;
    ColorRef color_a;
    ColorRef color_b;
    ColorRef color_c;
    ColorRef glow_color;
    TextSlice text;
};

struct CanvasSpec {
    uint32_t cmd_off;
    uint32_t cmd_cnt;
    float vb_x, vb_y, vb_w, vb_h;
    bool has_view_box;
    bool clip;
    bool foreground;
    TextSlice on_click_action;
    uint32_t on_click_handler;
    TextSlice on_hover_action;
    uint32_t on_hover_handler;
};

struct CanvasHoverSlot {
    uint32_t element_id;
    bool hovered;
    float last_x;
    float last_y;
    uint64_t last_used_frame;
};

enum class SortAxis : uint8_t { Y, X, Grid };
struct SortableSpec {
    TextSlice group, name, action;
    uint32_t handler, element, node;
    EtchRect frozen;
    SortAxis axis;
    bool container;
};
struct SortableSlot {
    uint32_t index, local, element, first, next;
    uint64_t drawn;
    EtchRect frozen;
    SortAxis axis;
    bool present, container;
};
struct SortableDrag {
    uint64_t revision, updated;
    uint32_t item, source, target, from, to, captured, frozen_count;
    EtchVec2 origin, visual;
    bool armed, moving, touch_owned;
};
struct SortableHandoff {
    uint64_t release_frame;
    uint32_t item, source, target, from, to;
    EtchRect origin, slot;
    EtchVec2 visual, velocity;
};

struct SwipeableSpec {
    uint8_t axis; // 0=x, 1=y, 2=both
    float threshold_px;
    float velocity_threshold;
    float min_x, max_x;
    float min_y, max_y;
    float snap_points[8];
    uint32_t snap_count;
    int32_t snap_index;
    bool has_snap_index;
    bool snap_back;
    bool dismiss_on_swipe;
    bool handoff_layout;
    ColorRef left_bg;
    ColorRef right_bg;
    TextSlice left_label;
    TextSlice right_label;
    TextSlice left_icon;
    TextSlice right_icon;
    TextSlice on_swipe_left_action;
    uint32_t on_swipe_left_handler;
    TextSlice on_swipe_right_action;
    uint32_t on_swipe_right_handler;
    TextSlice on_swipe_action;
    uint32_t on_swipe_handler;
    TextSlice on_snap_action;
    uint32_t on_snap_handler;
    TextSlice on_drag_end_action;
    uint32_t on_drag_end_handler;
};

struct SwipeableStateSlot {
    uint32_t element_id;
    bool dragging;
    bool drag_moved;
    bool was_pressed;
    bool axis_locked_out;
    bool initialized;
    bool has_prop_snap;
    int32_t snap_index;
    int32_t last_prop_snap;
    EtchVec2 drag_start_ptr;
    EtchVec2 drag_start_offset;
    EtchVec2 live_offset;
    EtchVec2 target_offset;
    uint64_t last_used_frame;
};

struct HoverCardSpec {
    float open_delay_ms;
    float close_delay_ms;
    float width_px;
};

struct ChoiceItemSpec {
    uint32_t key;
    TextSlice label;
    TextSlice value;
    TextSlice description;
    uint16_t icon_id;
    bool has_icon;
    bool disabled;
    bool selected;
};

struct InlayItemEntry {
    EtchStr label;
    bool disabled;
};

struct RadioGroupSpec {
    uint32_t item_off;
    uint32_t item_cnt;
    TextSlice value;
    TextSlice default_value;
    TextSlice field_name;
    bool has_value;
    bool has_default_value;
    bool required;
    bool horizontal;
    TextSlice on_change_action;
    uint32_t on_change_handler;
};

struct ToggleGroupSpec {
    uint32_t item_off;
    uint32_t item_cnt;
    TextSlice value;
    bool multiple;
    bool has_value;
    bool outline;
    TextSlice on_change_action;
    uint32_t on_change_handler;
};

// Civil days are packed Gregorian YYYYMMDD. Zero denotes an absent range endpoint.
struct DateSelection { int start, end; };
struct PickerSpec {
    DateSelection value;
    int initial_month, min_day, max_day, minutes, first_weekday;
    uint32_t disabled_offset, disabled_count;
    bool range, controlled, headless;
    TextSlice change_action, submit_action, label;
    uint32_t change_handler, submit_handler;
};
struct PickerState {
    uint32_t element_id;
    uint64_t last_used_frame;
    DateSelection selected;
    int cursor, minutes;
    float focused_overflow;
    bool open, sheet_visible, reveal_after_layout;
};
struct CalendarLabels {
    EtchStr month, weekday[7];
    int first_weekday;
    bool year_first;
};

struct ColorPickerSpec {
    EtchColor value;
    EtchColor default_value;
    bool has_value;
    bool has_default_value;
    EtchColor presets[16];
    uint8_t preset_count;
    TextSlice on_change_action;
    uint32_t on_change_handler;
};

struct PortalWidgetSpec {
    TextSlice url;
    TextSlice html;
    float zoom;
    bool has_zoom;
    TextSlice find_query;
    bool has_find;
    bool find_match_case;
    bool find_forward;
    TextSlice nav_action;
    TextSlice eval_script;
    TextSlice init_script;
    TextSlice post_message;
    TextSlice on_state_action;
    uint32_t on_state_handler;
    TextSlice on_msg_action;
    uint32_t on_msg_handler;
    TextSlice on_nav_action;
    uint32_t on_nav_handler;
};

struct PortalSyncSlot {
    uint32_t element_id;
    uint64_t url_hash;
    uint64_t html_hash;
    uint64_t find_hash;
    uint64_t nav_hash;
    uint64_t eval_hash;
    uint64_t init_hash;
    uint64_t post_hash;
    float applied_zoom;
    bool has_applied_zoom;
    uint64_t last_state_hash;
    uint64_t last_used_frame;
};

struct DiffAnnotationItem {
    uint32_t line;
    bool is_new_side;
    float height;
    TextSlice author;
    TextSlice body;
    ColorRef color;
};

struct DiffHunkActionItem {
    TextSlice id;
    TextSlice label;
};

struct DiffViewSpec {
    TextSlice old_text;
    TextSlice new_text;
    TextSlice language;
    TextSlice file_path;
    uint8_t mode; // 0 = split, 1 = unified
    uint32_t context_lines;
    bool collapse_unchanged;
    bool word_diff;
    bool show_overview_ruler;
    bool show_line_numbers;
    bool editable;
    float font_size;
    bool has_font_size;
    uint32_t ann_off;
    uint32_t ann_cnt;
    uint32_t hunk_action_off;
    uint32_t hunk_action_cnt;
    TextSlice on_gutter_click_action;
    uint32_t on_gutter_click_handler;
    TextSlice on_gutter_range_action;
    uint32_t on_gutter_range_handler;
    TextSlice on_change_action;
    uint32_t on_change_handler;
    TextSlice on_hunk_action;
    uint32_t on_hunk_handler;
    TextSlice visible_action;
    uint32_t visible_handler;
    uint32_t reveal_line;
    bool reveal_old;
};

struct DiffLineMeta {
    int8_t kind; // 0=same, 1=add, -1=del, 2=pad
    uint32_t orig_line;
    uint32_t context_old; // old line for an unchanged unified row
};

struct DiffHunk {
    uint32_t split_start;
    uint32_t split_end;
    uint32_t uni_start;
    uint32_t uni_end;
    uint32_t old_start;
    uint32_t old_count;
    uint32_t new_start;
    uint32_t new_count;
};

struct DiffVisibleRange {
    uint32_t old_start, old_end, new_start, new_end;
    bool operator==(const DiffVisibleRange&) const = default;
};
struct DiffViewCacheEntry {
    DiffVisibleRange visible;
    bool reported_visible, revealed_old, overview;
    uint32_t revealed_line;
    uint32_t element_id;
    uint64_t diff_hash;
    uint8_t mode;
    bool collapse_unchanged;
    bool word_diff;
    bool dark;
    uint32_t context_lines;
    EtchTextBuffer* left_buf;
    EtchTextBuffer* right_buf;
    EtchTextBuffer* unified_buf;
    DiffLineMeta* left_meta;
    DiffLineMeta* right_meta;
    DiffLineMeta* unified_meta;
    uint32_t split_line_count;
    uint32_t unified_line_count;
    EtchCodeInlineHighlight* left_hls;
    uint32_t left_hl_count;
    EtchCodeInlineHighlight* right_hls;
    uint32_t right_hl_count;
    EtchCodeInlineHighlight* unified_hls;
    uint32_t unified_hl_count;
    EtchCodeOverviewMarker* markers;
    uint32_t marker_count;
    EditorFoldItem* folds;
    uint32_t fold_count;
    DiffHunk* hunks;
    uint32_t hunk_count;
    uint32_t active_hunk;
    uint32_t added_lines;
    uint32_t removed_lines;
    float last_left_scroll_x;
    float last_right_scroll_x;
    float last_left_scroll_y;
    float last_right_scroll_y;
    uint64_t last_used_frame;
};

struct DockSyncEntry {
    uint32_t element_id;
    uint32_t* known_panes;
    uint32_t known_pane_count;
    uint32_t known_pane_cap;
    bool initialized;
    uint64_t applied_layout_hash;
    uint64_t last_layout_hash;
    uint32_t last_active_pane;
    uint64_t last_used_frame;
};

struct HoverCardStateSlot {
    uint32_t element_id;
    bool open;
    double hover_enter_ms;
    double hover_leave_ms;
    uint64_t last_used_frame;
};

struct ToastTimerSlot {
    uint32_t element_id;
    double opened_ms;
    bool fired;
    uint64_t last_used_frame;
};

struct ColorPickerSlot {
    uint32_t element_id;
    float h, s, v;
    bool initialized;
    EtchColor last_prop_rgb;
    bool has_last_prop;
    char hex_edit[16];
    bool hex_dirty;
    uint64_t last_used_frame;
};

struct EditorAppliedFold {
    uint32_t start;
    uint32_t end;
};

struct EditorScrollSlot {
    uint32_t element_id;
    float last_x, last_y;
    float applied_prop_x, applied_prop_y;
    bool had_prop_x, had_prop_y;
    uint32_t last_cursor_byte, last_anchor_byte;
    bool has_cursor_state;
    uint32_t revealed_line, range_start, range_end;
    bool range_reported;
    // Change-tracked native CodeEditor sync state (0 redundant calls on idle frames)
    uint64_t last_ghost_hash;
    uint32_t last_ghost_len;
    bool had_ghost;
    uint64_t last_search_hash;
    uint32_t last_search_len;
    bool last_search_case;
    bool had_search;
    uint64_t last_hints_hash;
    bool had_hints;
    uint64_t last_folds_hash;
    bool had_folds;
    EditorAppliedFold* applied_folds;
    uint32_t applied_fold_count;
    uint32_t applied_fold_cap;
    uint64_t last_used_frame;
};

// Retain only the visible model window and its previous input targets.
struct ModelRowIdentity {
    uint64_t key;
    uint32_t fallback;
    uint32_t id;
    uint64_t seen;
};

struct ModelSelectionEntry {
    ModelRowIdentity* rows;
    uint32_t row_cap;
    uint32_t row_count;
    uint32_t max_displacement;
    uint32_t element_id;
    uint64_t selected_row_id;
    uint32_t selected_index;
    bool has_selection;
    uint64_t last_used_frame;
    const InlayModel* last_model;
    uint64_t last_model_rev;
};

struct DragHoverSlot {
    uint32_t element_id;
    bool hovering;
    uint64_t last_used_frame;
};

enum SkeletonShape : uint8_t {
    SkeletonRect   = 0,
    SkeletonCircle = 1,
    SkeletonText   = 2
};

struct SkeletonSpec {
    uint8_t shape; // SkeletonShape
    uint8_t lines; // Number of text bars for SkeletonText
    float line_gap_px;
    bool animated;
    ColorRef shimmer_color;
};

// Persistent caches surviving across JS rebuilds (bounded LRU; freed on surface destroy).
struct DocCacheEntry {
    uint32_t element_id;
    uint32_t spec_index;
    InlayDoc* doc;
    uint64_t revision;
    uint64_t last_used_frame;
};

struct InlayTerminal;

struct TermCacheEntry {
    uint32_t element_id;
    InlayTerminal* term;
    char* source;
    uint32_t source_cap;
    uint32_t source_len;
    uint32_t cols;
    uint32_t rows;
    uint32_t spec_index;
    bool last_was_cr;
    uint8_t esc_state;
    uint32_t last_vis_cols;
    uint32_t last_vis_rows;
    uint64_t revision;
    uint64_t last_used_frame;
};

struct VirtualListWinEntry {
    uint32_t element_id;
    VirtualListRange requested;
    bool at_bottom;
    uint64_t last_used_frame;
};

struct TableSortCache {
    uint32_t reveal_row, reveal_col;
    uint32_t drag_owner, drag_origin_row, drag_origin_col, drag_row, drag_col;
    bool drag_started;
    uint32_t double_press;
    bool revealed;
    uint32_t element_id;
    uint32_t* row_order;
    uint32_t row_count;
    uint32_t row_cap;
    uint32_t sort_col;
    bool sort_desc;
    bool controlled_applied;
    int32_t last_controlled_col;
    bool last_controlled_desc;
    uint64_t data_hash;
    uint64_t tree_revision;
    uint64_t last_used_frame;
};

struct SkeletonPulseSlot {
    uint32_t element_id;
    float target;
    bool initialized;
    bool reduced;
    uint64_t last_used_frame;
};

struct ColorTweenSlot {
    uint32_t id_prop_hash;
    EtchColor start_col;
    EtchColor target_col;
    EtchColor current_col;
    double start_ms;
    float duration_sec;
    float delay_sec;
    uint8_t easing;
    float bezier[4];
    uint64_t last_frame;
    bool active;
};

constexpr uint8_t kClsDirRtl = 0x01u;
constexpr uint8_t kClsDirDependent = 0x02u;

struct ClsCacheEntry {
    uint64_t hash;
    uint32_t str_off;
    uint32_t last_hit;
    uint16_t str_len;
    uint8_t key_flags; // bit0=init_col, bit1=default_col_kind, bit2=has_cold, bit7=valid
    uint8_t dir_flags;
    NodeStyle style;
    ColdVisualStyle cold;
};

// ============================================================================
// Runtime Surface Struct & Frame Event Queue
// ============================================================================

struct ActionBinding {
    char name[64];
    InlayActionFn callback;
    void* user;
};

struct SlotBinding {
    char name[64];
    InlaySlotRenderFn callback;
    InlaySlotMeasureFn measure_callback;
    EtchA11yRole a11y_role;
    char a11y_label[64];
    void* user;
};

struct ContentBinding {
    char name[64];
    InlayUiKind kind;
    void* resource;
};

struct TerminalBinding {
    char name[64];
    InlayTerminalReadFn read_fn;
    void* user;
};

struct TimerEntry {
    JSValue function;
    JSValue args;
    double due;
    double interval_ms;
    uint32_t id;
    bool is_raf;
};

struct WidgetEvent {
    WidgetEvent* next;
    EtchStr name;
    EtchStr payload;
    uint32_t handler;
    bool is_click;
    uint32_t source = 0;
};

struct MobileWidgetState {
    uint32_t id;
    uint64_t frame;
    uint32_t screen;
    EtchVec2 origin;
    bool tracking;
    bool touch_down;
    bool threshold_crossed;
};

struct WidgetEvents {
    uint32_t source;
    WidgetEvent* first;
    WidgetEvent* last;
    bool vlist_refill;
    const SheetSpec* escape_sheet;
    int16_t escape_sheet_z;
    WidgetEvent overlay_back;
    int32_t overlay_back_z;
    bool has_overlay_back;
    uint32_t overlay_select_id;
    WidgetEvent navigation_back;
    bool has_navigation_back;
};

enum BadgeVariant : uint8_t {
    BadgeDefault   = 0,
    BadgeSecondary = 1,
    BadgeAccent    = 2,
    BadgePrimary   = 3,
    BadgeSuccess   = 4,
    BadgeWarning   = 5,
    BadgeDanger    = 6,
    BadgeInfo      = 7,
    BadgeOutline   = 8
};

enum CoreExtraFlags : uint32_t {
    CefNone                  = 0u,
    CefTextSelectable        = 1u << 0,
    CefProgressAnimated      = 1u << 1,
    CefProgressIndeterm      = 1u << 2,
    CefProgressRing          = 1u << 3,
    CefProgressShowPercent   = 1u << 4,
    CefBadgeDot              = 1u << 5,
    CefSwitchHasTrackW       = 1u << 6,
    CefSwitchHasTrackH       = 1u << 7,
    CefProgressHasThick      = 1u << 8,
    CefInputPassword         = 1u << 9,
    CefInputMultiline        = 1u << 10,
    CefInputReadOnly         = 1u << 11,
    CefInputWordWrap         = 1u << 12,
    CefInputRequired         = 1u << 13,
    CefStopPropagation       = 1u << 14,
    CefButtonSubmit          = 1u << 15,
    CefEditorHasGhost        = 1u << 16,
    CefEditorHasSearch       = 1u << 17,
    CefInputHasMinLen        = 1u << 18,
    CefInputHasMaxLen        = 1u << 19,
    CefSwitchHasTrackR       = 1u << 20,
    CefSwitchHasThumbR       = 1u << 21,
    CefSwitchHasThumbPad     = 1u << 22,
    CefInputHasSubmitEnter   = 1u << 23,
    CefInputSubmitEnterVal   = 1u << 24,
    CefWindowDragPassthrough = 1u << 25,
    CefSplitHasDividerSz     = 1u << 26,
    CefSplitHasDividerHit    = 1u << 27,
    CefSplitHideGrip         = 1u << 28,
    CefIconHasSecondaryCol   = 1u << 29,
    CefInputAutoGrow         = 1u << 30,
    CefInputHasAutoGrowRange = 1u << 31
};

enum CoreExtraFlags2 : uint16_t {
    Cef2None           = 0u,
    Cef2InputBare      = 1u << 0,
    Cef2TabsUnderline  = 1u << 1,
    Cef2ModalHeadless  = 1u << 2,
    Cef2MenuItemDanger = 1u << 3,
    Cef2HasA11y        = 1u << 4,
    Cef2ControlledVal  = 1u << 5,
    Cef2HasDefaultVal  = 1u << 6,
    Cef2DefaultChecked = 1u << 7,
    Cef2Searchable     = 1u << 8,
    Cef2NotSearchable  = 1u << 9,
    Cef2SliderHideValue = 1u << 10,
    Cef2Focusable      = 1u << 11,
    Cef2NotFocusable   = 1u << 12,
    Cef2DescribedBy    = 1u << 13,
    Cef2DefaultNum     = 1u << 14
};
enum SliderStyleBits : uint8_t {
    SliderStyleTrackHeight  = 1u << 0,
    SliderStyleThumbSize    = 1u << 1,
    SliderStyleTrackRadius  = 1u << 2,
    SliderStyleThumbRadius  = 1u << 3,
    SliderStyleThumbBorderW = 1u << 4
};

struct MobileInputProps {
    EtchTextInputKind kind;
    EtchTextCapitalization capitalization;
    bool disable_autocorrect;
    bool hide_touch_handles;
};

struct CoreNodeExtra {
    uint32_t flags;         // CoreExtraFlags
    uint16_t flags2;        // CoreExtraFlags2
    uint8_t badge_variant;  // BadgeVariant
    TextSlice dbl_action;
    uint32_t dbl_handler;
    TextSlice rclick_action;
    uint32_t rclick_handler;
    TextSlice password_text;
    TextSlice submit_action; // Input submit, Slider change end or Select query change
    uint32_t submit_handler;
    TextSlice select_empty, select_pending;
    bool select_loading, select_external, slider_range;
    TextSlice lower_label, upper_label;
    TextSlice field_name;
    TextSlice form_reset_key;
    TextSlice editor_ghost_text;
    TextSlice field_error;     // Input error text, Form onInvalid action, or CodeEditor searchQuery
    TextSlice field_pattern;
    TextSlice default_val_str;
    double default_val_num;
    TextSlice slot_props_json; // Serialized JSON props for <Slot>
    uint32_t invalid_handler;  // Form onInvalid handler (INLAY_UI_NONE if none)
    uint32_t min_length;       // Input minLength
    uint32_t max_length;       // Input maxLength
    ColorRef color_a;          // Text selection_color, Switch off_color, or Icon secondary_color
    ColorRef color_b;          // Switch thumb_color
    ColorRef color_c;          // Switch on_color
    float aux_f0;              // Switch track_width, Progress ring thickness, or Split divider_size_px
    float aux_f1;              // Switch track_height or Split divider_hit_px
    float aux_f2;              // Switch track_radius
    float aux_f3;              // Switch thumb_radius
    float aux_f4;              // Switch thumb_padding_px
    TextSlice long_press_action;
    uint32_t long_press_handler;
    MobileInputProps mobile_input;
    TextSlice tab_badge;
    uint32_t navigation_actions;
    uint32_t route_depth;
    TextSlice a11y_label;
    TextSlice a11y_description;
    uint8_t a11y_role;
    bool has_a11y_role;
    uint8_t slider_style;
    ColorRef slider_fill, slider_thumb, slider_hover_fill, slider_active_fill, slider_hover_thumb, slider_active_thumb;
    ColorRef slider_border, slider_focus;
    float slider_track_h, slider_thumb_size, slider_track_radius, slider_thumb_radius, slider_border_w;
};

// Memo replays a live subtree. An exiting Presence only retains display data.
struct CoreSnapshotTextField {
    TextSlice CoreNodeExtra::*member;
    bool keep_on_exit;
};
inline constexpr CoreSnapshotTextField kCoreSnapshotTextFields[] = {
    {&CoreNodeExtra::dbl_action, false},
    {&CoreNodeExtra::rclick_action, false},
    {&CoreNodeExtra::password_text, false},
    {&CoreNodeExtra::submit_action, false},
    {&CoreNodeExtra::select_empty, true},
    {&CoreNodeExtra::select_pending, true},
    {&CoreNodeExtra::lower_label, true},
    {&CoreNodeExtra::upper_label, true},
    {&CoreNodeExtra::field_name, true},
    {&CoreNodeExtra::form_reset_key, true},
    {&CoreNodeExtra::editor_ghost_text, true},
    {&CoreNodeExtra::field_error, true},
    {&CoreNodeExtra::field_pattern, false},
    {&CoreNodeExtra::default_val_str, false},
    {&CoreNodeExtra::slot_props_json, true},
    {&CoreNodeExtra::long_press_action, false},
    {&CoreNodeExtra::tab_badge, true},
    {&CoreNodeExtra::a11y_label, false},
    {&CoreNodeExtra::a11y_description, false},
};

enum SignalBindingKind : uint8_t {
    SigBindText = 0u,
    SigBindValue,
    SigBindNumValue,
    SigBindOpacity,
    SigBindColor,
    SigBindBg,
    SigBindBorderColor,
    SigBindDisabled,
    SigBindChecked,
    SigBindOpen,
    SigBindVisible,
    SigBindHidden,
    SigBindWidth,
    SigBindHeight,
    SigBindCls,
    SigBindStyle
};

enum SignalStyleLiveMask : uint16_t {
    SigLiveNone        = 0u,
    SigLiveOpacity     = 1u << 0,
    SigLiveColor       = 1u << 1,
    SigLiveBg          = 1u << 2,
    SigLiveBorderColor = 1u << 3,
    SigLiveDisabled    = 1u << 4,
    SigLiveChecked     = 1u << 5,
    SigLiveOpen        = 1u << 6,
    SigLiveHidden      = 1u << 7,
    SigLiveWidth       = 1u << 8,
    SigLiveHeight      = 1u << 9,
    SigLiveNumValue    = 1u << 10
};

enum SignalBindingFlags : uint8_t {
    SigBindFlagNone         = 0u,
    SigBindFlagHasBaseStyle = 1u << 0,
    SigBindFlagActive       = 1u << 1
};

struct SignalStyleBase {
    NodeStyle static_style;
    ColdVisualStyle static_cold;
    uint32_t node;
    uint16_t live_mask;
    uint16_t live_active_mask;
    uint8_t default_col;
    uint8_t has_static_cold;
};

struct SignalBinding {
    uint32_t node, offset, capacity, next;
    uint32_t style_base_idx;
    SignalBindingKind kind;
    uint8_t flags;
    JSValue project;
};

#define INLAY_FOR_EACH_REBUILD_AUX_POOL(X) \
    X(SignalBinding,        bindings,           binding_count,           binding_cap) \
    X(SignalStyleBase,      style_bases,        style_base_count,        style_base_cap) \
    X(ColdVisualStyle,      cold_visuals,        cold_visual_count,        cold_visual_cap) \
    X(ShadowSpec,           shadow_pool,         shadow_pool_count,        shadow_pool_cap) \
    X(GradientSpec,         gradient_pool,       gradient_pool_count,      gradient_pool_cap) \
    X(InlayItemEntry,       item_pool,           item_pool_count,          item_pool_cap) \
    X(EtchGridTrack,        grid_tracks,         grid_track_count,         grid_track_cap) \
    X(CoreNodeExtra,        core_extras,         core_extra_count,         core_extra_cap) \
    X(DocWidgetSpec,        doc_specs,           doc_spec_count,           doc_spec_cap) \
    X(TermWidgetSpec,       term_specs,          term_spec_count,          term_spec_cap) \
    X(VirtualListSpec,      vlist_specs,         vlist_spec_count,         vlist_spec_cap) \
    X(TableCellRange,       cell_ranges,         cell_range_count,         cell_range_cap) \
    X(TableSpec,            table_specs,         table_spec_count,         table_spec_cap) \
    X(TableColSpec,         table_cols,          table_col_count,          table_col_cap) \
    X(TextSlice,            table_cells,         table_cell_count,         table_cell_cap) \
    X(TableSpanCellSpec,    table_span_cells,    table_span_cell_count,    table_span_cell_cap) \
    X(TreeSpec,             tree_specs,          tree_spec_count,          tree_spec_cap) \
    X(TreeItemSpec,         tree_item_specs,     tree_item_spec_count,     tree_item_spec_cap) \
    X(MenuSpec,             menu_specs,          menu_spec_count,          menu_spec_cap) \
    X(MenuItemSpec,         menu_items,          menu_item_count,          menu_item_cap) \
    X(AvatarSpec,           avatar_specs,        avatar_spec_count,        avatar_spec_cap) \
    X(ToastSpec,            toast_specs,         toast_spec_count,         toast_spec_cap) \
    X(SkeletonSpec,         skeleton_specs,      skeleton_spec_count,      skeleton_spec_cap) \
    X(NodeDndSpec,          dnd_specs,           dnd_spec_count,           dnd_spec_cap) \
    X(InputRichSpec,        input_rich_specs,    input_rich_spec_count,    input_rich_spec_cap) \
    X(InputHighlightItem,   input_highlights,    input_highlight_count,    input_highlight_cap) \
    X(CodeEditorRichSpec,   editor_rich_specs,   editor_rich_spec_count,   editor_rich_spec_cap) \
    X(EditorInlayHintItem,  editor_hints,        editor_hint_count,        editor_hint_cap) \
    X(EditorInlineHlItem,   editor_inline_hls,   editor_inline_hl_count,   editor_inline_hl_cap) \
    X(EditorOverviewItem,   editor_markers,      editor_marker_count,      editor_marker_cap) \
    X(EditorLineDecoItem,   editor_line_decos,   editor_line_deco_count,   editor_line_deco_cap) \
    X(EditorFoldItem,       editor_folds,        editor_fold_count,        editor_fold_cap) \
    X(EditorViewZoneItem,   editor_view_zones,   editor_view_zone_count,   editor_view_zone_cap) \
    X(TermSearchMatchItem,  term_search_matches, term_search_match_count,  term_search_match_cap) \
    X(DockSpaceSpec,        dock_space_specs,    dock_space_spec_count,    dock_space_spec_cap) \
    X(DockPaneSpec,         dock_pane_specs,     dock_pane_spec_count,     dock_pane_spec_cap) \
    X(InlayVideoSpec,       video_specs,         video_spec_count,         video_spec_cap) \
    X(SheetSpec,            sheet_specs,         sheet_spec_count,         sheet_spec_cap) \
    X(HoverCardSpec,        hover_card_specs,    hover_card_spec_count,    hover_card_spec_cap) \
    X(ChoiceItemSpec,       choice_items,        choice_item_count,        choice_item_cap) \
    X(RadioGroupSpec,       radio_group_specs,   radio_group_spec_count,   radio_group_spec_cap) \
    X(ToggleGroupSpec,      toggle_group_specs,  toggle_group_spec_count,  toggle_group_spec_cap) \
    X(PickerSpec,           picker_specs,        picker_count,             picker_cap) \
    X(int,                  disabled_days,       disabled_day_count,       disabled_day_cap) \
    X(ColorPickerSpec,      color_picker_specs,  color_picker_spec_count,  color_picker_spec_cap) \
    X(PortalWidgetSpec,     portal_specs,        portal_spec_count,        portal_spec_cap) \
    X(DiffViewSpec,         diff_specs,          diff_spec_count,          diff_spec_cap) \
    X(DiffHunkActionItem,   diff_actions,        diff_action_count,        diff_action_cap) \
    X(DiffAnnotationItem,   diff_annotations,    diff_annotation_count,    diff_annotation_cap) \
    X(CanvasSpec,           canvas_specs,        canvas_spec_count,        canvas_spec_cap) \
    X(CanvasCmd,            canvas_cmds,         canvas_cmd_count,         canvas_cmd_cap) \
    X(EtchVec2,             canvas_points,       canvas_point_count,       canvas_point_cap) \
    X(SortableSpec,         sortable_specs,      sortable_spec_count,      sortable_spec_cap) \
    X(SwipeableSpec,        swipeable_specs,     swipeable_spec_count,     swipeable_spec_cap)

// Single-ownership per-rebuild tree & widget spec pools (atomically swapped on HMR commit).
struct RebuildTreePools {
    bool uses_signals;
    InlayUiNode* nodes;
    NodeStyle* styles;
    uint32_t* node_extra_idx;
    uint32_t node_count, node_capacity;
    char* text;
    uint32_t text_used, text_capacity;
    JSValue* handlers;
    TextSlice* handler_eb_keys;
    uint32_t handler_count, handler_capacity;
#define INLAY_DECL_REBUILD_POOL(T, ptr, cnt, cap) T* ptr; uint32_t cnt, cap;
    INLAY_FOR_EACH_REBUILD_AUX_POOL(INLAY_DECL_REBUILD_POOL)
#undef INLAY_DECL_REBUILD_POOL
    TextSlice boundary_keys[kMaxBoundaryRoots];
    uint32_t boundary_root_count;
    TextSlice cur_eb_key;
    uint32_t responsive_cls_hits;
    uint32_t dir_cls_hits;
    bool uses_responsive_cls;
};

struct InlaySurface {
    EtchContext* etch;
    InlaySurfaceDesc desc;
    JSRuntime* runtime;
    JSContext* js;
    RebuildTreePools tree;
    SortableDrag sort_drag;
    SortableHandoff sort_handoff;
    SortableSlot* sort_slots;
    uint32_t sort_slot_cap;
    bool sort_reduced_motion;
    MobileWidgetState* mobile_states;
    uint32_t mobile_state_count, mobile_state_cap;
    EtchSafeAreaInsets last_safe_area, last_keyboard_inset;
    JSValue back_handlers;
    uint32_t back_handler_count;
    uint8_t reads_mobile_insets;
    bool rendering_script;
    // Persistent widget & style caches
    DocCacheEntry* doc_cache;
    uint32_t doc_cache_count, doc_cache_cap;
    PortalSyncSlot* portal_sync_slots;
    uint32_t portal_sync_slot_count, portal_sync_slot_cap;
    DiffViewCacheEntry* diff_cache;
    uint32_t diff_cache_count, diff_cache_cap;
    TermCacheEntry* term_cache;
    uint32_t term_cache_count, term_cache_cap;
    VirtualListWinEntry* vlist_cache;
    uint32_t vlist_cache_count, vlist_cache_cap;
    TableSortCache* table_sort_cache;
    uint32_t table_sort_cache_count, table_sort_cache_cap;
    SkeletonPulseSlot* skeleton_cache;
    uint32_t skeleton_cache_count, skeleton_cache_cap;
    DockSyncEntry* dock_sync_cache;
    uint32_t dock_sync_cache_count, dock_sync_cache_cap;
    HoverCardStateSlot* hover_card_states;
    uint32_t hover_card_state_count, hover_card_state_cap;
    ToastTimerSlot* toast_timers;
    uint32_t toast_timer_count, toast_timer_cap;
    PickerState* picker_states;
    uint32_t picker_state_count, picker_state_cap;
    ColorPickerSlot* color_picker_states;
    uint32_t color_picker_state_count, color_picker_state_cap;
    EditorScrollSlot* editor_scroll_states;
    uint32_t editor_scroll_state_count, editor_scroll_state_cap;
    ModelSelectionEntry* model_selections;
    uint32_t model_selection_count, model_selection_cap;
    DragHoverSlot* drag_hover_states;
    uint32_t drag_hover_state_count, drag_hover_state_cap;
    SheetStateSlot* sheet_states;
    uint32_t sheet_state_count, sheet_state_cap;
    CanvasHoverSlot* canvas_hover_slots;
    uint32_t canvas_hover_slot_count, canvas_hover_slot_cap;
    SwipeableStateSlot* swipeable_states;
    uint32_t swipeable_state_count, swipeable_state_cap;
    ColorTweenSlot* color_tweens;
    uint32_t color_tween_count, color_tween_cap;
    // Persistent 2-way parsed `cls` utility cache (theme-independent ColorRef tokens)
    ClsCacheEntry* cls_cache;
    char* cls_cache_strs;
    uint32_t cls_cache_str_used;
    uint32_t cls_cache_clock;
    // Reusable JSX transpilation scratch buffer
    char* jsx_buf;
    size_t jsx_cap;
    // State, source, edit scratch
    char* state;
    char* json_scratch;
    uint32_t json_scratch_cap;
    char* edit_buffer;
    uint32_t edit_buffer_cap;
    char* source;
    uint32_t source_capacity, state_size, state_capacity;
    char error[1024], path[1024];
    ActionBinding* actions;
    uint32_t action_count, action_cap;
    SlotBinding* slots;
    uint32_t slot_count, slot_cap;
    ContentBinding* content;
    uint32_t content_count, content_cap;
    TerminalBinding* terminals;
    uint32_t terminal_count, terminal_cap;
    InlayVideoPolicy media_policy;
    char* media_asset_root;
    struct InlayMediaSlot* media_slots;
    uint32_t media_count, media_capacity;
    uint64_t media_budget_epoch;
    double native_wake_ms;
    InlayImageResolverFn image_resolver_fn;
    void* image_resolver_user_data;
    InlayRouteChangedFn route_changed;
    void* route_user;
    InlayConsoleFn console_fn;
    void* console_user_data;
    EtchSyntaxTokenizeFn code_tok_fn;
    void* code_tok_user_data;
    InlayCodeHighlightFn doc_hl_fn;
    void* doc_hl_user_data;
    InlayCustomFenceEstimateFn doc_fence_est;
    InlayCustomFenceRenderFn doc_fence_ren;
    void* doc_fence_user_data;
    TimerEntry* timers;
    uint32_t timer_cap;
    uint32_t next_timer;
    int64_t modified;
    uint64_t file_size, deadline, frame_counter, tree_revision;
    double frequency;
    bool running, drawing, draw_parent_col, timed_out, pending_state, state_dirty, loaded, hmr_file_error;
    bool hide_tree_guide;
    bool tree_disabled;
    struct TreeTraversal {
        uint32_t first, last, before, after, focused;
    } tree_traversal;
    float last_view_width_px;
    float current_container_width_px;
    uint64_t memo_reused_nodes;
    JSValue rejections[32];
    JSValue rejection_reasons[32];
    uint32_t rejection_count;
    InlaySurfaceStats stats;
    InlaySurfaceActivity activity;
};

struct SplitSyncEntry {
    uint32_t element_id;
    float last_prop_ratio;
    float last_live_ratio;
    uint64_t last_used_frame;
};

struct IndetPhaseSlot {
    uint32_t element_id;
    float target;
    bool initialized;
    bool reduced;
    uint64_t last_used_frame;
};

struct HoverTrackEntry {
    uint32_t element_id;
    bool hovered;
    bool focused;
    uint64_t last_used_frame;
};

struct ActionPolicyEntry {
    char name[64];
    InlayActionPermission permission;
    bool require_approval;
    char required_keys_csv[128];
};

struct MemoNativeEntry {
    uint32_t memo_key;
    uint32_t memo_rev;
    uint32_t last_used;
    uint32_t node_count;
    uint32_t cold_count;
    uint32_t extra_count;
    uint32_t text_len;
    uint8_t bp_bucket;
    bool root_explicit_id;
    bool has_responsive;
    bool uses_dir_cls;
    uint8_t dir_is_rtl;
    uint8_t* blob;
    size_t blob_bytes;
};

struct ContainerWidthEntry {
    uint32_t node_id;
    float width_px;
    float last_rebuild_view_w;
    uint8_t bucket;
    uint8_t built_bucket;
    uint8_t prev_bucket;
    bool measured;
    bool requested_measure;
    uint64_t last_rebuild_frame;
    uint64_t last_used_frame;
};

struct EventBoundaryTag {
    const WidgetEvent* ev;
    TextSlice eb_key;
};

struct FormStateEntry {
    uint32_t element_id;
    uint64_t reset_key_hash;
    bool show_errors;
    uint64_t last_used_frame;
};

struct ActiveFormField {
    uint32_t element_id;
    EtchStr name;
    EtchStr value;
    EtchStr error;
    bool valid;
    bool is_raw_json;
};

struct ActiveFormCtx {
    uint32_t form_elem_id;
    bool show_errors;
    bool submit_requested;
    uint32_t field_offset;
    uint32_t field_count;
};

struct UncontrolledControlSlot {
    uint32_t element_id;
    bool initialized;
    bool checked_val;
    bool has_str_val;
    bool has_num_val;
    bool slider_snapped;
    float num_val;
    double sel_num_val;
    int32_t int_val;
    char* str_val;
    uint32_t str_len;
    uint32_t str_cap;
    uint64_t last_used_frame;
};

enum EventConsumeBits : uint8_t {
    ConsumeNone     = 0u,
    ConsumeClick    = 1u << 0,
    ConsumeDblClick = 1u << 1,
    ConsumeRClick   = 1u << 2,
    ConsumeEscape   = 1u << 3
};

enum class AsyncActionPhase : uint8_t { Empty, Queued, Started, Cancelled };

struct AsyncActionName {
    char value[64];
};

struct RegisteredModule {
    char name[inlay_bundle::max_name_bytes + 1u];
    char* source;
    uint32_t length;
    bool pretranspiled;
};

struct RegisteredModuleSet {
    RegisteredModule* modules;
    uint32_t count;
    uint32_t cap;
};

struct BundleAsset {
    char name[inlay_bundle::max_name_bytes + 1u];
    uint32_t name_len;
    uint32_t kind;
    uint8_t* data;
    uint32_t data_len;
    EtchLoadedTexture cached_tex;
    bool decode_attempted;
};

struct BundleAssetSet {
    BundleAsset* items;
    uint32_t count;
    uint32_t cap;
};

bool inlay_ui_register_module(RegisteredModuleSet& set, EtchStr name, EtchStr source,
                              bool pretranspiled) noexcept;
void inlay_ui_free_modules(RegisteredModuleSet& set) noexcept;

struct PendingDialogSlot {
    JSValue settle[2];
    bool active;
    bool start_failed;
};

// Callback admission and bounded delivery use the same storage. Dequeue just before
// invoking JS so newly admitted work cannot evict an older undelivered command.
struct PendingCommands {
    static constexpr uint32_t capacity = 8u;
    uint32_t ids[capacity], head, count;
    void push(uint32_t id) noexcept { ids[(head + count++) % capacity] = id; }
    uint32_t pop() noexcept {
        uint32_t id = ids[head];
        head = (head + 1u) % capacity;
        --count;
        return id;
    }
};

struct CommandNameEntry {
    uint32_t id;
    char name[64];
};

struct AsyncActionSlot {
    JSValue settle[2];
    char* payload;
    uint32_t payload_length;
    uint32_t name_index;
    uint32_t id;
    AsyncActionPhase phase;
};

struct InspectorConsoleEntry {
    InlayConsoleLevel level;
    uint64_t tick;
    uint64_t frame;
    char* message;
    uint32_t length;
};

static constexpr uint32_t kMaxCachedSvgIcons  = 256u;
static constexpr uint32_t kMaxGroupStack      = 16u;
static constexpr uint32_t kMaxTextInherit     = 32u;
static constexpr uint32_t kMaxFocusWithinStk  = 32u;
static constexpr uint32_t kSelectStateInitCap = 16u;
static constexpr uint32_t kSelectStateSoftCap = 1024u;
static constexpr uint32_t kMaxFocusWithinSlot = 128u;

struct PresenceSnapshotSlot {
    uint32_t element_id;
    uint64_t captured_rev;
    uint64_t last_used_frame;
    uint32_t node_count;
    uint32_t cold_count;
    uint32_t extra_count;
    uint32_t shadow_count;
    uint32_t grad_count;
    uint32_t item_count;
    uint32_t grid_track_count;
    uint32_t text_len;
    uint8_t* blob;
    size_t blob_bytes;
};

struct SvgIconCacheSlot {
    uint64_t key_hash;
    uint16_t icon_id;
    uint64_t last_used_frame;
};

struct SelectStateSlot {
    uint32_t element_id;
    bool open;
    bool reveal_after_layout;
    int32_t highlight_idx;
    uint32_t highlight_id;
    char* filter;
    uint32_t filter_len, filter_cap;
    uint64_t last_used_frame;
};

struct FocusWithinSlot {
    uint32_t element_id;
    bool focused_within;
    uint64_t last_used_frame;
};

struct GroupStateEntry {
    uint32_t name_hash;
    bool hovered;
    bool pressed;
};

struct InheritedTextStyle {
    bool has_color;
    EtchColor color;
    bool has_font_size;
    float font_size;
    bool has_font_id;
    uint16_t font_id;
    bool has_line_height;
    float line_height;
    bool has_letter_spacing;
    float letter_spacing;
};

struct FocusWithinFrameEntry {
    uint32_t element_id;
    bool any_descendant_focused;
};

struct LocalStorageMutation;
struct HostEffect;
struct CommandEffect;

enum NativeVNodeFlags : uint8_t {
    NvnValidKind  = 1u << 0,
    NvnDefaultCol = 1u << 1,
    NvnHasKey     = 1u << 2,
};

struct NativeVNode {
    JSValue tag;
    JSValue props;
    JSValue children;
    JSValue key;
    InlayUiKind kind;
    uint8_t flags;
    uint16_t pad;
    uint32_t inline_cf2;
    uint32_t next_free;
};

struct VNodePool {
    NativeVNode* items;
    uint32_t count;
    uint32_t cap;
    uint32_t free_head;
    JSClassID class_id;
};

struct HotJsAtoms {
    JSAtom tag;
    JSAtom props;
    JSAtom children;
    JSAtom length;
    JSAtom id;
    JSAtom key;
    JSAtom text;
    JSAtom cls;
    JSAtom className;
    JSAtom width;
    JSAtom height;
    JSAtom color;
    JSAtom bg;
    JSAtom background;
    JSAtom fontSize;
    JSAtom gap;
    JSAtom padding;
    JSAtom axis;
    JSAtom onClick;
    JSAtom opacity;
    JSAtom radius;
    JSAtom disabled;
    JSAtom wrap;
    JSAtom actions;
};

struct RegisteredFontFamily {
    char name[64];
    uint16_t font_id;
};

inline constexpr uint32_t kStaticPropsCacheSlots = 64u;
struct StaticPropsCacheEntry {
    JSValue props_ref;
    NodeStyle style;
    ColdVisualStyle cold;
    uint32_t meta;
    uint8_t has_cold;
    uint8_t valid;
};

struct ElementAliasEntry { uint32_t hash; uint32_t eid; };

struct SurfaceStorage {
    InlaySurface pub; // Must remain first member (pointer-interconvertible with InlaySurface*).
    InlayPluginHost* plugin_host = nullptr;
    double last_hmr_check_ms;
    SplitSyncEntry split_sync[16];
    uint32_t split_sync_count;
    ElementAliasEntry* element_aliases;
    uint32_t element_alias_count, element_alias_cap;
    IndetPhaseSlot indet_slots[16];
    uint32_t indet_slot_count;
    HoverTrackEntry* hover_track;
    uint32_t hover_track_count, hover_track_cap;
    AsyncActionName* async_action_names;
    uint32_t async_action_name_count, async_action_name_cap;
    AsyncActionSlot* async_actions;
    uint32_t async_action_cap;
    uint32_t next_async_action;
    bool async_actions_closed;
    bool reload_error;
    bool has_dev_source_map;
    bool runtime_error;
    ActionPolicyEntry* action_policies;
    uint32_t action_policy_count;
    uint32_t action_policy_cap;
    InlayActionAuditFn audit_fn;
    void* audit_user;
    MemoNativeEntry* memo_cache;
    uint32_t memo_cache_cap;
    uint32_t memo_cache_clock;
    size_t memo_cache_bytes;
    JSAtom atom_memo_key;
    JSAtom atom_memo_rev;
    JSAtom atom_eb_key;
    JSAtom atom_sig_tag;
    StaticPropsCacheEntry* static_props_cache;
    HotJsAtoms atoms;
    bool has_hot_js_vals;
    bool globals_installed;
    bool memo_used;
    bool eb_used;
    uint32_t active_eb_depth;
    JSClassID vnode_class_id;
    JSValue vnode_proto;
    JSValue val_switch;
    JSValue val_toggle;
    JSValue val_text;
    JSValue val_box;
    JSValue val_row;
    JSValue val_col;
    JSValue val_scroll;
    JSValue val_button;
    JSValue val_span;
    JSValue val_card;
    JSValue val_h_slow;
    TextSlice draw_eb_key;
    EventBoundaryTag event_eb_tags[kMaxEventBoundaryTags];
    uint32_t event_eb_tag_count;
    FormStateEntry* form_states;
    uint32_t form_state_count;
    uint32_t form_state_cap;
    ActiveFormField* form_field_pool;
    uint32_t form_field_pool_used;
    uint32_t form_field_pool_cap;
    ActiveFormCtx* active_form;
    UncontrolledControlSlot* uncontrolled_slots;
    uint32_t uncontrolled_count;
    uint32_t uncontrolled_cap;
    uint32_t safe_area_top_depth;
    bool has_view_width;
    ContainerWidthEntry* container_widths;
    uint32_t container_width_count;
    uint32_t container_width_cap;
    uint32_t draw_path_id;
    bool needs_container_rebuild;
    uint8_t child_consumed_mask;
    uint8_t child_bubbled_mask;
    int16_t overlay_z_base;
    uint8_t* bootstrap_bc;
    size_t bootstrap_bc_len;
    uint8_t* bootstrap_globals_bc;
    size_t bootstrap_globals_bc_len;
    InlaySurface* host_surface;
#if defined(INLAY_ENABLE_NET)
    struct InlayNet* net;
#endif
    bool validating_candidate;
    HostEffect* host_effects;
    CommandEffect* staged_commands;
    float staged_zoom;
    bool has_staged_zoom;
    RegisteredModule* modules;
    uint32_t module_count;
    uint32_t module_cap;
    PendingDialogSlot pending_dialogs[8];
    EtchFileDialogInbox* dialog_inbox; // belongs to this committed VM, never borrowed by staging
    CommandNameEntry* command_names;
    uint32_t command_name_count;
    uint32_t command_name_cap;
    PendingCommands commands;
    uint32_t last_view_id;
    InlayStorageGetFn storage_get_fn;
    InlayStorageSetFn storage_set_fn;
    InlayStorageRemoveFn storage_remove_fn;
    InlayStorageKeysFn storage_keys_fn;
    void* storage_user;
    struct LocalStorageEntry {
        char* key;
        char* value;
    };
    LocalStorageEntry* ls_entries;
    uint32_t ls_count;
    uint32_t ls_cap;
    LocalStorageMutation* ls_mutations;
    uint32_t* node_drawn_ids;
    uint32_t  node_drawn_cap;
    InspectorConsoleEntry inspector_console[kInspectorConsoleCap];
    uint32_t  inspector_console_head;
    uint32_t  inspector_console_count;
    uint32_t  inspector_selected_node;
    uint32_t  inspector_hovered_node;
    uint32_t  inspector_collapsed_paths[kInspectorCollapsedCap];
    uint32_t  inspector_collapsed_count;
    uint32_t  inspector_pick_down_node;
    uint8_t   inspector_tab;
    bool      inspector_open;
    bool      inspector_pick_mode;
    bool      inspector_pick_armed;
    bool      inspector_pick_fallback_down;
    bool      inspector_bounds_primed;
    SvgIconCacheSlot      svg_icon_cache[kMaxCachedSvgIcons];
    uint32_t              svg_icon_cache_count;
    SelectStateSlot*      select_states;
    uint32_t              select_state_count;
    uint32_t              select_state_cap;
    PresenceSnapshotSlot* presence_snapshots;
    uint32_t              presence_snapshot_count;
    uint32_t              presence_snapshot_cap;
    size_t                presence_snapshot_bytes;
    bool                  in_presence_replay;
    uint32_t              selection_group_depth;
    FocusWithinSlot       focus_within_slots[kMaxFocusWithinSlot];
    uint32_t              focus_within_slot_count;
    GroupStateEntry       group_stack[kMaxGroupStack];
    uint32_t              group_depth;
    InheritedTextStyle    text_inherit_stack[kMaxTextInherit];
    uint32_t              text_inherit_depth;
    FocusWithinFrameEntry focus_within_stack[kMaxFocusWithinStk];
    uint32_t              focus_within_depth;
    bool                  cur_node_focus_within;
    bool                  in_cached_layout;
    uint32_t              active_canvas_spec_idx;
    bool                  in_canvas_paint;
    InlayUiStringsStorage ui_strings;
    InlayI18n*            i18n;
    InlayI18n*            host_i18n;
    RegisteredFontFamily* registered_fonts;
    uint32_t              registered_font_count;
    uint32_t              registered_font_cap;
    RegisteredFontFamily* bundle_fonts;
    uint32_t              bundle_font_count;
    uint32_t              bundle_font_cap;
    uint16_t*             active_bundle_font_slots;
    uint32_t              active_bundle_font_slot_count;
    uint32_t              active_bundle_font_slot_cap;
    uint16_t*             free_bundle_font_slots;
    uint32_t              free_bundle_font_slot_count;
    uint32_t              free_bundle_font_slot_cap;
    uint8_t               reads_system_prefs;
    uint64_t              last_locale_hash;
    uint64_t              last_i18n_rev;
    EtchLayoutDirection   last_layout_dir;
    float                 last_text_scale;
    bool                  last_dark_mode;
    bool                  last_reduced_motion;
    bool                  last_high_contrast;
    bool                  i18n_dirty;
    char                  staged_locale[32];
    InlayDirMode          staged_dir_mode;
    bool                  build_is_rtl;
    bool                  draw_is_rtl;
    uint32_t              choice_group, choice_member, choice_index;
    uint64_t              choice_frame;
    bool                  pending_effects;
    uint64_t              pending_effects_tree_rev;
    uint64_t              drawn_tree_rev;
    uint64_t              drawn_frame;
    uint32_t              effect_layout_marker_id;
    uint32_t              effect_layout_epoch;
    BundleAssetSet        bundle_assets;
};
static_assert(std::is_standard_layout_v<SurfaceStorage>);
static_assert(offsetof(SurfaceStorage, pub) == 0);

inline SurfaceStorage* inlay_ui_ext(InlaySurface* s) noexcept {
    return reinterpret_cast<SurfaceStorage*>(s);
}

inline const SurfaceStorage* inlay_ui_ext(const InlaySurface* s) noexcept {
    return reinterpret_cast<const SurfaceStorage*>(s);
}

inline uint32_t inlay_ui_lookup_element_alias(const InlaySurface* s, uint32_t hash) noexcept {
    if (!s || !hash) return 0u;
    const SurfaceStorage* e = inlay_ui_ext(s);
    for (uint32_t i = e->element_alias_count; i > 0u; --i) {
        const auto& entry = e->element_aliases[i - 1u];
        if (entry.hash == hash) return entry.eid;
    }
    return 0u;
}

inline void inlay_ui_reset_rebuild_pools(RebuildTreePools& p) noexcept {
    p.node_count = 0u;
    p.text_used = 0u;
    p.boundary_root_count = 0u;
    p.cur_eb_key = {};
    p.uses_responsive_cls = false;
    p.responsive_cls_hits = 0u;
    p.dir_cls_hits = 0u;
#define INLAY_RESET_POOL(T, ptr, cnt, cap) p.cnt = 0u;
    INLAY_FOR_EACH_REBUILD_AUX_POOL(INLAY_RESET_POOL)
#undef INLAY_RESET_POOL
}

inline void inlay_ui_destroy_rebuild_pools(RebuildTreePools& p) noexcept {
    SDL_free(p.nodes);
    SDL_free(p.styles);
    SDL_free(p.node_extra_idx);
    SDL_free(p.text);
    SDL_free(p.handlers);
    SDL_free(p.handler_eb_keys);
#define INLAY_FREE_REBUILD_POOL(T, ptr, cnt, cap) SDL_free(p.ptr);
    INLAY_FOR_EACH_REBUILD_AUX_POOL(INLAY_FREE_REBUILD_POOL)
#undef INLAY_FREE_REBUILD_POOL
    p = {};
}

inline void inlay_ui_commit_staged_pools(InlaySurface* dst, InlaySurface* src) noexcept {
    inlay_ui_destroy_rebuild_pools(dst->tree);
    dst->tree = src->tree;
    src->tree = {};

    SDL_free(dst->source);
    dst->source = src->source;
    dst->source_capacity = src->source_capacity;
    src->source = nullptr;
    src->source_capacity = 0u;

    SDL_free(dst->state);
    dst->state = src->state;
    dst->state_size = src->state_size;
    dst->state_capacity = src->state_capacity;
    src->state = nullptr;
    src->state_size = 0u;
    src->state_capacity = 0u;

    SDL_free(dst->timers);
    dst->timers = src->timers;
    dst->timer_cap = src->timer_cap;
    dst->next_timer = src->next_timer;
    src->timers = nullptr;
    src->timer_cap = 0u;

    auto* de = inlay_ui_ext(dst);
    auto* se = inlay_ui_ext(src);
    SDL_free(de->memo_cache);
    de->memo_cache = se->memo_cache;
    de->memo_cache_cap = se->memo_cache_cap;
    de->memo_cache_clock = se->memo_cache_clock;
    de->memo_cache_bytes = se->memo_cache_bytes;
    se->memo_cache = nullptr;
    se->memo_cache_cap = 0u;
    se->memo_cache_clock = 0u;
    se->memo_cache_bytes = 0u;
    de->pending_effects = se->pending_effects;
    de->pending_effects_tree_rev = se->pending_effects_tree_rev;
    de->effect_layout_marker_id = 0u;
    se->pending_effects = false;
    se->pending_effects_tree_rev = 0u;
    se->effect_layout_marker_id = 0u;

    if (de->node_drawn_ids && dst->tree.node_capacity > de->node_drawn_cap) {
        auto* nd = static_cast<uint32_t*>(
            SDL_realloc(de->node_drawn_ids, size_t(dst->tree.node_capacity) * sizeof(uint32_t)));
        if (nd) {
            std::memset(nd + de->node_drawn_cap, 0,
                        size_t(dst->tree.node_capacity - de->node_drawn_cap) * sizeof(uint32_t));
            de->node_drawn_ids = nd;
            de->node_drawn_cap = dst->tree.node_capacity;
        }
    }
}

inline const CoreNodeExtra* inlay_ui_get_core_extra(const InlaySurface* s, uint32_t node_index) noexcept {
    if (!s->tree.node_extra_idx || node_index >= s->tree.node_capacity) return nullptr;
    const uint32_t idx = s->tree.node_extra_idx[node_index];
    return (idx != INLAY_UI_NONE && idx < s->tree.core_extra_count) ? &s->tree.core_extras[idx] : nullptr;
}

// Coalescing adjacent labels and eliding their draw nodes must agree on which
// content is inert. In particular a hidden run must never leak into its sibling.
inline bool inlay_ui_plain_label(const InlaySurface* s, uint32_t i) noexcept {
    const auto& n = s->tree.nodes[i];
    const auto& st = s->tree.styles[i];
    return n.kind == INLAY_UI_TEXT && n.first_child == INLAY_UI_NONE &&
           !(st.flags3 & (Nf3Hidden | Nf3ClassHidden | Nf3HasSignalBind | Nf3BoundText)) &&
           st.flags == 0u && st.flags2 == 0u && !st.color.set &&
           st.cold_idx == INLAY_UI_NONE && !inlay_ui_get_core_extra(s, i);
}

inline void inlay_ui_stamp_drawn(InlaySurface* s, uint32_t node_index, uint32_t etch_id) noexcept {
    auto* e = inlay_ui_ext(s);
    if (e->node_drawn_ids && node_index < e->node_drawn_cap) {
        e->node_drawn_ids[node_index] = etch_id;
    }
}

// ============================================================================
// Inline Shared Utilities
// ============================================================================

inline bool inlay_ui_str_eq(const char* chars, size_t len, const char* lit) noexcept {
    const size_t n = std::strlen(lit);
    return len == n && (n == 0 || (chars && !std::memcmp(chars, lit, n)));
}

inline bool inlay_ui_equal(EtchStr value, const char* lit) noexcept {
    return inlay_ui_str_eq(value.chars, value.length, lit);
}

inline uint32_t inlay_ui_content_index(const InlaySurface* s, InlayUiKind kind, EtchStr name) noexcept {
    for (uint32_t i = 0; i < s->content_count; ++i) {
        if (s->content[i].kind == kind && inlay_ui_equal(name, s->content[i].name)) return i;
    }
    return s->content_count;
}

inline EtchStr inlay_ui_slice(const InlaySurface* s, TextSlice sl) noexcept {
    return sl.len ? EtchStr{s->tree.text + sl.off, sl.len, false} : EtchStr{};
}

inline EtchStr inlay_ui_frame_text(InlaySurface* s, EtchStr text) noexcept {
    return text.length ? etch_frame_arena_push_str(s->etch, text.chars, text.length) : EtchStr{};
}

inline EtchStr inlay_ui_surface_str(const InlaySurface* s, InlayUiStringId id, EtchStr fallback) noexcept {
    return s ? inlay_ui_string_get(inlay_ui_ext(s)->ui_strings, id, fallback) : fallback;
}

inline double inlay_ui_now_ms(const InlaySurface* s) noexcept {
    return double(SDL_GetPerformanceCounter()) * 1000.0 / s->frequency;
}

inline float inlay_ui_line_height(const NodeStyle& st, const ColdVisualStyle* cold, float font,
                                  const InheritedTextStyle* inherited) noexcept {
    if (cold && (cold->cflags & CfHasLineHeight)) return cold->line_height;
    if (st.type_role) {
        const auto m = etch_type_metrics(static_cast<EtchTypeRole>(st.type_role - 1u));
        return font * (m.line_height / m.size);
    }
    return inherited && inherited->has_line_height ? inherited->line_height : 0.f;
}

inline void inlay_ui_wake_at(InlaySurface* s, double when) noexcept {
    if (s->native_wake_ms <= 0. || when < s->native_wake_ms) s->native_wake_ms = when;
}

inline bool inlay_ui_box_container(InlayUiKind kind) noexcept {
    return kind == INLAY_UI_BOX || kind == INLAY_UI_SCROLL || kind == INLAY_UI_CARD ||
           kind == INLAY_UI_POPOVER || kind == INLAY_UI_FORM || kind == INLAY_UI_INPUT_GROUP ||
           kind == INLAY_UI_SELECTION_GROUP || kind == INLAY_UI_SAFE_AREA;
}

inline bool inlay_ui_has_control_size(InlayUiKind kind) noexcept {
    switch (kind) {
        case INLAY_UI_BUTTON: case INLAY_UI_INPUT: case INLAY_UI_CHECKBOX: case INLAY_UI_TOGGLE:
        case INLAY_UI_TABS: case INLAY_UI_SELECT: case INLAY_UI_COMBOBOX:
        case INLAY_UI_RADIO_GROUP: case INLAY_UI_TOGGLE_GROUP: case INLAY_UI_SLIDER: return true;
        default: return false;
    }
}

inline float inlay_ui_control_font(const NodeStyle& st, const EtchControlMetrics& m) noexcept {
    return (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : m.font;
}

inline EtchControlMetrics inlay_ui_control_metrics(const InlaySurface* s, const NodeStyle& st) noexcept {
    return etch_control_metrics(static_cast<EtchControlSize>(st.control_size), etch_is_touch_density(s->etch));
}

inline void inlay_ui_init_node_style(NodeStyle& st) noexcept {
    st = {};
    st.font_size = 15.f;
    st.opacity = 1.f;
    st.handler = INLAY_UI_NONE;
    st.cold_idx = INLAY_UI_NONE;
    st.ext_idx = INLAY_UI_NONE;
    st.flex_shrink = 1.f;
}

template <typename T>
inline uint32_t inlay_ui_alloc_pool(InlaySurface* s, T*& pool, uint32_t& count, uint32_t& cap,
                                    uint32_t need, uint32_t hard_cap) {
    if (need == 0u) return 0u;
    if (need > hard_cap || count > hard_cap - need) {
        JS_ThrowInternalError(s->js, "UI auxiliary pool capacity exceeded");
        return INLAY_UI_NONE;
    }
    if (!inlay_grow_pod(pool, cap, count + need, 32u, hard_cap)) {
        JS_ThrowInternalError(s->js, "UI auxiliary pool allocation failed");
        return INLAY_UI_NONE;
    }
    const uint32_t offset = count;
    count += need;
    return offset;
}

inline const ColdVisualStyle* inlay_ui_get_cold(const InlaySurface* s, const NodeStyle& st) noexcept {
    return (st.cold_idx != INLAY_UI_NONE && st.cold_idx < s->tree.cold_visual_count)
        ? &s->tree.cold_visuals[st.cold_idx]
        : nullptr;
}

inline ColorRef inlay_ui_eff_bg(const NodeStyle& st, const ColdVisualStyle* cold, bool dark) noexcept {
    return (dark && cold && cold->dark_bg.set) ? cold->dark_bg : st.bg;
}

inline ColorRef inlay_ui_eff_border(const NodeStyle& st, const ColdVisualStyle* cold, bool dark) noexcept {
    return (dark && cold && cold->dark_border_color.set) ? cold->dark_border_color : st.border_color;
}

inline ColorRef inlay_ui_eff_text(const NodeStyle& st, const ColdVisualStyle* cold, bool dark) noexcept {
    return (dark && cold && cold->dark_text_color.set) ? cold->dark_text_color : st.color;
}

inline void inlay_ui_init_cold_visual(ColdVisualStyle& c) noexcept {
    c = {};
    c.col_span = 1u;
    c.row_span = 1u;
    c.gradient_idx = INLAY_UI_NONE;
    c.backdrop_saturation = 1.f;
    c.backdrop_brightness = 1.f;
    c.hover_scale = 1.f;
    c.press_scale = 1.f;
    c.hover_opacity = 1.f;
    c.gh_opacity = 1.f;
    c.gh_scale = 1.f;
    c.ga_opacity = 1.f;
    c.ga_scale = 1.f;
    c.fw_border_width = 1.f;
    c.fw_ring_width = -1.f;
    c.focus_ring_width = -1.f;
    c.static_ring_width = -1.f;
    c.transform = {0.f, 0.f, 1.f, 1.f, 0.f};
    c.svg_vb[0] = 0.f; c.svg_vb[1] = 0.f; c.svg_vb[2] = 24.f; c.svg_vb[3] = 24.f;
    c.svg_stroke_width = 2.f;
    c.leading_icon_id = uint16_t(ETCH_INVALID_ICON);
    c.trailing_icon_id = uint16_t(ETCH_INVALID_ICON);
    c.exit_scale = 0.96f;
    c.exit_y = 4.f;
    c.on_hover_handler = INLAY_UI_NONE;
    c.on_focus_handler = INLAY_UI_NONE;
    c.on_key_handler = INLAY_UI_NONE;
    c.on_text_handler = INLAY_UI_NONE;
    c.dnd_idx = INLAY_UI_NONE;
}

inline ColdVisualStyle* inlay_ui_ensure_cold(InlaySurface* s, NodeStyle& st) {
    if (st.cold_idx != INLAY_UI_NONE && st.cold_idx < s->tree.cold_visual_count)
        return &s->tree.cold_visuals[st.cold_idx];
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.cold_visuals, s->tree.cold_visual_count,
                                             s->tree.cold_visual_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return nullptr;
    auto& c = s->tree.cold_visuals[idx];
    inlay_ui_init_cold_visual(c);
    st.cold_idx = idx;
    return &c;
}

// ============================================================================
// Cross-Module Function Contracts
// ============================================================================

// Core VM / JS property, reconciler & tick lifecycle helpers (src/inlay_ui.cpp)
bool inlay_ui_ensure_parse_vm(InlaySurface* s) noexcept;
JSValue inlay_ui_parse_json(InlaySurface* s, EtchStr json, uint32_t max_bytes = 0u);
bool inlay_ui_ensure_timers_cap(InlaySurface* s, uint32_t needed) noexcept;
bool inlay_ui_ensure_async_actions_cap(InlaySurface* s, uint32_t needed) noexcept;
bool inlay_ui_ensure_edit_buffer(InlaySurface* s, uint32_t needed) noexcept;
void inlay_ui_destroy_transient_state(InlaySurface* s) noexcept;
void inlay_ui_record_error(InlaySurface* s, const char* message);
void inlay_ui_record_reload_error(InlaySurface* s, const char* message);
int inlay_ui_interrupt(JSContext*, void* opaque);
void inlay_ui_begin_tick(InlaySurface* s, double budget_scale = 1.0);
bool inlay_ui_finish_tick(InlaySurface* s, uint64_t start);
bool inlay_ui_finish_tick_ex(InlaySurface* s, uint64_t start, bool allow_nonfatal);
void inlay_ui_clear_handlers(InlaySurface* s) noexcept;
void inlay_ui_clear_timers(InlaySurface* s) noexcept;
void inlay_ui_clear_rejections(InlaySurface* s) noexcept;
void inlay_ui_throw_first_rejection(InlaySurface* s);
void inlay_ui_emit_runtime_console_error(InlaySurface* s, const char* msg) noexcept;
bool inlay_ui_save_state(InlaySurface* s, const char* bytes, size_t length);
bool inlay_ui_install_state(InlaySurface* s, JSValueConst global);
void inlay_ui_rejection_tracker(JSContext* js, JSValueConst promise, JSValueConst, bool handled, void* opaque);
void inlay_ui_sync_state_json(InlaySurface* s);
bool inlay_ui_drain_jobs(InlaySurface* s);
bool inlay_ui_rebuild(InlaySurface* s, bool eager_state);
void inlay_ui_register_signals(InlaySurface* s, JSValueConst global);
void inlay_ui_signal_phase(InlaySurface* s, JSValueConst global, const char* phase);
bool inlay_ui_is_signal_value(InlaySurface* s, JSValueConst v) noexcept;
inline bool inlay_ui_is_reactive_value(InlaySurface* s, JSValueConst v) noexcept {
    return JS_IsFunction(s->js, v) || inlay_ui_is_signal_value(s, v);
}
bool inlay_ui_bind_node_signals(InlaySurface* s, JSValueConst props, uint32_t node,
                                InlayUiKind kind, bool default_col_hint);
bool inlay_ui_bind_text_children_signal(InlaySurface* s, JSValueConst children, uint32_t node);
bool inlay_ui_parse_sizing_value(InlaySurface* s, JSValueConst v, const char* name,
                                 uint8_t* out_kind, float* out_val,
                                 uint16_t* io_flags2, uint16_t explicit_bit,
                                 bool throw_on_invalid = true);
void inlay_ui_signal_tick_begin(InlaySurface* s, JSValueConst global) noexcept;
bool inlay_ui_signal_result(InlaySurface* s, JSValueConst global, JSValueConst result);
bool inlay_ui_signal_can_stay_local(InlaySurface* s, JSValueConst global, JSValueConst result);
bool inlay_ui_commit_event_update(InlaySurface* s, JSValueConst global, bool local);
void inlay_ui_clear_context(InlaySurface* s);
void inlay_ui_commit_storage_stage(InlaySurface* live, InlaySurface* stage);
void inlay_ui_discard_storage_stage(InlaySurface* stage);
inline constexpr uint8_t kReadsSafeArea = 1u;
inline constexpr uint8_t kReadsKeyboardInset = 2u;
inline constexpr uint8_t kReadsPrefsLocale = 1u << 0;
inline constexpr uint8_t kReadsPrefsDir    = 1u << 1;
inline constexpr uint8_t kReadsPrefsScale  = 1u << 2;
inline constexpr uint8_t kReadsPrefsTheme  = 1u << 3;
inline constexpr uint8_t kReadsPrefsAll    = 0x0Fu;

uint16_t inlay_ui_resolve_font_family(const InlaySurface* s, const char* name, size_t len) noexcept;
CalendarLabels inlay_ui_calendar_labels(const InlaySurface* s, int month) noexcept;
bool inlay_ui_parse_a11y_role(const char* name, size_t len, EtchA11yRole* out) noexcept;
bool inlay_ui_effective_is_rtl(const InlaySurface* s) noexcept;
EtchStr inlay_ui_effective_locale(const InlaySurface* s, char buf[32]) noexcept;
bool inlay_ui_check_system_prefs_changed(InlaySurface* s) noexcept;
void inlay_ui_sync_surface_i18n_locale(InlaySurface* s) noexcept;
CoreNodeExtra* inlay_ui_ensure_core_extra(InlaySurface* s, uint32_t node_index);
void inlay_ui_parse_dir_prop(InlaySurface* s, JSValueConst props, NodeStyle& st);
void inlay_ui_parse_a11y_props(InlaySurface* s, JSValueConst props, uint32_t node_index);

MobileInputProps inlay_ui_parse_mobile_input(InlaySurface* s, JSValueConst props);
void inlay_ui_parse_widget_icon(InlaySurface* s, JSValueConst props, NodeStyle& st);
void inlay_ui_parse_safe_area(InlaySurface* s, JSValueConst props, bool empty, NodeStyle& st);
void inlay_ui_apply_mobile_insets(const InlaySurface* s, uint32_t flags,
                                  EtchPadding& padding, EtchPadding& margin) noexcept;
void inlay_ui_set_overlay_back(WidgetEvents* events, EtchStr action, uint32_t handler, int32_t z, uint32_t select_id = 0u) noexcept;
bool inlay_ui_choice_number(const InlaySurface* s, const NodeStyle& st, double* out) noexcept;
EtchStr inlay_ui_format_choice_number(InlaySurface* s, double v) noexcept;
void inlay_ui_emit_selection_value(InlaySurface* s, WidgetEvents* events, const NodeStyle& host,
                                   const NodeStyle* item, int32_t fallback);
void inlay_ui_draw_mobile_widget(InlaySurface* s, uint32_t index, uint32_t id, const EtchTheme& theme,
                                  bool use_layer, WidgetEvents* events);

// Ordered union of viewport and container thresholds. Cls cache keys and memo
// replay reserve three bits each; adding a threshold requires widening both.
struct InlayBreakpoint {
    const char* prefix;
    float width;
};
inline constexpr InlayBreakpoint kInlayBreakpoints[] = {
    {"@sm:", 360.f}, {"sm:", 480.f}, {"@md:", 560.f}, {"md:", 768.f},
    {"@lg:", 840.f}, {"lg:", 1024.f}, {"xl:", 1280.f}
};
static_assert(sizeof(kInlayBreakpoints) / sizeof(InlayBreakpoint) < 8u);
inline uint8_t inlay_ui_responsive_width_bucket(float w, bool containers_only = false) noexcept {
    uint8_t bucket = 0u;
    for (const auto& bp : kInlayBreakpoints) {
        if (w < bp.width) break;
        if (!containers_only || bp.prefix[0] == '@') ++bucket;
    }
    return bucket;
}
void inlay_ui_note_responsive_cls(InlaySurface* s) noexcept;
inline void inlay_ui_note_dir_cls(InlaySurface* s) noexcept {
    if (!s) return;
    ++s->tree.dir_cls_hits;
    auto* e = inlay_ui_ext(s);
    e->reads_system_prefs |= kReadsPrefsDir;
    e->last_layout_dir = inlay_ui_effective_is_rtl(s) ? ETCH_LAYOUT_RTL : ETCH_LAYOUT_LTR;
}
inline void inlay_ui_clear_static_props_cache(InlaySurface* s) noexcept {
    if (!s) return;
    auto* e = inlay_ui_ext(s);
    if (!e->static_props_cache) return;
    for (uint32_t i = 0u; i < kStaticPropsCacheSlots; ++i) {
        if (e->static_props_cache[i].valid) {
            if (s->js) JS_FreeValue(s->js, e->static_props_cache[i].props_ref);
            e->static_props_cache[i].props_ref = JS_UNDEFINED;
            e->static_props_cache[i].valid = 0u;
        }
    }
}
inline void inlay_ui_clear_memo_cache(InlaySurface* s) noexcept {
    if (!s) return;
    inlay_ui_clear_static_props_cache(s);
    auto* e = inlay_ui_ext(s);
    if (e->memo_cache) {
        for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
            SDL_free(e->memo_cache[i].blob);
            e->memo_cache[i] = {};
        }
    }
    e->memo_cache_clock = 0u;
    e->memo_cache_bytes = 0u;
}
void inlay_ui_record_container_width(InlaySurface* s, uint32_t path_id, float width_px) noexcept;
bool inlay_ui_ensure_node_capacity_for(InlaySurface* s, uint32_t extra);
bool inlay_ui_ensure_text_space(InlaySurface* s, size_t extra);
uint32_t inlay_ui_hash_slot_id(uint32_t slot, InlayUiKind kind) noexcept;
uint32_t inlay_ui_splice_memo_native(InlaySurface* s, uint32_t memo_key, uint32_t memo_rev, uint32_t sibling_slot);
void inlay_ui_store_memo_native(InlaySurface* s, uint32_t memo_key, uint32_t memo_rev,
                                uint32_t node_start, uint32_t cold_start, uint32_t extra_start,
                                uint32_t text_start, uint32_t handler_start, uint32_t shadow_start,
                                uint32_t grad_start, uint32_t item_start, uint32_t grid_track_start,
                                uint32_t resp_hits_start, uint32_t dir_hits_start, bool root_explicit_id) noexcept;
TextSlice inlay_ui_copy_text_slice(InlaySurface* s, JSValueConst value);
EtchStr inlay_ui_copy_text(InlaySurface* s, JSValueConst value);
TextSlice inlay_ui_string_slice_prop(InlaySurface* s, JSValueConst obj, const char* name);
EtchStr inlay_ui_string_prop(InlaySurface* s, JSValueConst obj, const char* name);
bool inlay_ui_opt_number_prop(InlaySurface* s, JSValueConst obj, const char* name, float* out,
                              bool unbounded = false, double min_v = -1.0, double max_v = 16384.0);
bool inlay_ui_bool_prop(InlaySurface* s, JSValueConst obj, const char* name);
bool inlay_ui_opt_bool_prop(InlaySurface* s, JSValueConst obj, const char* name, bool* out);
bool inlay_ui_opt_uint_prop(InlaySurface* s, JSValueConst obj, const char* name,
                            uint32_t max_value, uint32_t* out);
bool inlay_ui_opt_int_prop(InlaySurface* s, JSValueConst obj, const char* name,
                           int32_t min_value, int32_t max_value, int32_t* out);
uint32_t inlay_ui_register_handler(InlaySurface* s, JSValueConst fn);
bool inlay_ui_parse_event_prop(InlaySurface* s, JSValueConst props, const char* name,
                               TextSlice* out_action, uint32_t* out_handler);
bool inlay_ui_check_watchdog(InlaySurface* s) noexcept;
void inlay_ui_queue_event(InlaySurface* s, WidgetEvents* events, EtchStr name, uint32_t handler,
                          EtchStr payload, bool is_click = false);
inline int16_t inlay_ui_floating_z(const InlaySurface* s, int16_t default_z, int16_t nested_offset,
                                   const ColdVisualStyle* cold) noexcept {
    if (cold && (cold->cflags & CfHasZIndex)) return cold->z_index;
    const int16_t base = inlay_ui_ext(s)->overlay_z_base;
    if (base > 0) {
        const int32_t lifted = int32_t(base) + int32_t(nested_offset);
        return static_cast<int16_t>(lifted > 30000 ? 30000 : lifted);
    }
    return default_z;
}
inline int16_t inlay_ui_next_overlay_base(int16_t prev_base, int16_t host_z) noexcept {
    const int32_t from_prev = prev_base > 0 ? (int32_t(prev_base) + 40) : 0;
    const int32_t from_host = int32_t(host_z) + 20;
    const int32_t next = from_prev > from_host ? from_prev : from_host;
    return static_cast<int16_t>(next > 29000 ? 29000 : next);
}

// Host bridge, action policy, async actions, JS globals & .d.ts export (src/inlay_ui_bridge.cpp)
void inlay_ui_release_async_action(InlaySurface* s, AsyncActionSlot& slot, bool notify_host) noexcept;
void inlay_ui_retire_async_actions(InlaySurface* s) noexcept;
AsyncActionSlot* inlay_ui_find_async_action(InlaySurface* s, uint32_t id) noexcept;
bool inlay_ui_check_action_authorized(InlaySurface* s, EtchStr name, EtchStr payload);
void inlay_ui_install_host_globals(InlaySurface* s, JSValueConst global);
#if defined(INLAY_ENABLE_NET)
bool inlay_net_install(InlaySurface*, JSValueConst global);
void inlay_net_shutdown(InlaySurface*);
void inlay_net_retire_vm(InlaySurface*);
void inlay_net_pump(InlaySurface*);
#endif
void inlay_ui_commit_host_effects(InlaySurface* live, InlaySurface* stage);
void inlay_ui_discard_host_effects(InlaySurface* stage);

// VM bootstrap, ESM loader & transactional HMR reload (src/inlay_ui_hmr.cpp)
char* inlay_ui_module_normalize_cb(JSContext* ctx, const char* base_name, const char* name, void* opaque);
JSModuleDef* inlay_ui_module_loader_cb(JSContext* ctx, const char* module_name, void* opaque);
bool inlay_ui_init_vm_context(InlaySurface* s, const char** out_err);
bool inlay_ui_load_script(InlaySurface* s, EtchStr script, bool is_hmr = false);
bool inlay_ui_install_source_map(JSContext*, const char* json, size_t size);
JSValue inlay_ui_resolve_vnode(InlaySurface* s, JSValue tree);
inline bool inlay_ui_effects_ready_to_flush(const InlaySurface* s) noexcept {
    const auto* e = inlay_ui_ext(s);
    if (!e->pending_effects || e->drawn_tree_rev < e->pending_effects_tree_rev) return false;
    if (!s->etch) return true;
    if (!etch_frame_in_progress(s->etch)) return true;
    if (e->effect_layout_marker_id == 0u) return false;
    EtchContext* prev = etch_current_context();
    etch_set_current_context(s->etch);
    EtchElementGeometry geom = {};
    const bool completed = etch_element_geometry(e->effect_layout_marker_id, &geom);
    etch_set_current_context(prev);
    return completed;
}

void inlay_ui_flush_pending_effects(InlaySurface* s, JSValueConst global);
void inlay_ui_rethrow_pending_effect_error(InlaySurface* s, JSValueConst global);
bool inlay_ui_run_post_layout_effects(InlaySurface* s);
void inlay_ui_dispatch_due_timers(InlaySurface* s, double current);
bool inlay_ui_isolate_timer_exception(InlaySurface* s);
void inlay_ui_free_bundle_assets(EtchContext* ctx, BundleAssetSet& set) noexcept;
void inlay_ui_trim_bundle_textures(InlaySurface* s) noexcept;
bool inlay_ui_resolve_bundle_image(InlaySurface* s, EtchStr src, InlayImageResult* out) noexcept;

inline bool inlay_ui_resolve_image(InlaySurface* s, EtchStr alt, EtchStr src, InlayImageResult* out) noexcept {
    if (!s || !out || !src.chars || src.length == 0u) return false;
    *out = {};
    if (s->image_resolver_fn &&
        s->image_resolver_fn(alt, src, out, s->image_resolver_user_data) &&
        out->texture != nullptr) {
        return true;
    }
    *out = {};
    return inlay_ui_resolve_bundle_image(s, src, out) && out->texture != nullptr;
}

inline bool slot_inactive_before_previous_frame(uint64_t last_used, uint64_t frame_counter) noexcept {
    return last_used < (frame_counter > 1u ? frame_counter - 1u : frame_counter);
}

template <typename SlotT>
inline uint32_t inlay_ui_lru_acquire_slot(SlotT*& arr, uint32_t& count, uint32_t& cap,
                                          uint32_t init_cap, uint32_t soft_cap, uint32_t hard_cap,
                                          uint32_t element_id, uint64_t frame_counter,
                                          bool* out_created = nullptr) noexcept {
    for (uint32_t i = 0u; i < count; ++i) {
        if (arr[i].element_id == element_id) {
            arr[i].last_used_frame = frame_counter;
            if (out_created) *out_created = false;
            return i;
        }
    }
    const uint32_t eff_hard = hard_cap >= soft_cap ? hard_cap : soft_cap;
    if (count < soft_cap && inlay_grow_pod(arr, cap, count + 1u, init_cap, eff_hard)) {
        const uint32_t idx = count++;
        arr[idx] = {};
        arr[idx].element_id = element_id;
        arr[idx].last_used_frame = frame_counter;
        if (out_created) *out_created = true;
        return idx;
    }
    uint32_t victim = INLAY_UI_NONE;
    for (uint32_t i = 0u; i < count; ++i) {
        if (slot_inactive_before_previous_frame(arr[i].last_used_frame, frame_counter) &&
            (victim == INLAY_UI_NONE || arr[i].last_used_frame < arr[victim].last_used_frame)) {
            victim = i;
        }
    }
    if (victim != INLAY_UI_NONE) {
        arr[victim] = {};
        arr[victim].element_id = element_id;
        arr[victim].last_used_frame = frame_counter;
        if (out_created) *out_created = true;
        return victim;
    }
    if (inlay_grow_pod(arr, cap, count + 1u, init_cap, eff_hard)) {
        const uint32_t idx = count++;
        arr[idx] = {};
        arr[idx].element_id = element_id;
        arr[idx].last_used_frame = frame_counter;
        if (out_created) *out_created = true;
        return idx;
    }
    if (out_created) *out_created = false;
    return INLAY_UI_NONE;
}

// Core widget rendering, box population & error card (src/inlay_ui_draw.cpp)
bool inlay_ui_node_captures_pointer(const InlaySurface* s, const NodeStyle& st,
                                    const ColdVisualStyle* cold, const CoreNodeExtra* extra) noexcept;
void inlay_ui_dispatch_box_interaction(InlaySurface* s, uint32_t index, uint32_t id, WidgetEvents* events);
EtchSizing inlay_ui_resolve_sizing(const InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold,
                                   bool vertical, EtchSizing fallback) noexcept;
EtchCorners inlay_ui_resolve_corners(const NodeStyle& st, const ColdVisualStyle* cold,
                                     const EtchTheme& theme, float fallback) noexcept;
void inlay_ui_populate_box_desc(InlaySurface* s, const NodeStyle& st, const EtchTheme& theme,
                                uint32_t id, EtchBoxDesc& box, bool use_layer, bool button_shell = false) noexcept;
bool inlay_ui_skip_hidden(InlaySurface* s, uint32_t index, uint32_t parent) noexcept;
void inlay_ui_draw_node(InlaySurface* s, uint32_t index, uint32_t parent,
                        const EtchTheme& theme, WidgetEvents* events);
void inlay_ui_draw_error_card(InlaySurface* s, const EtchTheme& theme, const char* error, bool reload);
void inlay_ui_free_svg_icon_cache(InlaySurface* s) noexcept;
void inlay_ui_free_presence_snapshots(InlaySurface* s) noexcept;

// Style, utility classes (`cls`/`className`), tokens & transitions (src/inlay_ui_style.cpp)
ColorRef inlay_ui_parse_color(const char* chars, size_t len) noexcept;
EtchColor inlay_ui_resolve_color(ColorRef ref, const EtchTheme& theme, EtchColor fallback) noexcept;
bool inlay_ui_parse_transition(const char* chars, size_t len, TransitionSpec* out) noexcept;
bool inlay_ui_parse_blend_mode(const char* chars, size_t len, EtchBlendMode* out) noexcept;
bool inlay_ui_parse_opentype_flags(const char* chars, size_t len, uint32_t* io_flags) noexcept;
bool inlay_ui_parse_alpha_mask(InlaySurface* s, JSValueConst val, EtchAlphaMaskDesc* out);
bool inlay_ui_parse_grid_tracks(InlaySurface* s, const char* chars, size_t len,
                                uint32_t* out_off, uint16_t* out_cnt) noexcept;
bool inlay_ui_parse_grid_auto_repeat(const char* chars, size_t len,
                                     uint8_t* out_mode, EtchGridTrack* out_track) noexcept;
uint16_t inlay_ui_resolve_icon_id(InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold) noexcept;
uint16_t inlay_ui_resolve_named_icon(InlaySurface* s, EtchStr name) noexcept;
uint16_t inlay_ui_resolve_svg_icon(InlaySurface* s, EtchStr path, EtchVec4 view_box,
                                   float stroke_width, bool filled) noexcept;
bool inlay_ui_current_group_state(const InlaySurface* s, uint32_t target_hash,
                                  bool* out_hovered, bool* out_pressed) noexcept;
const InheritedTextStyle* inlay_ui_current_text_inherit(const InlaySurface* s) noexcept;
SelectStateSlot* inlay_ui_find_or_add_select_state(InlaySurface* s, uint32_t element_id) noexcept;
UncontrolledControlSlot* inlay_ui_find_or_add_uncontrolled(InlaySurface* s, uint32_t element_id) noexcept;
void inlay_ui_uncontrolled_set_str(InlaySurface* s, UncontrolledControlSlot* slot, EtchStr val) noexcept;
void inlay_ui_free_uncontrolled_slots(InlaySurface* s) noexcept;
bool inlay_ui_form_push_field(InlaySurface* s, ActiveFormCtx* ctx, const ActiveFormField& field) noexcept;
bool inlay_ui_pattern_match(EtchStr pattern, EtchStr value) noexcept;
void inlay_ui_apply_cls(InlaySurface* s, const char* cls, size_t cls_len,
                        InlayUiKind kind, NodeStyle& st);
EtchColor inlay_ui_tween_color(InlaySurface* s, uint32_t element_id, uint16_t prop_bit,
                               EtchColor target, const TransitionSpec& trans) noexcept;
float inlay_ui_tween_scalar(InlaySurface* s, uint32_t element_id, uint16_t prop_bit,
                            float target, const TransitionSpec& trans) noexcept;

// Extended native & composite widgets (src/inlay_ui_widgets_*.cpp + src/inlay_ui_canvas.cpp)
bool inlay_ui_is_ext_widget(InlayUiKind kind) noexcept;
bool inlay_ui_parse_video(InlaySurface*, JSValueConst, NodeStyle&);
void inlay_ui_draw_video(InlaySurface*, uint32_t, uint32_t, const EtchTheme&, WidgetEvents*);
enum class InlayAnimationResult { NotAnimation, Frame, Unavailable };
InlayAnimationResult inlay_ui_resolve_animated(InlaySurface*, uint32_t, const ColdVisualStyle&, InlayImageResult*);
void inlay_ui_sweep_media(InlaySurface*, bool) noexcept;
EtchAnimatedImage* inlay_load_animation_asset(InlaySurface*, InlayMediaSlot*, const void*, size_t);

bool inlay_ui_parse_ext_widget(InlaySurface* s, JSValueConst props,
                               InlayUiKind kind, InlayUiNode& node, NodeStyle& st,
                               uint32_t path_id);
void inlay_ui_draw_ext_widget(InlaySurface* s, uint32_t index, uint32_t id, uint32_t parent_id,
                              const EtchTheme& theme, bool use_layer, WidgetEvents* events);
void inlay_ui_free_content_widget_caches(InlaySurface* s) noexcept;
void inlay_ui_free_widget_caches(InlaySurface* s) noexcept;
void inlay_ui_prepare_vlist_cache(InlaySurface* s) noexcept;
void inlay_ui_trim_document_cache(InlaySurface* s) noexcept;

// F12 Inspector console ring helpers (src/inlay_ui_inspector.cpp)
void inlay_ui_inspector_push_console(InlaySurface* s, InlayConsoleLevel level,
                                     const char* msg, uint32_t len) noexcept;
void inlay_ui_inspector_clear_console(InlaySurface* s) noexcept;

#endif // INLAY_ENABLE_SCRIPT
