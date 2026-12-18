#include "inlay_ui_internal.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#else
#include <ctime>
#endif

namespace {

inline constexpr uint32_t kMaxI18nJsonDepth = 16u;
inline constexpr uint32_t kMaxI18nLocales = 256u;
inline constexpr uint32_t kMaxI18nEntriesPerLocale = 131072u;
inline constexpr uint32_t kMaxI18nStringBytes = 1024u * 1024u;
inline constexpr uint32_t kMaxUiStringBytes = 4096u;

inline char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline char ascii_upper(char c) noexcept {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

inline bool is_ascii_alpha(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

inline bool is_ascii_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

inline bool is_ascii_alnum(char c) noexcept {
    return is_ascii_alpha(c) || is_ascii_digit(c);
}

inline bool ascii_eq_lit(const char* s, uint32_t len, const char* lit) noexcept {
    const size_t n = std::strlen(lit);
    return len == n && (n == 0u || (s && std::memcmp(s, lit, n) == 0));
}

enum class PluralRuleKind : uint8_t {
    None,
    OneI1,
    One01,
    OneWhole01,
    ZeroOrOne,
    RomanceOne01,
    RomanceOneI1,
    Danish,
    Hebrew,
    Filipino,
    EastSlavic,
    SouthSlavic,
    Polish,
    WestSlavic,
    Arabic,
    Welsh,
    Irish,
    LastOne,
    Slovenian,
    Romanian,
    Latvian,
    Lithuanian,
    Maltese
};

struct PluralLangRule {
    const char* lang;
    PluralRuleKind kind;
};

inline constexpr PluralLangRule kPluralRules[] = {
    {"zh", PluralRuleKind::None}, {"ja", PluralRuleKind::None}, {"ko", PluralRuleKind::None},
    {"vi", PluralRuleKind::None}, {"th", PluralRuleKind::None}, {"id", PluralRuleKind::None},
    {"ms", PluralRuleKind::None}, {"my", PluralRuleKind::None}, {"lo", PluralRuleKind::None},
    {"km", PluralRuleKind::None}, {"bo", PluralRuleKind::None}, {"dz", PluralRuleKind::None},
    {"yo", PluralRuleKind::None}, {"ig", PluralRuleKind::None},
    {"ka", PluralRuleKind::OneI1}, {"nb", PluralRuleKind::OneI1}, {"nn", PluralRuleKind::OneI1},
    {"no", PluralRuleKind::OneI1}, {"el", PluralRuleKind::OneI1}, {"hu", PluralRuleKind::OneI1},
    {"tr", PluralRuleKind::OneI1}, {"bg", PluralRuleKind::OneI1}, {"eu", PluralRuleKind::OneI1},
    {"af", PluralRuleKind::OneI1}, {"ta", PluralRuleKind::OneI1}, {"te", PluralRuleKind::OneI1},
    {"ml", PluralRuleKind::OneI1}, {"mr", PluralRuleKind::OneI1}, {"en", PluralRuleKind::OneI1},
    {"de", PluralRuleKind::OneI1}, {"nl", PluralRuleKind::OneI1}, {"sv", PluralRuleKind::OneI1},
    {"fi", PluralRuleKind::OneI1}, {"et", PluralRuleKind::OneI1}, {"gl", PluralRuleKind::OneI1},
    {"sw", PluralRuleKind::OneI1}, {"ur", PluralRuleKind::OneI1},
    {"hi", PluralRuleKind::One01}, {"bn", PluralRuleKind::One01}, {"fa", PluralRuleKind::One01},
    {"gu", PluralRuleKind::One01}, {"am", PluralRuleKind::One01}, {"zu", PluralRuleKind::One01},
    {"kn", PluralRuleKind::One01},
    {"hy", PluralRuleKind::OneWhole01},
    {"pa", PluralRuleKind::ZeroOrOne},
    {"fr", PluralRuleKind::RomanceOne01},
    {"it", PluralRuleKind::RomanceOneI1}, {"es", PluralRuleKind::RomanceOneI1}, {"ca", PluralRuleKind::RomanceOneI1},
    {"da", PluralRuleKind::Danish},
    {"he", PluralRuleKind::Hebrew},
    {"fil", PluralRuleKind::Filipino}, {"tl", PluralRuleKind::Filipino},
    {"ru", PluralRuleKind::EastSlavic}, {"uk", PluralRuleKind::EastSlavic}, {"be", PluralRuleKind::EastSlavic},
    {"sr", PluralRuleKind::SouthSlavic}, {"hr", PluralRuleKind::SouthSlavic}, {"bs", PluralRuleKind::SouthSlavic},
    {"pl", PluralRuleKind::Polish},
    {"cs", PluralRuleKind::WestSlavic}, {"sk", PluralRuleKind::WestSlavic},
    {"ar", PluralRuleKind::Arabic},
    {"cy", PluralRuleKind::Welsh},
    {"ga", PluralRuleKind::Irish},
    {"is", PluralRuleKind::LastOne}, {"mk", PluralRuleKind::LastOne},
    {"sl", PluralRuleKind::Slovenian},
    {"ro", PluralRuleKind::Romanian},
    {"lv", PluralRuleKind::Latvian},
    {"lt", PluralRuleKind::Lithuanian},
    {"mt", PluralRuleKind::Maltese},
};

// CLDR uses the fractional digits, not the last digits of the integer part.
struct FractionSuffix {
    uint32_t last_two;
    bool two_places;
};

FractionSuffix fraction_suffix(double n) noexcept {
    char text[32];
    std::snprintf(text, sizeof(text), "%.15g", n);
    const char* end = std::strchr(text, 'e');
    const bool scientific = end != nullptr;
    if (!end) end = text + std::strlen(text);
    const char* digits = text;
    if (!scientific) {
        while (digits < end && is_ascii_digit(*digits)) ++digits;
        if (digits == end) return {};
        ++digits;
    }
    uint32_t suffix = 0;
    for (const char* p = digits; p < end; ++p) {
        if (is_ascii_digit(*p)) suffix = (suffix * 10u + uint32_t(*p - '0')) % 100u;
    }
    return {suffix, !scientific && end - digits == 2};
}

PluralRuleKind find_plural_rule(EtchStr locale) noexcept {
    if (!locale.chars || locale.length == 0u) return PluralRuleKind::OneI1;
    char lang[12] = {};
    uint32_t len = 0u;
    while (len < locale.length && len + 1u < sizeof(lang)) {
        const char c = locale.chars[len];
        if (c == '-' || c == '_') break;
        lang[len++] = ascii_lower(c);
    }
    if (ascii_eq_lit(lang, len, "pt")) {
        uint32_t pos = len;
        while (pos < locale.length) {
            if (locale.chars[pos] == '-' || locale.chars[pos] == '_') {
                ++pos;
                continue;
            }
            const uint32_t seg_start = pos;
            while (pos < locale.length && locale.chars[pos] != '-' && locale.chars[pos] != '_') ++pos;
            const uint32_t seg_len = pos - seg_start;
            if (seg_len == 1u) break;
            if (seg_len == 2u &&
                ascii_lower(locale.chars[seg_start]) == 'p' &&
                ascii_lower(locale.chars[seg_start + 1u]) == 't') {
                return PluralRuleKind::RomanceOneI1;
            }
        }
        return PluralRuleKind::RomanceOne01;
    }
    for (const auto& r : kPluralRules) {
        if (ascii_eq_lit(lang, len, r.lang)) return r.kind;
    }
    return PluralRuleKind::OneI1;
}

const char* plural_category_suffix(InlayPluralCategory cat) noexcept {
    switch (cat) {
        case INLAY_PLURAL_ZERO:  return "_zero";
        case INLAY_PLURAL_ONE:   return "_one";
        case INLAY_PLURAL_TWO:   return "_two";
        case INLAY_PLURAL_FEW:   return "_few";
        case INLAY_PLURAL_MANY:  return "_many";
        case INLAY_PLURAL_OTHER:
        default:                 return "_other";
    }
}

struct I18nEntry {
    uint64_t key_hash;
    const char* key;
    const char* value;
    uint32_t key_len;
    uint32_t val_len;
};

constexpr uint32_t kI18nEmptyHashSlot = 0u;

struct I18nLocaleCatalog {
    char tag[32];
    uint32_t tag_len;
    uint64_t tag_hash;
    InlayHeapArena arena;
    I18nEntry* entries;
    uint32_t entry_count;
    uint32_t entry_cap;
    uint32_t* hash_slots_plus1;
    uint32_t hash_cap;
};

void catalog_destroy(I18nLocaleCatalog& cat) noexcept {
    cat.arena.destroy();
    SDL_free(cat.entries);
    SDL_free(cat.hash_slots_plus1);
    cat = {};
}

bool catalog_rehash(I18nLocaleCatalog& cat, uint32_t needed_entries) noexcept {
    uint32_t target = 32u;
    while (target < needed_entries * 2u && target < (1u << 20)) target <<= 1u;
    if (target <= cat.hash_cap && cat.hash_slots_plus1) return true;
    auto* slots = static_cast<uint32_t*>(SDL_calloc(target, sizeof(uint32_t)));
    if (!slots) return false;
    const uint32_t mask = target - 1u;
    for (uint32_t i = 0u; i < cat.entry_count; ++i) {
        uint32_t pos = static_cast<uint32_t>(cat.entries[i].key_hash) & mask;
        while (slots[pos] != kI18nEmptyHashSlot) pos = (pos + 1u) & mask;
        slots[pos] = i + 1u;
    }
    SDL_free(cat.hash_slots_plus1);
    cat.hash_slots_plus1 = slots;
    cat.hash_cap = target;
    return true;
}

const I18nEntry* catalog_find(const I18nLocaleCatalog& cat, const char* key, uint32_t key_len, uint64_t hash) noexcept {
    if (!cat.hash_slots_plus1 || cat.hash_cap == 0u || cat.entry_count == 0u) return nullptr;
    const uint32_t mask = cat.hash_cap - 1u;
    uint32_t pos = static_cast<uint32_t>(hash) & mask;
    while (cat.hash_slots_plus1[pos] != kI18nEmptyHashSlot) {
        const I18nEntry& e = cat.entries[cat.hash_slots_plus1[pos] - 1u];
        if (e.key_hash == hash && e.key_len == key_len &&
            (key_len == 0u || std::memcmp(e.key, key, key_len) == 0)) {
            return &e;
        }
        pos = (pos + 1u) & mask;
    }
    return nullptr;
}

bool catalog_upsert(I18nLocaleCatalog& cat, const char* key, uint32_t key_len,
                    const char* val, uint32_t val_len, bool copy_to_arena) noexcept {
    const uint64_t h = inlay_fnv1a_64(key, key_len);
    if (!cat.hash_slots_plus1 || (cat.entry_count + 1u) * 10u >= cat.hash_cap * 7u) {
        if (!catalog_rehash(cat, cat.entry_count + 1u)) return false;
    }
    const uint32_t mask = cat.hash_cap - 1u;
    uint32_t pos = static_cast<uint32_t>(h) & mask;
    while (cat.hash_slots_plus1[pos] != kI18nEmptyHashSlot) {
        I18nEntry& e = cat.entries[cat.hash_slots_plus1[pos] - 1u];
        if (e.key_hash == h && e.key_len == key_len &&
            (key_len == 0u || std::memcmp(e.key, key, key_len) == 0)) {
            if (copy_to_arena) {
                char* vc = static_cast<char*>(cat.arena.alloc(size_t(val_len) + 1u, 1u));
                if (!vc) return false;
                if (val_len > 0u) std::memcpy(vc, val, val_len);
                vc[val_len] = '\0';
                e.value = vc;
            } else {
                e.value = val;
            }
            e.val_len = val_len;
            return true;
        }
        pos = (pos + 1u) & mask;
    }
    if (!inlay_grow_pod(cat.entries, cat.entry_cap, cat.entry_count + 1u, 32u, kMaxI18nEntriesPerLocale)) {
        return false;
    }
    const char* stored_k = key;
    const char* stored_v = val;
    if (copy_to_arena) {
        char* kc = static_cast<char*>(cat.arena.alloc(size_t(key_len) + 1u, 1u));
        char* vc = static_cast<char*>(cat.arena.alloc(size_t(val_len) + 1u, 1u));
        if (!kc || !vc) return false;
        if (key_len > 0u) std::memcpy(kc, key, key_len);
        kc[key_len] = '\0';
        if (val_len > 0u) std::memcpy(vc, val, val_len);
        vc[val_len] = '\0';
        stored_k = kc;
        stored_v = vc;
    }
    const uint32_t idx = cat.entry_count++;
    cat.entries[idx] = {h, stored_k, stored_v, key_len, val_len};
    cat.hash_slots_plus1[pos] = idx + 1u;
    return true;
}

struct JsonStage {
    InlayHeapArena arena;
    I18nEntry* entries = nullptr;
    uint32_t count = 0u;
    uint32_t cap = 0u;
    char* scratch = nullptr;
    uint32_t scratch_cap = 0u;

    void destroy() noexcept {
        arena.destroy();
        SDL_free(entries);
        SDL_free(scratch);
        entries = nullptr;
        scratch = nullptr;
        count = 0u;
        cap = 0u;
        scratch_cap = 0u;
    }
};

bool json_parse_string_grow(InlayJsonScanner& sc, JsonStage& stage, uint32_t* out_len) noexcept {
    if (!sc.consume('"')) return false;
    uint32_t n = 0u;
    while (sc.pos < sc.len) {
        const uint8_t ch = static_cast<uint8_t>(sc.src[sc.pos]);
        if (ch < 0x20u) return false;
        if (ch == '"') {
            ++sc.pos;
            if (!inlay_grow_pod(stage.scratch, stage.scratch_cap, n + 1u, 256u, kMaxI18nStringBytes)) {
                return false;
            }
            stage.scratch[n] = '\0';
            *out_len = n;
            return true;
        }
        if (ch == '\\') {
            ++sc.pos;
            char esc[4] = {};
            const uint32_t esc_n = inlay_json_decode_escape(sc.src, sc.len, sc.pos, esc);
            if (esc_n == 0u) return false;
            if (!inlay_grow_pod(stage.scratch, stage.scratch_cap, n + esc_n + 1u, 256u, kMaxI18nStringBytes)) {
                return false;
            }
            std::memcpy(stage.scratch + n, esc, esc_n);
            n += esc_n;
            continue;
        }
        if (!inlay_grow_pod(stage.scratch, stage.scratch_cap, n + 2u, 256u, kMaxI18nStringBytes)) {
            return false;
        }
        stage.scratch[n++] = static_cast<char>(ch);
        ++sc.pos;
    }
    return false;
}

bool json_flatten_object(InlayJsonScanner& sc, JsonStage& stage,
                         const char* prefix, uint32_t prefix_len, uint32_t depth) noexcept {
    if (depth > kMaxI18nJsonDepth) return false;
    if (!sc.consume('{')) return false;
    char ch = '\0';
    if (!sc.peek(&ch)) return false;
    if (ch == '}') {
        ++sc.pos;
        return true;
    }
    for (;;) {
        uint32_t seg_len = 0u;
        if (!json_parse_string_grow(sc, stage, &seg_len)) return false;
        const uint32_t full_len = prefix_len ? (prefix_len + 1u + seg_len) : seg_len;
        char* full_key = static_cast<char*>(stage.arena.alloc(size_t(full_len) + 1u, 1u));
        if (!full_key) return false;
        if (prefix_len > 0u) {
            std::memcpy(full_key, prefix, prefix_len);
            full_key[prefix_len] = '.';
            if (seg_len > 0u) std::memcpy(full_key + prefix_len + 1u, stage.scratch, seg_len);
        } else if (seg_len > 0u) {
            std::memcpy(full_key, stage.scratch, seg_len);
        }
        full_key[full_len] = '\0';

        if (!sc.consume(':')) return false;
        if (!sc.peek(&ch)) return false;
        if (ch == '{') {
            if (!json_flatten_object(sc, stage, full_key, full_len, depth + 1u)) return false;
        } else if (ch == '"') {
            uint32_t val_len = 0u;
            if (!json_parse_string_grow(sc, stage, &val_len)) return false;
            char* val_copy = static_cast<char*>(stage.arena.alloc(size_t(val_len) + 1u, 1u));
            if (!val_copy) return false;
            if (val_len > 0u) std::memcpy(val_copy, stage.scratch, val_len);
            val_copy[val_len] = '\0';
            if (!inlay_grow_pod(stage.entries, stage.cap, stage.count + 1u, 32u, kMaxI18nEntriesPerLocale)) {
                return false;
            }
            stage.entries[stage.count++] = {
                inlay_fnv1a_64(full_key, full_len), full_key, val_copy, full_len, val_len
            };
        } else {
            if (!sc.skip_value_bounded(depth + 1u, kMaxI18nJsonDepth + 8u)) return false;
        }

        if (!sc.peek(&ch)) return false;
        if (ch == ',') {
            ++sc.pos;
            continue;
        }
        if (ch == '}') {
            ++sc.pos;
            return true;
        }
        return false;
    }
}

}

struct InlayI18n {
    I18nLocaleCatalog* locales;
    uint32_t locale_count;
    uint32_t locale_cap;
    char active_locale[32];
    uint32_t active_locale_len;
    char fallback_locale[32];
    uint32_t fallback_locale_len;
    uint64_t revision;
};

namespace {

I18nLocaleCatalog* i18n_find_locale(InlayI18n* i18n, const char* tag, uint32_t len) noexcept {
    if (!i18n || len == 0u) return nullptr;
    const uint64_t h = inlay_fnv1a_64(tag, len);
    for (uint32_t i = 0u; i < i18n->locale_count; ++i) {
        if (i18n->locales[i].tag_hash == h && i18n->locales[i].tag_len == len &&
            std::memcmp(i18n->locales[i].tag, tag, len) == 0) {
            return &i18n->locales[i];
        }
    }
    return nullptr;
}

const I18nLocaleCatalog* i18n_find_locale(const InlayI18n* i18n, const char* tag, uint32_t len) noexcept {
    return i18n_find_locale(const_cast<InlayI18n*>(i18n), tag, len);
}

const I18nEntry* lookup_in_catalog(const I18nLocaleCatalog& cat, EtchStr key,
                                   bool has_count, double count) noexcept {
    if (!has_count) {
        return catalog_find(cat, key.chars, key.length, inlay_fnv1a_64(key.chars, key.length));
    }

    const InlayPluralCategory pcat = inlay_i18n_plural_category(
        EtchStr{cat.tag, cat.tag_len, false}, count);

    char stack_buf[512];
    char* dyn_buf = nullptr;
    const uint32_t need = key.length + 8u;
    char* kbuf = stack_buf;
    if (need > sizeof(stack_buf)) {
        dyn_buf = static_cast<char*>(SDL_malloc(need));
        if (!dyn_buf) {
            return catalog_find(cat, key.chars, key.length, inlay_fnv1a_64(key.chars, key.length));
        }
        kbuf = dyn_buf;
    }
    std::memcpy(kbuf, key.chars, key.length);

    auto try_suffix = [&](const char* suffix) noexcept -> const I18nEntry* {
        const uint32_t slen = static_cast<uint32_t>(std::strlen(suffix));
        std::memcpy(kbuf + key.length, suffix, slen);
        const uint32_t total = key.length + slen;
        return catalog_find(cat, kbuf, total, inlay_fnv1a_64(kbuf, total));
    };

    const I18nEntry* hit = nullptr;
    if (count == 0.0 && pcat != INLAY_PLURAL_ZERO) {
        hit = try_suffix("_zero");
    }
    if (!hit) hit = try_suffix(plural_category_suffix(pcat));
    if (!hit && pcat != INLAY_PLURAL_OTHER) hit = try_suffix("_other");
    if (!hit) hit = catalog_find(cat, key.chars, key.length, inlay_fnv1a_64(key.chars, key.length));

    SDL_free(dyn_buf);
    return hit;
}

const I18nEntry* resolve_entry_chain(const InlayI18n* i18n, EtchStr key,
                                     bool has_count, double count) noexcept {
    auto try_chain = [&](const char* tag, uint32_t len) noexcept -> const I18nEntry* {
        if (!tag || len == 0u) return nullptr;
        char cur[32] = {};
        if (len >= sizeof(cur)) len = static_cast<uint32_t>(sizeof(cur) - 1u);
        std::memcpy(cur, tag, len);
        cur[len] = '\0';
        for (;;) {
            if (const I18nLocaleCatalog* cat = i18n_find_locale(i18n, cur, len)) {
                if (const I18nEntry* hit = lookup_in_catalog(*cat, key, has_count, count)) {
                    return hit;
                }
            }
            uint32_t dash = len;
            while (dash > 0u && cur[dash - 1u] != '-') --dash;
            if (dash <= 1u) break;
            len = dash - 1u;
            while (len >= 2u && cur[len - 2u] == '-') {
                len -= 2u;
            }
            cur[len] = '\0';
            if (len == 0u) break;
        }
        return nullptr;
    };

    if (const I18nEntry* hit = try_chain(i18n->active_locale, i18n->active_locale_len)) return hit;
    if (i18n->fallback_locale_len > 0u &&
        (i18n->fallback_locale_len != i18n->active_locale_len ||
         std::memcmp(i18n->fallback_locale, i18n->active_locale, i18n->fallback_locale_len) != 0)) {
        if (const I18nEntry* hit = try_chain(i18n->fallback_locale, i18n->fallback_locale_len)) return hit;
    }
    return nullptr;
}

uint32_t format_plain_double(double v, char out[64]) noexcept {
    if (!std::isfinite(v)) {
        if (std::isnan(v)) {
            std::memcpy(out, "NaN", 4u);
            return 3u;
        }
        if (v < 0.0) {
            std::memcpy(out, "-Infinity", 10u);
            return 9u;
        }
        std::memcpy(out, "Infinity", 9u);
        return 8u;
    }
    if (v == 0.0) v = 0.0;
    const double av = std::fabs(v);
    int n = 0;
    if (std::floor(av) == av && av < 9.0e15) {
        const long long iv = static_cast<long long>(v);
        n = std::snprintf(out, 64u, "%lld", iv);
    } else {
        n = std::snprintf(out, 64u, "%.6g", v);
    }
    return n > 0 ? static_cast<uint32_t>(n) : 0u;
}

uint32_t interpolate_template(const char* tmpl, uint32_t tmpl_len,
                              const InlayI18nVar* vars, uint32_t var_count,
                              bool has_count, double count,
                              char* out_buf, uint32_t cap) noexcept {
    InlayTextBuf tb{out_buf, cap, 0u};
    uint32_t i = 0u;
    while (i < tmpl_len) {
        const char c = tmpl[i];
        if (c == '{') {
            if (i + 1u < tmpl_len && tmpl[i + 1u] == '{') {
                tb.write_char('{');
                i += 2u;
                continue;
            }
            uint32_t end = i + 1u;
            while (end < tmpl_len && tmpl[end] != '}' && tmpl[end] != '{') ++end;
            if (end < tmpl_len && tmpl[end] == '}' && end > i + 1u) {
                uint32_t ns = i + 1u;
                uint32_t ne = end;
                while (ns < ne && tmpl[ns] == ' ') ++ns;
                while (ne > ns && tmpl[ne - 1u] == ' ') --ne;
                const char* name = tmpl + ns;
                const uint32_t nlen = ne - ns;
                bool matched = false;
                if (vars && var_count > 0u) {
                    for (uint32_t vi = 0u; vi < var_count; ++vi) {
                        if (vars[vi].name.length == nlen &&
                            (nlen == 0u || (vars[vi].name.chars &&
                                            std::memcmp(vars[vi].name.chars, name, nlen) == 0))) {
                            if (vars[vi].value.chars && vars[vi].value.length > 0u) {
                                tb.write(vars[vi].value.chars, vars[vi].value.length);
                            }
                            matched = true;
                            break;
                        }
                    }
                }
                if (!matched && has_count && ascii_eq_lit(name, nlen, "count")) {
                    char cbuf[64] = {};
                    const uint32_t clen = format_plain_double(count, cbuf);
                    tb.write(cbuf, clen);
                    matched = true;
                }
                if (!matched) {
                    tb.write(tmpl + i, (end + 1u) - i);
                }
                i = end + 1u;
                continue;
            }
        } else if (c == '}' && i + 1u < tmpl_len && tmpl[i + 1u] == '}') {
            tb.write_char('}');
            i += 2u;
            continue;
        }
        tb.write_char(c);
        ++i;
    }
    return tb.finish();
}

struct CurrencySymbolEntry {
    const char* code;
    const char* symbol;
    uint8_t default_frac;
};

inline constexpr CurrencySymbolEntry kCurrencyTable[] = {
    {"USD", "$",   2u},
    {"EUR", "\xE2\x82\xAC", 2u},
    {"GBP", "\xC2\xA3",     2u},
    {"JPY", "\xC2\xA5",     0u},
    {"CNY", "\xC2\xA5",     2u},
    {"KRW", "\xE2\x82\xA9", 0u},
    {"INR", "\xE2\x82\xB9", 2u},
    {"RUB", "\xE2\x82\xBD", 2u},
    {"TRY", "\xE2\x82\xBA", 2u},
    {"VND", "\xE2\x82\xAB", 0u},
    {"BRL", "R$",  2u},
    {"CAD", "CA$", 2u},
    {"AUD", "A$",  2u},
    {"HKD", "HK$", 2u},
    {"TWD", "NT$", 2u},
    {"CHF", "CHF", 2u}
};

void resolve_currency_info(const char code_in[4], char upper_code[4],
                           const char** out_symbol, uint8_t* out_default_frac) noexcept {
    upper_code[0] = upper_code[1] = upper_code[2] = upper_code[3] = '\0';
    for (uint32_t i = 0u; i < 3u && code_in[i] != '\0'; ++i) {
        if (is_ascii_alpha(code_in[i])) upper_code[i] = ascii_upper(code_in[i]);
    }
    if (upper_code[0] && upper_code[1] && upper_code[2]) {
        for (const auto& e : kCurrencyTable) {
            if (std::memcmp(e.code, upper_code, 3u) == 0) {
                *out_symbol = e.symbol;
                *out_default_frac = e.default_frac;
                return;
            }
        }
        *out_symbol = upper_code;
        *out_default_frac = 2u;
        return;
    }
    *out_symbol = nullptr;
    *out_default_frac = 2u;
}

void resolve_fraction_bounds(const InlayNumberFormatDesc& d, uint8_t currency_default_frac,
                             int* out_min, int* out_max) noexcept {
    int min_f = d.min_fraction;
    int max_f = d.max_fraction;
    if (min_f > 15) min_f = 15;
    if (max_f > 15) max_f = 15;
    if (d.style == INLAY_NUMBER_CURRENCY) {
        if (min_f < 0 && max_f < 0) {
            min_f = int(currency_default_frac);
            max_f = int(currency_default_frac);
        } else if (min_f < 0) {
            min_f = max_f;
        } else if (max_f < 0) {
            max_f = min_f > int(currency_default_frac) ? min_f : int(currency_default_frac);
        }
    } else if (d.style == INLAY_NUMBER_PERCENT) {
        if (min_f < 0 && max_f < 0) {
            min_f = 0;
            max_f = 0;
        } else if (min_f < 0) {
            min_f = 0;
        } else if (max_f < 0) {
            max_f = min_f;
        }
    } else {
        if (min_f < 0 && max_f < 0) {
            min_f = 0;
            max_f = 3;
        } else if (min_f < 0) {
            min_f = 0;
        } else if (max_f < 0) {
            max_f = min_f > 3 ? min_f : 3;
        }
    }
    if (min_f > max_f) min_f = max_f;
    *out_min = min_f;
    *out_max = max_f;
}

#if !defined(__APPLE__)
uint32_t format_canonical_decimal(double v, int min_f, int max_f, char out[384], uint32_t* out_frac) noexcept {
    if (v == 0.0) v = 0.0;
    int n = std::snprintf(out, 384u, "%.*f", max_f, v);
    if (n <= 0) {
        out[0] = '0';
        out[1] = '\0';
        *out_frac = 0u;
        return 1u;
    }
    uint32_t len = static_cast<uint32_t>(n < 383 ? n : 383);
    out[len] = '\0';
    int dot_pos = -1;
    for (uint32_t i = 0u; i < len; ++i) {
        if (out[i] == ',') out[i] = '.';
        if (out[i] == '.') dot_pos = int(i);
    }
    uint32_t actual_frac = 0u;
    if (dot_pos >= 0) {
        actual_frac = len - static_cast<uint32_t>(dot_pos + 1);
        while (actual_frac > static_cast<uint32_t>(min_f) && out[len - 1u] == '0') {
            --len;
            --actual_frac;
        }
        if (actual_frac == 0u && len > 0u && out[len - 1u] == '.') {
            --len;
        }
        out[len] = '\0';
    }
    bool all_zero = true;
    for (uint32_t i = (out[0] == '-' ? 1u : 0u); i < len; ++i) {
        if (out[i] >= '1' && out[i] <= '9') {
            all_zero = false;
            break;
        }
    }
    if (all_zero && out[0] == '-') {
        std::memmove(out, out + 1u, len);
        --len;
    }
    *out_frac = actual_frac;
    return len;
}
#endif

#if defined(_WIN32)

const wchar_t* win_resolve_locale(EtchStr locale, wchar_t buf[64]) noexcept {
    if (!locale.chars || locale.length == 0u) return LOCALE_NAME_USER_DEFAULT;
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return L"en-US";
    for (uint32_t i = 0u; i < nlen; ++i) buf[i] = static_cast<wchar_t>(norm[i]);
    buf[nlen] = L'\0';
    wchar_t probe[16] = {};
    if (GetLocaleInfoEx(buf, LOCALE_SDECIMAL, probe, 16) <= 0) {
        return L"en-US";
    }
    return buf;
}

UINT win_parse_grouping(const wchar_t* s) noexcept {
    if (!s || !s[0] || s[0] == L'0') return 0u;
    UINT result = 0u;
    for (const wchar_t* p = s; *p; ++p) {
        if (*p >= L'1' && *p <= L'9') {
            result = result * 10u + static_cast<UINT>(*p - L'0');
        } else if (*p == L'0') {
            break;
        }
    }
    return result;
}

uint32_t win_wide_to_utf8_buf(const wchar_t* wstr, InlayTextBuf& tb) noexcept {
    if (!wstr || !wstr[0]) return 0u;
    char u8[512] = {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, u8, int(sizeof(u8)), nullptr, nullptr);
    if (n <= 1) return 0u;
    const uint32_t len = static_cast<uint32_t>(n - 1);
    tb.write(u8, len);
    return len;
}

void win_build_medium_date_pattern(const wchar_t* long_pat, wchar_t out[128]) noexcept {
    uint32_t oi = 0u;
    bool in_quote = false;
    uint32_t len = 0u;
    while (long_pat[len] != L'\0') ++len;
    uint32_t i = 0u;
    while (i < len && oi + 1u < 128u) {
        const wchar_t c = long_pat[i];
        if (c == L'\'') {
            in_quote = !in_quote;
            out[oi++] = c;
            ++i;
            continue;
        }
        if (!in_quote && c == L'd') {
            uint32_t run = 0u;
            while (i + run < len && long_pat[i + run] == L'd') ++run;
            if (run >= 3u) {
                i += run;
                while (i < len && (long_pat[i] == L',' || long_pat[i] == L' ' ||
                                   long_pat[i] == L'\x3001' || long_pat[i] == L'\xFF0C')) {
                    ++i;
                }
                continue;
            }
        }
        if (!in_quote && c == L'M') {
            uint32_t run = 0u;
            while (i + run < len && long_pat[i + run] == L'M') ++run;
            if (run == 4u) {
                if (oi + 3u < 128u) {
                    out[oi++] = L'M';
                    out[oi++] = L'M';
                    out[oi++] = L'M';
                }
                i += 4u;
                continue;
            }
        }
        out[oi++] = c;
        ++i;
    }
    while (oi > 0u && (out[oi - 1u] == L' ' || out[oi - 1u] == L',')) --oi;
    out[oi] = L'\0';
}

#elif defined(__APPLE__)

bool cf_is_known_language(const char* norm, uint32_t nlen) noexcept {
    uint32_t lang_len = 0u;
    while (lang_len < nlen && norm[lang_len] != '-') ++lang_len;
    if (lang_len == 0u) return false;
    CFArrayRef codes = CFLocaleCopyISOLanguageCodes();
    if (!codes) return true;
    CFStringRef lang = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(norm),
                                               CFIndex(lang_len), kCFStringEncodingASCII, false);
    bool found = false;
    if (lang) {
        found = CFArrayContainsValue(codes, CFRangeMake(0, CFArrayGetCount(codes)), lang);
        CFRelease(lang);
    }
    CFRelease(codes);
    return found;
}

CFLocaleRef cf_create_locale(EtchStr locale) noexcept {
    if (!locale.chars || locale.length == 0u) return CFLocaleCopyCurrent();
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u || !cf_is_known_language(norm, nlen)) {
        return CFLocaleCreate(kCFAllocatorDefault, CFSTR("en-US"));
    }
    CFStringRef s = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(norm),
                                            CFIndex(nlen), kCFStringEncodingUTF8, false);
    if (!s) return CFLocaleCopyCurrent();
    CFLocaleRef loc = CFLocaleCreate(kCFAllocatorDefault, s);
    CFRelease(s);
    return loc ? loc : CFLocaleCopyCurrent();
}

void cf_write_string(CFStringRef cf_str, InlayTextBuf& tb) noexcept {
    if (!cf_str) return;
    char u8[512] = {};
    if (CFStringGetCString(cf_str, u8, sizeof(u8), kCFStringEncodingUTF8)) {
        tb.write(u8, static_cast<uint32_t>(std::strlen(u8)));
    }
}

#else

void fallback_write_grouped_number(const char* raw, uint32_t raw_len,
                                   const char* dec_sep, const char* grp_sep,
                                   bool use_grouping, InlayTextBuf& tb) noexcept {
    uint32_t start = 0u;
    if (raw_len > 0u && raw[0] == '-') {
        tb.write_char('-');
        start = 1u;
    }
    uint32_t dot = raw_len;
    for (uint32_t i = start; i < raw_len; ++i) {
        if (raw[i] == '.') {
            dot = i;
            break;
        }
    }
    const uint32_t int_digits = dot - start;
    for (uint32_t i = 0u; i < int_digits; ++i) {
        if (use_grouping && i > 0u && ((int_digits - i) % 3u) == 0u) {
            tb.write_lit(grp_sep);
        }
        tb.write_char(raw[start + i]);
    }
    if (dot < raw_len) {
        tb.write_lit(dec_sep);
        tb.write(raw + dot + 1u, raw_len - (dot + 1u));
    }
}

#endif

}

uint32_t inlay_i18n_normalize_locale(EtchStr input, char out[32]) noexcept {
    if (!out) return 0u;
    out[0] = '\0';
    if (!input.chars || input.length == 0u) return 0u;
    uint32_t s = 0u;
    uint32_t e = input.length;
    while (s < e && (input.chars[s] == ' ' || input.chars[s] == '\t')) ++s;
    while (e > s && (input.chars[e - 1u] == ' ' || input.chars[e - 1u] == '\t')) --e;
    if (s >= e || (e - s) >= 32u) return 0u;

    uint32_t oi = 0u;
    uint32_t seg_idx = 0u;
    bool in_extension = false;
    bool in_private_use = false;
    bool dangling_singleton = false;
    uint32_t dangling_pos = 0u;
    uint32_t i = s;
    while (i < e) {
        const uint32_t seg_start = i;
        while (i < e && input.chars[i] != '-' && input.chars[i] != '_') {
            if (!is_ascii_alnum(input.chars[i])) return 0u;
            ++i;
        }
        const uint32_t seg_len = i - seg_start;
        if (seg_len == 0u || seg_len > 8u) return 0u;

        if (seg_idx > 0u && !in_private_use && seg_len == 1u) {
            if (dangling_singleton) oi = dangling_pos;
            dangling_singleton = true;
            dangling_pos = oi;
            in_extension = true;
            if (ascii_lower(input.chars[seg_start]) == 'x') in_private_use = true;
        } else if (seg_idx > 0u) {
            dangling_singleton = false;
        }

        if (seg_idx > 0u) {
            if (oi + 1u >= 32u) return 0u;
            out[oi++] = '-';
        }
        if (oi + seg_len >= 32u) return 0u;

        bool all_alpha = true;
        for (uint32_t k = 0u; k < seg_len; ++k) {
            if (!is_ascii_alpha(input.chars[seg_start + k])) {
                all_alpha = false;
                break;
            }
        }

        if (seg_idx == 0u) {
            if (seg_len == 1u && ascii_lower(input.chars[seg_start]) == 'x') {
                if (i >= e) return 0u;
                out[oi++] = 'x';
                in_extension = true;
                in_private_use = true;
                dangling_singleton = true;
                dangling_pos = 0u;
            } else {
                if (seg_len < 2u || !all_alpha) return 0u;
                for (uint32_t k = 0u; k < seg_len; ++k) out[oi++] = ascii_lower(input.chars[seg_start + k]);
            }
        } else if (in_extension) {
            for (uint32_t k = 0u; k < seg_len; ++k) out[oi++] = ascii_lower(input.chars[seg_start + k]);
        } else if (seg_len == 4u && all_alpha) {
            out[oi++] = ascii_upper(input.chars[seg_start]);
            for (uint32_t k = 1u; k < seg_len; ++k) out[oi++] = ascii_lower(input.chars[seg_start + k]);
        } else if (seg_len == 2u && all_alpha) {
            out[oi++] = ascii_upper(input.chars[seg_start]);
            out[oi++] = ascii_upper(input.chars[seg_start + 1u]);
        } else {
            for (uint32_t k = 0u; k < seg_len; ++k) out[oi++] = ascii_lower(input.chars[seg_start + k]);
        }

        ++seg_idx;
        if (i < e) {
            ++i;
            if (i >= e) return 0u;
        }
    }
    if (dangling_singleton) {
        oi = dangling_pos;
    }
    out[oi] = '\0';
    return oi;
}

uint64_t inlay_i18n_revision(const InlayI18n* i18n) noexcept {
    return i18n ? i18n->revision : 0u;
}

InlayI18n* inlay_i18n_clone(const InlayI18n* src) noexcept {
    InlayI18n* dst = inlay_i18n_create();
    if (!dst || !src) return dst;
    std::memcpy(dst->active_locale, src->active_locale, sizeof(dst->active_locale));
    dst->active_locale_len = src->active_locale_len;
    std::memcpy(dst->fallback_locale, src->fallback_locale, sizeof(dst->fallback_locale));
    dst->fallback_locale_len = src->fallback_locale_len;
    dst->revision = src->revision;
    if (src->locale_count > 0u) {
        if (!inlay_grow_pod(dst->locales, dst->locale_cap, src->locale_count, 4u, kMaxI18nLocales)) {
            inlay_i18n_destroy(dst);
            return nullptr;
        }
        for (uint32_t i = 0u; i < src->locale_count; ++i) {
            const auto& sc = src->locales[i];
            auto& dc = dst->locales[dst->locale_count];
            dc = {};
            std::memcpy(dc.tag, sc.tag, sizeof(dc.tag));
            dc.tag_len = sc.tag_len;
            dc.tag_hash = sc.tag_hash;
            for (uint32_t j = 0u; j < sc.entry_count; ++j) {
                if (!catalog_upsert(dc, sc.entries[j].key, sc.entries[j].key_len,
                                    sc.entries[j].value, sc.entries[j].val_len, true)) {
                    catalog_destroy(dc);
                    inlay_i18n_destroy(dst);
                    return nullptr;
                }
            }
            ++dst->locale_count;
        }
    }
    return dst;
}

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
namespace {

bool ascii_ieq_str(const char* a, size_t a_len, const char* lit) noexcept {
    const size_t n = std::strlen(lit);
    if (a_len != n) return false;
    for (size_t i = 0u; i < n; ++i) {
        if (ascii_lower(a[i]) != ascii_lower(lit[i])) return false;
    }
    return true;
}

bool locale_tag_is_rtl(EtchStr loc) noexcept {
    if (!loc.chars || loc.length < 2u) return false;
    uint32_t lang_len = 0u;
    while (lang_len < loc.length && loc.chars[lang_len] != '-' && loc.chars[lang_len] != '_') ++lang_len;
    static constexpr const char* kRtlLangs[] = {
        "ar", "he", "iw", "fa", "ur", "ps", "sd", "yi", "ug", "dv", "ku"
    };
    for (const char* rl : kRtlLangs) {
        if (ascii_ieq_str(loc.chars, lang_len, rl)) return true;
    }
    return false;
}

}

uint16_t inlay_ui_resolve_font_family(const InlaySurface* s, const char* name, size_t len) noexcept {
    if (!name || len == 0u) return uint16_t(ETCH_INVALID_FONT);
    if (s) {
        const auto* e = inlay_ui_ext(s);
        for (uint32_t i = 0u; i < e->bundle_font_count; ++i) {
            if (ascii_ieq_str(name, len, e->bundle_fonts[i].name)) {
                return e->bundle_fonts[i].font_id;
            }
        }
        for (uint32_t i = 0u; i < e->registered_font_count; ++i) {
            if (ascii_ieq_str(name, len, e->registered_fonts[i].name)) {
                return e->registered_fonts[i].font_id;
            }
        }
    }
    if (ascii_ieq_str(name, len, "sans") || ascii_ieq_str(name, len, "system") || ascii_ieq_str(name, len, "regular")) {
        return uint16_t(ETCH_FONT_SANS);
    }
    if (ascii_ieq_str(name, len, "mono") || ascii_ieq_str(name, len, "monospace")) return uint16_t(ETCH_FONT_MONO);
    if (ascii_ieq_str(name, len, "bold")) return uint16_t(ETCH_FONT_BOLD);
    if (ascii_ieq_str(name, len, "semibold")) return uint16_t(ETCH_FONT_SEMIBOLD);
    if (ascii_ieq_str(name, len, "medium")) return uint16_t(ETCH_FONT_MEDIUM);
    if (ascii_ieq_str(name, len, "italic")) return uint16_t(ETCH_FONT_ITALIC);
    return uint16_t(ETCH_INVALID_FONT);
}

bool inlay_ui_parse_a11y_role(const char* name, size_t len, EtchA11yRole* out) noexcept {
    if (!name || len == 0u || !out) return false;
    struct RoleMap { const char* name; EtchA11yRole role; };
    static constexpr RoleMap kRoles[] = {
        {"none", ETCH_A11Y_NONE}, {"presentation", ETCH_A11Y_NONE},
        {"window", ETCH_A11Y_WINDOW},
        {"group", ETCH_A11Y_GROUP}, {"article", ETCH_A11Y_GROUP}, {"section", ETCH_A11Y_GROUP},
        {"region", ETCH_A11Y_REGION}, {"navigation", ETCH_A11Y_REGION}, {"main", ETCH_A11Y_REGION},
        {"banner", ETCH_A11Y_REGION}, {"contentinfo", ETCH_A11Y_REGION}, {"complementary", ETCH_A11Y_REGION},
        {"search", ETCH_A11Y_REGION}, {"form", ETCH_A11Y_REGION},
        {"toolbar", ETCH_A11Y_TOOLBAR},
        {"menubar", ETCH_A11Y_MENU_BAR},
        {"menu", ETCH_A11Y_MENU},
        {"menuitem", ETCH_A11Y_MENU_ITEM},
        {"tablist", ETCH_A11Y_TAB_LIST},
        {"tab", ETCH_A11Y_TAB},
        {"dialog", ETCH_A11Y_DIALOG}, {"alertdialog", ETCH_A11Y_DIALOG},
        {"scrollarea", ETCH_A11Y_SCROLL_AREA},
        {"list", ETCH_A11Y_LIST},
        {"listitem", ETCH_A11Y_LIST_ITEM},
        {"table", ETCH_A11Y_TABLE}, {"grid", ETCH_A11Y_TABLE},
        {"tree", ETCH_A11Y_TREE},
        {"treeitem", ETCH_A11Y_TREE_ITEM},
        {"text", ETCH_A11Y_STATIC_TEXT}, {"statictext", ETCH_A11Y_STATIC_TEXT},
        {"button", ETCH_A11Y_BUTTON},
        {"checkbox", ETCH_A11Y_CHECKBOX},
        {"radio", ETCH_A11Y_RADIO}, {"radiogroup", ETCH_A11Y_RADIO_GROUP},
        {"switch", ETCH_A11Y_SWITCH},
        {"slider", ETCH_A11Y_SLIDER},
        {"spinbutton", ETCH_A11Y_SPIN_BUTTON},
        {"progressbar", ETCH_A11Y_PROGRESS_BAR},
        {"combobox", ETCH_A11Y_COMBO_BOX},
        {"textbox", ETCH_A11Y_TEXT_INPUT}, {"searchbox", ETCH_A11Y_TEXT_INPUT},
        {"codeeditor", ETCH_A11Y_CODE_EDITOR},
        {"canvas", ETCH_A11Y_CANVAS},
        {"tooltip", ETCH_A11Y_TOOLTIP},
        {"heading", ETCH_A11Y_HEADING},
        {"link", ETCH_A11Y_LINK},
        {"document", ETCH_A11Y_DOCUMENT},
        {"math", ETCH_A11Y_MATH},
        {"figure", ETCH_A11Y_FIGURE}, {"img", ETCH_A11Y_FIGURE}, {"image", ETCH_A11Y_FIGURE},
        {"alert", ETCH_A11Y_ALERT},
        {"grid", ETCH_A11Y_GRID}, {"gridcell", ETCH_A11Y_GRID_CELL},
        {"status", ETCH_A11Y_STATUS}, {"log", ETCH_A11Y_STATUS}
    };
    for (const auto& r : kRoles) {
        if (ascii_ieq_str(name, len, r.name)) {
            *out = r.role;
            return true;
        }
    }
    return false;
}

EtchStr inlay_ui_effective_locale(const InlaySurface* s, char buf[32]) noexcept {
    if (!buf) return EtchStr{};
    buf[0] = '\0';
    if (!s) {
        std::memcpy(buf, "en", 3u);
        return EtchStr{buf, 2u, false};
    }
    const auto* e = inlay_ui_ext(s);
    if (e->staged_locale[0] != '\0') {
        const uint32_t n = static_cast<uint32_t>(std::strlen(e->staged_locale));
        std::memcpy(buf, e->staged_locale, n + 1u);
        return EtchStr{buf, n, false};
    }
    const EtchStr etch_loc = s->etch ? etch_active_locale(s->etch) : EtchStr{};
    if (etch_loc.chars && etch_loc.length > 0u) {
        const uint32_t n = inlay_i18n_normalize_locale(etch_loc, buf);
        if (n > 0u) return EtchStr{buf, n, false};
    }
    if (e->i18n) {
        const EtchStr iloc = inlay_i18n_locale(e->i18n);
        if (iloc.chars && iloc.length > 0u && iloc.length < 32u) {
            std::memcpy(buf, iloc.chars, iloc.length);
            buf[iloc.length] = '\0';
            return EtchStr{buf, iloc.length, false};
        }
    }
    std::memcpy(buf, "en", 3u);
    return EtchStr{buf, 2u, false};
}

CalendarLabels inlay_ui_calendar_labels(const InlaySurface* s, int month) noexcept {
    struct Names {
        const char* language;
        const char* months[12];
        const char* weekdays[7];
        int first;
    };
    static constexpr Names names[] = {
        {"en", {"January","February","March","April","May","June","July","August","September","October","November","December"},
               {"Su","Mo","Tu","We","Th","Fr","Sa"}, 0},
        {"fr", {"janvier","février","mars","avril","mai","juin","juillet","août","septembre","octobre","novembre","décembre"},
               {"di","lu","ma","me","je","ve","sa"}, 1},
        {"de", {"Januar","Februar","März","April","Mai","Juni","Juli","August","September","Oktober","November","Dezember"},
               {"So","Mo","Di","Mi","Do","Fr","Sa"}, 1},
        {"es", {"enero","febrero","marzo","abril","mayo","junio","julio","agosto","septiembre","octubre","noviembre","diciembre"},
               {"do","lu","ma","mi","ju","vi","sá"}, 1},
        {"zh", {"一月","二月","三月","四月","五月","六月","七月","八月","九月","十月","十一月","十二月"},
               {"日","一","二","三","四","五","六"}, 1},
        {"ja", {"1月","2月","3月","4月","5月","6月","7月","8月","9月","10月","11月","12月"},
               {"日","月","火","水","木","金","土"}, 0},
    };
    char tag[32];
    inlay_ui_effective_locale(s, tag);
    const Names* local = names;
    for (const auto& n : names) {
        if (!std::strncmp(tag, n.language, 2) && (tag[2] == '-' || !tag[2])) { local = &n; break; }
    }
    auto translated = [&](const char* key, const char* fallback) {
        const auto* i18n = inlay_ui_ext(s)->i18n;
        if (i18n) {
            if (const auto* entry = resolve_entry_chain(i18n, etch_str_cstr(key), false, 0)) {
                return EtchStr{entry->value, entry->val_len, false};
            }
        }
        return etch_str_cstr(fallback);
    };
    CalendarLabels result{};
    char key[32];
    std::snprintf(key, sizeof(key), "calendar.month.%d", month);
    result.month = translated(key, local->months[month - 1]);
    for (int i = 0; i < 7; ++i) {
        std::snprintf(key, sizeof(key), "calendar.weekday.%d", i);
        result.weekday[i] = translated(key, local->weekdays[i]);
    }
    result.year_first = !std::strcmp(local->language, "zh") || !std::strcmp(local->language, "ja");
    result.first_weekday = local->first;
    const char* region = std::strrchr(tag, '-');
    if (region) {
        if (!std::strcmp(region, "-US") || !std::strcmp(region, "-CA") || !std::strcmp(region, "-JP")) result.first_weekday = 0;
        else if (!std::strcmp(region, "-GB") || !std::strcmp(region, "-AU") || !std::strcmp(region, "-NZ")) result.first_weekday = 1;
    }
    const auto first = translated("calendar.firstDayOfWeek", "");
    if (first.length == 1 && first.chars[0] >= '0' && first.chars[0] <= '6') result.first_weekday = first.chars[0] - '0';
    return result;
}

bool inlay_ui_effective_is_rtl(const InlaySurface* s) noexcept {
    if (!s) return false;
    const auto* e = inlay_ui_ext(s);
    if (e->staged_dir_mode == InlayDirMode::Ltr) return false;
    if (e->staged_dir_mode == InlayDirMode::Rtl) return true;
    if (e->staged_dir_mode == InlayDirMode::Auto) {
        char lbuf[32] = {};
        return locale_tag_is_rtl(inlay_ui_effective_locale(s, lbuf));
    }
    return s->etch && etch_active_layout_direction(s->etch) == ETCH_LAYOUT_RTL;
}

void inlay_ui_sync_surface_i18n_locale(InlaySurface* s) noexcept {
    if (!s) return;
    auto* e = inlay_ui_ext(s);
    if (!e->i18n) return;
    char lbuf[32] = {};
    const EtchStr eff = inlay_ui_effective_locale(s, lbuf);
    if (eff.length > 0u) {
        const EtchStr cur = inlay_i18n_locale(e->i18n);
        if (cur.length != eff.length || std::memcmp(cur.chars, eff.chars, eff.length) != 0) {
            inlay_i18n_set_locale(e->i18n, eff);
        }
    }
}
#endif

void inlay_ui_strings_free(InlayUiStringsStorage& st) noexcept {
    SDL_free(st.buf);
    st = {};
}

void inlay_ui_strings_set(InlayUiStringsStorage& st, const InlayUiStringsDesc* desc) noexcept {
    if (!desc) {
        inlay_ui_strings_free(st);
        return;
    }
    InlayUiStringsDesc d = inlay_ui_strings_desc_default();
    if (!inlay_read_abi_struct(desc, &d)) return;

    const EtchStr fields[InlayUiStrCount] = {
        d.copy,
        d.copied,
        d.select_placeholder,
        d.menu_label,
        d.back_label,
        d.prev_label,
        d.next_label,
        d.field_required,
        d.field_too_short,
        d.field_too_long,
        d.form_validation_failed,
        d.no_results,
        d.search_placeholder,
        d.close_label
    };

    uint32_t total = 0u;
    uint32_t valid_lens[InlayUiStrCount] = {};
    for (uint32_t i = 0u; i < InlayUiStrCount; ++i) {
        if (fields[i].chars && fields[i].length > 0u && fields[i].length <= kMaxUiStringBytes &&
            inlay_is_valid_utf8(fields[i].chars, fields[i].length)) {
            valid_lens[i] = fields[i].length;
            total += fields[i].length + 1u;
        }
    }

    if (total == 0u) {
        inlay_ui_strings_free(st);
        return;
    }

    char* mem = static_cast<char*>(SDL_malloc(total));
    if (!mem) return;
    InlayUiStringsStorage next = {};
    next.buf = mem;
    uint32_t cursor = 0u;
    for (uint32_t i = 0u; i < InlayUiStrCount; ++i) {
        if (valid_lens[i] > 0u) {
            next.offsets[i] = cursor;
            next.lengths[i] = valid_lens[i];
            std::memcpy(mem + cursor, fields[i].chars, valid_lens[i]);
            mem[cursor + valid_lens[i]] = '\0';
            cursor += valid_lens[i] + 1u;
        }
    }
    inlay_ui_strings_free(st);
    st = next;
}

void inlay_ui_strings_copy(InlayUiStringsStorage& dst, const InlayUiStringsStorage& src) noexcept {
    if (!src.buf) {
        inlay_ui_strings_free(dst);
        return;
    }
    uint32_t total = 0u;
    for (uint32_t i = 0u; i < InlayUiStrCount; ++i) {
        if (src.lengths[i] > 0u) total += src.lengths[i] + 1u;
    }
    if (total == 0u) {
        inlay_ui_strings_free(dst);
        return;
    }
    char* mem = static_cast<char*>(SDL_malloc(total));
    if (!mem) return;
    InlayUiStringsStorage next = {};
    next.buf = mem;
    uint32_t cursor = 0u;
    for (uint32_t i = 0u; i < InlayUiStrCount; ++i) {
        if (src.lengths[i] > 0u) {
            next.offsets[i] = cursor;
            next.lengths[i] = src.lengths[i];
            std::memcpy(mem + cursor, src.buf + src.offsets[i], src.lengths[i]);
            mem[cursor + src.lengths[i]] = '\0';
            cursor += src.lengths[i] + 1u;
        }
    }
    inlay_ui_strings_free(dst);
    dst = next;
}

extern "C" {

INLAY_API InlayI18n* inlay_i18n_create(void) {
    auto* i18n = static_cast<InlayI18n*>(SDL_calloc(1u, sizeof(InlayI18n)));
    if (!i18n) return nullptr;
    std::memcpy(i18n->active_locale, "en", 3u);
    i18n->active_locale_len = 2u;
    std::memcpy(i18n->fallback_locale, "en", 3u);
    i18n->fallback_locale_len = 2u;
    i18n->revision = 1u;
    return i18n;
}

INLAY_API void inlay_i18n_destroy(InlayI18n* i18n) {
    if (!i18n) return;
    for (uint32_t i = 0u; i < i18n->locale_count; ++i) {
        catalog_destroy(i18n->locales[i]);
    }
    SDL_free(i18n->locales);
    SDL_free(i18n);
}

INLAY_API bool inlay_i18n_load_json(InlayI18n* i18n, EtchStr locale, EtchStr json_utf8) {
    if (!i18n || !json_utf8.chars || json_utf8.length == 0u) return false;
    if (!inlay_is_valid_utf8(json_utf8.chars, json_utf8.length)) return false;

    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return false;

    InlayJsonScanner sc{json_utf8.chars, json_utf8.length, 0u};
    JsonStage stage;
    const bool parsed = json_flatten_object(sc, stage, nullptr, 0u, 0u);
    if (!parsed) {
        stage.destroy();
        return false;
    }
    sc.skip_ws();
    if (sc.pos != sc.len) {
        stage.destroy();
        return false;
    }

    I18nLocaleCatalog* cat = i18n_find_locale(i18n, norm, nlen);
    const bool is_new = (cat == nullptr);
    if (is_new) {
        if (!inlay_grow_pod(i18n->locales, i18n->locale_cap, i18n->locale_count + 1u, 4u, kMaxI18nLocales)) {
            stage.destroy();
            return false;
        }
        cat = &i18n->locales[i18n->locale_count];
        *cat = {};
        std::memcpy(cat->tag, norm, nlen + 1u);
        cat->tag_len = nlen;
        cat->tag_hash = inlay_fnv1a_64(norm, nlen);
        cat->arena = stage.arena;
        stage.arena.head = nullptr;
        for (uint32_t i = 0u; i < stage.count; ++i) {
            if (!catalog_upsert(*cat, stage.entries[i].key, stage.entries[i].key_len,
                                stage.entries[i].value, stage.entries[i].val_len, false)) {
                catalog_destroy(*cat);
                stage.destroy();
                return false;
            }
        }
        ++i18n->locale_count;
    } else {
        I18nLocaleCatalog merged = {};
        std::memcpy(merged.tag, cat->tag, sizeof(merged.tag));
        merged.tag_len = cat->tag_len;
        merged.tag_hash = cat->tag_hash;
        bool merge_ok = true;
        for (uint32_t i = 0u; merge_ok && i < cat->entry_count; ++i) {
            merge_ok = catalog_upsert(merged, cat->entries[i].key, cat->entries[i].key_len,
                                      cat->entries[i].value, cat->entries[i].val_len, true);
        }
        for (uint32_t i = 0u; merge_ok && i < stage.count; ++i) {
            merge_ok = catalog_upsert(merged, stage.entries[i].key, stage.entries[i].key_len,
                                      stage.entries[i].value, stage.entries[i].val_len, true);
        }
        if (!merge_ok) {
            catalog_destroy(merged);
            stage.destroy();
            return false;
        }
        catalog_destroy(*cat);
        *cat = merged;
    }

    stage.destroy();
    ++i18n->revision;
    return true;
}

INLAY_API void inlay_i18n_clear_locale(InlayI18n* i18n, EtchStr locale) {
    if (!i18n) return;
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return;
    const uint64_t h = inlay_fnv1a_64(norm, nlen);
    for (uint32_t i = 0u; i < i18n->locale_count; ++i) {
        if (i18n->locales[i].tag_hash == h && i18n->locales[i].tag_len == nlen &&
            std::memcmp(i18n->locales[i].tag, norm, nlen) == 0) {
            catalog_destroy(i18n->locales[i]);
            if (i + 1u < i18n->locale_count) {
                i18n->locales[i] = i18n->locales[i18n->locale_count - 1u];
            }
            --i18n->locale_count;
            ++i18n->revision;
            return;
        }
    }
}

INLAY_API bool inlay_i18n_set_locale(InlayI18n* i18n, EtchStr locale) {
    if (!i18n) return false;
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return false;
    if (nlen == i18n->active_locale_len && std::memcmp(norm, i18n->active_locale, nlen) == 0) {
        return true;
    }
    std::memcpy(i18n->active_locale, norm, nlen + 1u);
    i18n->active_locale_len = nlen;
    ++i18n->revision;
    return true;
}

INLAY_API EtchStr inlay_i18n_locale(const InlayI18n* i18n) {
    if (!i18n || i18n->active_locale_len == 0u) return EtchStr{};
    return EtchStr{i18n->active_locale, i18n->active_locale_len, false};
}

INLAY_API bool inlay_i18n_set_fallback_locale(InlayI18n* i18n, EtchStr locale) {
    if (!i18n) return false;
    if (!locale.chars || locale.length == 0u) {
        if (i18n->fallback_locale_len != 0u) {
            i18n->fallback_locale[0] = '\0';
            i18n->fallback_locale_len = 0u;
            ++i18n->revision;
        }
        return true;
    }
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return false;
    if (nlen == i18n->fallback_locale_len && std::memcmp(norm, i18n->fallback_locale, nlen) == 0) {
        return true;
    }
    std::memcpy(i18n->fallback_locale, norm, nlen + 1u);
    i18n->fallback_locale_len = nlen;
    ++i18n->revision;
    return true;
}

INLAY_API EtchStr inlay_i18n_fallback_locale(const InlayI18n* i18n) {
    if (!i18n || i18n->fallback_locale_len == 0u) return EtchStr{};
    return EtchStr{i18n->fallback_locale, i18n->fallback_locale_len, false};
}

INLAY_API InlayPluralCategory inlay_i18n_plural_category(EtchStr locale, double count) {
    if (!std::isfinite(count)) return INLAY_PLURAL_OTHER;
    const PluralRuleKind rule = find_plural_rule(locale);
    if (rule == PluralRuleKind::None) return INLAY_PLURAL_OTHER;

    const double n = std::fabs(count);
    const double fl = std::floor(n);
    const bool is_int = (fl == n);
    const uint64_t mod100 = (is_int && n < 1.0e15)
        ? (static_cast<uint64_t>(n) % 100ull)
        : static_cast<uint64_t>(std::fmod(fl, 100.0));
    const uint64_t mod10 = mod100 % 10ull;

    const bool is_million = is_int && n >= 1000000.0 && std::fmod(n, 1000000.0) == 0.0;

    switch (rule) {
        case PluralRuleKind::OneI1:
            return (is_int && n == 1.0) ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;

        case PluralRuleKind::One01:
            return (fl == 0.0 || n == 1.0) ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;

        case PluralRuleKind::RomanceOneI1:
            if (is_int && n == 1.0) return INLAY_PLURAL_ONE;
            if (is_million) return INLAY_PLURAL_MANY;
            return INLAY_PLURAL_OTHER;

        case PluralRuleKind::RomanceOne01:
            if (fl == 0.0 || fl == 1.0) return INLAY_PLURAL_ONE;
            if (is_million) return INLAY_PLURAL_MANY;
            return INLAY_PLURAL_OTHER;

        case PluralRuleKind::EastSlavic:
            if (!is_int) return INLAY_PLURAL_OTHER;
            if (mod10 == 1ull && mod100 != 11ull) return INLAY_PLURAL_ONE;
            if (mod10 >= 2ull && mod10 <= 4ull && (mod100 < 12ull || mod100 > 14ull)) return INLAY_PLURAL_FEW;
            return INLAY_PLURAL_MANY;

        case PluralRuleKind::OneWhole01:
            return fl <= 1 ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;

        case PluralRuleKind::ZeroOrOne:
            return is_int && n <= 1 ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;

        case PluralRuleKind::Danish:
            return n == 1 || (!is_int && fl <= 1) ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;

        case PluralRuleKind::Hebrew:
            if (n == 1 || (!is_int && fl == 0)) return INLAY_PLURAL_ONE;
            return n == 2 ? INLAY_PLURAL_TWO : INLAY_PLURAL_OTHER;

        case PluralRuleKind::Filipino: {
            const auto last = is_int ? mod10 : fraction_suffix(n).last_two % 10u;
            return last == 4 || last == 6 || last == 9 ? INLAY_PLURAL_OTHER : INLAY_PLURAL_ONE;
        }

        case PluralRuleKind::Welsh:
            if (n == 0) return INLAY_PLURAL_ZERO;
            if (n == 1) return INLAY_PLURAL_ONE;
            if (n == 2) return INLAY_PLURAL_TWO;
            if (n == 3) return INLAY_PLURAL_FEW;
            return n == 6 ? INLAY_PLURAL_MANY : INLAY_PLURAL_OTHER;

        case PluralRuleKind::Irish:
            if (!is_int || n == 0 || n > 10) return INLAY_PLURAL_OTHER;
            if (n == 1) return INLAY_PLURAL_ONE;
            if (n == 2) return INLAY_PLURAL_TWO;
            return n <= 6 ? INLAY_PLURAL_FEW : INLAY_PLURAL_MANY;

        case PluralRuleKind::Slovenian:
            if (!is_int || mod100 == 3 || mod100 == 4) return INLAY_PLURAL_FEW;
            if (mod100 == 1) return INLAY_PLURAL_ONE;
            return mod100 == 2 ? INLAY_PLURAL_TWO : INLAY_PLURAL_OTHER;

        case PluralRuleKind::Romanian:
            if (n == 1) return INLAY_PLURAL_ONE;
            return !is_int || n == 0 || (mod100 >= 1 && mod100 <= 19) ? INLAY_PLURAL_FEW : INLAY_PLURAL_OTHER;

        case PluralRuleKind::Latvian: {
            if (is_int) {
                if (mod10 == 0 || (mod100 >= 11 && mod100 <= 19)) return INLAY_PLURAL_ZERO;
                return mod10 == 1 ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;
            }
            const auto f = fraction_suffix(n);
            if (f.two_places && f.last_two >= 11 && f.last_two <= 19) return INLAY_PLURAL_ZERO;
            return f.last_two % 10 == 1 ? INLAY_PLURAL_ONE : INLAY_PLURAL_OTHER;
        }

        case PluralRuleKind::Lithuanian:
            if (!is_int) return INLAY_PLURAL_MANY;
            if (mod10 == 0 || (mod100 >= 11 && mod100 <= 19)) return INLAY_PLURAL_OTHER;
            return mod10 == 1 ? INLAY_PLURAL_ONE : INLAY_PLURAL_FEW;

        case PluralRuleKind::Maltese:
            if (!is_int) return INLAY_PLURAL_OTHER;
            if (n == 1) return INLAY_PLURAL_ONE;
            if (n == 2) return INLAY_PLURAL_TWO;
            if (n == 0 || (mod100 >= 3 && mod100 <= 10)) return INLAY_PLURAL_FEW;
            return mod100 >= 11 && mod100 <= 19 ? INLAY_PLURAL_MANY : INLAY_PLURAL_OTHER;

        case PluralRuleKind::LastOne:
        case PluralRuleKind::SouthSlavic: {
            const auto suffix = is_int ? mod100 : fraction_suffix(n).last_two;
            const auto last = suffix % 10;
            if (last == 1 && suffix != 11) return INLAY_PLURAL_ONE;
            if (rule == PluralRuleKind::SouthSlavic && last >= 2 && last <= 4 && (suffix < 12 || suffix > 14))
                return INLAY_PLURAL_FEW;
            return INLAY_PLURAL_OTHER;
        }

        case PluralRuleKind::Polish:
            if (!is_int) return INLAY_PLURAL_OTHER;
            if (n == 1.0) return INLAY_PLURAL_ONE;
            if (mod10 >= 2ull && mod10 <= 4ull && (mod100 < 12ull || mod100 > 14ull)) return INLAY_PLURAL_FEW;
            return INLAY_PLURAL_MANY;

        case PluralRuleKind::WestSlavic:
            if (!is_int) return INLAY_PLURAL_MANY;
            if (n == 1.0) return INLAY_PLURAL_ONE;
            if (n >= 2.0 && n <= 4.0) return INLAY_PLURAL_FEW;
            return INLAY_PLURAL_OTHER;

        case PluralRuleKind::Arabic:
            if (!is_int) return INLAY_PLURAL_OTHER;
            if (n == 0.0) return INLAY_PLURAL_ZERO;
            if (n == 1.0) return INLAY_PLURAL_ONE;
            if (n == 2.0) return INLAY_PLURAL_TWO;
            if (mod100 >= 3ull && mod100 <= 10ull) return INLAY_PLURAL_FEW;
            if (mod100 >= 11ull && mod100 <= 99ull) return INLAY_PLURAL_MANY;
            return INLAY_PLURAL_OTHER;

        case PluralRuleKind::None:
        default:
            return INLAY_PLURAL_OTHER;
    }
}

INLAY_API uint32_t inlay_i18n_translate(const InlayI18n* i18n, EtchStr key,
                                        const InlayI18nVar* vars, uint32_t var_count,
                                        bool has_count, double count,
                                        char* out_buf, uint32_t cap) {
    if (!key.chars || key.length == 0u) {
        if (out_buf && cap > 0u) out_buf[0] = '\0';
        return 0u;
    }
    if (!i18n) {
        InlayTextBuf tb{out_buf, cap, 0u};
        tb.write(key.chars, key.length);
        return tb.finish();
    }
    const I18nEntry* entry = resolve_entry_chain(i18n, key, has_count, count);
    if (!entry) {
        InlayTextBuf tb{out_buf, cap, 0u};
        tb.write(key.chars, key.length);
        return tb.finish();
    }
    return interpolate_template(entry->value, entry->val_len, vars, var_count,
                                has_count, count, out_buf, cap);
}

INLAY_API InlayNumberFormatDesc inlay_number_format_desc_default(void) {
    InlayNumberFormatDesc d = {};
    d.struct_size = uint32_t(sizeof(InlayNumberFormatDesc));
    d.style = INLAY_NUMBER_DECIMAL;
    d.min_fraction = -1;
    d.max_fraction = -1;
    d.use_grouping = true;
    return d;
}

INLAY_API uint32_t inlay_format_number(EtchStr locale, double value,
                                       const InlayNumberFormatDesc* desc,
                                       char* out_buf, uint32_t cap) {
    InlayNumberFormatDesc d = inlay_number_format_desc_default();
    if (desc && !inlay_read_abi_struct(desc, &d)) {
        if (out_buf && cap > 0u) out_buf[0] = '\0';
        return 0u;
    }
    InlayTextBuf tb{out_buf, cap, 0u};
    if (!std::isfinite(value)) {
        char sp[64] = {};
        const uint32_t n = format_plain_double(value, sp);
        tb.write(sp, n);
        return tb.finish();
    }

    char upper_cur[4] = {};
    const char* cur_sym = nullptr;
    uint8_t cur_def_frac = 2u;
    resolve_currency_info(d.currency, upper_cur, &cur_sym, &cur_def_frac);

    int min_f = 0;
    int max_f = 0;
    resolve_fraction_bounds(d, cur_def_frac, &min_f, &max_f);

#if defined(_WIN32)
    const double scaled = (d.style == INLAY_NUMBER_PERCENT) ? (value * 100.0) : value;
    char raw[384] = {};
    uint32_t actual_frac = 0u;
    const uint32_t raw_len = format_canonical_decimal(scaled, min_f, max_f, raw, &actual_frac);
    wchar_t wraw[384] = {};
    for (uint32_t i = 0u; i < raw_len; ++i) wraw[i] = static_cast<wchar_t>(raw[i]);
    wraw[raw_len] = L'\0';

    wchar_t wloc_buf[64] = {};
    const wchar_t* wloc = win_resolve_locale(locale, wloc_buf);

    wchar_t wdec[16] = L".";
    wchar_t wthou[16] = L",";
    wchar_t wgrp[16] = L"3;0";
    DWORD lzero = 1u;
    DWORD neg_ord = 1u;
    GetLocaleInfoEx(wloc, LOCALE_SDECIMAL, wdec, 16);
    GetLocaleInfoEx(wloc, LOCALE_STHOUSAND, wthou, 16);
    GetLocaleInfoEx(wloc, LOCALE_SGROUPING, wgrp, 16);
    GetLocaleInfoEx(wloc, LOCALE_ILZERO | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&lzero), sizeof(lzero) / sizeof(wchar_t));
    GetLocaleInfoEx(wloc, LOCALE_INEGNUMBER | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&neg_ord), sizeof(neg_ord) / sizeof(wchar_t));

    wchar_t wout[512] = {};
    if (d.style == INLAY_NUMBER_CURRENCY) {
        wchar_t wcdec[16] = {};
        wchar_t wcthou[16] = {};
        wchar_t wcgrp[16] = {};
        wchar_t wcsym[32] = L"$";
        DWORD pos_curr = 0u;
        DWORD neg_curr = 1u;
        if (GetLocaleInfoEx(wloc, LOCALE_SMONDECIMALSEP, wcdec, 16) <= 0) std::memcpy(wcdec, wdec, sizeof(wcdec));
        if (GetLocaleInfoEx(wloc, LOCALE_SMONTHOUSANDSEP, wcthou, 16) <= 0) std::memcpy(wcthou, wthou, sizeof(wcthou));
        if (GetLocaleInfoEx(wloc, LOCALE_SMONGROUPING, wcgrp, 16) <= 0) std::memcpy(wcgrp, wgrp, sizeof(wcgrp));
        GetLocaleInfoEx(wloc, LOCALE_ICURRENCY | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&pos_curr), sizeof(pos_curr) / sizeof(wchar_t));
        GetLocaleInfoEx(wloc, LOCALE_INEGCURR | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&neg_curr), sizeof(neg_curr) / sizeof(wchar_t));
        if (cur_sym) {
            MultiByteToWideChar(CP_UTF8, 0, cur_sym, -1, wcsym, 32);
        } else {
            GetLocaleInfoEx(wloc, LOCALE_SCURRENCY, wcsym, 32);
        }
        CURRENCYFMTW cfmt = {};
        cfmt.NumDigits = actual_frac;
        cfmt.LeadingZero = lzero;
        cfmt.Grouping = d.use_grouping ? win_parse_grouping(wcgrp) : 0u;
        cfmt.lpDecimalSep = wcdec;
        cfmt.lpThousandSep = wcthou;
        cfmt.NegativeOrder = neg_curr;
        cfmt.PositiveOrder = pos_curr;
        cfmt.lpCurrencySymbol = wcsym;
        if (GetCurrencyFormatEx(wloc, 0u, wraw, &cfmt, wout, 512) > 0) {
            win_wide_to_utf8_buf(wout, tb);
            return tb.finish();
        }
    } else {
        NUMBERFMTW nfmt = {};
        nfmt.NumDigits = actual_frac;
        nfmt.LeadingZero = lzero;
        nfmt.Grouping = d.use_grouping ? win_parse_grouping(wgrp) : 0u;
        nfmt.lpDecimalSep = wdec;
        nfmt.lpThousandSep = wthou;
        nfmt.NegativeOrder = neg_ord;
        if (GetNumberFormatEx(wloc, 0u, wraw, &nfmt, wout, 512) > 0) {
            win_wide_to_utf8_buf(wout, tb);
            if (d.style == INLAY_NUMBER_PERCENT) tb.write_char('%');
            return tb.finish();
        }
    }
    tb.write(raw, raw_len);
    if (d.style == INLAY_NUMBER_PERCENT) tb.write_char('%');
    return tb.finish();

#elif defined(__APPLE__)
    CFLocaleRef cf_loc = cf_create_locale(locale);
    CFNumberFormatterStyle cf_style = kCFNumberFormatterDecimalStyle;
    if (d.style == INLAY_NUMBER_CURRENCY) cf_style = kCFNumberFormatterCurrencyStyle;
    else if (d.style == INLAY_NUMBER_PERCENT) cf_style = kCFNumberFormatterPercentStyle;

    CFNumberFormatterRef fmt = CFNumberFormatterCreate(kCFAllocatorDefault, cf_loc, cf_style);
    if (fmt) {
        CFNumberFormatterSetProperty(fmt, kCFNumberFormatterUseGroupingSeparator,
                                     d.use_grouping ? kCFBooleanTrue : kCFBooleanFalse);
        CFNumberRef cf_min = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &min_f);
        CFNumberRef cf_max = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &max_f);
        if (cf_min) { CFNumberFormatterSetProperty(fmt, kCFNumberFormatterMinFractionDigits, cf_min); CFRelease(cf_min); }
        if (cf_max) { CFNumberFormatterSetProperty(fmt, kCFNumberFormatterMaxFractionDigits, cf_max); CFRelease(cf_max); }
        if (d.style == INLAY_NUMBER_CURRENCY && upper_cur[0]) {
            CFStringRef cf_cur = CFStringCreateWithCString(kCFAllocatorDefault, upper_cur, kCFStringEncodingASCII);
            if (cf_cur) { CFNumberFormatterSetProperty(fmt, kCFNumberFormatterCurrencyCode, cf_cur); CFRelease(cf_cur); }
        }
        double v_clean = (value == 0.0) ? 0.0 : value;
        CFStringRef res = CFNumberFormatterCreateStringWithValue(kCFAllocatorDefault, fmt, kCFNumberDoubleType, &v_clean);
        if (res) {
            cf_write_string(res, tb);
            CFRelease(res);
        }
        CFRelease(fmt);
    }
    if (cf_loc) CFRelease(cf_loc);
    return tb.finish();

#else
    const double scaled = (d.style == INLAY_NUMBER_PERCENT) ? (value * 100.0) : value;
    char raw[384] = {};
    uint32_t actual_frac = 0u;
    const uint32_t raw_len = format_canonical_decimal(scaled, min_f, max_f, raw, &actual_frac);
    (void)actual_frac;

    char norm[32] = {};
    inlay_i18n_normalize_locale(locale, norm);
    const bool comma_dec = (norm[0] == 'd' && norm[1] == 'e') || (norm[0] == 'f' && norm[1] == 'r') ||
                           (norm[0] == 'e' && norm[1] == 's') || (norm[0] == 'i' && norm[1] == 't') ||
                           (norm[0] == 'p' && norm[1] == 't') || (norm[0] == 'n' && norm[1] == 'l') ||
                           (norm[0] == 'p' && norm[1] == 'l') || (norm[0] == 'r' && norm[1] == 'u') ||
                           (norm[0] == 's' && norm[1] == 'v') || (norm[0] == 't' && norm[1] == 'r');
    const bool space_grp = (norm[0] == 'f' && norm[1] == 'r') || (norm[0] == 'r' && norm[1] == 'u') ||
                           (norm[0] == 'p' && norm[1] == 'l') || (norm[0] == 's' && norm[1] == 'v');
    const char* dec_sep = comma_dec ? "," : ".";
    const char* grp_sep = space_grp ? " " : (comma_dec ? "." : ",");

    if (d.style == INLAY_NUMBER_CURRENCY) {
        const char* sym = cur_sym ? cur_sym : "$";
        const bool suffix_sym = comma_dec;
        const bool neg = (raw[0] == '-');
        if (neg) tb.write_char('-');
        if (!suffix_sym) tb.write_lit(sym);
        fallback_write_grouped_number(neg ? raw + 1u : raw, neg ? raw_len - 1u : raw_len,
                                      dec_sep, grp_sep, d.use_grouping, tb);
        if (suffix_sym) {
            tb.write_char(' ');
            tb.write_lit(sym);
        }
        return tb.finish();
    }
    fallback_write_grouped_number(raw, raw_len, dec_sep, grp_sep, d.use_grouping, tb);
    if (d.style == INLAY_NUMBER_PERCENT) tb.write_char('%');
    return tb.finish();
#endif
}

INLAY_API InlayDateFormatDesc inlay_date_format_desc_default(void) {
    InlayDateFormatDesc d = {};
    d.struct_size = uint32_t(sizeof(InlayDateFormatDesc));
    d.date_style = INLAY_DATE_MEDIUM;
    d.time_style = INLAY_DATE_NONE;
    d.utc = false;
    return d;
}

INLAY_API uint32_t inlay_format_date(EtchStr locale, int64_t unix_ms,
                                     const InlayDateFormatDesc* desc,
                                     char* out_buf, uint32_t cap) {
    InlayDateFormatDesc d = inlay_date_format_desc_default();
    if (desc && !inlay_read_abi_struct(desc, &d)) {
        if (out_buf && cap > 0u) out_buf[0] = '\0';
        return 0u;
    }
    InlayTextBuf tb{out_buf, cap, 0u};
    if (d.date_style == INLAY_DATE_NONE && d.time_style == INLAY_DATE_NONE) {
        return tb.finish();
    }

#if defined(_WIN32)
    static constexpr int64_t kWinEpochOffsetMs = 11644473600000LL;
    static constexpr int64_t kWinMaxUnixMs = 253402300799999LL;
    int64_t clamped_ms = unix_ms;
    if (clamped_ms < -kWinEpochOffsetMs) clamped_ms = -kWinEpochOffsetMs;
    if (clamped_ms > kWinMaxUnixMs) clamped_ms = kWinMaxUnixMs;

    const uint64_t ft100ns = static_cast<uint64_t>(clamped_ms + kWinEpochOffsetMs) * 10000ull;
    FILETIME ft_utc = {};
    ft_utc.dwLowDateTime = static_cast<DWORD>(ft100ns & 0xFFFFFFFFull);
    ft_utc.dwHighDateTime = static_cast<DWORD>(ft100ns >> 32);

    SYSTEMTIME st_utc = {};
    if (!FileTimeToSystemTime(&ft_utc, &st_utc)) {
        return tb.finish();
    }
    SYSTEMTIME st_use = st_utc;
    if (!d.utc) {
        SYSTEMTIME st_local = {};
        if (SystemTimeToTzSpecificLocalTime(nullptr, &st_utc, &st_local)) {
            st_use = st_local;
        }
    }

    wchar_t wloc_buf[64] = {};
    const wchar_t* wloc = win_resolve_locale(locale, wloc_buf);

    bool wrote_date = false;
    if (d.date_style != INLAY_DATE_NONE) {
        wchar_t wdate[128] = {};
        int r = 0;
        if (d.date_style == INLAY_DATE_SHORT) {
            r = GetDateFormatEx(wloc, DATE_SHORTDATE, &st_use, nullptr, wdate, 128, nullptr);
        } else if (d.date_style == INLAY_DATE_LONG) {
            r = GetDateFormatEx(wloc, DATE_LONGDATE, &st_use, nullptr, wdate, 128, nullptr);
        } else {
            wchar_t long_pat[128] = {};
            wchar_t med_pat[128] = {};
            if (GetLocaleInfoEx(wloc, LOCALE_SLONGDATE, long_pat, 128) > 0) {
                win_build_medium_date_pattern(long_pat, med_pat);
                if (med_pat[0]) {
                    r = GetDateFormatEx(wloc, 0u, &st_use, med_pat, wdate, 128, nullptr);
                }
            }
            if (r <= 0) {
                r = GetDateFormatEx(wloc, DATE_LONGDATE, &st_use, nullptr, wdate, 128, nullptr);
            }
        }
        if (r > 0) {
            win_wide_to_utf8_buf(wdate, tb);
            wrote_date = true;
        }
    }

    if (d.time_style != INLAY_DATE_NONE) {
        wchar_t wtime[128] = {};
        const DWORD tflags = (d.time_style == INLAY_DATE_SHORT) ? TIME_NOSECONDS : 0u;
        if (GetTimeFormatEx(wloc, tflags, &st_use, nullptr, wtime, 128) > 0) {
            if (wrote_date) tb.write_char(' ');
            win_wide_to_utf8_buf(wtime, tb);
            if (d.time_style == INLAY_DATE_LONG && d.utc) {
                tb.write_lit(" UTC");
            }
        }
    }
    return tb.finish();

#elif defined(__APPLE__)
    auto map_style = [](InlayDateStyle st) noexcept -> CFDateFormatterStyle {
        switch (st) {
            case INLAY_DATE_SHORT:  return kCFDateFormatterShortStyle;
            case INLAY_DATE_MEDIUM: return kCFDateFormatterMediumStyle;
            case INLAY_DATE_LONG:   return kCFDateFormatterLongStyle;
            case INLAY_DATE_NONE:
            default:                return kCFDateFormatterNoStyle;
        }
    };
    CFLocaleRef cf_loc = cf_create_locale(locale);
    CFDateFormatterRef fmt = CFDateFormatterCreate(kCFAllocatorDefault, cf_loc,
                                                   map_style(d.date_style), map_style(d.time_style));
    if (fmt) {
        if (d.utc) {
            CFTimeZoneRef tz = CFTimeZoneCreateWithTimeIntervalFromGMT(kCFAllocatorDefault, 0.0);
            if (tz) {
                CFDateFormatterSetProperty(fmt, kCFDateFormatterTimeZone, tz);
                CFRelease(tz);
            }
        }
        const CFAbsoluteTime at = (double(unix_ms) / 1000.0) - kCFAbsoluteTimeIntervalSince1970;
        CFStringRef res = CFDateFormatterCreateStringWithAbsoluteTime(kCFAllocatorDefault, fmt, at);
        if (res) {
            cf_write_string(res, tb);
            CFRelease(res);
        }
        CFRelease(fmt);
    }
    if (cf_loc) CFRelease(cf_loc);
    return tb.finish();

#else
    int64_t secs64 = unix_ms / 1000LL;
    if (unix_ms < 0LL && (unix_ms % 1000LL) != 0LL) --secs64;
    const time_t t = static_cast<time_t>(secs64);
    struct tm tm_val = {};
    if (d.utc) {
        if (!gmtime_r(&t, &tm_val)) return tb.finish();
    } else {
        if (!localtime_r(&t, &tm_val)) return tb.finish();
    }
    static constexpr const char* kShortMonths[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    static constexpr const char* kLongMonths[12] = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"
    };
    const int yr = tm_val.tm_year + 1900;
    const int mo = (tm_val.tm_mon >= 0 && tm_val.tm_mon < 12) ? tm_val.tm_mon : 0;
    const int md = tm_val.tm_mday;
    char norm[32] = {};
    inlay_i18n_normalize_locale(locale, norm);
    const bool ymd_cjk = (norm[0] == 'z' && norm[1] == 'h') || (norm[0] == 'j' && norm[1] == 'a') ||
                         (norm[0] == 'k' && norm[1] == 'o');
    const bool dmy_eu = (norm[0] == 'd' && norm[1] == 'e') || (norm[0] == 'f' && norm[1] == 'r') ||
                        (norm[0] == 'e' && norm[1] == 's') || (norm[0] == 'i' && norm[1] == 't');

    char tmp[128] = {};
    bool wrote_date = false;
    if (d.date_style != INLAY_DATE_NONE) {
        int n = 0;
        if (d.date_style == INLAY_DATE_SHORT) {
            if (ymd_cjk) n = std::snprintf(tmp, sizeof(tmp), "%04d/%d/%d", yr, mo + 1, md);
            else if (dmy_eu) n = std::snprintf(tmp, sizeof(tmp), "%02d.%02d.%04d", md, mo + 1, yr);
            else n = std::snprintf(tmp, sizeof(tmp), "%d/%d/%04d", mo + 1, md, yr);
        } else if (d.date_style == INLAY_DATE_LONG) {
            if (ymd_cjk) n = std::snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", yr, mo + 1, md);
            else if (dmy_eu) n = std::snprintf(tmp, sizeof(tmp), "%d %s %04d", md, kLongMonths[mo], yr);
            else n = std::snprintf(tmp, sizeof(tmp), "%s %d, %04d", kLongMonths[mo], md, yr);
        } else {
            if (ymd_cjk) n = std::snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", yr, mo + 1, md);
            else if (dmy_eu) n = std::snprintf(tmp, sizeof(tmp), "%d %s %04d", md, kShortMonths[mo], yr);
            else n = std::snprintf(tmp, sizeof(tmp), "%s %d, %04d", kShortMonths[mo], md, yr);
        }
        if (n > 0) {
            tb.write(tmp, static_cast<uint32_t>(n));
            wrote_date = true;
        }
    }
    if (d.time_style != INLAY_DATE_NONE) {
        int n = 0;
        if (d.time_style == INLAY_DATE_SHORT) {
            n = std::snprintf(tmp, sizeof(tmp), "%02d:%02d", tm_val.tm_hour, tm_val.tm_min);
        } else {
            n = std::snprintf(tmp, sizeof(tmp), "%02d:%02d:%02d%s",
                              tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec,
                              (d.time_style == INLAY_DATE_LONG && d.utc) ? " UTC" : "");
        }
        if (n > 0) {
            if (wrote_date) tb.write_char(' ');
            tb.write(tmp, static_cast<uint32_t>(n));
        }
    }
    return tb.finish();
#endif
}

INLAY_API InlayUiStringsDesc inlay_ui_strings_desc_default(void) {
    InlayUiStringsDesc d = {};
    d.struct_size = uint32_t(sizeof(InlayUiStringsDesc));
    return d;
}

INLAY_API void inlay_doc_set_ui_strings(InlayDoc* doc, const InlayUiStringsDesc* desc) {
    if (!doc) return;
    inlay_ui_strings_set(doc->ui_strings, desc);
    if (doc->context) etch_request_redraw(doc->context);
}

INLAY_API void inlay_surface_set_ui_strings(InlaySurface* surface, const InlayUiStringsDesc* desc) {
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    if (!surface) return;
    auto* e = inlay_ui_ext(surface);
    inlay_ui_strings_set(e->ui_strings, desc);
    for (uint32_t i = 0u; i < surface->doc_cache_count; ++i) {
        if (surface->doc_cache[i].doc) {
            inlay_ui_strings_copy(surface->doc_cache[i].doc->ui_strings, e->ui_strings);
        }
    }
    if (surface->etch) etch_request_redraw(surface->etch);
#else
    (void)surface;
    (void)desc;
#endif
}

INLAY_API bool inlay_surface_load_locale_json(InlaySurface* surface, EtchStr locale, EtchStr json_utf8) {
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    if (!surface || surface->running || surface->drawing) return false;
    auto* e = inlay_ui_ext(surface);
    if (!e->i18n) {
        e->i18n = inlay_i18n_create();
        if (!e->i18n) return false;
        inlay_ui_sync_surface_i18n_locale(surface);
    }
    if (!e->host_i18n) {
        e->host_i18n = inlay_i18n_create();
        if (!e->host_i18n) return false;
    }
    if (!json_utf8.chars || json_utf8.length == 0u || !inlay_is_valid_utf8(json_utf8.chars, json_utf8.length)) {
        return false;
    }
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return false;
    InlayJsonScanner sc{json_utf8.chars, json_utf8.length, 0u};
    JsonStage stage;
    if (!json_flatten_object(sc, stage, nullptr, 0u, 0u)) {
        stage.destroy();
        return false;
    }
    sc.skip_ws();
    if (sc.pos != sc.len) {
        stage.destroy();
        return false;
    }

    auto prepare_merge = [&](InlayI18n* target, I18nLocaleCatalog& out_cat, I18nLocaleCatalog*& out_slot) -> bool {
        out_cat = {};
        out_slot = i18n_find_locale(target, norm, nlen);
        if (!out_slot && !inlay_grow_pod(target->locales, target->locale_cap, target->locale_count + 1u, 4u, kMaxI18nLocales)) {
            return false;
        }
        std::memcpy(out_cat.tag, norm, nlen + 1u);
        out_cat.tag_len = nlen;
        out_cat.tag_hash = inlay_fnv1a_64(norm, nlen);
        if (out_slot) {
            for (uint32_t i = 0u; i < out_slot->entry_count; ++i) {
                if (!catalog_upsert(out_cat, out_slot->entries[i].key, out_slot->entries[i].key_len,
                                    out_slot->entries[i].value, out_slot->entries[i].val_len, true)) {
                    catalog_destroy(out_cat);
                    return false;
                }
            }
        }
        for (uint32_t i = 0u; i < stage.count; ++i) {
            if (!catalog_upsert(out_cat, stage.entries[i].key, stage.entries[i].key_len,
                                stage.entries[i].value, stage.entries[i].val_len, true)) {
                catalog_destroy(out_cat);
                return false;
            }
        }
        return true;
    };

    I18nLocaleCatalog host_merged = {};
    I18nLocaleCatalog live_merged = {};
    I18nLocaleCatalog* host_slot = nullptr;
    I18nLocaleCatalog* live_slot = nullptr;
    if (!prepare_merge(e->host_i18n, host_merged, host_slot) ||
        !prepare_merge(e->i18n, live_merged, live_slot)) {
        catalog_destroy(host_merged);
        catalog_destroy(live_merged);
        stage.destroy();
        return false;
    }
    stage.destroy();
    auto commit_merge = [](InlayI18n* target, I18nLocaleCatalog& merged, I18nLocaleCatalog* slot) {
        if (slot) {
            catalog_destroy(*slot);
            *slot = merged;
        } else {
            target->locales[target->locale_count++] = merged;
        }
        ++target->revision;
    };
    commit_merge(e->host_i18n, host_merged, host_slot);
    commit_merge(e->i18n, live_merged, live_slot);
    e->i18n_dirty = true;
    if (surface->etch) etch_request_redraw(surface->etch);
    return true;
#else
    (void)surface;
    (void)locale;
    (void)json_utf8;
    return false;
#endif
}

INLAY_API bool inlay_surface_set_locale(InlaySurface* surface, EtchStr locale) {
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    if (!surface || surface->running || surface->drawing) return false;
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(locale, norm);
    if (nlen == 0u) return false;
    char cur_buf[32] = {};
    const EtchStr cur_eff = inlay_ui_effective_locale(surface, cur_buf);
    const bool already_same = (cur_eff.length == nlen && std::memcmp(cur_eff.chars, norm, nlen) == 0);
    auto* e = inlay_ui_ext(surface);
    if (!e->i18n) {
        e->i18n = inlay_i18n_create();
        if (!e->i18n) return false;
    }
    const EtchStr norm_str{norm, nlen, false};
    if (!inlay_i18n_set_locale(e->i18n, norm_str)) return false;
    if (already_same) return true;
    if (surface->etch) {
        etch_set_locale(surface->etch, norm_str);
        etch_request_redraw(surface->etch);
    }
    e->i18n_dirty = true;
    return true;
#else
    (void)surface;
    (void)locale;
    return false;
#endif
}

INLAY_API EtchStr inlay_surface_locale(const InlaySurface* surface) {
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    if (!surface) return EtchStr{};
    auto* e = inlay_ui_ext(const_cast<InlaySurface*>(surface));
    if (e->i18n) {
        inlay_ui_sync_surface_i18n_locale(const_cast<InlaySurface*>(surface));
        return inlay_i18n_locale(e->i18n);
    }
    return surface->etch ? etch_active_locale(surface->etch) : EtchStr{};
#else
    (void)surface;
    return EtchStr{};
#endif
}

INLAY_API bool inlay_surface_register_font(InlaySurface* surface, EtchStr family, uint16_t etch_font_id) {
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    if (!surface || surface->running || surface->drawing || !family.chars || family.length == 0u ||
        family.length >= sizeof(RegisteredFontFamily::name) ||
        std::memchr(family.chars, 0, family.length) ||
        etch_font_id == uint16_t(ETCH_INVALID_FONT) || etch_font_id >= uint16_t(ETCH_MAX_FONT_SLOTS)) {
        return false;
    }
    auto* e = inlay_ui_ext(surface);
    for (uint32_t i = 0u; i < e->registered_font_count; ++i) {
        if (ascii_ieq_str(family.chars, family.length, e->registered_fonts[i].name)) {
            if (e->registered_fonts[i].font_id == etch_font_id) return true;
            e->registered_fonts[i].font_id = etch_font_id;
            inlay_ui_clear_memo_cache(surface);
            if (surface->loaded) e->i18n_dirty = true;
            if (surface->etch) etch_request_redraw(surface->etch);
            return true;
        }
    }
    if (!inlay_grow_pod(e->registered_fonts, e->registered_font_cap, e->registered_font_count + 1u,
                        8u, uint32_t(ETCH_MAX_FONT_SLOTS))) {
        return false;
    }
    auto& dst = e->registered_fonts[e->registered_font_count++];
    dst = {};
    std::memcpy(dst.name, family.chars, family.length);
    dst.name[family.length] = '\0';
    dst.font_id = etch_font_id;
    inlay_ui_clear_memo_cache(surface);
    if (surface->loaded) e->i18n_dirty = true;
    if (surface->etch) etch_request_redraw(surface->etch);
    return true;
#else
    (void)surface;
    (void)family;
    (void)etch_font_id;
    return false;
#endif
}

INLAY_API uint16_t inlay_surface_load_font_file(InlaySurface* surface, EtchStr family, const char* path) {
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    if (!surface || surface->running || surface->drawing || !surface->etch ||
        !family.chars || family.length == 0u || family.length >= sizeof(RegisteredFontFamily::name) ||
        !path || !path[0]) {
        return uint16_t(ETCH_INVALID_FONT);
    }
    const uint16_t fid = etch_load_font_file(surface->etch, path, uint16_t(ETCH_INVALID_FONT), 0);
    if (fid == uint16_t(ETCH_INVALID_FONT)) return uint16_t(ETCH_INVALID_FONT);
    if (!inlay_surface_register_font(surface, family, fid)) return uint16_t(ETCH_INVALID_FONT);
    return fid;
#else
    (void)surface;
    (void)family;
    (void)path;
    return uint16_t(ETCH_INVALID_FONT);
#endif
}

}
