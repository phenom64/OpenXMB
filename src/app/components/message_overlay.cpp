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
#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <ranges>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <chrono>
#include <optional>
#include <vector>
#include <cmath>

module openxmb.app;
import :message_overlay;

import auroreengine;
import :dialog_chrome;
import :main;
import :text_entry;
import :xmb_presentation;
import glm;
import spdlog;
import openxmb.config;

namespace app {
    message_overlay::message_overlay(std::string title, std::string message, std::vector<std::string> choices,
        std::function<void(unsigned int)> confirm_callback, bool cancelable, std::function<void()> cancel_callback
    ) : title(std::move(title)), message(std::move(message)), choices(std::move(choices)),
        confirm_callback(std::move(confirm_callback)), cancelable(cancelable), cancel_callback(std::move(cancel_callback))
    {
        {
            std::string lower=this->title;
            for(auto& ch:lower)ch=static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            error=lower.starts_with("cannot")||lower.ends_with("failed")||lower=="unavailable"||lower.find("error")!=std::string::npos;
        }
        this->title=openxmb::localization::shell_locale::translate(this->title);
        this->message=openxmb::localization::shell_locale::translate(this->message);
        for(auto& label:this->choices) label=openxmb::localization::shell_locale::translate(label);
    }

    message_overlay::~message_overlay() {
        if(icon_ready_.valid()) {
            try { icon_ready_.wait(); } catch(...) {}
        }
    }

    void message_overlay::set_text_field(std::string keyboard_title, std::string value, std::function<void(std::string)> accept) {
        has_field=true;field_focused=true;
        this->keyboard_title=openxmb::localization::shell_locale::translate(keyboard_title);
        field_value=std::move(value);field_accept=std::move(accept);
        if(choices.empty()) choices.push_back(openxmb::localization::shell_locale::translate("OK"));
        selected=0;
    }

    void message_overlay::set_icon(std::filesystem::path icon_path) {
        icon_path_ = std::move(icon_path);
        two_column_target_ = false;
        wrapped_pixels = -1;
    }

    void message_overlay::set_two_column_target(std::filesystem::path icon_path, std::string target_label,
                                                bool show_user_diamond) {
        icon_path_ = std::move(icon_path);
        target_label_ = std::move(target_label);
        show_user_diamond_ = show_user_diamond;
        two_column_target_ = true;
        wrapped_pixels = -1;
    }

    void message_overlay::set_selected(unsigned int index) {
        if(!choices.empty()) selected = std::min<unsigned int>(index, static_cast<unsigned int>(choices.size() - 1));
    }

    std::chrono::milliseconds message_overlay::fade_duration() const {
        return dialog_chrome::message_fade;
    }

    void message_overlay::render(auroreengine::gui_renderer& renderer, shell* xmb) {
        if(choices.empty()) {
            selected = 0;
        } else {
            selected = std::min<unsigned int>(selected, static_cast<unsigned int>(choices.size() - 1));
        }

        // Staged entrance from the playlist capture (one partly dropped-frame
        // trial, ~0.25 s): footer hints first, then prompt, field and button,
        // and the dividers last, while the crossbar fades out underneath.
        const float age = dialog_chrome::seconds_since(start_time);
        const float footer_alpha = dialog_chrome::smooth01(age / 0.12F);
        const float content_alpha = dialog_chrome::smooth01((age - 0.03F) / 0.15F);
        const float divider_alpha = dialog_chrome::smooth01((age - 0.12F) / 0.13F);

        xmb_canvas c(renderer);
        const bool in_game = xmb && xmb->get_ingame_mode();
        const float shade = in_game ? 0.22F : dialog_chrome::shade_alpha(has_field?0.06F:dialog_chrome::message_shade);
        c.rect(0,0,1920,1080,{0,0,0,shade*footer_alpha});
        dialog_chrome::divider_frame(c, divider_alpha);
        if(!header_title_.empty()) dialog_chrome::header_bar(c, header_title_, content_alpha);
        if(!bottom_hint_.empty()) dialog_chrome::bottom_hint(c, bottom_hint_, content_alpha);
        const float ui=config::CONFIG.textScale;
        const float pixels=24*c.scale*ui;
        const float title_pixels=dialog_chrome::prompt_size*c.scale*ui;
        const auto font=config::CONFIG.fontPath.string();
        const bool has_icon = !has_field && (!icon_path_.empty() || two_column_target_);
        if(has_icon && !icon_requested_ && xmb != nullptr) {
            icon_requested_ = true;
            if(auto* loader = xmb->resource_loader_ptr()) {
                std::error_code ec;
                if(std::filesystem::is_regular_file(icon_path_, ec) && !ec) {
                    try {
                        icon_texture_ = std::make_unique<auroreengine::texture>(loader->make_texture());
                        icon_ready_ = loader->loadTexture(icon_texture_.get(), icon_path_);
                    } catch(...) {
                        icon_texture_.reset();
                    }
                }
            }
        }
        const float wrap_width = (has_icon ? 780.0F : 1150.0F) * c.scale;
        if(wrapped_pixels!=pixels||wrapped_font!=font) {
            wrapped_pixels=pixels;wrapped_font=font;
            title_lines=dialog_text::wrap(title,wrap_width,[&](auto v){return renderer.text_width_pixels(v,title_pixels);});
            if(title_lines.size()>2) {title_lines.resize(2);title_lines.back()=dialog_text::ellipsize(title_lines.back()+"…",wrap_width,[&](auto v){return renderer.text_width_pixels(v,title_pixels);});}
            body_lines=dialog_text::wrap(message,wrap_width,[&](auto v){return renderer.text_width_pixels(v,pixels);});
        }
        const auto title_metrics=renderer.text_line_metrics_pixels(title_pixels)/c.scale;
        const float title_pitch=title_metrics.x+title_metrics.y+8*ui;
        const glm::vec4 white{1,1,1,content_alpha};
        const float press=dialog_chrome::press_amount(pressed_at);
        if(has_field) {
            for(std::size_t i=0;i<title_lines.size();++i)
                dialog_chrome::dialog_shadowed_text(c,title_lines[i],960,dialog_chrome::prompt_baseline_y+i*title_pitch,dialog_chrome::prompt_size,content_alpha,0.0F,true);
            dialog_chrome::text_field(c,renderer,dialog_chrome::field_x,dialog_chrome::field_y,dialog_chrome::field_width,dialog_chrome::field_height,
                field_value,{.focus=field_focused?1.0F:0.0F,.pressed=field_focused?press:0.0F,.alpha=content_alpha});
            dialog_chrome::push_button_row(c,renderer,960,dialog_chrome::field_y+dialog_chrome::field_height+dialog_chrome::field_to_button_gap,
                choices,field_focused?choices.size():selected,field_focused?choices.size():selected,press,content_alpha);
        } else if(two_column_target_) {
            // Authentic PS3 two-column delete confirmation (Image 11 & 025622):
            // left column = target icon (+ optional focus diamond) + target label;
            // right column = warning message + Yes/No directly underneath.
            const auto body_metrics = renderer.text_line_metrics_pixels(pixels) / c.scale;
            const float body_pitch = body_metrics.x + body_metrics.y + 10.0F * ui;
            const float left_cx = 640.0F;
            const float icon_cy = 505.0F;
            constexpr float icon_box = 128.0F;
            if(icon_texture_ && icon_texture_->loaded.load(std::memory_order_acquire) &&
               icon_texture_->width > 0 && icon_texture_->height > 0) {
                const float iw = static_cast<float>(icon_texture_->width);
                const float ih = static_cast<float>(icon_texture_->height);
                const float fit = std::min(icon_box / iw, icon_box / ih);
                const float dw = iw * fit * c.scale;
                const float dh = ih * fit * c.scale;
                const float fw = static_cast<float>(renderer.frame_size.width);
                const float fh = static_cast<float>(renderer.frame_size.height);
                const float dx = c.ox + left_cx * c.scale - dw * 0.5F;
                const float dy = c.oy + icon_cy * c.scale - dh * 0.5F;
                renderer.draw_image(auroreengine::rhi::texture_ref(*icon_texture_),
                                    dx / fw, dy / fh, dw / fh, dh / fh,
                                    {1.0F, 1.0F, 1.0F, content_alpha});
            }
            if(show_user_diamond_) {
                c.shape(left_cx - 88.0F, icon_cy - 10.0F, 20.0F, 20.0F, {1, 1, 1, 0.85F * content_alpha}, 4.0F, 1.5F, 0.45F);
            }
            if(!target_label_.empty()) {
                dialog_chrome::dialog_shadowed_text(c, target_label_, left_cx, 668.0F, 24.0F, content_alpha, 0.0F, true);
            }
            const float right_x = 1040.0F;
            const float body_h = static_cast<float>(body_lines.size()) * body_pitch;
            const float top_y = 510.0F - body_h * 0.5F;
            line_count = body_lines.size();
            visible_lines = line_count;
            for(std::size_t i = 0; i < body_lines.size(); ++i) {
                dialog_chrome::dialog_shadowed_text(c, body_lines[i], right_x, top_y + i * body_pitch, 24.0F, content_alpha, 0.0F, false);
            }
            if(!choices.empty()) {
                dialog_chrome::text_choice_row(c, renderer, right_x + 210.0F, top_y + body_h + 64.0F, choices, selected, press, content_alpha);
            }
        } else if(has_icon) {
            // Reusable PS3 app/package installer layout: icon on the left,
            // left-aligned shadowed description on the right, choices centred below.
            const auto body_metrics=renderer.text_line_metrics_pixels(pixels)/c.scale;
            const float body_pitch=body_metrics.x+body_metrics.y+10*ui;
            const float title_h = title_lines.empty() ? 0.0F : static_cast<float>(title_lines.size()) * title_pitch + 12.0F * ui;
            const float body_h = static_cast<float>(body_lines.size()) * body_pitch;
            const float text_h = title_h + body_h;
            constexpr float icon_box = 160.0F;
            const float content_h = std::max(icon_box, text_h);
            const float block_h = content_h + (choices.empty() ? 0.0F : 92.0F);
            const float block_top = 540.0F - block_h * 0.5F;
            const float icon_cx = 540.0F;
            const float icon_cy = block_top + content_h * 0.5F;
            const float text_x = 668.0F;
            const float text_top = block_top + (content_h - text_h) * 0.5F;

            if(icon_texture_ && icon_texture_->loaded.load(std::memory_order_acquire) &&
               icon_texture_->width > 0 && icon_texture_->height > 0) {
                const float iw = static_cast<float>(icon_texture_->width);
                const float ih = static_cast<float>(icon_texture_->height);
                const float fit = std::min(icon_box / iw, icon_box / ih);
                const float dw = iw * fit * c.scale;
                const float dh = ih * fit * c.scale;
                const float fw = static_cast<float>(renderer.frame_size.width);
                const float fh = static_cast<float>(renderer.frame_size.height);
                const float dx = c.ox + icon_cx * c.scale - dw * 0.5F;
                const float dy = c.oy + icon_cy * c.scale - dh * 0.5F;
                renderer.draw_image(auroreengine::rhi::texture_ref(*icon_texture_),
                                    (dx + 3.0F * c.scale) / fw, (dy + 4.0F * c.scale) / fh,
                                    dw / fh, dh / fh, {0.0F, 0.0F, 0.0F, 0.45F * content_alpha});
                renderer.draw_image(auroreengine::rhi::texture_ref(*icon_texture_),
                                    dx / fw, dy / fh, dw / fh, dh / fh,
                                    {1.0F, 1.0F, 1.0F, content_alpha});
            }
            float y = text_top + title_metrics.x;
            for(std::size_t i=0;i<title_lines.size();++i) {
                dialog_chrome::dialog_shadowed_text(c, title_lines[i], text_x, y, dialog_chrome::prompt_size, content_alpha, 0.0F, false);
                y += title_pitch;
            }
            if(!title_lines.empty()) y += 12.0F * ui;
            else y = text_top + body_metrics.x;
            line_count = body_lines.size();
            visible_lines = line_count;
            for(std::size_t i=0;i<body_lines.size();++i) {
                dialog_chrome::dialog_shadowed_text(c, body_lines[i], text_x, y + i * body_pitch, 24, content_alpha, 0.0F, false);
            }
            if(!choices.empty()) {
                const float choice_baseline = block_top + content_h + 76.0F;
                dialog_chrome::text_choice_row(c, renderer, 960, choice_baseline, choices, selected, press, content_alpha);
            }
        } else {
            const auto body_metrics=renderer.text_line_metrics_pixels(pixels)/c.scale;
            const auto button_metrics=renderer.text_line_metrics_pixels(dialog_chrome::choice_text_size*c.scale*ui)/c.scale;
            const auto page=dialog_text::message_layout(title_lines.size(),body_lines.size(),choices.size(),
                {title_metrics.x,title_metrics.y},{body_metrics.x,body_metrics.y},{button_metrics.x,button_metrics.y},ui);
            for(std::size_t i=0;i<title_lines.size();++i)
                dialog_chrome::dialog_shadowed_text(c,title_lines[i],960,page.title_last_baseline-(title_lines.size()-1-i)*title_pitch,dialog_chrome::prompt_size,content_alpha,0.0F,true);
            line_count=body_lines.size();visible_lines=page.capacity;
            scroll_line=std::min(scroll_line,line_count>visible_lines?line_count-visible_lines:0);
            for(std::size_t i=0;i<visible_lines&&i+scroll_line<line_count;++i)
                dialog_chrome::dialog_shadowed_text(c,body_lines[i+scroll_line],960,page.body_first_baseline+i*page.body_pitch,24,content_alpha,0.0F,true);
            if(!choices.empty())
                dialog_chrome::text_choice_row(c,renderer,960,page.choice_first_baseline,choices,selected,press,content_alpha);
            if(line_count>visible_lines) {
                if(scroll_line)c.text("▲",1540,page.body_top+body_metrics.x,20,white);
                if(scroll_line+visible_lines<line_count)c.text("▼",1540,page.body_bottom,20,white);
            }
        }
        const auto edit_or_enter=has_field&&field_focused?"Edit":"Enter";
        xmb->render_message_footer(renderer,std::array{
            std::pair{action::ok,edit_or_enter},std::pair{cancelable?action::cancel:action::none,"Back"}},footer_alpha);
    }

    result message_overlay::tick(shell* xmb) {
        if(!pending||dialog_chrome::seconds_since(pressed_at)<std::chrono::duration<float>(dialog_chrome::press_feedback).count())
            return result::success;
        pending=false;
        if(has_field&&field_focused) {
            xmb->emplace_overlay<text_entry_overlay>(keyboard_title,field_value,
                [this](std::string value){field_value=std::move(value);},std::function<void()>{},keyboard_context::message);
            return result::success | result::confirm_sound;
        }
        if(has_field) {
            if(field_accept) field_accept(field_value);
        } else if(confirm_callback) {
            confirm_callback(selected);
        }
        return result::success | result::close | result::confirm_sound;
    }

    result message_overlay::on_action(action action) {
        if(pending) return result::success;
        switch(action) {
            case action::up:
                if(has_field) {
                    if(field_focused) return result::success | result::error_rumble;
                    field_focused=true;return result::success | result::ok_sound;
                }
                if(scroll_line) --scroll_line;
                return result::success;
            case action::down:
                if(has_field) {
                    if(!field_focused) return result::success | result::error_rumble;
                    field_focused=false;selected=0;return result::success | result::ok_sound;
                }
                if(scroll_line+visible_lines<line_count) ++scroll_line;
                return result::success;
            case action::cancel:
                if(cancelable) {
                    if(cancel_callback) {
                        cancel_callback();
                    }
                    return result::success | result::close | result::cancel_sound;
                }
                return result::success;
            case action::ok:
                pending=true;pressed_at=std::chrono::steady_clock::now();
                return result::success;
            case action::left:
                if(choices.empty() || (has_field && field_focused)) {
                    return result::success | result::error_rumble;
                }
                if(selected > 0) {
                    selected--;
                    return result::success | result::ok_sound;
                }
                return result::success | result::error_rumble;
            case action::right:
                if(choices.empty() || (has_field && field_focused)) {
                    return result::success | result::error_rumble;
                }
                if(selected + 1 < choices.size()) {
                    selected++;
                    return result::success | result::ok_sound;
                }
                return result::success | result::error_rumble;
            default:
                return result::success;
        }
    }
}
