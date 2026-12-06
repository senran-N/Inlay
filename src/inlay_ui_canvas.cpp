#include "inlay_ui_widgets_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT

namespace {

constexpr uint32_t kCanvasCmdHardCap = 65536u;
constexpr uint32_t kCanvasPointHardCap = 262144u;
constexpr float kCanvasDegToRad = 3.14159265358979323846f / 180.0f;

bool parse_vec2_val(InlaySurface* s, JSValueConst v, EtchVec2* out) {
    if (JS_IsArray(v)) {
        const JSValue x_v = JS_GetPropertyUint32(s->js, v, 0u);
        const JSValue y_v = JS_GetPropertyUint32(s->js, v, 1u);
        double x = 0.0, y = 0.0;
        const bool ok = JS_ToFloat64(s->js, &x, x_v) == 0 && JS_ToFloat64(s->js, &y, y_v) == 0 &&
                        std::isfinite(x) && std::isfinite(y);
        JS_FreeValue(s->js, x_v);
        JS_FreeValue(s->js, y_v);
        if (ok) *out = {static_cast<float>(x), static_cast<float>(y)};
        return ok;
    }
    if (JS_IsObject(v) && !JS_IsNull(v)) {
        float x = 0.f, y = 0.f;
        if (inlay_ui_opt_number_prop(s, v, "x", &x, true) &&
            inlay_ui_opt_number_prop(s, v, "y", &y, true)) {
            *out = {x, y};
            return true;
        }
    }
    return false;
}

bool parse_vec2_prop(InlaySurface* s, JSValueConst obj, const char* key, EtchVec2* out) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, key);
    const bool ok = parse_vec2_val(s, v, out);
    JS_FreeValue(s->js, v);
    return ok;
}

bool parse_canvas_points_val(InlaySurface* s, JSValueConst arr, uint32_t* out_off, uint32_t* out_cnt) {
    *out_off = s->tree.canvas_point_count;
    *out_cnt = 0u;
    if (!JS_IsArray(arr)) return false;
    uint32_t len = 0u;
    if (!read_array_length(s, arr, &len) || len == 0u) return true;
    const uint32_t max_pts = (len > 16384u) ? 16384u : len;
    const JSValue first = JS_GetPropertyUint32(s->js, arr, 0u);
    const bool flat_nums = JS_IsNumber(first);
    JS_FreeValue(s->js, first);

    if (flat_nums) {
        const uint32_t pair_cnt = max_pts / 2u;
        if (pair_cnt == 0u) return true;
        const uint32_t base = inlay_ui_alloc_pool(s, s->tree.canvas_points, s->tree.canvas_point_count,
                                                  s->tree.canvas_point_cap, pair_cnt, kCanvasPointHardCap);
        if (base == INLAY_UI_NONE) return false;
        uint32_t written = 0u;
        for (uint32_t i = 0u; i < pair_cnt; ++i) {
            const JSValue xv = JS_GetPropertyUint32(s->js, arr, i * 2u);
            const JSValue yv = JS_GetPropertyUint32(s->js, arr, i * 2u + 1u);
            double x = 0.0, y = 0.0;
            if (JS_ToFloat64(s->js, &x, xv) == 0 && JS_ToFloat64(s->js, &y, yv) == 0 &&
                std::isfinite(x) && std::isfinite(y)) {
                s->tree.canvas_points[base + written++] = {static_cast<float>(x), static_cast<float>(y)};
            }
            JS_FreeValue(s->js, xv);
            JS_FreeValue(s->js, yv);
        }
        s->tree.canvas_point_count = base + written;
        *out_off = base;
        *out_cnt = written;
        return true;
    }

    const uint32_t base = inlay_ui_alloc_pool(s, s->tree.canvas_points, s->tree.canvas_point_count,
                                              s->tree.canvas_point_cap, max_pts, kCanvasPointHardCap);
    if (base == INLAY_UI_NONE) return false;
    uint32_t written = 0u;
    for (uint32_t i = 0u; i < max_pts; ++i) {
        const JSValue item = JS_GetPropertyUint32(s->js, arr, i);
        EtchVec2 pt = {};
        if (parse_vec2_val(s, item, &pt)) {
            s->tree.canvas_points[base + written++] = pt;
        }
        JS_FreeValue(s->js, item);
    }
    s->tree.canvas_point_count = base + written;
    *out_off = base;
    *out_cnt = written;
    return true;
}

bool parse_canvas_viewbox(InlaySurface* s, JSValueConst props, float* vx, float* vy, float* vw, float* vh) {
    const JSValue vb = JS_GetPropertyStr(s->js, props, "viewBox");
    bool ok = false;
    if (JS_IsArray(vb)) {
        double f[4] = {};
        bool all_ok = true;
        for (uint32_t i = 0u; i < 4u; ++i) {
            const JSValue iv = JS_GetPropertyUint32(s->js, vb, i);
            if (JS_ToFloat64(s->js, &f[i], iv) != 0 || !std::isfinite(f[i])) all_ok = false;
            JS_FreeValue(s->js, iv);
        }
        if (all_ok && f[2] > 0.0 && f[3] > 0.0) {
            *vx = static_cast<float>(f[0]); *vy = static_cast<float>(f[1]);
            *vw = static_cast<float>(f[2]); *vh = static_cast<float>(f[3]);
            ok = true;
        }
    } else if (JS_IsString(vb)) {
        size_t len = 0u;
        const char* cs = JS_ToCStringLen(s->js, &len, vb);
        if (cs) {
            float f[4] = {};
            int parsed = 0;
            const char* p = cs;
            while (*p && parsed < 4) {
                while (*p == ' ' || *p == ',' || *p == '\t') ++p;
                if (!*p) break;
                char* endp = nullptr;
                const float val = std::strtof(p, &endp);
                if (endp == p) break;
                f[parsed++] = val;
                p = endp;
            }
            if (parsed == 4 && std::isfinite(f[0]) && std::isfinite(f[1]) &&
                std::isfinite(f[2]) && std::isfinite(f[3]) && f[2] > 0.f && f[3] > 0.f) {
                *vx = f[0]; *vy = f[1]; *vw = f[2]; *vh = f[3];
                ok = true;
            }
            JS_FreeCString(s->js, cs);
        }
    }
    JS_FreeValue(s->js, vb);
    return ok;
}

bool parse_canvas_cmd_props(InlaySurface* s, CanvasCmdKind kind, JSValueConst props, bool has_props, CanvasCmd& cmd) {
    cmd = {};
    cmd.kind = static_cast<uint8_t>(kind);
    cmd.icon_id = ETCH_INVALID_ICON;
    cmd.font_id = uint16_t(ETCH_FONT_SANS);
    if (!has_props) return true;

    bool fg_flag = false;
    if (inlay_ui_opt_bool_prop(s, props, "foreground", &fg_flag) && fg_flag) {
        cmd.flags |= CcfForeground;
    }

    switch (kind) {
        case CanvasCmdLine: {
            parse_vec2_prop(s, props, "from", &cmd.p[0]);
            parse_vec2_prop(s, props, "to", &cmd.p[1]);
            inlay_ui_opt_number_prop(s, props, "x1", &cmd.p[0].x, true);
            inlay_ui_opt_number_prop(s, props, "y1", &cmd.p[0].y, true);
            inlay_ui_opt_number_prop(s, props, "x2", &cmd.p[1].x, true);
            inlay_ui_opt_number_prop(s, props, "y2", &cmd.p[1].y, true);
            parse_color_prop(s, props, "color", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "stroke", &cmd.color_a);
            parse_color_prop(s, props, "colorEnd", &cmd.color_b);
            parse_color_prop(s, props, "glowColor", &cmd.glow_color);
            cmd.f0 = 1.5f;
            if (!inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f0, false, 0.25, 128.0)) {
                inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f0, false, 0.25, 128.0);
            }
            inlay_ui_opt_number_prop(s, props, "glowPx", &cmd.f1, false, 0.0, 64.0);
            break;
        }
        case CanvasCmdPolyline: {
            const JSValue pts = JS_GetPropertyStr(s->js, props, "points");
            parse_canvas_points_val(s, pts, &cmd.pt_off, &cmd.pt_cnt);
            JS_FreeValue(s->js, pts);
            parse_color_prop(s, props, "color", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "stroke", &cmd.color_a);
            parse_color_prop(s, props, "glowColor", &cmd.glow_color);
            cmd.f0 = 1.5f;
            if (!inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f0, false, 0.25, 128.0)) {
                inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f0, false, 0.25, 128.0);
            }
            inlay_ui_opt_number_prop(s, props, "glowPx", &cmd.f1, false, 0.0, 64.0);
            bool closed = false;
            if (inlay_ui_opt_bool_prop(s, props, "closed", &closed) && closed) cmd.flags |= CcfClosed;
            break;
        }
        case CanvasCmdArea: {
            const JSValue pts = JS_GetPropertyStr(s->js, props, "points");
            parse_canvas_points_val(s, pts, &cmd.pt_off, &cmd.pt_cnt);
            JS_FreeValue(s->js, pts);
            cmd.f0 = -1e9f; // sentinel: default to viewBox bottom
            inlay_ui_opt_number_prop(s, props, "baselineY", &cmd.f0, true);
            parse_color_prop(s, props, "topColor", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "fillTop", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "color", &cmd.color_a);
            parse_color_prop(s, props, "bottomColor", &cmd.color_b);
            if (!cmd.color_b.set) parse_color_prop(s, props, "fillBottom", &cmd.color_b);
            parse_color_prop(s, props, "lineColor", &cmd.color_c);
            if (!cmd.color_c.set) parse_color_prop(s, props, "stroke", &cmd.color_c);
            cmd.f1 = cmd.color_c.set ? 2.0f : 0.0f;
            if (!inlay_ui_opt_number_prop(s, props, "lineThickness", &cmd.f1, false, 0.0, 64.0)) {
                if (!inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f1, false, 0.0, 64.0)) {
                    inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f1, false, 0.0, 64.0);
                }
            }
            bool smooth = true;
            inlay_ui_opt_bool_prop(s, props, "smooth", &smooth);
            if (smooth) cmd.flags |= CcfSmooth;
            break;
        }
        case CanvasCmdBezier: {
            parse_vec2_prop(s, props, "p0", &cmd.p[0]);
            parse_vec2_prop(s, props, "p1", &cmd.p[1]);
            parse_vec2_prop(s, props, "p2", &cmd.p[2]);
            const bool has_p3 = parse_vec2_prop(s, props, "p3", &cmd.p[3]);
            bool cubic = has_p3;
            inlay_ui_opt_bool_prop(s, props, "cubic", &cubic);
            if (cubic) cmd.flags |= CcfCubic;
            parse_color_prop(s, props, "color", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "colorStart", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "stroke", &cmd.color_a);
            parse_color_prop(s, props, "colorEnd", &cmd.color_b);
            parse_color_prop(s, props, "glowColor", &cmd.glow_color);
            cmd.f0 = 1.5f;
            if (!inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f0, false, 0.25, 128.0)) {
                inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f0, false, 0.25, 128.0);
            }
            inlay_ui_opt_number_prop(s, props, "glowPx", &cmd.f1, false, 0.0, 64.0);
            break;
        }
        case CanvasCmdPath: {
            cmd.text = inlay_ui_string_slice_prop(s, props, "d");
            if (cmd.text.len == 0u) cmd.text = inlay_ui_string_slice_prop(s, props, "path");
            parse_vec2_prop(s, props, "offset", &cmd.p[0]);
            inlay_ui_opt_number_prop(s, props, "x", &cmd.p[0].x, true);
            inlay_ui_opt_number_prop(s, props, "y", &cmd.p[0].y, true);
            cmd.f0 = 1.0f;
            inlay_ui_opt_number_prop(s, props, "scale", &cmd.f0, false, 0.01, 100.0);
            parse_color_prop(s, props, "fill", &cmd.color_a);
            parse_color_prop(s, props, "fillEnd", &cmd.color_b);
            parse_color_prop(s, props, "stroke", &cmd.color_c);
            if (!cmd.color_c.set) parse_color_prop(s, props, "strokeColor", &cmd.color_c);
            cmd.f1 = cmd.color_c.set ? 1.5f : 0.0f;
            if (!inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f1, false, 0.0, 64.0)) {
                inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f1, false, 0.0, 64.0);
            }
            bool rad = false;
            if (inlay_ui_opt_bool_prop(s, props, "radialGradient", &rad) && rad) cmd.flags |= CcfRadial;
            peek_str_prop(s, props, "fillRule", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "evenodd") || inlay_ui_str_eq(c, n, "even-odd")) {
                    cmd.fill_rule = 1u; return true;
                }
                if (inlay_ui_str_eq(c, n, "nonzero") || inlay_ui_str_eq(c, n, "non-zero")) {
                    cmd.fill_rule = 0u; return true;
                }
                return false;
            });
            peek_str_prop(s, props, "strokeCap", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "round"))  { cmd.stroke_cap = 1u; return true; }
                if (inlay_ui_str_eq(c, n, "butt"))   { cmd.stroke_cap = 2u; return true; }
                if (inlay_ui_str_eq(c, n, "square")) { cmd.stroke_cap = 3u; return true; }
                return false;
            });
            peek_str_prop(s, props, "strokeJoin", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "round")) { cmd.stroke_join = 1u; return true; }
                if (inlay_ui_str_eq(c, n, "miter")) { cmd.stroke_join = 2u; return true; }
                if (inlay_ui_str_eq(c, n, "bevel")) { cmd.stroke_join = 3u; return true; }
                return false;
            });
            {
                const JSValue dv = JS_GetPropertyStr(s->js, props, "strokeDash");
                if (JS_IsArray(dv)) {
                    uint32_t dlen = 0u;
                    if (read_array_length(s, dv, &dlen) && dlen >= 1u) {
                        const JSValue v0 = JS_GetPropertyUint32(s->js, dv, 0u);
                        double d0 = 0.0;
                        if (JS_ToFloat64(s->js, &d0, v0) == 0 && std::isfinite(d0) && d0 > 0.0) {
                            cmd.dash_on = static_cast<float>(d0);
                            cmd.dash_off = static_cast<float>(d0);
                        }
                        JS_FreeValue(s->js, v0);
                        if (dlen >= 2u) {
                            const JSValue v1 = JS_GetPropertyUint32(s->js, dv, 1u);
                            double d1 = 0.0;
                            if (JS_ToFloat64(s->js, &d1, v1) == 0 && std::isfinite(d1) && d1 > 0.0) {
                                cmd.dash_off = static_cast<float>(d1);
                            }
                            JS_FreeValue(s->js, v1);
                        }
                    }
                } else if (JS_IsNumber(dv)) {
                    double d0 = 0.0;
                    if (JS_ToFloat64(s->js, &d0, dv) == 0 && std::isfinite(d0) && d0 > 0.0) {
                        cmd.dash_on = static_cast<float>(d0);
                        cmd.dash_off = static_cast<float>(d0);
                    }
                }
                JS_FreeValue(s->js, dv);
                inlay_ui_opt_number_prop(s, props, "dashOn", &cmd.dash_on, false, 0.0, 2048.0);
                inlay_ui_opt_number_prop(s, props, "dashOff", &cmd.dash_off, false, 0.0, 2048.0);
            }
            break;
        }
        case CanvasCmdPolygon: {
            const JSValue pts = JS_GetPropertyStr(s->js, props, "points");
            parse_canvas_points_val(s, pts, &cmd.pt_off, &cmd.pt_cnt);
            JS_FreeValue(s->js, pts);
            parse_color_prop(s, props, "fill", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "color", &cmd.color_a);
            parse_color_prop(s, props, "fillEnd", &cmd.color_b);
            parse_color_prop(s, props, "stroke", &cmd.color_c);
            if (!cmd.color_c.set) parse_color_prop(s, props, "strokeColor", &cmd.color_c);
            cmd.f1 = cmd.color_c.set ? 1.5f : 0.0f;
            if (!inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f1, false, 0.0, 64.0)) {
                inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f1, false, 0.0, 64.0);
            }
            bool rad = false;
            if (inlay_ui_opt_bool_prop(s, props, "radialGradient", &rad) && rad) cmd.flags |= CcfRadial;
            break;
        }
        case CanvasCmdRing: {
            parse_vec2_prop(s, props, "center", &cmd.p[0]);
            inlay_ui_opt_number_prop(s, props, "cx", &cmd.p[0].x, true);
            inlay_ui_opt_number_prop(s, props, "cy", &cmd.p[0].y, true);
            cmd.f0 = 20.0f; // radius
            if (!inlay_ui_opt_number_prop(s, props, "radius", &cmd.f0, false, 0.5, 4096.0)) {
                inlay_ui_opt_number_prop(s, props, "r", &cmd.f0, false, 0.5, 4096.0);
            }
            cmd.f1 = 3.0f; // thickness
            if (!inlay_ui_opt_number_prop(s, props, "thickness", &cmd.f1, false, 0.25, 256.0)) {
                inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f1, false, 0.25, 256.0);
            }
            cmd.f2 = -90.0f; // startAngle deg
            cmd.f3 = 360.0f; // sweepAngle deg
            inlay_ui_opt_number_prop(s, props, "startAngle", &cmd.f2, true);
            float end_deg = 0.0f, sweep_deg = 0.0f, prog = 0.0f;
            if (inlay_ui_opt_number_prop(s, props, "sweepAngle", &sweep_deg, true)) {
                cmd.f3 = sweep_deg;
                cmd.flags |= CcfHasSweep;
            } else if (inlay_ui_opt_number_prop(s, props, "endAngle", &end_deg, true)) {
                cmd.f3 = end_deg - cmd.f2;
                cmd.flags |= CcfHasSweep;
            } else if (inlay_ui_opt_number_prop(s, props, "progress", &prog, false, 0.0, 1.0)) {
                cmd.f3 = prog * 360.0f;
                cmd.flags |= CcfHasSweep;
            }
            parse_color_prop(s, props, "color", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "stroke", &cmd.color_a);
            parse_color_prop(s, props, "colorEnd", &cmd.color_b);
            parse_color_prop(s, props, "trackColor", &cmd.color_c);
            parse_color_prop(s, props, "glowColor", &cmd.glow_color);
            inlay_ui_opt_number_prop(s, props, "glowPx", &cmd.p[1].x, false, 0.0, 64.0);
            bool rc = true;
            inlay_ui_opt_bool_prop(s, props, "roundCaps", &rc);
            if (rc) cmd.flags |= CcfRoundCaps;
            break;
        }
        case CanvasCmdRect: {
            inlay_ui_opt_number_prop(s, props, "x", &cmd.p[0].x, true);
            inlay_ui_opt_number_prop(s, props, "y", &cmd.p[0].y, true);
            if (!inlay_ui_opt_number_prop(s, props, "w", &cmd.p[1].x, false, 0.0, 16384.0)) {
                inlay_ui_opt_number_prop(s, props, "width", &cmd.p[1].x, false, 0.0, 16384.0);
            }
            if (!inlay_ui_opt_number_prop(s, props, "h", &cmd.p[1].y, false, 0.0, 16384.0)) {
                inlay_ui_opt_number_prop(s, props, "height", &cmd.p[1].y, false, 0.0, 16384.0);
            }
            inlay_ui_opt_number_prop(s, props, "radius", &cmd.f0, false, 0.0, 4096.0);
            parse_color_prop(s, props, "fill", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "bg", &cmd.color_a);
            parse_color_prop(s, props, "fillEnd", &cmd.color_b);
            parse_color_prop(s, props, "borderColor", &cmd.color_c);
            if (!cmd.color_c.set) parse_color_prop(s, props, "stroke", &cmd.color_c);
            cmd.f1 = cmd.color_c.set ? 1.0f : 0.0f;
            if (!inlay_ui_opt_number_prop(s, props, "borderWidth", &cmd.f1, false, 0.0, 64.0)) {
                inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f1, false, 0.0, 64.0);
            }
            bool cc = true;
            inlay_ui_opt_bool_prop(s, props, "continuousCorners", &cc);
            if (cc) cmd.flags |= CcfContinuous;
            break;
        }
        case CanvasCmdCircle: {
            parse_vec2_prop(s, props, "center", &cmd.p[0]);
            if (!inlay_ui_opt_number_prop(s, props, "cx", &cmd.p[0].x, true)) {
                inlay_ui_opt_number_prop(s, props, "x", &cmd.p[0].x, true);
            }
            if (!inlay_ui_opt_number_prop(s, props, "cy", &cmd.p[0].y, true)) {
                inlay_ui_opt_number_prop(s, props, "y", &cmd.p[0].y, true);
            }
            cmd.f0 = 4.0f;
            if (!inlay_ui_opt_number_prop(s, props, "r", &cmd.f0, false, 0.25, 4096.0)) {
                inlay_ui_opt_number_prop(s, props, "radius", &cmd.f0, false, 0.25, 4096.0);
            }
            parse_color_prop(s, props, "fill", &cmd.color_a);
            if (!cmd.color_a.set) parse_color_prop(s, props, "color", &cmd.color_a);
            parse_color_prop(s, props, "stroke", &cmd.color_c);
            if (!cmd.color_c.set) parse_color_prop(s, props, "borderColor", &cmd.color_c);
            cmd.f1 = cmd.color_c.set ? 1.0f : 0.0f;
            if (!inlay_ui_opt_number_prop(s, props, "strokeWidth", &cmd.f1, false, 0.0, 64.0)) {
                inlay_ui_opt_number_prop(s, props, "borderWidth", &cmd.f1, false, 0.0, 64.0);
            }
            break;
        }
        case CanvasCmdText: {
            inlay_ui_opt_number_prop(s, props, "x", &cmd.p[0].x, true);
            inlay_ui_opt_number_prop(s, props, "y", &cmd.p[0].y, true);
            cmd.text = inlay_ui_string_slice_prop(s, props, "text");
            if (cmd.text.len == 0u) cmd.text = inlay_ui_string_slice_prop(s, props, "value");
            cmd.f0 = 12.0f;
            if (!inlay_ui_opt_number_prop(s, props, "fontSize", &cmd.f0, false, 6.0, 256.0)) {
                inlay_ui_opt_number_prop(s, props, "size", &cmd.f0, false, 6.0, 256.0);
            }
            inlay_ui_opt_number_prop(s, props, "maxWidth", &cmd.f1, false, 0.0, 16384.0);
            parse_color_prop(s, props, "color", &cmd.color_a);
            peek_str_prop(s, props, "font", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "mono")) { cmd.font_id = uint16_t(ETCH_FONT_MONO); return true; }
                if (inlay_ui_str_eq(c, n, "bold")) { cmd.font_id = uint16_t(ETCH_FONT_BOLD); return true; }
                if (inlay_ui_str_eq(c, n, "semibold") || inlay_ui_str_eq(c, n, "medium")) {
                    cmd.font_id = uint16_t(ETCH_FONT_SEMIBOLD); return true;
                }
                if (inlay_ui_str_eq(c, n, "italic")) { cmd.font_id = uint16_t(ETCH_FONT_ITALIC); return true; }
                return false;
            });
            peek_str_prop(s, props, "fontWeight", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "bold") || inlay_ui_str_eq(c, n, "700")) { cmd.font_id = uint16_t(ETCH_FONT_BOLD); return true; }
                if (inlay_ui_str_eq(c, n, "semibold") || inlay_ui_str_eq(c, n, "medium") || inlay_ui_str_eq(c, n, "600")) {
                    cmd.font_id = uint16_t(ETCH_FONT_SEMIBOLD); return true;
                }
                return false;
            });
            peek_str_prop(s, props, "align", [&](const char* c, size_t n) noexcept {
                EtchAlignX ax = ETCH_ALIGN_X_LEFT;
                if (parse_align_x_token(c, n, &ax)) { cmd.align_x = uint8_t(ax); return true; }
                return false;
            });
            peek_str_prop(s, props, "alignY", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "center")) { cmd.align_y = uint8_t(ETCH_ALIGN_Y_CENTER); return true; }
                if (inlay_ui_str_eq(c, n, "bottom")) { cmd.align_y = uint8_t(ETCH_ALIGN_Y_BOTTOM); return true; }
                if (inlay_ui_str_eq(c, n, "baseline")) { cmd.align_y = uint8_t(ETCH_ALIGN_Y_BASELINE); return true; }
                return false;
            });
            break;
        }
        case CanvasCmdIcon: {
            inlay_ui_opt_number_prop(s, props, "x", &cmd.p[0].x, true);
            inlay_ui_opt_number_prop(s, props, "y", &cmd.p[0].y, true);
            cmd.text = inlay_ui_string_slice_prop(s, props, "name");
            cmd.f0 = 16.0f;
            inlay_ui_opt_number_prop(s, props, "size", &cmd.f0, false, 4.0, 512.0);
            inlay_ui_opt_number_prop(s, props, "angle", &cmd.f1, true);
            parse_color_prop(s, props, "color", &cmd.color_a);
            float iid = 0.f;
            if (inlay_ui_opt_number_prop(s, props, "iconId", &iid, false, 0.0, 65534.0)) {
                cmd.icon_id = static_cast<uint16_t>(iid);
            }
            break;
        }
    }
    return !JS_HasException(s->js);
}

bool append_canvas_cmd(InlaySurface* s, const CanvasCmd& cmd, uint32_t* out_idx = nullptr) {
    const uint32_t ci = inlay_ui_alloc_pool(s, s->tree.canvas_cmds, s->tree.canvas_cmd_count,
                                            s->tree.canvas_cmd_cap, 1u, kCanvasCmdHardCap);
    if (ci == INLAY_UI_NONE) return false;
    s->tree.canvas_cmds[ci] = cmd;
    if (out_idx) *out_idx = ci;
    return true;
}

// C-backed `onPaint(ctx, view)` recording methods (run ONLY on JS rebuild; 0 idle JS ticks!)
JSValue js_canvas_ctx_record(JSContext* js, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    auto* e = s ? inlay_ui_ext(s) : nullptr;
    if (!s || !e || !e->in_canvas_paint || e->active_canvas_spec_idx >= s->tree.canvas_spec_count) {
        return JS_UNDEFINED;
    }
    const auto kind = static_cast<CanvasCmdKind>(magic);
    CanvasCmd cmd = {};
    const bool single_obj = (argc == 1 && JS_IsObject(argv[0]) && !JS_IsArray(argv[0]) && !JS_IsNull(argv[0]));
    if (single_obj) {
        if (!parse_canvas_cmd_props(s, kind, argv[0], true, cmd)) return JS_EXCEPTION;
    } else {
        // Positional convenience: parse optional trailing opts object first, then override positional args
        int opts_arg = -1;
        switch (kind) {
            case CanvasCmdLine:     opts_arg = 2; break;
            case CanvasCmdPolyline: opts_arg = 1; break;
            case CanvasCmdArea:     opts_arg = 1; break;
            case CanvasCmdBezier:   opts_arg = 4; break;
            case CanvasCmdPath:     opts_arg = 1; break;
            case CanvasCmdPolygon:  opts_arg = 1; break;
            case CanvasCmdRing:     opts_arg = 2; break;
            case CanvasCmdRect:     opts_arg = 4; break;
            case CanvasCmdCircle:   opts_arg = 3; break;
            case CanvasCmdText:     opts_arg = 3; break;
            case CanvasCmdIcon:     opts_arg = 3; break;
        }
        const bool has_opts = (opts_arg >= 0 && argc > opts_arg && JS_IsObject(argv[opts_arg]) && !JS_IsNull(argv[opts_arg]));
        if (!parse_canvas_cmd_props(s, kind, has_opts ? argv[opts_arg] : JS_UNDEFINED, has_opts, cmd)) {
            return JS_EXCEPTION;
        }
        auto read_f = [&](int idx, float* dst) {
            if (idx < argc) {
                double d = 0.0;
                if (JS_ToFloat64(js, &d, argv[idx]) == 0 && std::isfinite(d)) *dst = static_cast<float>(d);
            }
        };
        switch (kind) {
            case CanvasCmdLine:
                if (argc > 0) parse_vec2_val(s, argv[0], &cmd.p[0]);
                if (argc > 1) parse_vec2_val(s, argv[1], &cmd.p[1]);
                break;
            case CanvasCmdPolyline:
            case CanvasCmdArea:
            case CanvasCmdPolygon:
                if (argc > 0) parse_canvas_points_val(s, argv[0], &cmd.pt_off, &cmd.pt_cnt);
                break;
            case CanvasCmdBezier:
                if (argc > 0) parse_vec2_val(s, argv[0], &cmd.p[0]);
                if (argc > 1) parse_vec2_val(s, argv[1], &cmd.p[1]);
                if (argc > 2) parse_vec2_val(s, argv[2], &cmd.p[2]);
                if (argc > 3 && (JS_IsArray(argv[3]) || (JS_IsObject(argv[3]) && !JS_IsNull(argv[3])))) {
                    if (parse_vec2_val(s, argv[3], &cmd.p[3])) cmd.flags |= CcfCubic;
                }
                break;
            case CanvasCmdPath:
                if (argc > 0 && JS_IsString(argv[0])) cmd.text = inlay_ui_copy_text_slice(s, argv[0]);
                break;
            case CanvasCmdRing:
                if (argc > 0) parse_vec2_val(s, argv[0], &cmd.p[0]);
                read_f(1, &cmd.f0);
                break;
            case CanvasCmdRect:
                read_f(0, &cmd.p[0].x);
                read_f(1, &cmd.p[0].y);
                read_f(2, &cmd.p[1].x);
                read_f(3, &cmd.p[1].y);
                break;
            case CanvasCmdCircle:
                read_f(0, &cmd.p[0].x);
                read_f(1, &cmd.p[0].y);
                read_f(2, &cmd.f0);
                break;
            case CanvasCmdText:
                read_f(0, &cmd.p[0].x);
                read_f(1, &cmd.p[0].y);
                if (argc > 2 && !JS_IsUndefined(argv[2]) && !JS_IsNull(argv[2])) {
                    cmd.text = inlay_ui_copy_text_slice(s, argv[2]);
                }
                break;
            case CanvasCmdIcon:
                read_f(0, &cmd.p[0].x);
                read_f(1, &cmd.p[0].y);
                if (argc > 2 && JS_IsString(argv[2])) cmd.text = inlay_ui_copy_text_slice(s, argv[2]);
                break;
        }
    }
    if (JS_HasException(js)) return JS_EXCEPTION;
    if (!append_canvas_cmd(s, cmd)) return JS_EXCEPTION;
    ++s->tree.canvas_specs[e->active_canvas_spec_idx].cmd_cnt;
    return JS_UNDEFINED;
}

inline bool is_canvas_child_kind(InlayUiKind kind) noexcept {
    return kind >= INLAY_UI_CANVAS_LINE && kind <= INLAY_UI_CANVAS_ICON;
}

struct FrameCanvasCmd {
    CanvasCmd cmd;
    const EtchVec2* pts;
    EtchStr text;
    uint16_t resolved_icon_id;
};

struct FrameCanvasPayload {
    EtchContext* etch;
    EtchTheme theme;
    FrameCanvasCmd* cmds;
    uint32_t cmd_count;
    float vb_x, vb_y, vb_w, vb_h;
    bool has_view_box;
};

void canvas_layout_draw_cb(EtchRect local_bounds, void* user_data) noexcept {
    const auto* pl = static_cast<const FrameCanvasPayload*>(user_data);
    if (!pl || !pl->cmds || pl->cmd_count == 0u || local_bounds.w <= 0.f || local_bounds.h <= 0.f) return;

    const float vx = pl->has_view_box ? pl->vb_x : 0.f;
    const float vy = pl->has_view_box ? pl->vb_y : 0.f;
    const float vw = (pl->has_view_box && pl->vb_w > 0.f) ? pl->vb_w : local_bounds.w;
    const float vh = (pl->has_view_box && pl->vb_h > 0.f) ? pl->vb_h : local_bounds.h;
    const float sx = local_bounds.w / vw;
    const float sy = local_bounds.h / vh;
    const float s_min = std::fmin(sx, sy);
    const EtchTheme& theme = pl->theme;

    const auto map_pt = [&](EtchVec2 p) noexcept -> EtchVec2 {
        return {(p.x - vx) * sx, (p.y - vy) * sy};
    };

    for (uint32_t i = 0u; i < pl->cmd_count; ++i) {
        const auto& fc = pl->cmds[i];
        const auto& c = fc.cmd;
        const bool fg = (c.flags & CcfForeground) != 0u;
        switch (static_cast<CanvasCmdKind>(c.kind)) {
            case CanvasCmdLine: {
                auto d = etch_line_draw_desc_default();
                d.from = map_pt(c.p[0]);
                d.to = map_pt(c.p[1]);
                d.color = resolve_ref(c.color_a, theme, theme.text_secondary);
                if (c.color_b.set) d.color_end = resolve_ref(c.color_b, theme, d.color);
                if (c.glow_color.set) d.glow_color = resolve_ref(c.glow_color, theme, {});
                d.thickness = std::fmax(0.5f, c.f0 * s_min);
                d.glow_px = c.f1 * s_min;
                d.foreground = fg;
                etch_draw_line(&d);
                break;
            }
            case CanvasCmdPolyline: {
                if (!fc.pts || c.pt_cnt < 2u) break;
                auto* mpts = static_cast<EtchVec2*>(
                    etch_frame_arena_alloc(pl->etch, size_t(c.pt_cnt) * sizeof(EtchVec2), alignof(EtchVec2)));
                if (!mpts) break;
                for (uint32_t k = 0u; k < c.pt_cnt; ++k) mpts[k] = map_pt(fc.pts[k]);
                auto d = etch_polyline_desc_default();
                d.points = mpts;
                d.point_count = c.pt_cnt;
                d.color = resolve_ref(c.color_a, theme, theme.accent);
                d.thickness = std::fmax(0.5f, c.f0 * s_min);
                if (c.glow_color.set) d.glow_color = resolve_ref(c.glow_color, theme, {});
                d.glow_px = c.f1 * s_min;
                d.closed = (c.flags & CcfClosed) != 0u;
                d.foreground = fg;
                etch_draw_polyline(&d);
                break;
            }
            case CanvasCmdArea: {
                if (!fc.pts || c.pt_cnt < 2u) break;
                auto* mpts = static_cast<EtchVec2*>(
                    etch_frame_arena_alloc(pl->etch, size_t(c.pt_cnt) * sizeof(EtchVec2), alignof(EtchVec2)));
                if (!mpts) break;
                for (uint32_t k = 0u; k < c.pt_cnt; ++k) mpts[k] = map_pt(fc.pts[k]);
                auto d = etch_area_series_desc_default();
                d.points = mpts;
                d.point_count = c.pt_cnt;
                const float base_y_vb = (c.f0 > -1e8f) ? c.f0 : (vy + vh);
                d.baseline_y = (base_y_vb - vy) * sy;
                d.fill_top = resolve_ref(c.color_a, theme, etch_rgba8(theme.accent.r, theme.accent.g, theme.accent.b, 96u));
                d.fill_bottom = c.color_b.set
                    ? resolve_ref(c.color_b, theme, etch_color_transparent())
                    : etch_rgba8(d.fill_top.r, d.fill_top.g, d.fill_top.b, 0u);
                if (c.color_c.set) {
                    d.line_color = resolve_ref(c.color_c, theme, theme.accent);
                    d.line_thickness = c.f1 > 0.f ? std::fmax(0.5f, c.f1 * s_min) : 0.f;
                } else {
                    d.line_color = etch_color_transparent();
                    d.line_thickness = 0.f;
                }
                d.smooth = (c.flags & CcfSmooth) != 0u;
                d.foreground = fg;
                etch_draw_area_series(&d);
                break;
            }
            case CanvasCmdBezier: {
                auto d = etch_bezier_desc_default();
                d.p0 = map_pt(c.p[0]);
                d.p1 = map_pt(c.p[1]);
                d.p2 = map_pt(c.p[2]);
                d.p3 = map_pt(c.p[3]);
                d.cubic = (c.flags & CcfCubic) != 0u;
                d.color_start = resolve_ref(c.color_a, theme, theme.accent);
                d.color_end = c.color_b.set ? resolve_ref(c.color_b, theme, d.color_start) : d.color_start;
                d.thickness = std::fmax(0.5f, c.f0 * s_min);
                if (c.glow_color.set) d.glow_color = resolve_ref(c.glow_color, theme, {});
                d.glow_px = c.f1 * s_min;
                d.foreground = fg;
                etch_draw_bezier(&d);
                break;
            }
            case CanvasCmdPath: {
                if (fc.text.length == 0u) break;
                auto d = etch_filled_path_desc_default();
                d.svg_path_d = fc.text;
                d.offset = map_pt(c.p[0]);
                d.scale = std::fmax(0.01f, c.f0 * s_min);
                d.fill = c.color_a.set ? resolve_ref(c.color_a, theme, theme.accent) : etch_color_transparent();
                if (c.color_b.set) d.fill_end = resolve_ref(c.color_b, theme, d.fill);
                d.radial_gradient = (c.flags & CcfRadial) != 0u;
                d.fill_rule = (c.fill_rule == 1u) ? ETCH_FILL_EVENODD : ETCH_FILL_NONZERO;
                if (c.color_c.set) {
                    d.stroke_color = resolve_ref(c.color_c, theme, theme.text_primary);
                    d.stroke_width = std::fmax(0.5f, c.f1 * s_min);
                }
                if (c.stroke_cap == 1u) d.stroke_cap = ETCH_STROKE_CAP_ROUND;
                else if (c.stroke_cap == 2u) d.stroke_cap = ETCH_STROKE_CAP_BUTT;
                else if (c.stroke_cap == 3u) d.stroke_cap = ETCH_STROKE_CAP_SQUARE;
                if (c.stroke_join == 1u) d.stroke_join = ETCH_STROKE_JOIN_ROUND;
                else if (c.stroke_join == 2u) d.stroke_join = ETCH_STROKE_JOIN_MITER;
                else if (c.stroke_join == 3u) d.stroke_join = ETCH_STROKE_JOIN_BEVEL;
                if (c.dash_on > 0.f) {
                    d.dash_on_px = c.dash_on * s_min;
                    d.dash_off_px = (c.dash_off > 0.f ? c.dash_off : c.dash_on) * s_min;
                }
                d.foreground = fg;
                etch_draw_filled_path(&d);
                break;
            }
            case CanvasCmdPolygon: {
                if (!fc.pts || c.pt_cnt < 3u) break;
                auto* mpts = static_cast<EtchVec2*>(
                    etch_frame_arena_alloc(pl->etch, size_t(c.pt_cnt) * sizeof(EtchVec2), alignof(EtchVec2)));
                if (!mpts) break;
                for (uint32_t k = 0u; k < c.pt_cnt; ++k) mpts[k] = map_pt(fc.pts[k]);
                auto d = etch_filled_polygon_desc_default();
                d.points = mpts;
                d.point_count = c.pt_cnt;
                d.fill = c.color_a.set ? resolve_ref(c.color_a, theme, theme.accent) : etch_color_transparent();
                if (c.color_b.set) d.fill_end = resolve_ref(c.color_b, theme, d.fill);
                d.radial_gradient = (c.flags & CcfRadial) != 0u;
                if (c.color_c.set) {
                    d.stroke_color = resolve_ref(c.color_c, theme, theme.text_primary);
                    d.stroke_width = std::fmax(0.5f, c.f1 * s_min);
                }
                d.foreground = fg;
                etch_draw_filled_polygon(&d);
                break;
            }
            case CanvasCmdRing: {
                auto d = etch_ring_desc_default();
                d.center = map_pt(c.p[0]);
                d.radius = std::fmax(0.5f, c.f0 * s_min);
                d.thickness = std::fmax(0.5f, c.f1 * s_min);
                d.start_angle_rad = c.f2 * kCanvasDegToRad;
                d.sweep_angle_rad = c.f3 * kCanvasDegToRad;
                d.color = resolve_ref(c.color_a, theme, theme.accent);
                if (c.color_b.set) d.color_end = resolve_ref(c.color_b, theme, d.color);
                if (c.color_c.set) d.track_color = resolve_ref(c.color_c, theme, {});
                if (c.glow_color.set) d.glow_color = resolve_ref(c.glow_color, theme, {});
                d.glow_px = c.p[1].x * s_min;
                d.round_caps = (c.flags & CcfRoundCaps) != 0u;
                d.foreground = fg;
                etch_draw_ring(&d);
                break;
            }
            case CanvasCmdRect: {
                const EtchVec2 tl = map_pt(c.p[0]);
                const EtchVec2 br = map_pt({c.p[0].x + c.p[1].x, c.p[0].y + c.p[1].y});
                auto d = etch_rect_draw_desc_default();
                d.rect = {tl.x, tl.y, std::fmax(0.f, br.x - tl.x), std::fmax(0.f, br.y - tl.y)};
                d.fill = c.color_a.set ? resolve_ref(c.color_a, theme, theme.surface_control) : etch_color_transparent();
                if (c.color_b.set) {
                    set_rect_linear_gradient(d, d.fill, resolve_ref(c.color_b, theme, d.fill), 0.f, 1.f);
                }
                d.radius = etch_corners_all(c.f0 * s_min);
                d.continuous_corners = (c.flags & CcfContinuous) != 0u;
                if (c.color_c.set) {
                    d.border_color = resolve_ref(c.color_c, theme, theme.border_subtle);
                    d.border_width = std::fmax(0.5f, c.f1 * s_min);
                }
                d.foreground = fg;
                etch_draw_rect(&d);
                break;
            }
            case CanvasCmdCircle: {
                const EtchVec2 ctr = map_pt(c.p[0]);
                const float rx = std::fmax(0.5f, c.f0 * sx);
                const float ry = std::fmax(0.5f, c.f0 * sy);
                auto d = etch_rect_draw_desc_default();
                d.rect = {ctr.x - rx, ctr.y - ry, rx * 2.f, ry * 2.f};
                d.fill = c.color_a.set ? resolve_ref(c.color_a, theme, theme.accent) : etch_color_transparent();
                d.radius = etch_corners_all(std::fmin(rx, ry));
                d.continuous_corners = false;
                if (c.color_c.set) {
                    d.border_color = resolve_ref(c.color_c, theme, theme.border_subtle);
                    d.border_width = std::fmax(0.5f, c.f1 * s_min);
                }
                d.foreground = fg;
                etch_draw_rect(&d);
                break;
            }
            case CanvasCmdText: {
                if (fc.text.length == 0u) break;
                auto d = etch_text_draw_desc_default();
                d.text = fc.text;
                d.pos = map_pt(c.p[0]);
                d.font_id = c.font_id;
                d.size = std::fmax(6.f, c.f0 * s_min);
                d.color = resolve_ref(c.color_a, theme, theme.text_primary);
                d.align_x = static_cast<EtchAlignX>(c.align_x);
                d.align_y = static_cast<EtchAlignY>(c.align_y);
                d.max_width_px = c.f1 > 0.f ? c.f1 * sx : 0.f;
                d.foreground = fg;
                etch_draw_text(&d);
                break;
            }
            case CanvasCmdIcon: {
                if (fc.resolved_icon_id == ETCH_INVALID_ICON) break;
                const EtchVec2 pos = map_pt(c.p[0]);
                const float sz = std::fmax(4.f, c.f0 * s_min);
                auto d = etch_icon_draw_desc_default();
                d.icon_id = fc.resolved_icon_id;
                d.rect = {pos.x, pos.y, sz, sz};
                d.color = resolve_ref(c.color_a, theme, theme.text_primary);
                d.angle_rad = c.f1 * kCanvasDegToRad;
                d.foreground = fg;
                etch_draw_icon(&d);
                break;
            }
        }
    }
}

CanvasHoverSlot* find_or_add_canvas_hover(InlaySurface* s, uint32_t element_id) noexcept {
    if (!s) return nullptr;
    for (uint32_t i = 0u; i < s->canvas_hover_slot_count; ++i) {
        if (s->canvas_hover_slots[i].element_id == element_id) {
            s->canvas_hover_slots[i].last_used_frame = s->frame_counter;
            return &s->canvas_hover_slots[i];
        }
    }
    CanvasHoverSlot* slot = nullptr;
    if (s->canvas_hover_slot_count < 64u &&
        inlay_grow_pod(s->canvas_hover_slots, s->canvas_hover_slot_cap, s->canvas_hover_slot_count + 1u, 8u, 64u)) {
        slot = &s->canvas_hover_slots[s->canvas_hover_slot_count++];
    } else if (s->canvas_hover_slot_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->canvas_hover_slot_count; ++i) {
            if (s->canvas_hover_slots[i].last_used_frame < s->canvas_hover_slots[victim].last_used_frame) victim = i;
        }
        slot = &s->canvas_hover_slots[victim];
    } else {
        return nullptr;
    }
    *slot = {};
    slot->element_id = element_id;
    slot->last_used_frame = s->frame_counter;
    return slot;
}

SwipeableStateSlot* find_or_add_swipeable_state(InlaySurface* s, uint32_t element_id) noexcept {
    if (!s) return nullptr;
    for (uint32_t i = 0u; i < s->swipeable_state_count; ++i) {
        if (s->swipeable_states[i].element_id == element_id) {
            s->swipeable_states[i].last_used_frame = s->frame_counter;
            return &s->swipeable_states[i];
        }
    }
    SwipeableStateSlot* slot = nullptr;
    if (s->swipeable_state_count < 128u &&
        inlay_grow_pod(s->swipeable_states, s->swipeable_state_cap, s->swipeable_state_count + 1u, 16u, 128u)) {
        slot = &s->swipeable_states[s->swipeable_state_count++];
    } else if (s->swipeable_state_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->swipeable_state_count; ++i) {
            if (s->swipeable_states[i].last_used_frame < s->swipeable_states[victim].last_used_frame) victim = i;
        }
        slot = &s->swipeable_states[victim];
    } else {
        return nullptr;
    }
    *slot = {};
    slot->element_id = element_id;
    slot->last_used_frame = s->frame_counter;
    return slot;
}

inline float rubber_band_clamp(float val, float lo, float hi) noexcept {
    if (val < lo) return lo + (val - lo) * 0.25f;
    if (val > hi) return hi + (val - hi) * 0.25f;
    return val;
}

} // namespace

bool inlay_ui_parse_canvas_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.canvas_specs, s->tree.canvas_spec_count,
                                             s->tree.canvas_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    CanvasSpec spec = {};
    spec.cmd_off = s->tree.canvas_cmd_count;
    spec.cmd_cnt = 0u;
    spec.clip = true;
    spec.on_click_handler = INLAY_UI_NONE;
    spec.on_hover_handler = INLAY_UI_NONE;

    if (has_props) {
        spec.has_view_box = parse_canvas_viewbox(s, props, &spec.vb_x, &spec.vb_y, &spec.vb_w, &spec.vb_h);
        inlay_ui_opt_bool_prop(s, props, "clip", &spec.clip);
        inlay_ui_opt_bool_prop(s, props, "foreground", &spec.foreground);
        inlay_ui_parse_event_prop(s, props, "onClick", &spec.on_click_action, &spec.on_click_handler);
        inlay_ui_parse_event_prop(s, props, "onHover", &spec.on_hover_action, &spec.on_hover_handler);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.canvas_specs[idx] = spec;

    if (has_props) {
        const JSValue paint_fn = JS_GetPropertyStr(s->js, props, "onPaint");
        if (JS_IsFunction(s->js, paint_fn)) {
            JSValue ctx_obj = JS_NewObject(s->js);
            JSValue view_obj = JS_NewObject(s->js);
            if (!JS_IsException(ctx_obj) && !JS_IsException(view_obj)) {
                struct MethodDef { const char* name; int magic; };
                static constexpr MethodDef kMethods[] = {
                    {"line",     CanvasCmdLine},
                    {"polyline", CanvasCmdPolyline},
                    {"area",     CanvasCmdArea},
                    {"bezier",   CanvasCmdBezier},
                    {"path",     CanvasCmdPath},
                    {"polygon",  CanvasCmdPolygon},
                    {"ring",     CanvasCmdRing},
                    {"rect",     CanvasCmdRect},
                    {"circle",   CanvasCmdCircle},
                    {"text",     CanvasCmdText},
                    {"icon",     CanvasCmdIcon},
                };
                for (const auto& m : kMethods) {
                    JS_SetPropertyStr(s->js, ctx_obj, m.name,
                                      JS_NewCFunctionMagic(s->js, js_canvas_ctx_record, m.name, 5, JS_CFUNC_generic_magic, m.magic));
                }
                const float vw = spec.has_view_box ? spec.vb_w
                               : ((st.flags2 & Nf2WExplicit) && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val > 0.f ? st.w_val : 300.f);
                const float vh = spec.has_view_box ? spec.vb_h
                               : ((st.flags2 & Nf2HExplicit) && st.h_kind == uint8_t(ETCH_SIZING_FIXED) && st.h_val > 0.f ? st.h_val : 150.f);
                JS_SetPropertyStr(s->js, view_obj, "width", JS_NewFloat64(s->js, vw));
                JS_SetPropertyStr(s->js, view_obj, "height", JS_NewFloat64(s->js, vh));
                JS_SetPropertyStr(s->js, view_obj, "dark",
                                  JS_NewBool(s->js, inlay_is_dark_theme(etch_get_theme(s->etch))));

                auto* e = inlay_ui_ext(s);
                const uint32_t prev_spec = e->active_canvas_spec_idx;
                const bool prev_in = e->in_canvas_paint;
                e->active_canvas_spec_idx = idx;
                e->in_canvas_paint = true;
                JSValue args[2] = {ctx_obj, view_obj};
                const JSValue res = JS_Call(s->js, paint_fn, JS_UNDEFINED, 2, args);
                e->active_canvas_spec_idx = prev_spec;
                e->in_canvas_paint = prev_in;
                JS_FreeValue(s->js, res);
            }
            JS_FreeValue(s->js, ctx_obj);
            JS_FreeValue(s->js, view_obj);
        }
        JS_FreeValue(s->js, paint_fn);
        if (JS_HasException(s->js)) return false;
    }
    return true;
}

bool inlay_ui_parse_canvas_child_widget(InlaySurface* s, InlayUiKind kind, JSValueConst props, bool has_props, NodeStyle& st) {
    CanvasCmdKind ck = CanvasCmdLine;
    switch (kind) {
        case INLAY_UI_CANVAS_LINE:     ck = CanvasCmdLine; break;
        case INLAY_UI_CANVAS_POLYLINE: ck = CanvasCmdPolyline; break;
        case INLAY_UI_CANVAS_AREA:     ck = CanvasCmdArea; break;
        case INLAY_UI_CANVAS_BEZIER:   ck = CanvasCmdBezier; break;
        case INLAY_UI_CANVAS_PATH:     ck = CanvasCmdPath; break;
        case INLAY_UI_CANVAS_POLYGON:  ck = CanvasCmdPolygon; break;
        case INLAY_UI_CANVAS_RING:     ck = CanvasCmdRing; break;
        case INLAY_UI_CANVAS_RECT:     ck = CanvasCmdRect; break;
        case INLAY_UI_CANVAS_CIRCLE:   ck = CanvasCmdCircle; break;
        case INLAY_UI_CANVAS_TEXT:     ck = CanvasCmdText; break;
        case INLAY_UI_CANVAS_ICON:     ck = CanvasCmdIcon; break;
        default: return true;
    }
    CanvasCmd cmd = {};
    if (!parse_canvas_cmd_props(s, ck, props, has_props, cmd)) return false;
    uint32_t ci = INLAY_UI_NONE;
    if (!append_canvas_cmd(s, cmd, &ci)) return false;
    st.ext_idx = ci;
    return true;
}

void inlay_ui_draw_canvas_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                        uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.canvas_spec_count) return;
    const CanvasSpec& spec = s->tree.canvas_specs[st.ext_idx];

    auto box = etch_box_desc_default();
    box.axis = ETCH_AXIS_COL;
    box.width = etch_sizing_grow(0.f, 0.f);
    box.height = etch_sizing_fixed(120.f);
    box.clip_children = spec.clip;
    if (has_event(spec.on_click_action, spec.on_click_handler)) {
        box.focusable = true;
    }
    inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
    if (!(st.flags & NfHasClipChildren)) box.clip_children = spec.clip;

    // Count total compiled commands (onPaint cmds + declarative <Canvas*> children)
    uint32_t child_cmd_cnt = 0u;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        if (is_canvas_child_kind(s->tree.nodes[at].kind) &&
            s->tree.styles[at].ext_idx != INLAY_UI_NONE && s->tree.styles[at].ext_idx < s->tree.canvas_cmd_count) {
            ++child_cmd_cnt;
        }
    }
    const uint32_t total_cmds = spec.cmd_cnt + child_cmd_cnt;

    etch_begin_box(&box);

    if (total_cmds > 0u) {
        auto* pl = static_cast<FrameCanvasPayload*>(
            etch_frame_arena_alloc(s->etch, sizeof(FrameCanvasPayload), alignof(FrameCanvasPayload)));
        auto* fcmds = static_cast<FrameCanvasCmd*>(
            etch_frame_arena_alloc(s->etch, size_t(total_cmds) * sizeof(FrameCanvasCmd), alignof(FrameCanvasCmd)));
        if (pl && fcmds) {
            uint32_t out_i = 0u;
            const auto pack_cmd = [&](const CanvasCmd& src) {
                FrameCanvasCmd fc = {};
                fc.cmd = src;
                fc.resolved_icon_id = src.icon_id;
                if (src.pt_cnt > 0u && src.pt_off + src.pt_cnt <= s->tree.canvas_point_count) {
                    auto* pts = static_cast<EtchVec2*>(
                        etch_frame_arena_alloc(s->etch, size_t(src.pt_cnt) * sizeof(EtchVec2), alignof(EtchVec2)));
                    if (pts) {
                        std::memcpy(pts, s->tree.canvas_points + src.pt_off, size_t(src.pt_cnt) * sizeof(EtchVec2));
                        fc.pts = pts;
                    }
                }
                if (src.text.len > 0u) {
                    const EtchStr sl = inlay_ui_slice(s, src.text);
                    if (src.kind == CanvasCmdIcon) {
                        if (fc.resolved_icon_id == ETCH_INVALID_ICON) {
                            fc.resolved_icon_id = etch_builtin_icon(s->etch, sl);
                        }
                    } else {
                        fc.text = inlay_ui_frame_text(s, sl);
                    }
                }
                fcmds[out_i++] = fc;
            };
            for (uint32_t i = 0u; i < spec.cmd_cnt && spec.cmd_off + i < s->tree.canvas_cmd_count; ++i) {
                pack_cmd(s->tree.canvas_cmds[spec.cmd_off + i]);
            }
            for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                if (is_canvas_child_kind(s->tree.nodes[at].kind)) {
                    const uint32_t ci = s->tree.styles[at].ext_idx;
                    if (ci != INLAY_UI_NONE && ci < s->tree.canvas_cmd_count) {
                        pack_cmd(s->tree.canvas_cmds[ci]);
                    }
                }
            }
            *pl = {s->etch, theme, fcmds, out_i, spec.vb_x, spec.vb_y, spec.vb_w, spec.vb_h, spec.has_view_box};
            etch_draw_after_layout(canvas_layout_draw_cb, pl, spec.foreground);
        }
    }

    // Draw any non-CanvasCmd overlay children (e.g., absolute tooltips/labels over the canvas)
    const bool prev_col = s->draw_parent_col;
    s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        if (!is_canvas_child_kind(s->tree.nodes[at].kind)) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
    }
    s->draw_parent_col = prev_col;

    etch_end_box();

    // Pointer interaction payload: {x, y, width, height, u, v, vx, vy, hovered}
    const bool has_click = has_event(spec.on_click_action, spec.on_click_handler);
    const bool has_hover = has_event(spec.on_hover_action, spec.on_hover_handler);
    if (has_click || has_hover) {
        const EtchRect b = etch_element_bounds(id);
        const EtchVec2 ptr = etch_pointer_pos();
        const bool hov = etch_hovered(id);
        const auto build_ptr_json = [&](bool is_hovered) -> EtchStr {
            const float rx = ptr.x - b.x;
            const float ry = ptr.y - b.y;
            const float u = b.w > 0.f ? std::fmin(1.f, std::fmax(0.f, rx / b.w)) : 0.f;
            const float v = b.h > 0.f ? std::fmin(1.f, std::fmax(0.f, ry / b.h)) : 0.f;
            const float vw = spec.has_view_box ? spec.vb_w : b.w;
            const float vh = spec.has_view_box ? spec.vb_h : b.h;
            const float vx = (spec.has_view_box ? spec.vb_x : 0.f) + u * vw;
            const float vy = (spec.has_view_box ? spec.vb_y : 0.f) + v * vh;
            auto jb = frame_json_begin(s->etch, 256u);
            frame_json_lit(jb, "{\"x\":"); frame_json_f32(jb, rx);
            frame_json_lit(jb, ",\"y\":"); frame_json_f32(jb, ry);
            frame_json_lit(jb, ",\"width\":"); frame_json_f32(jb, b.w);
            frame_json_lit(jb, ",\"height\":"); frame_json_f32(jb, b.h);
            frame_json_lit(jb, ",\"u\":"); frame_json_f32(jb, u);
            frame_json_lit(jb, ",\"v\":"); frame_json_f32(jb, v);
            frame_json_lit(jb, ",\"vx\":"); frame_json_f32(jb, vx);
            frame_json_lit(jb, ",\"vy\":"); frame_json_f32(jb, vy);
            frame_json_lit(jb, ",\"hovered\":"); frame_json_bool(jb, is_hovered);
            frame_json_lit(jb, "}");
            return frame_json_finish(jb);
        };
        if (has_click && hov) etch_set_cursor(ETCH_CURSOR_HAND);
        if (has_click && etch_clicked(id)) {
            queue_slice_event(s, events, spec.on_click_action, spec.on_click_handler, build_ptr_json(hov), true);
        }
        if (has_hover) {
            if (CanvasHoverSlot* hs = find_or_add_canvas_hover(s, id)) {
                const float rx = ptr.x - b.x;
                const float ry = ptr.y - b.y;
                const bool changed = (hov != hs->hovered) ||
                                     (hov && (std::fabs(rx - hs->last_x) > 0.5f || std::fabs(ry - hs->last_y) > 0.5f));
                if (changed) {
                    hs->hovered = hov;
                    hs->last_x = rx;
                    hs->last_y = ry;
                    queue_slice_event(s, events, spec.on_hover_action, spec.on_hover_handler, build_ptr_json(hov), false);
                }
            }
        }
    }
}

bool inlay_ui_parse_swipeable_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.swipeable_specs, s->tree.swipeable_spec_count,
                                             s->tree.swipeable_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    SwipeableSpec spec = {};
    spec.axis = 0u; // x
    spec.threshold_px = 72.f;
    spec.velocity_threshold = 480.f;
    spec.min_x = -160.f;
    spec.max_x = 160.f;
    spec.min_y = -160.f;
    spec.max_y = 160.f;
    spec.snap_back = true;
    spec.on_swipe_left_handler = INLAY_UI_NONE;
    spec.on_swipe_right_handler = INLAY_UI_NONE;
    spec.on_swipe_handler = INLAY_UI_NONE;
    spec.on_snap_handler = INLAY_UI_NONE;
    spec.on_drag_end_handler = INLAY_UI_NONE;

    if (has_props) {
        peek_str_prop(s, props, "axis", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "y") || inlay_ui_str_eq(c, n, "vertical")) { spec.axis = 1u; return true; }
            if (inlay_ui_str_eq(c, n, "both") || inlay_ui_str_eq(c, n, "xy")) { spec.axis = 2u; return true; }
            spec.axis = 0u;
            return true;
        });
        inlay_ui_opt_number_prop(s, props, "threshold", &spec.threshold_px, false, 8.0, 2048.0);
        inlay_ui_opt_number_prop(s, props, "velocityThreshold", &spec.velocity_threshold, false, 40.0, 20000.0);
        float max_l = 0.f, max_r = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "maxLeft", &max_l, false, 0.0, 4096.0)) spec.min_x = -max_l;
        if (inlay_ui_opt_number_prop(s, props, "maxRight", &max_r, false, 0.0, 4096.0)) spec.max_x = max_r;
        inlay_ui_opt_number_prop(s, props, "minX", &spec.min_x, true, -4096.0, 4096.0);
        inlay_ui_opt_number_prop(s, props, "maxX", &spec.max_x, true, -4096.0, 4096.0);
        inlay_ui_opt_number_prop(s, props, "minY", &spec.min_y, true, -4096.0, 4096.0);
        inlay_ui_opt_number_prop(s, props, "maxY", &spec.max_y, true, -4096.0, 4096.0);
        inlay_ui_opt_bool_prop(s, props, "snapBack", &spec.snap_back);
        inlay_ui_opt_bool_prop(s, props, "dismissOnSwipe", &spec.dismiss_on_swipe);
        inlay_ui_opt_bool_prop(s, props, "handoffLayout", &spec.handoff_layout);

        const JSValue sp_v = JS_GetPropertyStr(s->js, props, "snapPoints");
        if (JS_IsArray(sp_v)) {
            uint32_t slen = 0u;
            if (read_array_length(s, sp_v, &slen)) {
                if (slen > 8u) slen = 8u;
                for (uint32_t i = 0u; i < slen; ++i) {
                    const JSValue iv = JS_GetPropertyUint32(s->js, sp_v, i);
                    double fv = 0.0;
                    if (JS_ToFloat64(s->js, &fv, iv) == 0 && std::isfinite(fv)) {
                        spec.snap_points[spec.snap_count++] = static_cast<float>(fv);
                    }
                    JS_FreeValue(s->js, iv);
                }
            }
        }
        JS_FreeValue(s->js, sp_v);

        float si_f = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "snapIndex", &si_f, true, 0.0, 7.0)) {
            spec.snap_index = static_cast<int32_t>(si_f);
            spec.has_snap_index = true;
        }
        parse_color_prop(s, props, "leftBg", &spec.left_bg);
        parse_color_prop(s, props, "rightBg", &spec.right_bg);
        spec.left_label = inlay_ui_string_slice_prop(s, props, "leftLabel");
        spec.right_label = inlay_ui_string_slice_prop(s, props, "rightLabel");
        spec.left_icon = inlay_ui_string_slice_prop(s, props, "leftIcon");
        spec.right_icon = inlay_ui_string_slice_prop(s, props, "rightIcon");

        inlay_ui_parse_event_prop(s, props, "onSwipeLeft", &spec.on_swipe_left_action, &spec.on_swipe_left_handler);
        inlay_ui_parse_event_prop(s, props, "onSwipeRight", &spec.on_swipe_right_action, &spec.on_swipe_right_handler);
        inlay_ui_parse_event_prop(s, props, "onSwipe", &spec.on_swipe_action, &spec.on_swipe_handler);
        inlay_ui_parse_event_prop(s, props, "onSnapChange", &spec.on_snap_action, &spec.on_snap_handler);
        inlay_ui_parse_event_prop(s, props, "onDragEnd", &spec.on_drag_end_action, &spec.on_drag_end_handler);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.swipeable_specs[idx] = spec;
    return true;
}

void inlay_ui_draw_swipeable_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                           uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.swipeable_spec_count) return;
    const SwipeableSpec& spec = s->tree.swipeable_specs[st.ext_idx];
    SwipeableStateSlot* slot = find_or_add_swipeable_state(s, id);
    const uint32_t anim_id = etch_id_index(id, 0x5A19u);
    const uint32_t drag_id = etch_id_index(id, 0x5A1Au);
    const EtchSpringSpec spring_spec = etch_spring_spec_snappy();

    EtchVec2 visual_offset = {0.f, 0.f};
    bool is_animating = false;
    if (slot) {
        if (!slot->initialized) {
            slot->initialized = true;
            if (spec.has_snap_index && spec.snap_count > 0u) {
                const uint32_t si = (spec.snap_index >= 0 && uint32_t(spec.snap_index) < spec.snap_count)
                    ? uint32_t(spec.snap_index) : 0u;
                slot->snap_index = int32_t(si);
                slot->last_prop_snap = slot->snap_index;
                slot->has_prop_snap = true;
                if (spec.axis == 1u) slot->target_offset.y = spec.snap_points[si];
                else slot->target_offset.x = spec.snap_points[si];
                slot->live_offset = slot->target_offset;
                etch_spring_vec2_handoff(anim_id, slot->target_offset, {0.f, 0.f});
            }
        } else if (spec.has_snap_index && spec.snap_count > 0u &&
                   (!slot->has_prop_snap || slot->last_prop_snap != spec.snap_index)) {
            const uint32_t si = (spec.snap_index >= 0 && uint32_t(spec.snap_index) < spec.snap_count)
                ? uint32_t(spec.snap_index) : 0u;
            slot->snap_index = int32_t(si);
            slot->last_prop_snap = spec.snap_index;
            slot->has_prop_snap = true;
            if (spec.axis == 1u) slot->target_offset = {0.f, spec.snap_points[si]};
            else slot->target_offset = {spec.snap_points[si], 0.f};
        }

        const bool pressed_now = etch_pressed(drag_id) ||
                                 subtree_pressed(s, node.first_child, drag_id) ||
                                 (slot->dragging && etch_active(drag_id));
        const EtchVec2 ptr = etch_pointer_pos();

        if (pressed_now && !slot->was_pressed && !slot->axis_locked_out) {
            // Interrupt mid-flight spring cleanly at its exact current visual position!
            slot->dragging = true;
            slot->drag_moved = false;
            slot->drag_start_ptr = ptr;
            slot->drag_start_offset = slot->live_offset;
        } else if (pressed_now && slot->dragging) {
            const float raw_dx = ptr.x - slot->drag_start_ptr.x;
            const float raw_dy = ptr.y - slot->drag_start_ptr.y;
            if (!slot->drag_moved &&
                ((spec.axis == 0u && std::fabs(raw_dy) > 8.f && std::fabs(raw_dy) > std::fabs(raw_dx) * 1.2f) ||
                 (spec.axis == 1u && std::fabs(raw_dx) > 8.f && std::fabs(raw_dx) > std::fabs(raw_dy) * 1.2f))) {
                slot->dragging = false;
                slot->axis_locked_out = true;
            }
            if (slot->dragging) {
                const bool capture_ok =
                    (spec.axis == 0u) ? (std::fabs(raw_dx) > 8.f && std::fabs(raw_dx) > std::fabs(raw_dy) * 1.25f)
                  : (spec.axis == 1u) ? (std::fabs(raw_dy) > 8.f && std::fabs(raw_dy) > std::fabs(raw_dx) * 1.25f)
                                      : (std::fabs(raw_dx) > 8.f || std::fabs(raw_dy) > 8.f);
                if (!slot->drag_moved && capture_ok) {
                    slot->drag_moved = true;
                    slot->drag_start_offset = slot->live_offset;
                    slot->drag_start_ptr = ptr;
                    etch_set_active(drag_id);
                }
                if (slot->drag_moved) {
                    const float cur_dx = (spec.axis == 1u) ? 0.f : (ptr.x - slot->drag_start_ptr.x);
                    const float cur_dy = (spec.axis == 0u) ? 0.f : (ptr.y - slot->drag_start_ptr.y);
                    slot->live_offset.x = rubber_band_clamp(slot->drag_start_offset.x + cur_dx, spec.min_x, spec.max_x);
                    slot->live_offset.y = rubber_band_clamp(slot->drag_start_offset.y + cur_dy, spec.min_y, spec.max_y);
                    etch_spring_vec2_handoff(anim_id, slot->live_offset, {0.f, 0.f});
                }
            }
        } else if (!pressed_now && slot->dragging) {
            // Released! Inherit true pointer velocity directly into Etch's spring solver!
            const bool did_move = slot->drag_moved;
            slot->dragging = false;
            slot->drag_moved = false;
            if (did_move) {
                EtchVec2 vel = etch_pointer_velocity();
                if (spec.axis == 0u) vel.y = 0.f;
                else if (spec.axis == 1u) vel.x = 0.f;
                const EtchVec2 cur = slot->live_offset;
                const EtchVec2 proj = {cur.x + vel.x * 0.14f, cur.y + vel.y * 0.14f};
                const EtchRect b = etch_element_bounds(id);

                int32_t new_snap = slot->snap_index;
                const char* swipe_dir = nullptr;
                if (spec.snap_count > 0u) {
                    const float pval = (spec.axis == 1u) ? proj.y : proj.x;
                    uint32_t best = 0u;
                    float best_d = std::fabs(pval - spec.snap_points[0]);
                    for (uint32_t i = 1u; i < spec.snap_count; ++i) {
                        const float d = std::fabs(pval - spec.snap_points[i]);
                        if (d < best_d) { best_d = d; best = i; }
                    }
                    new_snap = int32_t(best);
                    if (spec.axis == 1u) slot->target_offset = {0.f, spec.snap_points[best]};
                    else slot->target_offset = {spec.snap_points[best], 0.f};
                    if (new_snap != slot->snap_index) {
                        slot->snap_index = new_snap;
                        slot->last_prop_snap = new_snap;
                        if (has_event(spec.on_snap_action, spec.on_snap_handler)) {
                            auto jb = frame_json_begin(s->etch, 16u);
                            frame_json_i32(jb, new_snap);
                            queue_slice_event(s, events, spec.on_snap_action, spec.on_snap_handler, frame_json_finish(jb), false);
                        }
                    }
                } else {
                    const bool left_hit = (spec.axis != 1u) &&
                        (proj.x <= -spec.threshold_px || vel.x <= -spec.velocity_threshold);
                    const bool right_hit = (spec.axis != 1u) &&
                        (proj.x >= spec.threshold_px || vel.x >= spec.velocity_threshold);
                    if (left_hit && (has_event(spec.on_swipe_left_action, spec.on_swipe_left_handler) ||
                                     has_event(spec.on_swipe_action, spec.on_swipe_handler))) {
                        swipe_dir = "left";
                        slot->target_offset = spec.dismiss_on_swipe ? EtchVec2{-(b.w > 0.f ? b.w : 320.f), 0.f} : EtchVec2{0.f, 0.f};
                        queue_slice_event(s, events, spec.on_swipe_left_action, spec.on_swipe_left_handler, ETCH_STR_LIT("\"left\""), false);
                        queue_slice_event(s, events, spec.on_swipe_action, spec.on_swipe_handler, ETCH_STR_LIT("\"left\""), false);
                    } else if (right_hit && (has_event(spec.on_swipe_right_action, spec.on_swipe_right_handler) ||
                                             has_event(spec.on_swipe_action, spec.on_swipe_handler))) {
                        swipe_dir = "right";
                        slot->target_offset = spec.dismiss_on_swipe ? EtchVec2{(b.w > 0.f ? b.w : 320.f), 0.f} : EtchVec2{0.f, 0.f};
                        queue_slice_event(s, events, spec.on_swipe_right_action, spec.on_swipe_right_handler, ETCH_STR_LIT("\"right\""), false);
                        queue_slice_event(s, events, spec.on_swipe_action, spec.on_swipe_handler, ETCH_STR_LIT("\"right\""), false);
                    } else if (spec.snap_back) {
                        slot->target_offset = {0.f, 0.f};
                    } else {
                        slot->target_offset = cur;
                    }
                }

                // Hand off real release position + pointer velocity into Etch's spring solver!
                etch_spring_vec2_handoff(anim_id, cur, vel);
                if (spec.handoff_layout || (st.flags & NfAnimateLayout) != 0u) {
                    etch_layout_handoff_offset(id, cur, vel);
                }

                if (has_event(spec.on_drag_end_action, spec.on_drag_end_handler)) {
                    auto jb = frame_json_begin(s->etch, 192u);
                    frame_json_lit(jb, "{\"x\":"); frame_json_f32(jb, cur.x);
                    frame_json_lit(jb, ",\"y\":"); frame_json_f32(jb, cur.y);
                    frame_json_lit(jb, ",\"vx\":"); frame_json_f32(jb, vel.x);
                    frame_json_lit(jb, ",\"vy\":"); frame_json_f32(jb, vel.y);
                    frame_json_lit(jb, ",\"snapIndex\":"); frame_json_i32(jb, new_snap);
                    if (swipe_dir) {
                        frame_json_lit(jb, ",\"direction\":\"");
                        frame_json_lit(jb, swipe_dir);
                        frame_json_lit(jb, "\"");
                    }
                    frame_json_lit(jb, "}");
                    queue_slice_event(s, events, spec.on_drag_end_action, spec.on_drag_end_handler, frame_json_finish(jb), false);
                }
            }
        }
        if (!pressed_now) slot->axis_locked_out = false;
        slot->was_pressed = pressed_now;
        if (slot->dragging && slot->drag_moved) {
            visual_offset = slot->live_offset;
            is_animating = true;
        } else {
            visual_offset = etch_spring_vec2(anim_id, slot->target_offset, spring_spec);
            slot->live_offset = visual_offset;
            is_animating = std::fabs(visual_offset.x - slot->target_offset.x) > 0.05f ||
                           std::fabs(visual_offset.y - slot->target_offset.y) > 0.05f;
        }
    }

    auto outer = etch_box_desc_default();
    outer.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
    outer.width = etch_sizing_grow(0.f, 0.f);
    outer.height = etch_sizing_fit(0.f, 0.f);
    outer.clip_children = true;
    inlay_ui_populate_box_desc(s, st, theme, id, outer, use_layer);
    if (!(st.flags & NfHasClipChildren)) outer.clip_children = true;
    etch_begin_box(&outer);

    // Optional left/right swipe-reveal action backdrop behind the sliding foreground
    const bool has_left_tray = spec.left_bg.set || spec.left_label.len > 0u || spec.left_icon.len > 0u;
    const bool has_right_tray = spec.right_bg.set || spec.right_label.len > 0u || spec.right_icon.len > 0u;
    if ((has_left_tray && visual_offset.x > 2.f) || (has_right_tray && visual_offset.x < -2.f)) {
        const bool is_left = visual_offset.x > 2.f;
        const bool tray_clickable = slot && !slot->dragging && std::fabs(visual_offset.x) > 8.f;
        const uint32_t tray_id = etch_id_index(id, is_left ? 0x5A1Bu : 0x5A1Cu);
        auto tray = etch_box_desc_default();
        tray.id = tray_id;
        tray.position_mode = ETCH_POSITION_ABSOLUTE;
        tray.insets = etch_insets_all(0.f);
        tray.z_index = 0;
        tray.pointer_passthrough = !tray_clickable;
        tray.focusable = tray_clickable;
        tray.axis = ETCH_AXIS_ROW;
        tray.align_y = ETCH_ALIGN_Y_CENTER;
        tray.justify = is_left ? ETCH_JUSTIFY_START : ETCH_JUSTIFY_END;
        tray.padding = etch_padding_xy(14.f, 0.f);
        tray.gap = 6.f;
        tray.background = is_left
            ? resolve_ref(spec.left_bg, theme, theme.accent)
            : resolve_ref(spec.right_bg, theme, theme.danger);
        tray.radius = outer.radius;
        tray.continuous_corners = outer.continuous_corners;
        etch_begin_box(&tray);
        const TextSlice ic_sl = is_left ? spec.left_icon : spec.right_icon;
        const TextSlice lbl_sl = is_left ? spec.left_label : spec.right_label;
        if (ic_sl.len > 0u) {
            const uint16_t iid = etch_builtin_icon(s->etch, inlay_ui_slice(s, ic_sl));
            if (iid != ETCH_INVALID_ICON) {
                auto ic = etch_icon_desc_default();
                ic.icon_id = iid;
                ic.size_px = 14.f;
                ic.color = etch_color_white(255u);
                etch_icon(&ic);
            }
        }
        if (lbl_sl.len > 0u) {
            auto td = etch_text_desc_default();
            td.font_size_px = 12.f;
            td.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
            td.color = etch_color_white(255u);
            td.wrap = false;
            etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, lbl_sl)), &td);
        }
        etch_end_box();

        if (tray_clickable) {
            if (etch_hovered(tray_id)) etch_set_cursor(ETCH_CURSOR_HAND);
            if (is_activated(tray_id)) {
                if (is_left) {
                    queue_slice_event(s, events, spec.on_swipe_right_action, spec.on_swipe_right_handler, ETCH_STR_LIT("\"right\""), true);
                    queue_slice_event(s, events, spec.on_swipe_action, spec.on_swipe_handler, ETCH_STR_LIT("\"right\""), true);
                } else {
                    queue_slice_event(s, events, spec.on_swipe_left_action, spec.on_swipe_left_handler, ETCH_STR_LIT("\"left\""), true);
                    queue_slice_event(s, events, spec.on_swipe_action, spec.on_swipe_handler, ETCH_STR_LIT("\"left\""), true);
                }
                slot->target_offset = {0.f, 0.f};
                if (spec.snap_count > 0u) {
                    uint32_t best = 0u;
                    float best_d = std::fabs(spec.snap_points[0]);
                    for (uint32_t si = 1u; si < spec.snap_count; ++si) {
                        const float d = std::fabs(spec.snap_points[si]);
                        if (d < best_d) { best_d = d; best = si; }
                    }
                    slot->snap_index = int32_t(best);
                    slot->last_prop_snap = int32_t(best);
                }
                etch_request_redraw(s->etch);
            }
        }
    }

    const bool has_offset = std::fabs(visual_offset.x) > 0.05f || std::fabs(visual_offset.y) > 0.05f;
    if (has_offset) {
        auto layer = etch_layer_desc_default();
        layer.translate = visual_offset;
        layer.animating = is_animating;
        etch_push_layer(&layer);
    }

    auto fg = etch_box_desc_default();
    fg.id = drag_id;
    fg.axis = outer.axis;
    fg.width = etch_sizing_grow(0.f, 0.f);
    fg.height = etch_sizing_fit(0.f, 0.f);
    fg.focusable = true;
    etch_begin_box(&fg);
    const bool prev_col = s->draw_parent_col;
    s->draw_parent_col = (fg.axis == ETCH_AXIS_COL);
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        inlay_ui_draw_node(s, at, drag_id, theme, events);
    }
    s->draw_parent_col = prev_col;
    etch_end_box();

    if (has_offset) etch_pop_layer();
    etch_end_box();
}

void inlay_ui_free_canvas_widget_caches(InlaySurface* s) noexcept {
    SDL_free(s->canvas_hover_slots); s->canvas_hover_slots = nullptr; s->canvas_hover_slot_count = 0u; s->canvas_hover_slot_cap = 0u;
    SDL_free(s->swipeable_states);   s->swipeable_states = nullptr;   s->swipeable_state_count = 0u;   s->swipeable_state_cap = 0u;
}

#endif // INLAY_ENABLE_SCRIPT