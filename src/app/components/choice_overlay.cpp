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

#include "dialog_text_layout.hpp"
#include "../../localization/shell_locale.hpp"
#include "openxmb/xmb/background.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <cmath>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

module openxmb.app;
import :choice_overlay;
import :dialog_chrome;
import :setup_controls;
import :xmb_presentation;
import openxmb.config;

import auroreengine;
import glm;
import openxmb.utils;

namespace app {

choice_overlay::choice_overlay(std::vector<std::string> choices, unsigned int selection_index,
    std::function<void(unsigned int)> confirm_callback,
    std::function<void()> cancel_callback,
    std::function<void(unsigned int)> preview_callback)
    : choices{std::move(choices)}, confirm_callback{std::move(confirm_callback)},
      cancel_callback{std::move(cancel_callback)},
      preview_callback{std::move(preview_callback)}
{
    if(this->choices.empty()) {
        this->selection_index = 0;
        this->last_selection_index = 0;
    } else {
        this->selection_index = std::min<unsigned int>(selection_index, static_cast<unsigned int>(this->choices.size() - 1));
        this->last_selection_index = this->selection_index;
    }
}

result choice_overlay::on_action(action action) {
    if(sub_open_) {
        auto it = sub_menus_.find(sub_parent_);
        if(it == sub_menus_.end() || it->second.items.empty()) {
            sub_open_ = false;
        } else {
            auto& sub = it->second;
            switch(action) {
                case action::left:
                case action::cancel:
                    sub_open_ = false;
                    sub_toggled_time_ = std::chrono::steady_clock::now();
                    return result::success | result::back_sound;
                case action::options:
                    if(close_on_options) {
                        if(cancel_callback) cancel_callback();
                        return result::close | result::back_sound;
                    }
                    return result::success | result::error_rumble;
                case action::up:
                    if(sub_selection_ == 0) return result::success | result::error_rumble;
                    --sub_selection_;
                    return result::success | result::ok_sound;
                case action::down:
                    if(sub_selection_ + 1 >= sub.items.size()) return result::success | result::error_rumble;
                    ++sub_selection_;
                    return result::success | result::ok_sound;
                case action::ok:
                    sub.selected = sub_selection_;
                    if(sub.on_select) sub.on_select(sub_selection_);
                    return result::close | result::confirm_sound;
                default:
                    return result::success;
            }
        }
    }
    switch(action) {
        case action::options:
            if(!close_on_options) {
                return result::success | result::error_rumble;
            }
            [[fallthrough]];
        case action::cancel:
            if(cancel_callback) {
                cancel_callback();
            }
            return result::close | result::back_sound;
        case action::right:
            if(auto it = sub_menus_.find(selection_index); it != sub_menus_.end() && !it->second.items.empty() && !disabled_items_.contains(selection_index)) {
                sub_open_ = true;
                sub_parent_ = selection_index;
                sub_selection_ = std::min<unsigned int>(it->second.selected, static_cast<unsigned int>(it->second.items.size() - 1));
                sub_visual_selection_ = static_cast<float>(sub_selection_);
                sub_toggled_time_ = std::chrono::steady_clock::now();
                return result::success | result::ok_sound;
            }
            if(selected_total_lines>selected_page_lines)text_scroll_line=std::min(text_scroll_line+selected_page_lines,selected_total_lines-selected_page_lines);
            return result::success;
        case action::ok:
            if(choices.empty() || disabled_items_.contains(selection_index)) {
                return result::success | result::error_rumble;
            }
            if(auto it = sub_menus_.find(selection_index); it != sub_menus_.end() && !it->second.items.empty()) {
                sub_open_ = true;
                sub_parent_ = selection_index;
                sub_selection_ = std::min<unsigned int>(it->second.selected, static_cast<unsigned int>(it->second.items.size() - 1));
                sub_visual_selection_ = static_cast<float>(sub_selection_);
                sub_toggled_time_ = std::chrono::steady_clock::now();
                return result::success | result::ok_sound;
            }
            if(confirm_callback) {
                confirm_callback(selection_index);
            }
            return result::close | result::confirm_sound;
        case action::left:
            text_scroll_line=text_scroll_line>selected_page_lines?text_scroll_line-selected_page_lines:0;
            return result::success;
        case action::up:
            return select_relative(action::up) ? result::success | result::ok_sound : result::success | result::error_rumble;
        case action::down:
            return select_relative(action::down) ? result::success | result::ok_sound : result::success | result::error_rumble;
        default:
            return result::success | result::error_rumble;
    }
}

bool choice_overlay::select_relative(action dir) {
    if(choices.empty()) {
        return false;
    }

    if(dir == action::up) {
        if(selection_index <= 0) {
            return false;
        }
        last_selection_index = selection_index;
        last_selection_time = std::chrono::system_clock::now();
        selection_index = (selection_index + choices.size() - 1) % choices.size();
    } else if(dir == action::down) {
        if(selection_index >= choices.size() - 1) {
            return false;
        }
        last_selection_index = selection_index;
        last_selection_time = std::chrono::system_clock::now();
        selection_index = (selection_index + 1) % choices.size();
    } else {
        return false;
    }
    text_scroll_line=0;
    if(preview_callback) {
        preview_callback(selection_index);
    }
    return true;
}

void choice_overlay::render(auroreengine::gui_renderer& renderer, class shell* xmb) {

    struct gradient_stop {
        float position;
        glm::vec4 colour;
    };

    // The options panel is a translucent wash of light over the live theme
    // (RPCS3 Users > Triangle and Theme Settings > Colour captures with the
    // October brown background): a faint bright rim at the left edge, a peak
    // near 16% of the width, fading out by ~1700 px. Alpha stops are the
    // measured sRGB brightening relative to the background just outside the
    // panel, converted for linear blending. The firmware lifts every channel
    // by about the same sRGB amount, so the band keeps the theme's hue; in
    // linear blending that needs light tinted towards the theme colour.
    const auto open_elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - opened_time);
    const auto open_linear = std::clamp(
        open_elapsed / std::chrono::duration<double>(open_duration), 0.0, 1.0);
    const auto open_alpha =
        static_cast<float>(open_linear * open_linear * (3.0 - 2.0 * open_linear));
    // Placed on the centred 1920x1080 canvas like the list's text, so the
    // two stay together on screens that are not 16:9.
    const xmb_canvas panel_canvas(renderer);
    const float frame_width = static_cast<float>(renderer.frame_size.width);
    const auto canvas_x = [&](float logical) { return (panel_canvas.ox + logical * panel_canvas.scale) / frame_width; };
    // Smooth cascade slide when a 2nd-tier sub-panel opens (Images 2-3, 6-9).
    float sub_progress = 0.0F;
    if(sub_toggled_time_.time_since_epoch().count() > 0) {
        const double sub_elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - sub_toggled_time_).count();
        const float p = static_cast<float>(std::clamp(sub_elapsed / 0.18, 0.0, 1.0));
        const float eased = p * p * (3.0F - 2.0F * p);
        sub_progress = sub_open_ ? eased : (1.0F - eased);
    } else if(sub_open_) {
        sub_progress = 1.0F;
    }
    const float cascade_shift_px = sub_progress * 320.0F;
    const float x_shift = ((1.0F - open_alpha) * 12.0F - cascade_shift_px) * panel_canvas.scale / frame_width;
    constexpr float panel_native_alpha_scale = 0.92F;
    const float panel_left = canvas_x(1322.0F);
    const float panel_right = canvas_x(1700.0F);
    const glm::vec3 tint = [] {
        std::array<float, 3> theme{};
        if(config::CONFIG.themeOriginalColour) {
            const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::tm local{};
#if defined(_WIN32)
            localtime_s(&local, &now);
#else
            localtime_r(&now, &local);
#endif
            theme = openxmb::xmb::resolve_background_gradient(local.tm_mon, 12.0F).top_rgb;
        } else {
            const auto custom = config::CONFIG.themeCustomColour;
            theme = {custom.r, custom.g, custom.b};
        }
        const float peak = std::max({theme[0], theme[1], theme[2], 0.001F});
        return glm::vec3{theme[0], theme[1], theme[2]} / peak;
    }();
    constexpr std::array<gradient_stop, 8> stops{{
        {0.000F, {1.0F, 1.0F, 1.0F, 0.10F}},
        {0.016F, {1.0F, 1.0F, 1.0F, 0.11F}},
        {0.053F, {1.0F, 1.0F, 1.0F, 0.23F}},
        {0.158F, {1.0F, 1.0F, 1.0F, 0.27F}},
        {0.342F, {1.0F, 1.0F, 1.0F, 0.245F}},
        {0.605F, {1.0F, 1.0F, 1.0F, 0.175F}},
        {0.790F, {1.0F, 1.0F, 1.0F, 0.09F}},
        {1.000F, {1.0F, 1.0F, 1.0F, 0.00F}},
    }};
    renderer.draw_rect({panel_left + x_shift, 0.0F}, {panel_canvas.scale / frame_width, 1.0F},
        glm::vec4(tint, app::dialog_chrome::light_alpha(0.18F) * open_alpha));
    for(std::size_t i = 0; i + 1 < stops.size(); ++i) {
        const float x0 = panel_left + x_shift + (panel_right - panel_left) * stops[i].position;
        const float x1 = panel_left + x_shift + (panel_right - panel_left) * stops[i + 1].position;
        auto c0 = glm::vec4(tint, stops[i].colour.a);
        auto c1 = glm::vec4(tint, stops[i + 1].colour.a);
        c0.a = app::dialog_chrome::light_alpha(c0.a) * open_alpha * panel_native_alpha_scale;
        c1.a = app::dialog_chrome::light_alpha(c1.a) * open_alpha * panel_native_alpha_scale;
        renderer.draw_quad(std::array{
            auroreengine::simple_renderer::vertex_data{{x0, 0.0f}, c0, {0.0f, 0.0f}},
            auroreengine::simple_renderer::vertex_data{{x0, 1.0f}, c0, {0.0f, 1.0f}},
            auroreengine::simple_renderer::vertex_data{{x1, 0.0f}, c1, {1.0f, 0.0f}},
            auroreengine::simple_renderer::vertex_data{{x1, 1.0f}, c1, {1.0f, 1.0f}},
        }, auroreengine::simple_renderer::params{});
    }

    auto now = std::chrono::system_clock::now();
    double selected = selection_index;
    auto time_since_transition = std::chrono::duration<double>(now - last_selection_time);
    if(time_since_transition < transition_duration) {
        double p = std::clamp(time_since_transition / transition_duration, 0.0, 1.0);
        p = p * p * (3.0 - 2.0 * p);
        selected = last_selection_index + (selected - last_selection_index) * p;
    }

    xmb_canvas canvas(renderer);
    const float ui=config::CONFIG.textScale;
    const float pixels=28*canvas.scale*ui;
    const auto font=config::CONFIG.fontPath.string();
    const auto metrics=renderer.text_line_metrics_pixels(pixels)/canvas.scale;
    const float line_height=metrics.x+metrics.y,pitch=line_height+8*ui;
    constexpr float available_width=337;
    if(wrapped_pixels!=pixels||wrapped_font!=font) {
        wrapped_pixels=pixels;wrapped_font=font;
        wrapped_choices.clear();row_heights.clear();
        for(const auto& entry:choices) {
            auto lines=dialog_text::wrap(entry,available_width*canvas.scale,[&](auto v){return renderer.text_width_pixels(v,pixels);});
            row_heights.push_back(line_height+(lines.size()-1)*pitch+12*ui);
            wrapped_choices.push_back(std::move(lines));
        }
    }
    const float x=1340+(1-open_alpha)*12 - cascade_shift_px;
    const bool has_split = group_split_ > 0 && group_split_ < choices.size();
    float top = has_split ? (330.0F - metrics.x) : (first_baseline - metrics.x);
    if(!top_action.empty()) {
        auto labels=dialog_text::wrap(top_action,available_width*canvas.scale,[&](auto v){return renderer.text_width_pixels(v,pixels);});
        if(labels.size()>2){labels.resize(2);labels.back()=dialog_text::ellipsize(labels.back()+"…",available_width*canvas.scale,[&](auto v){return renderer.text_width_pixels(v,pixels);});}
        const float baseline=top_action_y*1080;
        for(std::size_t i=0;i<labels.size();++i)canvas.text(labels[i],x,baseline+i*pitch,28,{1,1,1,0.9F*open_alpha});
        top=std::max(top,baseline+(labels.size()-1)*pitch+metrics.y+24*ui);
    }
    const float bottom=1000,viewport=std::max(line_height,bottom-top);
    const auto window=dialog_text::choice_window(row_heights,selection_index,viewport,first_visible);
    first_visible=window.first;
    selected_page_lines=dialog_text::line_capacity(viewport,pitch,line_height);
    selected_total_lines=wrapped_choices.empty()?0:wrapped_choices[selection_index].size();
    text_scroll_line=std::min(text_scroll_line,selected_total_lines>selected_page_lines?selected_total_lines-selected_page_lines:0);
    renderer.set_clip((canvas.ox+(1334-cascade_shift_px)*canvas.scale)/renderer.frame_size.width,
        (canvas.oy+top*canvas.scale)/renderer.frame_size.height,
        363*canvas.scale/renderer.frame_size.width,viewport*canvas.scale/renderer.frame_size.height);
    float y=top+metrics.x;
    float sub_anchor_y = first_baseline;
    for(std::size_t i=window.first;i<window.last;++i) {
        if(has_split && i == group_split_) {
            y = std::max(y + 120.0F * ui, 560.0F);
        }
        if(i == sub_parent_) sub_anchor_y = y;
        const double focus=1-std::clamp(std::abs(static_cast<double>(i)-selected),0.0,1.0);
        const float eased=static_cast<float>(focus*focus*(3-2*focus));
        const bool focused=(i==selection_index) && !sub_open_;
        const bool disabled = disabled_items_.contains(i);
        const float dim = disabled ? 0.36F : (sub_open_ && i != sub_parent_ ? 0.55F : 1.0F);
        if(!swatches.empty()&&!focused&&i<swatches.size()) {
            canvas.rect(x,y-metrics.x,27,27,{swatches[i],open_alpha});
        } else {
            const std::size_t start=focused?text_scroll_line:0;
            const auto& lines=wrapped_choices[i];
            const auto count=std::min(lines.size()-start,selected_page_lines);
            const float row_size = 24.0F + 4.0F * eased;
            if(focused) {
                setup_controls::focus_glow_text(canvas, lines[start], x, y, row_size, open_alpha * (disabled ? 1.0F : 0.72F), false, disabled);
            }
            for(std::size_t line=0;line<count;++line) {
                const float glow = focused ? (disabled ? 0.42F * xmb_canvas::pulse() : 1.05F * xmb_canvas::pulse()) : 0.0F;
                const glm::vec4 col = disabled
                    ? glm::vec4{0.78F, 0.80F, 0.84F, (focused ? 0.56F : 0.36F) * open_alpha * (sub_open_ && i != sub_parent_ ? 0.6F : 1.0F)}
                    : glm::vec4{1.0F, 1.0F, 1.0F, (0.84F + 0.16F * eased) * open_alpha * dim};
                canvas.text(lines[start+line],x,y+line*pitch,row_size,col,glow);
            }
            if(auto bit = item_buttons_.find(i); bit != item_buttons_.end() && xmb != nullptr) {
                const float lw = renderer.text_width_pixels(lines[0], row_size * canvas.scale * ui) / canvas.scale;
                xmb->render_inline_button(renderer, bit->second, x + lw + 14.0F, y, row_size * 0.92F, open_alpha * (disabled ? 0.48F : dim));
            }
            if(sub_menus_.contains(i) && !sub_open_) {
                const float ax = x + 314.0F;
                const float ay = y - metrics.x * 0.42F;
                const float fh = static_cast<float>(renderer.frame_size.height);
                const auto pt = [&](float lx, float ly) -> glm::vec2 {
                    return {(canvas.ox + lx * canvas.scale) / frame_width, (canvas.oy + ly * canvas.scale) / fh};
                };
                const glm::vec4 col{1.0F, 1.0F, 1.0F, (focused ? 0.96F : 0.72F) * open_alpha * dim};
                const std::array<auroreengine::simple_renderer::vertex_data, 3> tri{{
                    {pt(ax, ay - 7.0F), col, {}},
                    {pt(ax + 10.0F, ay), col, {}},
                    {pt(ax, ay + 7.0F), col, {}},
                }};
                renderer.draw_generic(tri);
            }
        }
        y+=row_heights[i];
    }
    renderer.reset_clip();
    if(window.first)canvas.text("▲",x,top-12*ui,20,{1,1,1,open_alpha});
    if(window.last<choices.size())canvas.text("▼",x,1034,20,{1,1,1,open_alpha});
    if(selected_total_lines>selected_page_lines)canvas.text("← More text →",x,1064,16,{1,1,1,open_alpha});

    // Cascading 2nd-tier frosted glass sub-panel (Images 2-3, 6-9).
    if(sub_progress > 0.001F) {
        if(auto sit = sub_menus_.find(sub_parent_); sit != sub_menus_.end() && !sit->second.items.empty()) {
            const float sub_left = 1322.0F + (1.0F - sub_progress) * 48.0F;
            const float sub_right = 1700.0F + (1.0F - sub_progress) * 48.0F;
            const float sub_alpha = open_alpha * sub_progress;
            app::dialog_chrome::frosted_side_panel(renderer, panel_canvas, sub_left, sub_right, sub_alpha, tint);
            // Crisp white ◂ pointer on the seam aimed at the active parent row.
            {
                const float px = sub_left - 8.0F;
                const float py = sub_anchor_y - metrics.x * 0.42F;
                const float fh = static_cast<float>(renderer.frame_size.height);
                const auto pt = [&](float lx, float ly) -> glm::vec2 {
                    return {(canvas.ox + lx * canvas.scale) / frame_width, (canvas.oy + ly * canvas.scale) / fh};
                };
                const glm::vec4 col{1.0F, 1.0F, 1.0F, 0.94F * sub_alpha};
                const std::array<auroreengine::simple_renderer::vertex_data, 3> tri{{
                    {pt(px, py - 8.0F), col, {}},
                    {pt(px - 11.0F, py), col, {}},
                    {pt(px, py + 8.0F), col, {}},
                }};
                renderer.draw_generic(tri);
            }
            const auto& sitems = sit->second.items;
            const auto steady_now = std::chrono::steady_clock::now();
            const float dt = last_render_time_.time_since_epoch().count() > 0
                ? std::clamp(std::chrono::duration<float>(steady_now - last_render_time_).count(), 0.0F, 0.05F)
                : 0.016F;
            last_render_time_ = steady_now;
            const float target_sub = static_cast<float>(sub_selection_);
            sub_visual_selection_ += (target_sub - sub_visual_selection_) * (1.0F - std::exp(-18.0F * dt));
            if(std::abs(target_sub - sub_visual_selection_) < 0.002F) sub_visual_selection_ = target_sub;
            const float sub_x = sub_left + 20.0F;
            const float sy = std::clamp(sub_anchor_y - sub_visual_selection_ * pitch, 240.0F, 560.0F);
            for(std::size_t j = 0; j < sitems.size(); ++j) {
                const float sfocus_amt = 1.0F - std::clamp(std::abs(static_cast<float>(j) - sub_visual_selection_), 0.0F, 1.0F);
                const float seased = sfocus_amt * sfocus_amt * (3.0F - 2.0F * sfocus_amt);
                const bool sfocus = (j == sub_selection_);
                const float srow_size = 24.0F + 4.0F * seased;
                if(sfocus) {
                    setup_controls::focus_glow_text(canvas, sitems[j], sub_x, sy + static_cast<float>(j) * pitch,
                                                    srow_size, sub_alpha * 0.72F, false, false);
                }
                canvas.text(sitems[j], sub_x, sy + static_cast<float>(j) * pitch,
                            srow_size,
                            {1, 1, 1, (0.78F + 0.22F * seased) * sub_alpha},
                            sfocus ? 1.05F * xmb_canvas::pulse() : 0.0F);
            }
        }
    }
}

}
