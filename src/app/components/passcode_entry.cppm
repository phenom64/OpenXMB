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
#include "openxmb/desktop/passcode.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

export module openxmb.app:passcode_entry;

import auroreengine;
import glm;
import openxmb.config;
import openxmb.utils;
import :component;
import :dialog_chrome;
import :main;
import :message_overlay;
import :user_information;
import :xmb_presentation;

export namespace app {

namespace passcode = openxmb::desktop::passcode;

[[nodiscard]] inline std::string stored_passcode() {
    return config::CONFIG.preference(std::string(passcode::preference), "");
}
[[nodiscard]] inline bool passcode_set() { return passcode::is_sealed(stored_passcode()); }
[[nodiscard]] inline bool sign_in_locked() {
    return passcode_set() && config::CONFIG.preference("security.signin.lock", "Off") == "On";
}

// Earlier builds kept the four digits in config.json as "security.pin".
// Seal them under the new key and drop the plain copy.
inline void migrate_legacy_passcode() {
    auto& prefs = config::CONFIG.preferences;
    const auto legacy = config::CONFIG.preference(std::string(passcode::legacy_preference), "");
    if(!prefs.contains(std::string(passcode::legacy_preference))) return;
    if(passcode::well_formed(legacy) && !passcode_set()) prefs[std::string(passcode::preference)] = passcode::seal(legacy);
    prefs.erase(std::string(passcode::legacy_preference));
    config::CONFIG.save_config();
}

// The passcode keypad: four masked digit boxes over a phone-style 3x4 pad,
// each key lettered like a T9 keypad. The D-pad moves between keys and Cross
// presses one; with a controller every digit is also a single press (see
// openxmb::desktop::passcode::QuickInput), shown on the key, and a keyboard
// types digits directly. Circle deletes, or backs out once nothing is typed.
//
// `submit` receives the four digits and returns an error message to show
// (the entry shakes and clears) or nullopt to accept and close.
class passcode_entry_overlay : public message_overlay, public event_receiver {
public:
    using submit_fn = std::function<std::optional<std::string>(const std::string&)>;

    passcode_entry_overlay(std::string prompt, submit_fn submit, std::function<void()> cancelled = {}, bool cancelable = true)
        : message_overlay("", ""), prompt_(std::move(prompt)), submit_(std::move(submit)),
          cancelled_(std::move(cancelled)), cancelable_(cancelable) {}

    result tick(shell*) override {
        if(!pending_ || dialog_chrome::seconds_since(pressed_at_) < 0.16F) return result::success;
        pending_ = false;
        const auto digits = std::exchange(digits_, std::string{});
        const auto outcome = submit_ ? submit_(digits) : std::nullopt;
        if(!outcome) return result::success | result::close | result::confirm_sound;
        error_ = *outcome;
        shake_at_ = std::chrono::steady_clock::now();
        return result::success | result::error_rumble;
    }

    result on_action(action a) override { return handle_action(a); }

    result on_event(const event& input) override {
        // Everything is swallowed: input never reaches what lies beneath,
        // which for the sign-in lock is the hidden XMB.
        if(const auto* button = input.get<events::controller_button_down>()) {
            if(const auto quick = quick_input(button->button)) return type(passcode::digit_for(*quick));
        }
        if(const auto* axis = input.get<events::joystick_axis>()) {
            if(axis->index == events::logical_joystick_index::right)
                if(const auto quick = flick_.update(axis->x, axis->y)) return type(passcode::digit_for(*quick));
            return result::success;
        }
        if(const auto* key = input.get<events::key_down>()) {
            if(const auto digit = key_digit(key->keycode)) return type(*digit);
            if(key->keycode == 42) return erase(); // Backspace
        }
        if(input.action != action::none) return handle_action(input.action);
        return result::success;
    }

    void render(auroreengine::gui_renderer& r, shell* xmb) override {
        xmb_canvas c(r);
        const float age = dialog_chrome::seconds_since(opened_);
        const float a = dialog_chrome::smooth01((age - 0.03F) / 0.15F);
        c.rect(0, 0, 1920, 1080, {0, 0, 0, dialog_chrome::shade_alpha(dialog_chrome::message_shade) * dialog_chrome::smooth01(age / 0.12F)});
        dialog_chrome::divider_frame(c, dialog_chrome::smooth01((age - 0.12F) / 0.13F));
        dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate(prompt_), 960, 292,
                                            dialog_chrome::prompt_size, a, 0.0F, true);
        render_boxes(c, a);
        if(!error_.empty())
            c.text(::openxmb::localization::shell_locale::translate(error_), 960, 430, 22, {1, 1, 1, a * 0.85F}, 0, true);
        render_pad(c, r, xmb, a);
        const auto back = digits_.empty() ? "Back" : "Delete";
        if(cancelable_ || !digits_.empty())
            xmb->render_message_footer(r, std::array{std::pair{action::ok, "Enter"}, std::pair{action::cancel, back}},
                                       dialog_chrome::smooth01(age / 0.12F));
        else
            xmb->render_message_footer(r, std::array{std::pair{action::ok, "Enter"}}, dialog_chrome::smooth01(age / 0.12F));
    }

private:
    // Keys in reading order; slot 9 (left of 0) is empty and slot 11 deletes.
    static constexpr int columns = 3, rows = 4, blank = 9, zero = 10, del = 11;
    static constexpr float key_w = 150.0F, key_h = 80.0F, key_gap = 14.0F, pad_top = 458.0F;

    [[nodiscard]] static int key_value(int slot) { return slot == zero ? 0 : slot + 1; }

    [[nodiscard]] static std::optional<passcode::QuickInput> quick_input(events::logical_controller_button button) {
        using B = events::logical_controller_button;
        using Q = passcode::QuickInput;
        switch(button) {
        case B::leftshoulder: return Q::l1;
        case B::rightshoulder: return Q::r1;
        case B::lefttrigger: return Q::l2;
        case B::righttrigger: return Q::r2;
        case B::y: return Q::triangle;
        case B::x: return Q::square;
        default: return std::nullopt;
        }
    }

    // SDL scancodes: 1-9 then 0 on the number row, and on the keypad.
    [[nodiscard]] static std::optional<int> key_digit(unsigned code) {
        if(code >= 30 && code <= 38) return static_cast<int>(code - 29);
        if(code == 39) return 0;
        if(code >= 89 && code <= 97) return static_cast<int>(code - 88);
        if(code == 98) return 0;
        return std::nullopt;
    }

    result type(int digit) {
        if(pending_ || digits_.size() >= passcode::length) return result::success;
        error_.clear();
        digits_.push_back(static_cast<char>('0' + digit));
        typed_at_ = std::chrono::steady_clock::now();
        if(digits_.size() == passcode::length) {pending_ = true;pressed_at_ = std::chrono::steady_clock::now();}
        return result::success | result::ok_sound;
    }

    result erase() {
        if(pending_) return result::success;
        if(digits_.empty()) return result::success | result::error_rumble;
        digits_.pop_back();
        return result::success | result::back_sound;
    }

    result move(int dx, int dy) {
        int column = focus_ % columns, row = focus_ / columns;
        column += dx; row += dy;
        if(column < 0 || column >= columns || row < 0 || row >= rows) return result::success | result::error_rumble;
        int next = row * columns + column;
        if(next == blank) {
            if(dx != 0) return result::success | result::error_rumble;
            next = zero;
        }
        focus_ = next;
        return result::success | result::ok_sound;
    }

    result handle_action(action a) {
        if(pending_) return result::success;
        switch(a) {
        case action::up: return move(0, -1);
        case action::down: return move(0, 1);
        case action::left: return move(-1, 0);
        case action::right: return move(1, 0);
        case action::ok:
            key_pressed_at_ = std::chrono::steady_clock::now();
            return focus_ == del ? erase() : type(key_value(focus_));
        case action::cancel:
            if(!digits_.empty()) return erase();
            if(!cancelable_) return result::success | result::error_rumble;
            if(cancelled_) cancelled_();
            return result::success | result::close | result::cancel_sound;
        default:
            return result::success;
        }
    }

    void render_boxes(const xmb_canvas& c, float a) const {
        constexpr float box_w = 58.0F, box_h = 66.0F, gap = 22.0F;
        const float total = box_w * static_cast<float>(passcode::length) + gap * static_cast<float>(passcode::length - 1);
        // A wrong passcode shakes the row for a third of a second.
        const float since = dialog_chrome::seconds_since(shake_at_);
        const float shake = shake_at_.time_since_epoch().count() != 0 && since < 0.35F
            ? 14.0F * std::sin(since * 55.0F) * (1.0F - since / 0.35F) : 0.0F;
        const float left = 960.0F - total * 0.5F + shake;
        for(std::size_t i = 0; i < passcode::length; ++i) {
            const float x = left + static_cast<float>(i) * (box_w + gap);
            const bool current = i == digits_.size() && !pending_;
            dialog_chrome::text_box(c, x, 336, box_w, box_h, {.focus = current ? 1.0F : 0.0F, .alpha = a});
            if(i < digits_.size()) {
                // The newest digit shows a moment before it is masked.
                const bool reveal = i + 1 == digits_.size() && dialog_chrome::seconds_since(typed_at_) < 0.6F;
                c.text(reveal ? std::string(1, digits_[i]) : std::string("*"), x + box_w * 0.5F, reveal ? 381.0F : 392.0F,
                       reveal ? 34.0F : 40.0F, {1, 1, 1, a}, 0, true);
            }
        }
    }

    void render_pad(const xmb_canvas& c, auroreengine::gui_renderer& r, shell* xmb, float a) const {
        const float pad_w = key_w * columns + key_gap * (columns - 1);
        const float left = 960.0F - pad_w * 0.5F;
        const auto family = xmb->get_controller_type();
        const bool controller = family != "keyboard" && family != "none";
        const float press = dialog_chrome::press_amount(key_pressed_at_);
        for(int slot = 0; slot < columns * rows; ++slot) {
            if(slot == blank) continue;
            const float x = left + static_cast<float>(slot % columns) * (key_w + key_gap);
            const float y = pad_top + static_cast<float>(slot / columns) * (key_h + key_gap);
            const bool focused = slot == focus_;
            const float breath = dialog_chrome::focus_breath();
            if(focused)
                c.glow(x, y, key_w, key_h, dialog_chrome::light(0.30F * (0.4F + 0.6F * breath) * (1.0F - press), a), 3.0F, 2.5F, 0.0F);
            dialog_chrome::button_body(c, x, y, key_w, key_h, (focused ? 1.0F : 0.55F) * (1.0F - (focused ? 0.35F * press : 0.0F)),
                                       focused ? 0.04F + 0.08F * breath : 0.0F, a);
            if(slot == del) {
                c.text("Delete", x + key_w * 0.5F, y + key_h * 0.5F + 9.0F, 24, {1, 1, 1, a}, 0, true);
                continue;
            }
            const int digit = key_value(slot);
            const auto letters = passcode::letters(digit);
            c.text(std::to_string(digit), x + key_w * 0.5F, y + (letters.empty() ? 52.0F : 44.0F), 36, {1, 1, 1, a}, 0, true);
            if(!letters.empty()) c.text(letters, x + key_w * 0.5F, y + 68.0F, 15, {1, 1, 1, a * 0.7F}, 0, true);
            if(controller) render_quick_glyph(c, r, xmb, x + 8.0F, y + 8.0F, passcode::input_for(digit), family == "xbox", a);
        }
    }

    // The quick-entry input for a key, in its top-left corner: the face
    // button artwork, a keycap for shoulders and triggers, and a small stick
    // with its knob pushed the way to flick it.
    static void render_quick_glyph(const xmb_canvas& c, auroreengine::gui_renderer& r, shell* xmb, float x, float y,
                                   passcode::QuickInput input, bool xbox, float a) {
        using Q = passcode::QuickInput;
        constexpr float size = 22.0F;
        const float alpha = a * 0.8F;
        if(input == Q::triangle || input == Q::square) {
            const auto act = input == Q::triangle ? action::options : action::extra;
            if(const auto* icon = xmb->get_button_icon(act); icon && icon->loaded) {
                c.image(*icon, x, y, size * xmb->get_button_aspect(act), size, {1, 1, 1, alpha});
                return;
            }
            auto label = xmb->get_button_label(act);
            if(label.empty()) label = input == Q::triangle ? "Y" : "X";
            xmb->render_keycap_fallback(r, c.ox + x * c.scale, c.oy + (y + size * 0.5F) * c.scale, size * c.scale, size * c.scale, label,
                                        13.0F * c.scale, alpha);
            return;
        }
        if(input == Q::l1 || input == Q::r1 || input == Q::l2 || input == Q::r2) {
            static constexpr std::array<std::string_view, 4> ps{"L1", "R1", "L2", "R2"}, xb{"LB", "RB", "LT", "RT"};
            const auto index = input == Q::l1 ? 0 : input == Q::r1 ? 1 : input == Q::l2 ? 2 : 3;
            const auto label = (xbox ? xb : ps)[static_cast<std::size_t>(index)];
            xmb->render_keycap_fallback(r, c.ox + x * c.scale, c.oy + (y + size * 0.5F) * c.scale, 32.0F * c.scale, size * c.scale, label,
                                        13.0F * c.scale, alpha);
            return;
        }
        const glm::vec2 push = input == Q::stick_left ? glm::vec2{-1, 0} : input == Q::stick_right ? glm::vec2{1, 0}
                             : input == Q::stick_up ? glm::vec2{0, -1} : glm::vec2{0, 1};
        c.shape(x, y, size, size, {1, 1, 1, 0.85F * alpha}, size * 0.5F, 0.9F, 0.0F);
        constexpr float knob = 9.0F;
        const float kx = x + (size - knob) * 0.5F + push.x * 5.0F, ky = y + (size - knob) * 0.5F + push.y * 5.0F;
        c.shape(kx, ky, knob, knob, {1, 1, 1, alpha}, knob * 0.5F);
        c.text(std::string_view("R"), x + size + 4.0F, y + 17.0F, 13, {1, 1, 1, alpha});
    }

    std::string prompt_;
    submit_fn submit_;
    std::function<void()> cancelled_;
    bool cancelable_;
    std::string digits_, error_;
    int focus_{0};
    bool pending_{};
    passcode::StickFlick flick_;
    std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()}, pressed_at_{}, typed_at_{}, shake_at_{}, key_pressed_at_{};
};

// Asks for the passcode, then runs `granted`. Without a passcode set there
// is nothing to ask and `granted` runs at once.
inline void require_passcode(shell* xmb, std::string prompt, std::function<void()> granted) {
    if(!passcode_set()) {
        if(granted) granted();
        return;
    }
    xmb->push_overlay(std::make_unique<passcode_entry_overlay>(std::move(prompt), [granted](const std::string& digits) -> std::optional<std::string> {
        if(!passcode::matches(stored_passcode(), digits)) return std::string("The passcode is incorrect.");
        if(granted) granted();
        return std::nullopt;
    }));
}

// New passcode, entered twice; `done` runs once it is saved.
inline void choose_new_passcode(shell* xmb, std::function<void()> done = {}) {
    xmb->push_overlay(std::make_unique<passcode_entry_overlay>("Enter a new passcode.", [xmb, done](const std::string& first) -> std::optional<std::string> {
        xmb->push_overlay(std::make_unique<passcode_entry_overlay>("Enter the new passcode again to confirm.",
            [first, done, xmb](const std::string& second) -> std::optional<std::string> {
                if(second != first) return std::string("The passcodes do not match.");
                config::CONFIG.preferences[std::string(passcode::preference)] = passcode::seal(first);
                config::CONFIG.save_config();
                xmb->emplace_overlay<message_overlay>("Change Passcode", "The passcode has been changed.");
                if(done) done();
                return std::nullopt;
            }));
        return std::nullopt;
    }));
}

// Security Settings > Change Passcode: the current passcode first, as on
// the PS3; with none set yet, straight to choosing one.
inline void change_passcode(shell* xmb) {
    if(!passcode_set()) {
        choose_new_passcode(xmb);
        return;
    }
    require_passcode(xmb, "Enter the current passcode.", [xmb] {
        xmb->emplace_overlay<message_overlay>("Change Passcode", "Change the passcode, or remove it?",
            std::vector<std::string>{"Change", "Remove"}, [xmb](unsigned index) {
                if(index == 0) {
                    choose_new_passcode(xmb);
                    return;
                }
                config::CONFIG.preferences.erase(std::string(passcode::preference));
                config::CONFIG.preferences["security.signin.lock"] = "Off";
                config::CONFIG.preferences["security.browser.lock"] = "Off";
                config::CONFIG.save_config();
                xmb->emplace_overlay<message_overlay>("Change Passcode", "The passcode has been removed.");
            });
    });
}

// The sign-in screen shown after the coldboot while the sign-in lock is on:
// the user's avatar with the name beside it; choosing it asks for the
// passcode. Nothing closes it but the right passcode.
// A plain opaque screen rather than a message: the background is not
// blurred until the keypad, a message, opens over it.
class sign_in_overlay final : public component, public event_receiver {
public:
    sign_in_overlay() = default;

    result tick(shell* xmb) override {
        icon_.load(*xmb->get_window()->loader);
        if(*granted_) return result::success | result::close;
        if(!pending_ || dialog_chrome::seconds_since(pressed_at_) < std::chrono::duration<float>(dialog_chrome::press_feedback).count())
            return result::success;
        pending_ = false;
        auto granted = granted_;
        xmb->push_overlay(std::make_unique<passcode_entry_overlay>("Enter the passcode to sign in.",
            [granted](const std::string& digits) -> std::optional<std::string> {
                if(!passcode::matches(stored_passcode(), digits)) return std::string("The passcode is incorrect.");
                *granted = true;
                return std::nullopt;
            }));
        return result::success | result::confirm_sound;
    }

    result on_event(const event& input) override { return handle(input.action); }

    void render(auroreengine::gui_renderer& r, shell* xmb) override {
        // It sits under the coldboot until that finishes, so its entrance
        // starts the first time it is actually drawn.
        if(!shown_) {shown_ = true;opened_ = std::chrono::steady_clock::now();}
        xmb_canvas c(r);
        const float age = dialog_chrome::seconds_since(opened_);
        const float a = dialog_chrome::smooth01((age - 0.05F) / 0.25F);
        dialog_chrome::divider_frame(c, dialog_chrome::smooth01((age - 0.15F) / 0.2F));
        const float press = dialog_chrome::press_amount(pressed_at_);
        // Avatar on the left of centre, the name to its right.
        constexpr float frame = 208.0F, icon = 113.0F, frame_x = 640.0F, frame_y = 436.0F;
        dialog_chrome::avatar_frame(c, frame_x, frame_y, frame, dialog_chrome::focus_breath() * (1.0F - 0.75F * press), a);
        icon_.draw(c, frame_x + (frame - icon) * 0.5F, frame_y + (frame - icon) * 0.5F, icon, user_icon_tints[user_icon_index()], a);
        c.text(user_display_name(::openxmb::localization::shell_locale::translate("User")), frame_x + frame + 36.0F, 552, 34, {1, 1, 1, a});
        xmb->render_message_footer(r, std::array{std::pair{action::ok, "Sign In"}}, dialog_chrome::smooth01(age / 0.2F));
    }

    // Whatever lies beneath (the XMB) stays hidden until signed in; it
    // fades away when the right passcode is entered.
    [[nodiscard]] bool is_opaque() const override { return true; }
    [[nodiscard]] bool do_fade_out() const override { return true; }
    [[nodiscard]] float fade_zoom() const override { return 1.0F; }

private:
    result handle(action a) {
        if(a == action::ok && !pending_) {
            pending_ = true;
            pressed_at_ = std::chrono::steady_clock::now();
            return result::success;
        }
        return result::success;
    }

    bool shown_{}, pending_{};
    std::shared_ptr<bool> granted_{std::make_shared<bool>(false)};
    user_icon_texture icon_;
    std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()}, pressed_at_{};
};

}
