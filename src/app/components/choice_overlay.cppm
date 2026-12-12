/* XMBShell, a console-like desktop shell
 * Copyright (C) 2025 - JCM
 *
 * This file (or substantial portions of it) is derived from XMBShell:
 *   https://github.com/JnCrMx/xmbshell
 *
 * Modified by Syndromatic Ltd for OpenXMB.
 * Portions Copyright (C) 2025 Syndromatic Ltd, Kavish Krishnakumar.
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

#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

export module openxmb.app:choice_overlay;

import auroreengine;
import sdl2;
import openxmb.utils;
import :component;
import glm;

namespace app {

export class choice_overlay : public component, public action_receiver {
    public:
        choice_overlay(std::vector<std::string> choices, unsigned int selection_index = 0,
            std::function<void(unsigned int)> confirm_callback = [](unsigned int){},
            std::function<void()> cancel_callback = [](){},
            std::function<void(unsigned int)> preview_callback = [](unsigned int){}
        );
        struct sub_menu {
            std::vector<std::string> items;
            unsigned int selected = 0;
            std::function<void(unsigned int)> on_select;
        };
        // Optional colour swatches to display next to each choice (same length as choices or empty)
        void set_colour_swatches(const std::vector<glm::vec3>& cols) { swatches = cols; }
        // Splits choices into an upper view-control group [0..split_index) and
        // lower item-action group [split_index..N), matching PS3 Game/MemCard Options.
        void set_group_split(std::size_t split_index) { group_split_ = split_index; }
        // Attaches a cascading 2nd-tier glass sub-panel to row `index`.
        void set_sub_menu(std::size_t index, sub_menu sub) { sub_menus_[index] = std::move(sub); }
        void set_item_disabled(std::size_t index, bool disabled) {
            if(disabled) disabled_items_[index] = true; else disabled_items_.erase(index);
        }
        // Attaches an input-device-aware shell button prompt next to row `index`
        // (automatically adapts between PlayStation, Xbox, and Keyboard icons).
        void set_item_button(std::size_t index, prompt_button btn) {
            item_buttons_[index] = btn;
        }
        // Baseline of the first option row in 1080p design units: 518 matches
        // Settings > Colour; the Users options list sat lower, at 559.
        void set_first_baseline(float y) { first_baseline = y; }
        void set_top_action(std::string label, float y = 390.0F / 1080.0F) {
            top_action = std::move(label);
            top_action_y = y;
        }
        // An options menu opened with Triangle is closed by Triangle again on
        // the PS3, exactly as Circle closes it. Value lists opened by Cross
        // keep Triangle inert.
        void set_close_on_options(bool enabled) { close_on_options = enabled; }
        [[nodiscard]] bool closes_on_options() const { return close_on_options; }
        void render(auroreengine::gui_renderer& renderer, class shell* xmb) override;
        result on_action(action action) override;

        [[nodiscard]] bool is_opaque() const override { return false; }
        [[nodiscard]] bool do_fade_in() const override { return false; }
        [[nodiscard]] bool do_fade_out() const override { return true; }
    private:
        using time_point = std::chrono::time_point<std::chrono::system_clock>;
        using steady_time_point = std::chrono::time_point<std::chrono::steady_clock>;

        std::vector<std::string> choices;
        std::function<void(unsigned int)> confirm_callback;
        std::function<void()> cancel_callback;
        std::function<void(unsigned int)> preview_callback;

        bool select_relative(action dir);

        unsigned int selection_index = 0;
        unsigned int last_selection_index = 0;
        time_point last_selection_time = std::chrono::system_clock::now();
        steady_time_point opened_time = std::chrono::steady_clock::now();

        constexpr static auto open_duration = std::chrono::milliseconds(250);
        constexpr static auto transition_duration = std::chrono::milliseconds(100);

        std::size_t first_visible = 0, text_scroll_line = 0, selected_page_lines = 1, selected_total_lines = 0;
        float wrapped_pixels = -1;
        std::string wrapped_font;
        std::vector<std::vector<std::string>> wrapped_choices;
        std::vector<float> row_heights;
        std::vector<glm::vec3> swatches;
        std::string top_action;
        float top_action_y = 390.0F / 1080.0F;
        float first_baseline = 518.0F;
        bool close_on_options = false;
        std::size_t group_split_ = 0;
        std::map<std::size_t, sub_menu> sub_menus_;
        std::map<std::size_t, bool> disabled_items_;
        std::map<std::size_t, prompt_button> item_buttons_;
        bool sub_open_ = false;
        std::size_t sub_parent_ = 0;
        unsigned int sub_selection_ = 0;
        float sub_visual_selection_ = 0.0F;
        steady_time_point sub_toggled_time_{};
        steady_time_point last_render_time_{};
};

}
