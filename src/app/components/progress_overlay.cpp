/* XMBShell, a console-like desktop shell
 * Copyright (C) 2025 - JCM
 *
 * This file (or substantial portions of it) is derived from XMBShell:
 *   https://github.com/JnCrMx/xmbshell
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

#include <array>
#include <format>
#include <string_view>
#include <utility>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

module openxmb.app;
import :progress_overlay;

import :message_overlay;
import :dialog_chrome;
import :main;
import :xmb_presentation;

import auroreengine;
import glm;
import spdlog;

namespace app {
    progress_overlay::progress_overlay(std::string title, std::unique_ptr<progress_item>&& item, bool show_progress)
        : title(std::move(title)), item(std::move(item)), show_progress(show_progress)
    {
        auto status = this->item->init(status_message);
        if(status == progress_item::status::error) {
            failed = true;
        } else if(status == progress_item::status::success) {
            done = true;
        }
    }

    result progress_overlay::tick(shell* xmb) {
        auto status = item->progress(progress, status_message);
        if(status == progress_item::status::error) {
            failed = true;
        } else if(status == progress_item::status::success) {
            done = true;
        }

        if(failed) {
            spdlog::error("Progress failed: \"{}\"", status_message);
            if(!status_message.empty()) {
                xmb->emplace_overlay<message_overlay>(title, status_message, std::vector<std::string>{"OK"});
            }
            return result::failure | result::close;
        }
        if(done) {
            spdlog::info("Progress done: \"{}\"", status_message);
            if(!status_message.empty()) {
                xmb->emplace_overlay<message_overlay>(title, status_message, std::vector<std::string>{"OK"});
            }
            return result::success | result::close;
        }
        return result::success;
    }

    void progress_overlay::render(auroreengine::gui_renderer& renderer, shell* xmb) {
        const xmb_canvas c(renderer);
        c.rect(0,0,1920,1080,{0,0,0,0.2F});
        dialog_chrome::divider_frame(c,1);
        c.text(title,180,171,35);
        // Multi-line status sits above the bar, its last line where the
        // shared block puts a single status line.
        std::vector<std::string_view> lines;
        for(const auto line:std::views::split(std::string_view(status_message),'\n')) lines.emplace_back(line);
        constexpr float line_pitch=34.0F;
        for(std::size_t i=0;i+1<lines.size();++i)
            c.text(lines[i],960,dialog_chrome::progress_y-dialog_chrome::progress_status_gap-line_pitch*static_cast<float>(lines.size()-1-i),24,{1,1,1,1},0,true);
        const std::string_view status=lines.empty()?std::string_view{}:lines.back();
        if(show_progress) {
            dialog_chrome::progress_block(c,status,progress<0?std::nullopt:std::optional<float>(static_cast<float>(progress)),{},1);
        } else if(!status.empty()) {
            c.text(status,960,dialog_chrome::progress_y-dialog_chrome::progress_status_gap,24,{1,1,1,1},0,true);
        }
        xmb->render_message_footer(renderer,std::array{std::pair{action::cancel,"Back"}},1);
    }

    result progress_overlay::on_action(action action) {
        switch(action) {
            case action::cancel:
                return item->cancel(status_message) ? result::success | result::close : result::unsupported | result::error_rumble;
            default:
                return result::unsupported;
        }
    }
}
