#include "inlay_dts.h"
#include "inlay_ui_builtins.h"
#include "inlay_declarations.h"
#include <cstring>
#include <span>

namespace inlay_dts {

uint32_t write(Visit bindings, const void* owner, char* out_buf, uint32_t cap) noexcept {
    struct DtsWriter {
        char* buf;
        uint32_t cap;
        uint32_t len;
        bool has_name;
        void put_raw(const char* p, uint32_t n) noexcept {
            if (buf && cap > 1u && len < cap - 1u) {
                const uint32_t avail = (cap - 1u) - len;
                const uint32_t take = n < avail ? n : avail;
                std::memcpy(buf + len, p, take);
            }
            len += n;
        }
        void put(const char* lit) noexcept {
            put_raw(lit, static_cast<uint32_t>(std::strlen(lit)));
        }
        void put_ts_str(const char* str) noexcept {
            put_raw("'", 1u);
            for (const char* p = str; *p; ++p) {
                const char c = *p;
                if (c == '\'' || c == '\\') {
                    put_raw("\\", 1u);
                    put_raw(&c, 1u);
                } else if (c == '\n') {
                    put_raw("\\n", 2u);
                } else if (c == '\r') {
                    put_raw("\\r", 2u);
                } else {
                    put_raw(&c, 1u);
                }
            }
            put_raw("'", 1u);
        }
    };

    DtsWriter w{out_buf, cap, 0u, false};
    w.put("// Auto-generated Inlay surface declarations\n");
    static constexpr const char* names[] = {"Action", "AsyncAction", "Slot", "Document", "Buffer", "Model", "Portal", "Terminal"};
    for (unsigned k = Action; k <= Terminal; ++k) {
        w.put("export type ");
        w.put(names[k]);
        w.put("Name = ");
        w.has_name = false;
        bindings(owner, static_cast<Kind>(k), [](void* target, const char* name) {
            auto& out = *static_cast<DtsWriter*>(target);
            if (out.has_name) out.put(" | ");
            out.put_ts_str(name);
            out.has_name = true;
        }, &w);
        w.put(w.has_name ? ";\n" : "never;\n");
    }
    const auto choices = [&](const char* name, std::span<const inlay_builtin::Choice> entries) {
        w.put("export type ");
        w.put(name);
        w.put(" = ");
        bool first = true;
        for (const auto& entry : entries) {
            if (!first) w.put(" | ");
            w.put_ts_str(entry.name);
            first = false;
        }
        w.put(";\n");
    };
    choices("ControlSize", inlay_builtin::control_sizes);
    choices("Material", inlay_builtin::materials);
    choices("MotionRole", inlay_builtin::motion_roles);
    choices("ButtonVariant", inlay_builtin::button_variants);
    for (const char* line : inlay_surface_declarations) w.put(line);

    // JSX resolves capitalized tags as values. Describe the actual string globals,
    // then associate each wire tag with the props already declared for its builtin.
    w.put("declare global {\n");
    const auto tag = [&](const char* name, const char* wire) {
        w.put("  const "); w.put(name); w.put(": ");
        const bool tabs = !std::strcmp(wire, "tabs");
        const bool choice = tabs || !std::strcmp(wire, "select") || !std::strcmp(wire, "combobox");
        if (choice) w.put("_ChoiceTag<");
        w.put_ts_str(wire);
        if (choice) w.put(tabs ? ", TabsProps>" : ", SelectProps>");
        w.put(";\n");
    };
#define INLAY_TAG(n, wire, kind, defaults, factory) tag(#n, wire);
#define INLAY_CHOICE(n, wire, kind, handler) INLAY_TAG(n, #wire, kind, Plain, Factory)
#define INLAY_RAW(wire, target)
#define INLAY_EXTRA(n, target) w.put("  const " #n ": typeof " #target ";\n");
    INLAY_BUILTIN_TAGS(INLAY_TAG, INLAY_CHOICE, INLAY_RAW, INLAY_EXTRA)
#undef INLAY_TAG
#undef INLAY_EXTRA
#define INLAY_TAG(n, wire, kind, defaults, factory) w.put("    '" wire "': _InlayJsxIntrinsicElements['" #n "'];\n");
#define INLAY_EXTRA(n, target)
    w.put("  namespace JSX { interface IntrinsicElements {\n");
    INLAY_BUILTIN_TAGS(INLAY_TAG, INLAY_CHOICE, INLAY_RAW, INLAY_EXTRA)
    w.put("    math: MathProps;\n  } }\n}\n");
#undef INLAY_TAG
#undef INLAY_CHOICE
#undef INLAY_RAW
#undef INLAY_EXTRA
    if (out_buf && cap) out_buf[w.len < cap ? w.len : cap - 1u] = '\0';
    return w.len;
}
}
