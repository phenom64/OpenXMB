/* This file is a part of the OpenXMB desktop experience project.
 * Copyright (C) 2025-2026 Syndromatic Ltd. All rights reserved
 * Designed by Kavish Krishnakumar in Manchester.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

module;

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <string_view>

export module openxmb.app:dialog_chrome;

import auroreengine;
import glm;
import openxmb.config;
import :xmb_presentation;

// Shared message-screen chrome: dividers, push buttons, text fields and focus
// frames. Geometry and translucency come from 1920x1080 RPCS3 captures of the
// playlist name message, the user information screen and the icon chooser.
// They are single-trial visual estimates, not calibrated firmware constants.
export namespace app::dialog_chrome {

inline constexpr float divider_top_y = 199.0F;
inline constexpr float divider_bottom_y = 879.0F;
inline constexpr float prompt_baseline_y = 324.0F;
inline constexpr float prompt_size = 26.0F;
inline constexpr float field_x = 556.0F;
inline constexpr float field_y = 480.0F;
inline constexpr float field_width = 808.0F;
inline constexpr float field_height = 40.0F;
inline constexpr float field_text_size = 24.0F;
inline constexpr float button_height = 44.0F;
inline constexpr float button_text_size = 24.0F;
inline constexpr float button_min_width = 60.0F;
inline constexpr float button_padding = 15.0F;
inline constexpr float button_gap = 34.0F;
inline constexpr float field_to_button_gap = 34.0F;

// Message cross-fade observed at roughly a quarter second (one partly
// dropped-frame trial); kept as one tunable constant.
inline constexpr auto message_fade = std::chrono::milliseconds(250);
// Activation feedback: the focused field lost its highlight for a few frames
// before the keyboard appeared (single observation).
inline constexpr auto press_feedback = std::chrono::milliseconds(140);

struct widget_state {
    float focus = 0.0F;   // 0 = idle, 1 = focused
    float pressed = 0.0F; // 0..1 activation feedback
    float alpha = 1.0F;
};

[[nodiscard]] inline float seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
}

[[nodiscard]] inline float smooth01(float value) {
    value = std::clamp(value, 0.0F, 1.0F);
    return value * value * (3.0F - 2.0F * value);
}

// Every focused message widget breathes on one linear triangle wave: the
// avatar frame, name field and value box all peaked every ~1.167 s (70
// frames at 60 fps) across five cycles of the RPCS3 captures.
inline constexpr float focus_breath_period = 7.0F / 6.0F;

[[nodiscard]] inline float focus_breath() {
    const float t = static_cast<float>(xmb_canvas::animation_seconds());
    const float phase = std::fmod(t, focus_breath_period) / focus_breath_period;
    return 1.0F - std::abs(2.0F * phase - 1.0F);
}

[[nodiscard]] inline float press_amount(std::chrono::steady_clock::time_point pressed_at) {
    if(pressed_at.time_since_epoch().count() == 0) {
        return 0.0F;
    }
    const float t = seconds_since(pressed_at) /
        std::chrono::duration<float>(press_feedback).count();
    return t >= 1.0F ? 0.0F : 1.0F - smooth01(t);
}

// The captures are gamma-encoded (sRGB) and the PS3 blends in that space,
// while this renderer blends in linear light on an sRGB target. Measured
// colours and alphas are written as sRGB values and converted here so the
// composited result matches the capture.
[[nodiscard]] inline float linear(float srgb) {
    return std::pow(std::clamp(srgb, 0.0F, 1.0F), 2.2F);
}

[[nodiscard]] inline glm::vec4 linear(glm::vec4 srgb) {
    return {linear(srgb.r), linear(srgb.g), linear(srgb.b), srgb.a};
}

// Black overlay: an sRGB darkening factor is independent of the background.
[[nodiscard]] inline float shade_alpha(float srgb_alpha) {
    return 1.0F - std::pow(1.0F - std::clamp(srgb_alpha, 0.0F, 1.0F), 2.2F);
}

// White overlay: the equivalent depends on the background, so it is matched
// at the dark theme backgrounds the captures were measured on (~23% grey).
[[nodiscard]] inline float light_alpha(float srgb_alpha) {
    constexpr float background = 0.227F;
    const float base = linear(background);
    const float target = linear(background + std::clamp(srgb_alpha, 0.0F, 1.0F) * (1.0F - background));
    return (target - base) / (1.0F - base);
}

[[nodiscard]] inline glm::vec4 light(float srgb_alpha, float alpha = 1.0F) {
    return {1, 1, 1, light_alpha(srgb_alpha) * alpha};
}

// The PS3 message dialog (RenderDoc capture, 1920x1080) darkens the blurred
// frame to 0.545 of its level and draws one-pixel, full-width dividers at
// sRGB white 0.745 (190 over black, 193 over the red theme).
inline constexpr float message_shade = 0.455F;
inline constexpr float divider_level = 0.745F;

inline void divider_frame(const xmb_canvas& c, float alpha) {
    const float hairline=std::max(1.0F,1.0F/c.scale);
    c.rect(0, divider_top_y, 1920, hairline, light(divider_level, alpha));
    c.rect(0, divider_bottom_y, 1920, hairline, light(divider_level, alpha));
}

// Rim with an inner glow: sRGB white alpha `rim` along the edge, decaying
// exponentially (falloff in px) to `fill` inside, scaled by level. Every
// captured message widget rounds its corners by ~3 px.
inline void edge_glow(const xmb_canvas& c, float x, float y, float w, float h, float rim, float fill,
                      float falloff, float level, float alpha, float radius = 3.0F) {
    if(level <= 0.0F || alpha <= 0.0F) return;
    const float edge = light_alpha(rim * level);
    c.shape(x, y, w, h, {1, 1, 1, edge * alpha}, radius, falloff, light_alpha(fill * level) / std::max(edge, 0.0001F));
}

// Focused avatar frame. At the breath peak the rim reads 0.73 and the glow
// falls to a 0.15 wash about nine pixels in; it breathes all the way out to
// nothing and is not drawn at all while something else has focus.
inline void avatar_frame(const xmb_canvas& c, float x, float y, float size, float level, float alpha) {
    edge_glow(c, x, y, size, size, 0.73F, 0.15F, 2.6F, level, alpha, 3.5F);
}

// Text field: the same structure, shallower (rim 0.50 to a 0.13 interior).
// Focused, it breathed between ~20% and 100% of this; the unfocused field was
// not captured and is assumed to rest at the trough.
inline void text_box(const xmb_canvas& c, float x, float y, float w, float h, widget_state s) {
    const float focus = std::clamp(s.focus, 0.0F, 1.0F);
    const float level = (0.2F + 0.8F * focus * focus_breath()) * (1.0F - 0.75F * s.pressed);
    edge_glow(c, x, y, w, h, 0.50F, 0.13F, 2.1F, level, s.alpha);
}

inline void text_field(const xmb_canvas& c, auroreengine::gui_renderer& r, float x, float y, float w, float h,
                       std::string_view value, widget_state s) {
    text_box(c, x, y, w, h, s);
    const float pixels = field_text_size * c.scale * config::CONFIG.textScale;
    const float inset = 7.0F;
    const auto metrics = r.text_line_metrics_pixels(pixels) / c.scale;
    const float baseline = y + h * 0.5F + (metrics.x - metrics.y) * 0.5F;
    r.set_clip((c.ox + (x + 2) * c.scale) / r.frame_size.width, (c.oy + y * c.scale) / r.frame_size.height,
               (w - 4) * c.scale / r.frame_size.width, h * c.scale / r.frame_size.height);
    c.text(value, x + inset, baseline, field_text_size, {1, 1, 1, s.alpha});
    r.reset_clip();
}

[[nodiscard]] inline float push_button_width(auroreengine::gui_renderer& r, const xmb_canvas& c, std::string_view label) {
    const float pixels = button_text_size * c.scale * config::CONFIG.textScale;
    return std::max(button_min_width, r.text_width_pixels(label, pixels) / c.scale + 2.0F * button_padding);
}

// Glossy push-button body, after the vertical sRGB alpha profile of the
// playlist OK button (44 px tall; other heights scale it): bright top edge,
// a glossy band easing into a flat middle, a brightening lower part and a
// bright bottom edge. The sides brighten ~0.15 over their first few pixels,
// a faint dark line rims the outside, and the corners round by ~3 px.
inline void button_body(const xmb_canvas& c, float x, float y, float w, float h,
                        float level, float lift, float alpha) {
    const auto body = [&](float v) { return light((v + lift) * level, alpha); };
    const float k = 1.0F / h;
    c.shape(x - 1, y - 1, w + 2, h + 2, {0, 0, 0, shade_alpha(0.06F) * alpha}, 4.0F, 0.6F, 0.0F);
    const std::array<std::pair<float, glm::vec4>, 8> stops{{
        {0.0F, body(0.62F)}, {k, body(0.50F)}, {8.0F / 44.0F, body(0.50F)}, {13.0F / 44.0F, body(0.33F)},
        {31.0F / 44.0F, body(0.37F)}, {39.0F / 44.0F, body(0.44F)}, {1.0F - k, body(0.62F)}, {1.0F, body(0.66F)}}};
    c.gradient_shape(x, y, w, h, stops, 3.0F);
    const glm::vec4 clear{1, 1, 1, 0};
    const auto side = light(0.16F * level, alpha);
    c.hgradient(x + 1, y + 3, 5, h - 6, side, clear);
    c.hgradient(x + w - 6, y + 3, 5, h - 6, clear, side);
}

// Value box (the user name under the avatar). Unfocused: a faint 2 px rim
// over a slightly darkened interior with a darker line just inside the rim.
// Focused: the push-button gloss, breathing between ~50% and 100% of it.
inline void value_box(const xmb_canvas& c, float x, float y, float w, float h, widget_state s) {
    const float focus = std::clamp(s.focus, 0.0F, 1.0F);
    if(focus > 0.0F) {
        const float level = (0.5F + 0.5F * focus_breath()) * (1.0F - 0.6F * s.pressed);
        button_body(c, x, y, w, h, level, 0.0F, s.alpha * focus);
    }
    const float rest = s.alpha * (1.0F - focus);
    if(rest <= 0.0F) return;
    c.shape(x + 2, y + 2, w - 4, h - 4, {0, 0, 0, shade_alpha(0.22F) * rest}, 2.0F, 1.0F, 0.45F);
    edge_glow(c, x, y, w, h, 0.08F, 0.0F, 1.2F, 1.0F, rest);
}

// Push button. Unfocused it is the measured OK button. The focused and
// pressed treatments were not captured; focus is inferred from the breathing
// value box (a brighter body and soft glow on the shared breath), a press dims.
inline void push_button(const xmb_canvas& c, auroreengine::gui_renderer& r, float x, float y, float w,
                        std::string_view label, widget_state s) {
    const float a = s.alpha;
    const float press = std::clamp(s.pressed, 0.0F, 1.0F);
    const float focus = std::clamp(s.focus, 0.0F, 1.0F);
    const float breath = focus_breath();
    const float lift = focus * (0.04F + 0.08F * breath) * (1.0F - press);
    if(focus > 0.0F)
        c.glow(x, y, w, button_height, light(0.30F * focus * (0.4F + 0.6F * breath) * (1.0F - press), a), 3.0F, 2.5F, 0.0F);
    button_body(c, x, y, w, button_height, 1.0F - 0.35F * press, lift, a);
    const float pixels = button_text_size * c.scale * config::CONFIG.textScale;
    const auto metrics = r.text_line_metrics_pixels(pixels) / c.scale;
    const float baseline = y + button_height * 0.5F + (metrics.x - metrics.y) * 0.5F;
    c.text(label, x + w * 0.5F, baseline, button_text_size, {1, 1, 1, a}, 0, true);
}

// Message-dialog choices are bare labels, not push buttons: the focused one
// sits inside a smooth circular/capsule white halo (fitted directly to the
// 1920x1080 PS3 RenderDoc dialog capture: ~0.37 linear / ~0.65 sRGB across the
// inner core including counters like the 'O' hole, feathering smoothly outward
// ~14 px with no hard pill rim). Unfocused labels are plain shadowed text.
inline constexpr float choice_text_size = 24.0F;
inline constexpr float choice_cap_height = 0.75F; // of the text size
inline constexpr float choice_gap = 64.0F;

inline void dialog_shadowed_text(const xmb_canvas& c, std::string_view text, float cx, float baseline,
                                 float size, float alpha, float glow = 0.0F, bool centered = true) {
    if(alpha <= 0.001F) return;
    const float px_size = size * c.scale * config::CONFIG.textScale;
    const float bx = c.ox + cx * c.scale;
    const float by = c.oy + baseline * c.scale;
    // Crisp dark drop shadow offset (+1.6, +2.0) px matching PS3 XMB dialog text.
    // Focused choices draw their shadow beneath the white focus halo so the halo
    // stays velvety smooth inside glyph counters like the 'O' hole.
    if(glow <= 0.001F) {
        c.renderer.draw_text_pixels(
            text, bx + 1.6F * c.scale, by + 2.0F * c.scale, px_size,
            {0.0F, 0.0F, 0.0F, 0.84F * alpha}, 0.0F, 0.35F, centered);
    }
    c.renderer.draw_text_pixels(
        text, bx, by, px_size,
        {1.0F, 1.0F, 1.0F, alpha}, glow > 0.001F ? 0.0F : 0.85F, 0.22F * glow, centered);
}

inline void choice_focus_halo(const xmb_canvas& c, float x, float top, float w, float cap, float level, float alpha) {
    if(level <= 0.001F || alpha <= 0.001F) return;
    const float a = level * alpha;
    // Three concentric soft SDF capsules (all with inner = 1.0 so simple_renderer
    // never jumps discontinuously at sd == 0) sum to the smooth bell-shouldered
    // PS3 focus halo (~0.35 linear / ~0.55 sRGB delta in the core, ~14 px radial feather).
    const float w1 = std::max(w - 6.0F, 2.0F);
    const float h1 = std::max(cap - 4.0F, 2.0F);
    c.glow(x + (w - w1) * 0.5F, top + (cap - h1) * 0.5F, w1, h1, {1, 1, 1, 0.14F * a}, h1 * 0.5F, 3.8F, 1.0F);

    const float w2 = std::max(w - 2.0F, 2.0F);
    const float h2 = cap;
    c.glow(x + (w - w2) * 0.5F, top, w2, h2, {1, 1, 1, 0.18F * a}, h2 * 0.5F, 2.2F, 1.0F);

    const float w3 = w + 2.0F;
    const float h3 = cap + 2.0F;
    c.glow(x - 1.0F, top - 1.0F, w3, h3, {1, 1, 1, 0.05F * a}, h3 * 0.5F, 1.2F, 1.0F);
}

inline void text_choice_row(const xmb_canvas& c, auroreengine::gui_renderer& r, float cx, float baseline,
                            const auto& labels, std::size_t focused, float pressed, float alpha) {
    const float pixels = choice_text_size * c.scale * config::CONFIG.textScale;
    float total = 0;
    for(const auto& label : labels) total += r.text_width_pixels(label, pixels) / c.scale;
    if(!labels.empty()) total += choice_gap * static_cast<float>(labels.size() - 1);
    float x = cx - total * 0.5F;
    const float cap = choice_text_size * choice_cap_height * config::CONFIG.textScale;
    std::size_t index = 0;
    for(const auto& label : labels) {
        const float w = r.text_width_pixels(label, pixels) / c.scale;
        float focus = 0.0F;
        if(index == focused) {
            const float breath = 0.86F + 0.14F * focus_breath();
            focus = breath * (1.0F - 0.65F * std::clamp(pressed, 0.0F, 1.0F));
            // Drop shadow sits under the glow just like PS3 XMB
            c.renderer.draw_text_pixels(
                label, c.ox + (x + w * 0.5F + 1.6F) * c.scale, c.oy + (baseline + 2.0F) * c.scale, pixels,
                {0.0F, 0.0F, 0.0F, 0.84F * alpha}, 0.0F, 0.35F, true);
            choice_focus_halo(c, x, baseline - cap - 1.0F, w, cap, focus, alpha);
        }
        dialog_shadowed_text(c, label, x + w * 0.5F, baseline, choice_text_size, alpha, focus, true);
        x += w + choice_gap;
        ++index;
    }
}

// Glass progress bar, rebuilt row for row from the firmware's own bar art
// (sacd_plugin.rco tex_progress_bar / tex_progress_bar_in, 1080p pixels).
// The trough is 13 px of translucent glass: bright rims, a darker band under
// the top rim brightening towards the bottom. The fill sits 3 px inside it,
// 7 px tall, with a glossy top, a darker waist and a brighter bottom. The
// firmware fill is lime (the source of the old #838d22 bar); OpenXMB keeps
// its luminance profile in white and pale blue and adds a bright leading edge.
inline constexpr float progress_x = 560.0F;
inline constexpr float progress_y = 555.0F;
inline constexpr float progress_width = 800.0F;
inline constexpr float progress_height = 13.0F;
inline constexpr float progress_inset = 3.0F;
inline constexpr float progress_fill_height = 7.0F;
inline constexpr float progress_status_gap = 30.0F;  // status baseline above the trough
inline constexpr float progress_detail_gap = 40.0F;  // percentage baseline below it
inline constexpr float progress_segment = 160.0F;    // indeterminate sweep

inline void progress_trough(const xmb_canvas& c, float x, float y, float w, float alpha) {
    // (sRGB grey, alpha) per texture row.
    constexpr std::array<std::pair<float, float>, 13> rows{{
        {192, 59}, {209, 135}, {213, 123}, {176, 105}, {158, 105}, {165, 105}, {177, 105},
        {192, 105}, {204, 105}, {235, 105}, {233, 129}, {219, 135}, {212, 31}}};
    std::array<std::pair<float, glm::vec4>, rows.size()> stops{};
    for(std::size_t i = 0; i < rows.size(); ++i) {
        const float g = linear(rows[i].first / 255.0F);
        stops[i] = {(static_cast<float>(i) + 0.5F) / progress_height, {g, g, g, rows[i].second / 255.0F * alpha}};
    }
    stops.front().first = 0.0F;
    stops.back().first = 1.0F;
    c.gradient_shape(x, y, w, progress_height, stops, 3.0F);
    // The side rims are as bright as the top and bottom ones (alpha 135 over 105).
    const glm::vec4 rim{linear(209.0F / 255.0F), linear(209.0F / 255.0F), linear(209.0F / 255.0F), 30.0F / 255.0F * alpha};
    c.rect(x + 1, y + 2, 2, progress_height - 4, rim);
    c.rect(x + w - 3, y + 2, 2, progress_height - 4, rim);
}

// Fill between x0 and x1 (trough coordinates already inset). `edge` adds the
// bright leading edge at x1.
inline void progress_fill(const xmb_canvas& c, float x0, float x1, float y, float alpha, bool edge) {
    if(x1 - x0 < 1.0F) return;
    // Luminance of the firmware fill rows. Lime carries the firmware bar
    // against the grey trough; a white fill needs the profile lifted
    // (0.6 + 0.4 L) to stay luminous, then tinted towards pale blue.
    constexpr std::array<float, 7> luma{0.90F, 0.72F, 0.60F, 0.51F, 0.49F, 0.58F, 0.72F};
    constexpr glm::vec3 tint{0.90F, 0.96F, 1.0F};
    std::array<std::pair<float, glm::vec4>, luma.size()> stops{};
    for(std::size_t i = 0; i < luma.size(); ++i) {
        const glm::vec3 srgb = tint * (0.6F + 0.4F * luma[i]);
        stops[i] = {(static_cast<float>(i) + 0.5F) / progress_fill_height,
                    {linear(srgb.r), linear(srgb.g), linear(srgb.b), alpha}};
    }
    stops.front().first = 0.0F;
    stops.back().first = 1.0F;
    c.gradient_shape(x0, y, x1 - x0, progress_fill_height, stops, 1.5F);
    if(edge) {
        c.glow(x1 - 2.0F, y, 2.0F, progress_fill_height, {0.85F, 0.93F, 1.0F, 0.45F * alpha}, 1.0F, 2.0F);
        c.rect(x1 - 2.0F, y, 2.0F, progress_fill_height, {1, 1, 1, 0.9F * alpha}, 1.0F);
    }
}

// The bar itself: a known amount in 0..1, or nullopt for an indeterminate
// sweep across the trough.
inline void progress_bar(const xmb_canvas& c, float x, float y, float w, std::optional<float> amount, float alpha) {
    progress_trough(c, x, y, w, alpha);
    const float left = x + progress_inset, span = w - 2.0F * progress_inset, top = y + progress_inset;
    if(amount) {
        const float fraction = std::clamp(*amount, 0.0F, 1.0F);
        progress_fill(c, left, left + span * fraction, top, alpha, fraction < 1.0F);
        return;
    }
    const float t = static_cast<float>(xmb_canvas::animation_seconds());
    const float position = 0.5F + 0.5F * std::sin(t * 2.0F);
    const float start = left + position * (span - progress_segment);
    progress_fill(c, start, start + progress_segment, top, alpha, true);
}

// The shared progress block: status above the bar, the bar, the percentage
// below it (when the amount is known) and an optional detail line under that.
inline void progress_block(const xmb_canvas& c, std::string_view status, std::optional<float> amount,
                           std::string_view detail, float alpha) {
    if(!status.empty())
        c.text(status, 960, progress_y - progress_status_gap, 24, {1, 1, 1, alpha}, 0, true);
    progress_bar(c, progress_x, progress_y, progress_width, amount, alpha);
    float baseline = progress_y + progress_height + progress_detail_gap;
    if(amount) {
        c.text(std::format("{:.0f}%", std::clamp(*amount, 0.0F, 1.0F) * 100.0F), 960, baseline, 24, {1, 1, 1, alpha}, 0, true);
        baseline += 34.0F;
    }
    if(!detail.empty())
        c.text(detail, 960, baseline, 22, {1, 1, 1, 0.72F * alpha}, 0, true);
}

// A horizontal row of push buttons centred on cx; an out-of-range focused or
// pressed index leaves every button idle.
inline void push_button_row(const xmb_canvas& c, auroreengine::gui_renderer& r, float cx, float y,
                            const auto& labels, std::size_t focused, std::size_t pressed_index,
                            float pressed, float alpha) {
    float total = 0;
    for(const auto& label : labels) total += push_button_width(r, c, label);
    if(!labels.empty()) total += button_gap * static_cast<float>(labels.size() - 1);
    float x = cx - total * 0.5F;
    std::size_t index = 0;
    for(const auto& label : labels) {
        const float w = push_button_width(r, c, label);
        push_button(c, r, x, y, w, label, {
            .focus = index == focused ? 1.0F : 0.0F,
            .pressed = index == pressed_index ? pressed : 0.0F,
            .alpha = alpha});
        x += w + button_gap;
        ++index;
    }
}

}
