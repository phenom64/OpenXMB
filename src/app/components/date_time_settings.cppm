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

#include "../../localization/shell_locale.hpp"
#include "openxmb/setup/model.hpp"
#include "openxmb/xmb/background.hpp"
#include "openxmb/xmb/earth_geometry.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:date_time_settings;

import auroreengine;
import glm;
import openxmb.config;
import openxmb.utils;
import :choice_overlay;
import :component;
import :dialog_chrome;
import :main;
import :message_overlay;
import :setup_controls;
import :xmb_presentation;

// Date and Time Settings, after the PS3's: Date and Time (set automatically
// or by hand), Time Zone, Daylight Saving Time, then the clock's formats.
// As in Initial Setup these set OpenXMB's clock only, never the computer's.
export namespace app::date_time {

using openxmb::setup::CivilTime;
using openxmb::setup::Zone;

[[nodiscard]] inline const std::vector<Zone>& zones() {
    static const auto list = openxmb::setup::time_zones();
    return list;
}

// The saved zone, or the one detected from the computer before any is saved.
[[nodiscard]] inline std::size_t zone_index() {
    const auto& list = zones();
    const auto saved = config::CONFIG.preference("system.timezone");
    if(!saved.empty())
        for(std::size_t i = 0; i < list.size(); ++i)
            if(list[i].id == saved) return i;
    static const std::size_t detected = [] {
        try {
            return openxmb::setup::detect_defaults(openxmb::setup::supported_languages(), zones()).zone_index;
        } catch(const std::exception&) { return std::size_t{0}; }
    }();
    return std::min(detected, list.size() - 1);
}
[[nodiscard]] inline const Zone& current_zone() { return zones()[zone_index()]; }

[[nodiscard]] inline bool automatic_clock() {
    return config::CONFIG.preference("system.clock.automatic", "On") != "Off";
}
// Daylight Saving, after the PS3's Standard / Daylight Saving: Automatic
// follows the zone's rules ("On"), Daylight Saving keeps the clock an hour
// ahead ("Summer") and Standard keeps winter time ("Off").
[[nodiscard]] inline std::string daylight_mode() {
    const auto mode = config::CONFIG.preference("system.timezone.daylight", "On");
    return mode == "Summer" || mode == "Off" ? mode : "On";
}
[[nodiscard]] inline bool automatic_daylight() { return daylight_mode() == "On"; }
[[nodiscard]] inline std::string daylight_label() {
    const auto mode = daylight_mode();
    return mode == "Summer" ? "Daylight Saving (Summer Time)" : mode == "Off" ? "Standard (Winter Time)" : "Automatic";
}
// The zone as the clock keeps it, an hour ahead when held at summer time.
[[nodiscard]] inline Zone clock_zone() {
    auto zone = current_zone();
    if(daylight_mode() == "Summer") zone.standard_minutes += 60;
    return zone;
}

// Writes the zone as Initial Setup does. A new zone follows its own daylight
// saving rules.
inline void store_zone(const Zone& zone, std::optional<std::string> daylight = std::nullopt) {
    auto& prefs = config::CONFIG.preferences;
    prefs["system.timezone"] = zone.id;
    prefs["system.timezone.cities"] = zone.cities;
    prefs["system.timezone.standard-minutes"] = std::to_string(zone.standard_minutes);
    prefs["system.timezone.daylight"] = daylight.value_or(zone.observes_daylight && zone.rules_available ? "On" : "Off");
    if(!prefs.contains("system.clock.automatic")) prefs["system.clock.automatic"] = "On";
}
// The clock only reads its settings once a zone is saved; settle on the
// detected one before changing any of them.
inline void ensure_zone_saved() {
    if(config::CONFIG.preference("system.timezone").empty()) store_zone(current_zone(), daylight_mode());
}

[[nodiscard]] inline std::chrono::seconds clock_offset() {
    return std::chrono::seconds{static_cast<std::int64_t>(
        std::clamp(config::CONFIG.number("system.clock.offset-seconds", 0), -6311433600.0, 6311433600.0))};
}
[[nodiscard]] inline CivilTime local_now() {
    auto now = openxmb::xmb::wall_clock_now();
    if(!automatic_clock()) now += clock_offset();
    return openxmb::setup::local_time(clock_zone(), now, automatic_daylight());
}

inline void set_automatic_clock() {
    ensure_zone_saved();
    config::CONFIG.preferences["system.clock.automatic"] = "On";
    config::CONFIG.preferences["system.clock.offset-seconds"] = "0";
    config::CONFIG.save_config();
}

inline void set_daylight(std::string_view label) {
    ensure_zone_saved();
    config::CONFIG.preferences["system.timezone.daylight"] =
        label == "Daylight Saving (Summer Time)" ? "Summer" : label == "Standard (Winter Time)" ? "Off" : "On";
    config::CONFIG.save_config();
}

// The value list of zones over the real Earth: the background fades to black
// and the Earth fades in, turned to the highlighted zone and lit as it is
// there now; it glides from place to place as the highlight moves.
inline void open_time_zone_list(shell* host) {
    const auto& list = zones();
    std::vector<std::string> labels;
    labels.reserve(list.size());
    for(const auto& zone : list) labels.push_back(zone.label());
    const auto focus = [host](unsigned index) {
        if(index < zones().size()) host->set_globe_focus(openxmb::xmb::zone_location(zones()[index].id));
    };
    const auto selected = static_cast<unsigned>(zone_index());
    focus(selected);
    host->emplace_overlay<choice_overlay>(
        std::move(labels), selected,
        [host](unsigned index) {
            host->set_globe_focus(std::nullopt);
            if(index >= zones().size()) return;
            store_zone(zones()[index]);
            config::CONFIG.save_config();
        },
        [host] { host->set_globe_focus(std::nullopt); },
        focus);
}

// Date and Time > Set Manually: the day, month, year, hour and minute on
// spinners, in the order Date Format sets. Left and Right move between them,
// Up and Down change one, Cross sets the clock and Circle leaves it alone.
class date_time_entry_overlay final : public message_overlay {
public:
    date_time_entry_overlay() : message_overlay("", ""), value_(local_now()) {
        const auto format = config::CONFIG.preference("date.format", "DD/MM/YYYY");
        if(format == "MM/DD/YYYY") order_ = {1, 0, 2, 3, 4};
        else if(format == "YYYY-MM-DD") order_ = {2, 1, 0, 3, 4};
        separator_ = format == "YYYY-MM-DD" ? "-" : "/";
    }

    result on_action(action a) override {
        error_.clear();
        switch(a) {
        case action::left: focus_ = (focus_ + 4) % 5; return result::success | result::ok_sound;
        case action::right: focus_ = (focus_ + 1) % 5; return result::success | result::ok_sound;
        case action::up:
        case action::down:
            value_ = openxmb::setup::adjust_segment(value_, order_[focus_], a == action::up ? 1 : -1);
            return result::success | result::ok_sound;
        case action::ok: return set();
        case action::cancel: return result::success | result::close | result::cancel_sound;
        default: return result::success;
        }
    }

    void render(auroreengine::gui_renderer& r, shell* xmb) override {
        namespace controls = setup_controls;
        xmb_canvas c(r);
        const float age = dialog_chrome::seconds_since(opened_);
        const float a = dialog_chrome::smooth01((age - 0.03F) / 0.15F);
        c.rect(0, 0, 1920, 1080, {0, 0, 0, dialog_chrome::shade_alpha(dialog_chrome::message_shade) * dialog_chrome::smooth01(age / 0.12F)});
        dialog_chrome::divider_frame(c, dialog_chrome::smooth01((age - 0.12F) / 0.13F));
        dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate("Set the date and time."),
                                            960, 430, dialog_chrome::prompt_size, a, 0.0F, true);

        // Fixed character cells keep the digits still as values change, as
        // on the Initial Setup date page.
        constexpr float size = 28, baseline = 549;
        const auto pieces = parts();
        const float em = size * static_cast<float>(config::CONFIG.textScale);
        const auto cell = [&](char ch) {
            const float tabular = (ch == '/' || ch == '-' ? 13.0F : ch == ':' ? 8.5F : ch == ' ' ? 12.0F : 17.0F) * em / size;
            return std::max(tabular, controls::width(c, std::string_view(&ch, 1), size, false));
        };
        const auto piece_width = [&](std::string_view piece) { float w = 0; for(const char ch : piece) w += cell(ch); return w; };
        float total = 0;
        for(const auto& piece : pieces) total += piece_width(piece);
        float x = 960 - total * 0.5F;
        for(std::size_t i = 0; i < pieces.size(); ++i) {
            const float w = piece_width(pieces[i]);
            const bool focused = i % 2 == 0 && i / 2 == focus_;
            if(focused) {
                controls::focus_glow(c, x, baseline, w, size, a);
                controls::spin_arrow(c, x + w * 0.5F, baseline - controls::cap_height(size) - 6.5F, true, a);
                controls::spin_arrow(c, x + w * 0.5F, baseline + 5.0F, false, a);
            }
            for(const char ch : pieces[i]) {
                const float cw = cell(ch);
                controls::text(c, std::string_view(&ch, 1), x + cw * 0.5F, baseline, size, focused, a, true, false);
                x += cw;
            }
        }
        if(!error_.empty())
            c.text(::openxmb::localization::shell_locale::translate(error_), 960, 640, 22, {1, 1, 1, a * 0.85F}, 0, true);
        xmb->render_message_footer(r, std::array{std::pair{action::ok, "Set"}, std::pair{action::cancel, "Back"}},
                                   dialog_chrome::smooth01(age / 0.12F));
    }

private:
    // Date pieces in display order, separators between; the time follows.
    [[nodiscard]] std::array<std::string, 9> parts() const {
        const auto segment = [this](int which) {
            switch(which) {
            case 0: return std::format("{:02}", value_.day);
            case 1: return std::format("{:02}", value_.month);
            case 2: return std::format("{:04}", value_.year);
            case 3: return std::format("{:02}", value_.hour);
            default: return std::format("{:02}", value_.minute);
            }
        };
        return {segment(order_[0]), separator_, segment(order_[1]), separator_, segment(order_[2]), " ",
                segment(order_[3]), ":", segment(order_[4])};
    }

    result set() {
        ensure_zone_saved();
        const auto instant = openxmb::setup::to_instant(clock_zone(), value_, automatic_daylight());
        if(!instant) {
            error_ = "This local time is skipped or repeated by daylight saving. Choose a different time or set Daylight Saving to Daylight Saving or Standard instead of Automatic.";
            return result::success | result::error_rumble;
        }
        const auto offset = std::chrono::duration_cast<std::chrono::seconds>(*instant - openxmb::xmb::wall_clock_now());
        config::CONFIG.preferences["system.clock.automatic"] = "Off";
        config::CONFIG.preferences["system.clock.offset-seconds"] = std::to_string(offset.count());
        config::CONFIG.save_config();
        return result::success | result::close | result::confirm_sound;
    }

    CivilTime value_;
    std::array<int, 5> order_{0, 1, 2, 3, 4};
    std::string separator_ = "/";
    std::size_t focus_ = 0;
    std::string error_;
    std::chrono::steady_clock::time_point opened_ = std::chrono::steady_clock::now();
};

} // namespace app::date_time
