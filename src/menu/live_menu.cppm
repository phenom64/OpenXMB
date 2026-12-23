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
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:live_menu;
import :menu_base;
import :menu_utils;
import auroreengine;
import openxmb.config;
import openxmb.utils;

// A nested XMB list whose rows are rebuilt from live data. Folder-like tools
// (Emulation, Disc Media, Local Profiles, Game Library...) open with Cross and
// slide in exactly like a Photo folder or Music album, instead of drawing their
// own full-screen panel.
export namespace menu {

// Icons are shared by path for the lifetime of the tool tree, so rebuilding
// rows never frees a texture that a frame or a transition snapshot still uses.
class icon_cache {
public:
    struct icons {
        std::shared_ptr<auroreengine::texture> colour;
        std::shared_ptr<auroreengine::texture> glass;
    };
    explicit icon_cache(auroreengine::resource_loader& loader) : loader_(loader) {}
    const icons& get(const std::filesystem::path& requested) {
        auto& slot = cache_[requested];
        if(slot.colour) return slot;
        std::filesystem::path path = requested;
        std::error_code error;
        // Absolute image files (avatars, game icons) are used as they are;
        // theme icons resolve through the active icon pack.
        if(!path.is_absolute() || !std::filesystem::is_regular_file(path, error) || error)
            path = icon_or_fallback(config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons" / requested));
        slot.colour = std::make_shared<auroreengine::texture>(loader_.make_texture());
        loader_.loadTexture(slot.colour.get(), path);
        if(const auto normal = xmb_web_normal_map_for_icon(path)) {
            slot.glass = std::make_shared<auroreengine::texture>(loader_.make_texture(auroreengine::texture_encoding::linear));
            loader_.loadTexture(slot.glass.get(), *normal);
        }
        return slot;
    }
private:
    auroreengine::resource_loader& loader_;
    std::map<std::filesystem::path, icons> cache_;
};

// State shared by every list of one tool: icons, and a generation counter that
// any row can bump to have every list of the tool rebuild from fresh data.
struct live_tree {
    explicit live_tree(auroreengine::resource_loader& loader) : icons(loader) {}
    icon_cache icons;
    std::uint64_t generation = 1;
    void refresh() { ++generation; }
};

struct live_row {
    std::string title;
    std::string detail;
    std::filesystem::path icon{"theme/icon_setting_item.png"};
    std::filesystem::path badge{};
    // Cross, Triangle and the other actions on a plain row (and Triangle on a folder row).
    std::function<result(action)> act;
    // A non-empty builder makes the row a nested list that opens with Cross.
    std::function<std::vector<live_row>()> children;
    // Any other nested menu (e.g. a folder) opened with Cross.
    std::function<std::unique_ptr<menu>()> nested;
    bool keep_colour = false;
    bool has_options = false;

    static live_row action(std::string title, std::string detail, std::filesystem::path icon,
                           std::function<void()> on_ok) {
        live_row row{std::move(title), std::move(detail), std::move(icon)};
        row.act = [on_ok = std::move(on_ok)](::action input) {
            if(input != ::action::ok) return result::unsupported;
            if(on_ok) on_ok();
            return result::success;
        };
        return row;
    }
    static live_row folder(std::string title, std::string detail, std::filesystem::path icon,
                           std::function<std::vector<live_row>()> rows) {
        live_row row{std::move(title), std::move(detail), std::move(icon)};
        row.children = std::move(rows);
        return row;
    }
};

class live_entry final : public menu_entry {
public:
    live_entry(std::string name, std::string description, icon_cache::icons icons,
               std::function<result(action)> act, bool keep_colour,
               std::shared_ptr<auroreengine::texture> badge = nullptr, bool has_options = false)
        : name_(std::move(name)), description_(std::move(description)), icons_(std::move(icons)),
          act_(std::move(act)), keep_colour_(keep_colour), badge_(std::move(badge)), has_options_(has_options) {}
    std::string_view get_name() const override { return name_; }
    std::string_view get_description() const override { return description_; }
    const auroreengine::texture& get_icon() const override { return *icons_.colour; }
    const auroreengine::texture* get_glass_icon() const override { return icons_.glass.get(); }
    const auroreengine::texture* get_badge_icon() const override { return badge_.get(); }
    bool preserve_icon_colour() const override { return keep_colour_; }
    [[nodiscard]] bool has_options() const { return has_options_; }
    result activate(action input) override { return act_ ? act_(input) : result::unsupported; }
private:
    std::string name_, description_;
    icon_cache::icons icons_;
    std::function<result(action)> act_;
    bool keep_colour_;
    std::shared_ptr<auroreengine::texture> badge_;
    bool has_options_;
};

// Forwards to another nested menu (a folder, for instance) and records whether
// it is on screen, so its parent never rebuilds underneath it.
class tracked_menu final : public menu {
public:
    explicit tracked_menu(std::unique_ptr<menu> body) : body_(std::move(body)) {}
    std::string_view get_name() const override { return body_->get_name(); }
    std::string_view get_description() const override { return body_->get_description(); }
    const auroreengine::texture& get_icon() const override { return body_->get_icon(); }
    const auroreengine::texture* get_glass_icon() const override { return body_->get_glass_icon(); }
    bool preserve_icon_colour() const override { return body_->preserve_icon_colour(); }
    void prepare_icons() override { body_->prepare_icons(); }
    unsigned int get_submenus_count() const override { return body_->get_submenus_count(); }
    unsigned int get_selected_submenu() const override { return body_->get_selected_submenu(); }
    void select_submenu(unsigned int index) override { body_->select_submenu(index); }
    menu_entry& get_submenu(unsigned int index) const override { return body_->get_submenu(index); }
    void on_open() override { open_ = true; body_->on_open(); }
    void on_close() override { open_ = false; body_->on_close(); }
    void get_button_actions(std::vector<std::pair<action, std::string>>& actions) override { body_->get_button_actions(actions); }
    result activate(action input) override { return body_->activate(input); }
    [[nodiscard]] bool is_open() const { return open_; }
private:
    std::unique_ptr<menu> body_;
    bool open_ = false;
};

class live_menu final : public menu {
public:
    using builder = std::function<std::vector<live_row>()>;
    live_menu(std::string name, std::string description, icon_cache::icons icons,
              std::shared_ptr<live_tree> tree, builder build, bool keep_colour = false,
              std::function<void()> closed = {}, std::function<result(action)> unopened_act = {},
              std::shared_ptr<auroreengine::texture> badge = nullptr, bool has_options = false)
        : name_(std::move(name)), description_(std::move(description)), icons_(std::move(icons)),
          tree_(std::move(tree)), build_(std::move(build)), keep_colour_(keep_colour),
          closed_(std::move(closed)), unopened_act_(std::move(unopened_act)),
          badge_(std::move(badge)), has_options_(has_options) {}
    // A tool's top-level row, created while the XMB columns are built.
    static std::unique_ptr<live_menu> root(std::string name, std::filesystem::path icon,
                                           std::shared_ptr<live_tree> tree, builder build,
                                           std::string description = {}, std::function<void()> closed = {}) {
        auto icons = tree->icons.get(icon);
        return std::make_unique<live_menu>(std::move(name), std::move(description), std::move(icons),
                                           std::move(tree), std::move(build), false, std::move(closed));
    }

    std::string_view get_name() const override { return name_; }
    std::string_view get_description() const override { return description_; }
    const auroreengine::texture& get_icon() const override { return *icons_.colour; }
    const auroreengine::texture* get_glass_icon() const override { return icons_.glass.get(); }
    const auroreengine::texture* get_badge_icon() const override { return badge_.get(); }
    bool preserve_icon_colour() const override { return keep_colour_; }

    unsigned int get_submenus_count() const override { sync(); return static_cast<unsigned int>(entries_.size()); }
    unsigned int get_selected_submenu() const override { sync(); return selected_; }
    void select_submenu(unsigned int index) override { selected_ = index; }
    menu_entry& get_submenu(unsigned int index) const override { sync(); return *entries_.at(index); }

    void on_open() override { open_ = true; built_ = 0; sync(); }
    void prepare_icons() override {
        for(auto& entry : entries_) if(auto* nested = dynamic_cast<menu*>(entry.get())) nested->prepare_icons();
    }
    void on_close() override {
        open_ = false;
        if(closed_) closed_();
    }
    void get_button_actions(std::vector<std::pair<action, std::string>>& actions) override {
        if(!open_) {
            if(has_options_ || unopened_act_) actions.emplace_back(action::options, "Options");
            return;
        }
        sync();
        if(selected_ >= entries_.size()) return;
        auto* entry = entries_[selected_].get();
        if(auto* child_menu = dynamic_cast<menu*>(entry)) {
            child_menu->get_button_actions(actions);
        } else if(auto* plain = dynamic_cast<live_entry*>(entry); plain && plain->has_options()) {
            actions.emplace_back(action::options, "Options");
        }
    }
    result activate(action input) override {
        if(!open_) {
            if(input == action::ok) return result::submenu;
            if(unopened_act_) return unopened_act_(input);
            return result::unsupported;
        }
        sync();
        if(selected_ >= entries_.size()) return result::unsupported;
        auto* entry = entries_[selected_].get();
        const auto outcome = entry->activate(input);
        // A plain row may have changed what this tool shows. A nested list
        // keeps its rows until it is opened.
        if(!dynamic_cast<menu*>(entry)) tree_->refresh();
        return outcome;
    }
    [[nodiscard]] const std::shared_ptr<live_tree>& tree() const { return tree_; }

private:
    bool child_open() const {
        for(const auto* child : children_) if(child->open_) return true;
        for(const auto* child : nested_) if(child->is_open()) return true;
        return false;
    }
    // Rows are rebuilt only while no nested list of this one is on screen, so
    // the main menu's submenu stack never holds a destroyed menu.
    void sync() const {
        if(built_ == tree_->generation || child_open() || !build_) return;
        built_ = tree_->generation;
        std::string focused;
        if(selected_ < entries_.size()) focused = std::string(entries_[selected_]->get_name());
        // The previous generation stays alive until the next rebuild: a list
        // that is sliding out still has its on_close() call pending.
        retired_ = std::move(entries_);
        entries_.clear();
        children_.clear();
        nested_.clear();
        for(auto& row : build_()) {
            auto icons = tree_->icons.get(row.icon);
            std::shared_ptr<auroreengine::texture> badge;
            if(!row.badge.empty()) badge = tree_->icons.get(row.badge).colour;
            if(row.children) {
                const bool opts = row.has_options || static_cast<bool>(row.act);
                auto child = std::make_unique<live_menu>(row.title, row.detail, std::move(icons), tree_,
                                                         std::move(row.children), row.keep_colour, std::function<void()>{},
                                                         std::move(row.act), std::move(badge), opts);
                children_.push_back(child.get());
                entries_.push_back(std::move(child));
            } else if(row.nested) {
                if(auto body = row.nested()) {
                    auto nested = std::make_unique<tracked_menu>(std::move(body));
                    nested_.push_back(nested.get());
                    entries_.push_back(std::move(nested));
                }
            } else {
                entries_.push_back(std::make_unique<live_entry>(row.title, row.detail, std::move(icons),
                                                                std::move(row.act), row.keep_colour,
                                                                std::move(badge), row.has_options));
            }
        }
        const auto same = std::ranges::find_if(entries_, [&](const auto& entry) { return entry->get_name() == focused; });
        if(same != entries_.end()) selected_ = static_cast<unsigned int>(same - entries_.begin());
        if(selected_ >= entries_.size()) selected_ = entries_.empty() ? 0 : static_cast<unsigned int>(entries_.size() - 1);
    }

    std::string name_, description_;
    icon_cache::icons icons_;
    std::shared_ptr<live_tree> tree_;
    builder build_;
    bool keep_colour_;
    std::function<void()> closed_;
    std::function<result(action)> unopened_act_;
    std::shared_ptr<auroreengine::texture> badge_;
    bool has_options_ = false;
    bool open_ = false;
    mutable std::uint64_t built_ = 0;
    mutable unsigned int selected_ = 0;
    mutable std::vector<std::unique_ptr<menu_entry>> entries_, retired_;
    mutable std::vector<live_menu*> children_;
    mutable std::vector<tracked_menu*> nested_;
};

}
