#include "inlay_ui_widgets_internal.h"
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <cfloat>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

// The holder owns its borrowed Etch frame until the next request; never share
// a mutable frame between two independently paused instances of the same src.

namespace {
void release_slot(InlayMediaSlot &m) noexcept {
    if (m.movie)
        etch_destroy_video_surface(m.movie);
    if (m.animation)
        etch_destroy_animated_image(m.animation);
    if (m.snapshot) {
        SDL_RemovePath(m.snapshot);
        SDL_free(m.snapshot);
    }
    SDL_free(m.key);
    m = {};
}

bool animated_suffix(EtchStr src) noexcept {
    return (src.length >= 4u && !SDL_strncasecmp(src.chars + src.length - 4u, ".gif", 4u)) ||
           (src.length >= 5u && !SDL_strncasecmp(src.chars + src.length - 5u, ".webp", 5u));
}

// The native video API takes a filename; feed it only a new private snapshot
// of the exact bytes authorized by the host, never a re-opened project path.
char *snapshot_mp4(const void *bytes, size_t size) noexcept {
    const auto *b = static_cast<const uint8_t *>(bytes);
    if (size < 12u || std::memcmp(b + 4, "ftyp", 4u))
        return nullptr;
#if defined(_WIN32)
    wchar_t tmp[MAX_PATH + 1]{}, path[MAX_PATH + 1]{}, tag[40]{};
    const DWORD n = GetTempPathW(MAX_PATH, tmp);
    GUID guid{};
    if (!n || n >= MAX_PATH || FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, tag, 40) ||
        swprintf_s(path, MAX_PATH, L"%lsinlay-media-%ls.mp4", tmp, tag) < 0)
        return nullptr;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return nullptr;
    size_t off = 0;
    while (off < size) {
        const DWORD chunk = DWORD(SDL_min(size - off, size_t(1048576)));
        DWORD done = 0;
        if (!WriteFile(h, b + off, chunk, &done, nullptr) || !done)
            break;
        off += done;
    }
    const BOOL closed = CloseHandle(h);
    char utf8[MAX_PATH * 4]{};
    char *result = off == size && closed &&
                           WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), nullptr, nullptr)
                       ? SDL_strdup(utf8)
                       : nullptr;
    if (!result)
        DeleteFileW(path);
    return result;
#else
    char path[] = "/tmp/inlay-media-XXXXXX.mp4";
    const int fd = mkstemps(path, 4);
    if (fd < 0)
        return nullptr;
    size_t off = 0;
    while (off < size) {
        const ssize_t written = write(fd, b + off, size - off);
        if (written <= 0)
            break;
        off += static_cast<size_t>(written);
    }
    const int closed = close(fd);
    char *result = (off == size && closed == 0) ? SDL_strdup(path) : nullptr;
    if (!result)
        unlink(path);
    return result;
#endif
}

InlayMediaSlot *mount(InlaySurface *s, uint32_t id, EtchStr src, bool video, double now) {
    if (!video && (!s->media_policy.read || !src.length)) return nullptr;
    if (!src.length) src = ETCH_STR_LIT("");
    InlayMediaSlot *slot = nullptr;
    for (uint32_t i = 0; i < s->media_count; ++i)
        if (s->media_slots[i].id == id) {
            slot = s->media_slots + i;
            break;
        }
    if (slot && slot->video == video && SDL_strlen(slot->key) == src.length &&
        !std::memcmp(slot->key, src.chars, src.length) &&
        (!slot->budget_retry || slot->blocked_epoch == s->media_budget_epoch)) {
        slot->seen = s->frame_counter;
        return slot;
    }
    char *key = static_cast<char *>(SDL_malloc(size_t(src.length) + 1u));
    if (!key)
        return nullptr;
    std::memcpy(key, src.chars, src.length);
    key[src.length] = 0;
    if (slot) {
        if (slot->animation)
            ++s->media_budget_epoch;
        release_slot(*slot);
    } else {
        if (!inlay_grow_pod(s->media_slots, s->media_capacity, s->media_count + 1u, 4u, s->desc.max_nodes)) {
            SDL_free(key);
            return nullptr;
        }
        slot = s->media_slots + s->media_count++;
    }
    *slot = {};
    slot->id = id;
    slot->video = video;
    slot->key = key;
    slot->seen = s->frame_counter;
    slot->anchor = now;
    slot->rate = 1.f;
    slot->duration = UINT64_MAX;
    const void *bytes = nullptr;
    size_t size = 0;
    if (!src.length || !s->media_policy.read ||
        !s->media_policy.read(src, s->media_policy.asset_root, &bytes, &size, s->media_policy.user))
        return slot;
    if (bytes && size && size <= 268435456u) {
        if (video) {
            if (etch_native_video_available())
                slot->snapshot = snapshot_mp4(bytes, size);
            if (slot->snapshot) {
                auto desc = etch_native_video_desc_default();
                desc.source = slot->snapshot;
                desc.transfer = s->media_policy.transfer;
                slot->movie = etch_open_native_video(s->etch, &desc);
                if (!slot->movie) {
                    SDL_RemovePath(slot->snapshot);
                    SDL_free(slot->snapshot);
                    slot->snapshot = nullptr;
                }
            }
        } else
            slot->animation = inlay_load_animation_asset(s, slot, bytes, size);
    }
    s->media_policy.release(bytes, s->media_policy.user);
    return slot;
}

void advance(InlayMediaSlot &m, double now, bool desired, float rate) noexcept {
    if (m.playing && !m.audio_buffering)
        m.position += SDL_max(0., now - m.anchor) * double(m.rate);
    m.anchor = now;
    m.rate = rate;
    if (m.desired != desired) {
        m.playing = desired;
        if (desired && m.ended) {
            m.position = 0.0;
            m.ended = false;
        }
        m.desired = desired;
    }
}

uint64_t position_ms(double v) noexcept { return static_cast<uint64_t>(SDL_clamp(v, 0., 9.0e15)); }
void frame_wake(InlaySurface *s, const InlayMediaSlot &m, EtchMediaFrame f, double now) noexcept {
    if (m.playing && f.next_ms != UINT64_MAX)
        inlay_ui_wake_at(s, now + SDL_max(1., (double(f.next_ms) - m.position) / double(m.rate)));
}

void video_controls(InlaySurface* s, const NodeStyle& style, uint32_t id, InlayMediaSlot& m,
                    const EtchTheme& theme, double now) {
    const auto metrics = inlay_ui_control_metrics(s, style);
    const bool disabled = (style.flags & NfDisabled) != 0u;
    auto bar = etch_box_desc_default();
    bar.width = etch_sizing_grow(0.f, 0.f);
    bar.height = etch_sizing_fixed(metrics.height + metrics.gap);
    bar.align_y = ETCH_ALIGN_Y_CENTER;
    bar.background = theme.bg_surface;
    bar.padding = etch_padding_xy(metrics.gap * .5f, 0.f);
    bar.gap = metrics.gap;
    etch_begin_box(&bar);

    auto button = etch_button_desc_default();
    button.id = etch_id_index(id, 0x20u);
    button.variant = ETCH_BUTTON_GHOST;
    button.width = button.height = etch_sizing_fixed(metrics.height);
    button.padding = etch_padding_all(0.f);
    button.disabled = disabled;
    button.font_size_px = metrics.indicator;
    button.icon_id = etch_builtin_icon(s->etch, m.playing ? ETCH_STR_LIT("pause") : ETCH_STR_LIT("play"));
    const auto play_label = m.playing ? ETCH_STR_LIT("Pause") : ETCH_STR_LIT("Play");
    if (etch_button(&button)) {
        if (m.ended) {
            m.position = 0.;
            m.audio_seek = true;
            m.ended = false;
        }
        m.playing = !m.playing;
        m.anchor = now;
        inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
        etch_request_redraw(s->etch);
    }
    EtchA11yOverrideDesc name{};
    name.has_label = true;
    name.element_id = button.id;
    name.label = play_label;
    etch_set_a11y_override(&name);
    etch_set_tooltip_text(button.id, play_label);

    if (m.duration != UINT64_MAX && m.duration) {
        float value = float(m.position / 1000.);
        auto slider = etch_slider_desc_default();
        slider.id = etch_id_index(id, 0x21u);
        slider.value = &value;
        slider.max_value = float(double(m.duration) / 1000.);
        slider.height_px = metrics.height;
        slider.track_color = theme.border_control;
        slider.show_value = false;
        slider.disabled = disabled;
        if (etch_slider(&slider)) {
            m.position = double(value) * 1000.;
            m.audio_seek = true;
            m.ended = false;
            m.anchor = now;
            inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
            etch_request_redraw(s->etch);
        }
        name.element_id = slider.id;
        name.label = ETCH_STR_LIT("Seek");
        etch_set_a11y_override(&name);
    }
    const uint64_t seconds = position_ms(m.position) / 1000u;
    char clock[32];
    std::snprintf(clock, sizeof(clock), "%02llu:%02u", static_cast<unsigned long long>(seconds / 60u),
                  static_cast<unsigned>(seconds % 60u));
    auto time = etch_text_desc_default();
    time.font_id = ETCH_FONT_MONO;
    time.font_size_px = metrics.font;
    time.color = theme.text_secondary;
    time.wrap = false;
    etch_text(inlay_ui_frame_text(s, etch_str_cstr(clock)), &time);
    etch_end_box();
}
} // namespace

bool inlay_ui_parse_video(InlaySurface *s, JSValueConst props, NodeStyle &style) {
    bool muted = false;
    float volume = 1.f;
    const auto mute_prop = JS_GetPropertyStr(s->js, props, "muted");
    if (JS_IsException(mute_prop))
        return false;
    bool valid = JS_IsUndefined(mute_prop) || JS_IsBool(mute_prop);
    if (valid && !JS_IsUndefined(mute_prop))
        muted = JS_ToBool(s->js, mute_prop) > 0;
    JS_FreeValue(s->js, mute_prop);
    if (!valid) {
        JS_ThrowTypeError(s->js, "Video.muted must be boolean");
        return false;
    }
    const auto volume_prop = JS_GetPropertyStr(s->js, props, "volume");
    if (JS_IsException(volume_prop))
        return false;
    if (!JS_IsUndefined(volume_prop)) {
        double number = 0.;
        valid = JS_IsNumber(volume_prop) && JS_ToFloat64(s->js, &number, volume_prop) == 0 && number >= 0. &&
                number <= 1.;
        if (valid)
            volume = float(number);
    }
    JS_FreeValue(s->js, volume_prop);
    if (!valid) {
        JS_ThrowTypeError(s->js, "Video.volume must be a finite number between 0 and 1");
        return false;
    }
    const uint32_t at = inlay_ui_alloc_pool(s, s->tree.video_specs, s->tree.video_spec_count,
                                            s->tree.video_spec_cap, 1u, s->desc.max_nodes);
    if (at == INLAY_UI_NONE)
        return false;
    style.ext_idx = at;
    InlayVideoSpec parsed = {};
    auto *c = &parsed;
    c->src = inlay_ui_string_slice_prop(s, props, "src");
    c->media_play = inlay_ui_bool_prop(s, props, "playing");
    c->media_loop = inlay_ui_bool_prop(s, props, "loop");
    c->media_controls = inlay_ui_bool_prop(s, props, "controls");
    c->media_rate = 1.f;
    c->media_volume = volume;
    c->media_muted = muted;
    (void)inlay_ui_opt_number_prop(s, props, "playbackRate", &c->media_rate, false, 0.0625, 16.);
    c->media_has_seek = inlay_ui_opt_number_prop(s, props, "currentTime", &c->media_seek, false, 0., 864000.);
    c->media_time_handler = INLAY_UI_NONE;
    c->media_end_handler = INLAY_UI_NONE;
    c->media_error_handler = INLAY_UI_NONE;
    inlay_ui_parse_event_prop(s, props, "onTimeUpdate", &c->media_time_action, &c->media_time_handler);
    inlay_ui_parse_event_prop(s, props, "onEnded", &c->media_end_action, &c->media_end_handler);
    inlay_ui_parse_event_prop(s, props, "onError", &c->media_error_action, &c->media_error_handler);
    s->tree.video_specs[at] = parsed;
    return true;
}

void inlay_ui_sweep_media(InlaySurface *s, bool all) noexcept {
    bool freed = false;
    for (uint32_t i = 0; i < s->media_count;) {
        if (!all && s->media_slots[i].seen == s->frame_counter) {
            ++i;
            continue;
        }
        if (s->media_slots[i].animation) {
            ++s->media_budget_epoch;
            freed = true;
        }
        release_slot(s->media_slots[i]);
        --s->media_count;
        if (i != s->media_count)
            s->media_slots[i] = s->media_slots[s->media_count];
    }
    if (freed && !all)
        for (uint32_t i = 0; i < s->media_count; ++i)
            if (s->media_slots[i].budget_retry) {
                etch_request_redraw(s->etch);
                break;
            }
    if (all) {
        SDL_free(s->media_slots);
        s->media_slots = nullptr;
        s->media_capacity = 0u;
        s->native_wake_ms = 0.;
    }
}

InlayAnimationResult inlay_ui_resolve_animated(InlaySurface *s, uint32_t id, const ColdVisualStyle &cold,
                                               InlayImageResult *out) {
    const EtchStr src = inlay_ui_slice(s, cold.src);
    if (!animated_suffix(src))
        return InlayAnimationResult::NotAnimation;
    const double now = inlay_ui_now_ms(s);
    auto *m = mount(s, id, src, false, now);
    if (!m || !m->recognized_animation)
        return InlayAnimationResult::NotAnimation;
    if (!m->animation)
        return InlayAnimationResult::Unavailable;
    advance(*m, now, !cold.media_paused, 1.f);
    const auto f = etch_animated_image_frame(m->animation, position_ms(m->position), true);
    frame_wake(s, *m, f, now);
    if (!f.texture)
        return InlayAnimationResult::Unavailable;
    *out = {f.texture, float(f.width), float(f.height), 0.f};
    return InlayAnimationResult::Frame;
}

void inlay_ui_draw_video(InlaySurface *s, uint32_t index, uint32_t id, const EtchTheme &theme,
                         WidgetEvents *events) {
    const auto &style = s->tree.styles[index];
    const auto *cold = inlay_ui_get_cold(s, style);
    const auto *c = &s->tree.video_specs[style.ext_idx];
    const auto now = inlay_ui_now_ms(s);
    auto *m = mount(s, id, inlay_ui_slice(s, c->src), true, now);
    auto box = etch_box_desc_default();
    box.id = id;
    box.axis = ETCH_AXIS_COL;
    box.width = inlay_ui_resolve_sizing(s, style, cold, false, etch_sizing_fixed(320.f));
    box.height = inlay_ui_resolve_sizing(s, style, cold, true, etch_sizing_fit(0.f, 0.f));
    etch_begin_box(&box);
    etch_emit_a11y_node(id, ETCH_A11Y_GROUP, ETCH_STR_LIT("Video"), {}, 0u, 0u, 0.f, etch_element_bounds(id));
    EtchStr error{};
    if (m && m->movie) {
        const bool was_playing = m->playing;
        advance(*m, now, c->media_play, c->media_rate);
        if (c->media_has_seek && (!m->had_seek || m->last_seek != c->media_seek)) {
            m->position = double(c->media_seek) * 1000.;
            m->last_seek = c->media_seek;
            m->audio_seek = true;
            m->ended = false;
        }
        m->had_seek = c->media_has_seek;
        if (m->duration != UINT64_MAX && m->duration && m->position >= double(m->duration) && c->media_loop) {
            m->position = std::fmod(m->position, double(m->duration));
            m->audio_seek = true;
        }
        const auto f = etch_video_surface_frame(m->movie, position_ms(m->position), true);
        const auto status = etch_video_surface_status(m->movie);
        m->duration = status.duration_ms;
        if (status.state == ETCH_VIDEO_FRAME_ENDED && !m->ended) {
            if (c->media_loop) {
                m->position = 0.;
                m->audio_seek = true;
                inlay_ui_wake_at(s, now + 1.);
            } else {
                m->ended = true;
                m->playing = false;
                if (m->duration != UINT64_MAX)
                    m->position = double(m->duration);
                queue_slice_event(s, events, c->media_end_action, c->media_end_handler, ETCH_STR_LIT("null"));
            }
        }
        EtchVideoAudioControl sound{sizeof(EtchVideoAudioControl),
                                    position_ms(m->position),
                                    m->rate,
                                    c->media_volume,
                                    m->playing,
                                    c->media_muted,
                                    m->audio_seek,
                                    s->media_policy.audio_device};
        const bool starting = m->playing && (!was_playing || m->audio_seek || !m->clock_primed);
        m->audio_seek = false;
        const auto audio = etch_video_surface_audio(m->movie, &sound);
        // Expensive decoder/device initialization and discontinuity seeks precede presentation.
        // Anchor after the first presentable frame, not before opening the file/driver.
        if (starting || m->audio_buffering) {
            m->anchor = inlay_ui_now_ms(s);
            m->clock_primed = f.texture != nullptr;
        }
        m->audio_buffering = audio == ETCH_VIDEO_AUDIO_BUFFERING;
        if (audio == ETCH_VIDEO_AUDIO_ACTIVE || m->audio_buffering)
            inlay_ui_wake_at(s, now + 20.);
        if (audio == ETCH_VIDEO_AUDIO_ERROR || audio == ETCH_VIDEO_AUDIO_UNSUPPORTED) {
            auto label = etch_text_desc_default();
            etch_text(ETCH_STR_LIT("Audio unavailable"), &label);
            error = ETCH_STR_LIT("\"audio-unavailable\"");
        }
        if (f.texture) {
            auto image = etch_image_desc_default();
            image.id = etch_id_index(id, 0x19u);
            image.texture = f.texture;
            image.width = etch_sizing_percent(1.f);
            if (box.height.kind == ETCH_SIZING_FIT) {
                image.height = etch_sizing_fit(0.f, 0.f);
                image.aspect_ratio = float(f.width) / float(f.height);
            } else {
                image.height = etch_sizing_grow(0.f, 0.f);
            }
            if (style.flags & NfRadiusSet)
                image.radius = inlay_ui_resolve_corners(style, cold, theme, 0.f);
            image.fit = ETCH_IMAGE_FIT_CONTAIN;
            etch_image(&image);
        }
        if (m->playing && now - m->last_event >= 250. && has_event(c->media_time_action, c->media_time_handler)) {
            m->last_event = now;
            char payload[64];
            const int n = std::snprintf(payload, sizeof(payload), "%.3f", m->position / 1000.);
            if (n > 0 && size_t(n) < sizeof(payload)) {
                const auto slice = inlay_ui_frame_text(s, {payload, uint32_t(n), false});
                queue_slice_event(s, events, c->media_time_action, c->media_time_handler, slice);
            }
        }
        frame_wake(s, *m, f, now);
        if (c->media_controls) video_controls(s, style, id, *m, theme, now);
    } else {
        auto label = etch_text_desc_default();
        etch_text(ETCH_STR_LIT("Video unavailable"), &label);
        error = ETCH_STR_LIT("\"video-unavailable\"");
    }
    if (m) {
        if (error.length && !m->error_reported)
            queue_slice_event(s, events, c->media_error_action, c->media_error_handler, error);
        m->error_reported = error.length != 0;
    }
    etch_end_box();
}
#endif
