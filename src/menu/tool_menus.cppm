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

#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/runners.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "openxmb/integrations/disc.hpp"
#include "../localization/shell_locale.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:tool_menus;
import :menu_base;
import :menu_utils;
import :live_menu;
import :main;
import :choice_overlay;
import :message_overlay;
import :text_entry;
import :files_menu;
import auroreengine;
import openxmb.config;
import openxmb.utils;

// The desktop tools as nested XMB lists. Every list opens with Cross and slides
// in like a Photo folder; values are changed through the same Cross value list,
// on-screen keyboard and Yes/No dialogs as the System Settings rows.
namespace menu::tools {
namespace desktop = openxmb::desktop;
namespace integrations = openxmb::integrations;
namespace fs = std::filesystem;
using tree_ptr = std::shared_ptr<live_tree>;

namespace {
std::string tr(std::string_view value) { return openxmb::localization::shell_locale::translate(value); }
std::string text_of(const fs::path& path) { const auto value = path.u8string(); return {value.begin(), value.end()}; }
fs::path path_of(const std::string& text) { return fs::u8path(text); }
std::string on_off(bool value) { return tr(value ? "On" : "Off"); }

void notice(app::shell* shell, std::string title, std::string text) {
    shell->emplace_overlay<app::message_overlay>(std::move(title), std::move(text), std::vector<std::string>{"OK"});
}
// Runs a change and rebuilds the tool's lists; a failure is shown as a dialog.
void attempt(app::shell* shell, const tree_ptr& tree, const std::function<void()>& change) {
    try { change(); } catch(const std::exception& error) { notice(shell, tr("Error"), error.what()); }
    tree->refresh();
}
void ask(app::shell* shell, tree_ptr tree, std::string title, std::string initial, std::function<void(std::string)> accept) {
    shell->emplace_overlay<app::text_entry_overlay>(std::move(title), std::move(initial),
        [shell, tree, accept = std::move(accept)](std::string value) { attempt(shell, tree, [&] { accept(std::move(value)); }); });
}
void confirm(app::shell* shell, tree_ptr tree, std::string title, std::string text, std::function<void()> accept) {
    shell->emplace_overlay<app::message_overlay>(std::move(title), std::move(text), std::vector<std::string>{"No", "Yes"},
        [shell, tree, accept = std::move(accept)](unsigned index) { if(index == 1) attempt(shell, tree, accept); });
}
// The value list opened by Cross, as for Settings > Theme Settings > Colour.
void choose(app::shell* shell, tree_ptr tree, std::vector<std::string> values, unsigned selected, std::function<void(unsigned)> accept) {
    shell->emplace_overlay<app::choice_overlay>(std::move(values), selected,
        [shell, tree, accept = std::move(accept)](unsigned index) { attempt(shell, tree, [&] { accept(index); }); });
}
live_row value_row(app::shell* shell, tree_ptr tree, std::string title, std::string value, std::string keyboard_title,
                   std::function<void(std::string)> accept, fs::path icon = "theme/icon_setting_item.png") {
    auto row = live_row::action(title, value.empty() ? std::string{} : value, std::move(icon), {});
    row.act = [shell, tree, keyboard_title = std::move(keyboard_title), value, accept = std::move(accept)](action input) {
        if(input != action::ok) return result::unsupported;
        ask(shell, tree, keyboard_title, value, accept);
        return result::success;
    };
    return row;
}
fs::path image_or(const fs::path& image, fs::path fallback) {
    std::error_code error;
    return !image.empty() && fs::is_regular_file(image, error) && !error ? image : std::move(fallback);
}
// A list whose data could not be read shows why, instead of disappearing.
std::vector<live_row> guarded(const std::function<std::vector<live_row>()>& build) {
    try { return build(); }
    catch(const std::exception& error) {
        return {live_row::action(tr("Unavailable"), error.what(), "theme/icon_setting_item.png", {})};
    }
}
template<typename T> T find_by_id(const std::vector<T>& values, const std::string& id) {
    for(const auto& value : values) if(value.id == id) return value;
    throw std::runtime_error(tr("This item no longer exists."));
}
desktop::GameDiscoveryOptions discovery_options() {
    desktop::GameDiscoveryOptions options;
    options.rpcs3_executable = fs::u8path(config::CONFIG.preference("runner.rpcs3.path"));
    return options;
}
} // namespace

// ---------------------------------------------------------------- Emulation
export std::unique_ptr<menu> emulation(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    struct state { integrations::Preferences preferences; std::vector<fs::path> cores; std::int64_t process{-1}; bool scanned{}; };
    static state current;
    auto tree = std::make_shared<live_tree>(loader);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree] {
        auto& s = current;
        if(!s.scanned) {
            s.preferences = integrations::load_preferences();
            s.cores = integrations::discover_libretro_cores();
            if(s.preferences.core.empty() && !s.cores.empty()) s.preferences.core = s.cores.front();
            s.scanned = true;
        }
        if(s.process > 0 && integrations::process_exit_status(s.process)) s.process = -1;
        const auto save = [] { if(const auto saved = integrations::save_preferences(current.preferences); !saved) throw std::runtime_error(saved.message); };
        std::vector<live_row> rows;
        auto core = live_row::action(tr("Core"), s.preferences.core.empty() ? tr("Not Selected") : text_of(s.preferences.core.filename()), "theme/icon_game_setting.png", {});
        core.act = [shell, tree, save](action input) {
            if(input != action::ok) return result::unsupported;
            auto& s = current;
            if(s.cores.empty()) { notice(shell, tr("Core"), tr("No libretro cores were found. Download one from a game's options, or install cores with RetroArch.")); return result::success; }
            std::vector<std::string> names;
            for(const auto& path : s.cores) names.push_back(text_of(path.filename()));
            const auto found = std::ranges::find(s.cores, s.preferences.core);
            choose(shell, tree, std::move(names), found == s.cores.end() ? 0U : static_cast<unsigned>(found - s.cores.begin()),
                [save](unsigned index) { current.preferences.core = current.cores.at(index); save(); });
            return result::success;
        };
        rows.push_back(std::move(core));
        rows.push_back(value_row(shell, tree, tr("Game Content"), s.preferences.content.empty() ? tr("None") : text_of(s.preferences.content.filename()),
            "Game content file (leave empty for cores that need none)", [save](std::string value) { current.preferences.content = path_of(value); save(); },
            "theme/icon_gamedata.png"));
        if(s.process > 0) {
            rows.push_back(live_row::action(tr("Stop"), tr("The core is running in its own window."), "actions/quit_session.png", [shell] {
                const auto stopped = integrations::stop_process(current.process);
                if(!stopped) notice(shell, tr("Emulation"), stopped.message);
                current.process = -1;
            }));
        } else {
            rows.push_back(live_row::action(tr("Start"), tr("Keyboard: arrow keys, Z X A S. F5 saves, F8 loads."), "theme/icon_game.png", [shell] {
                const auto launched = integrations::launch_libretro(current.preferences.core, current.preferences.content);
                if(launched) current.process = launched.process_id;
                else notice(shell, tr("Emulation"), launched.message);
            }));
        }
        rows.push_back(live_row::action(tr("Refresh Installed Cores"), std::to_string(s.cores.size()) + " " + tr("cores found"), "theme/icon_update.png", [] {
            current.cores = integrations::discover_libretro_cores();
        }));
        return rows;
    }, {}, [tree] { tree->refresh(); });
}

// ---------------------------------------------------------------- Disc Media
export std::unique_ptr<menu> discs(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    struct state { std::vector<integrations::DiscInfo> found; bool stale{true}; std::vector<std::int64_t> players; };
    static state current;
    auto tree = std::make_shared<live_tree>(loader);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree] {
        auto& s = current;
        if(s.stale) { s.found = integrations::discover_discs(); s.stale = false; }
        std::vector<live_row> rows;
        for(const auto& disc : s.found) {
            const auto kind = disc.kind;
            const fs::path disc_icon = kind == integrations::DiscKind::audio_cd ? "theme/icon_music.png" : "theme/icon_video.png";
            rows.push_back(live_row::action(disc.label.empty() ? std::string(integrations::disc_kind_name(kind)) : disc.label,
                std::string(integrations::disc_kind_name(kind)), disc_icon, [shell, disc] {
                    const auto launched = integrations::play_disc(disc);
                    if(launched) current.players.push_back(launched.process_id);
                    else notice(shell, tr("Disc Media"), launched.message);
                }));
        }
        if(rows.empty()) rows.push_back(live_row::action(tr("No Disc"), tr("No audio CD, DVD or Blu-ray was found."), "theme/icon_bdvd_setting.png", {}));
        rows.push_back(live_row::action(tr("Refresh"), tr("Look for discs again."), "theme/icon_update.png", [] { current.stale = true; }));
        rows.push_back(value_row(shell, tree, tr("Open Disc Folder or Device"), {}, "Mounted disc folder or device",
            [](std::string value) {
                auto disc = integrations::probe_disc(path_of(value));
                if(disc.kind == integrations::DiscKind::absent || disc.kind == integrations::DiscKind::data)
                    throw std::runtime_error(tr("No playable disc structure was found at that location."));
                current.found = {std::move(disc)};
            }, "theme/icon_bdvd_setting.png"));
        return rows;
    }, {}, [tree] { current.stale = true; tree->refresh(); });
}

// ---------------------------------------------------------------- System Tools
export std::unique_ptr<menu> system_tools(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    auto tree = std::make_shared<live_tree>(loader);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree] {
        std::vector<live_row> rows;
        rows.push_back(live_row::action(tr("Take Screenshot"), tr("Saves a picture of the desktop."), "actions/screenshot.png", [shell] {
            const auto now = std::chrono::system_clock::now().time_since_epoch();
            const auto file = integrations::user_data_directory() / "screenshots" /
                ("OpenXMB-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()) + ".png");
            notice(shell, tr("Take Screenshot"), integrations::capture_screenshot(file).message);
        }));
        const bool autostart = integrations::autostart_enabled();
        auto login = live_row::action(tr("Start at Login"), on_off(autostart), "theme/icon_system_setting.png", {});
        login.act = [shell, tree, autostart](action input) {
            if(input != action::ok) return result::unsupported;
            choose(shell, tree, {tr("On"), tr("Off")}, autostart ? 0U : 1U, [](unsigned index) {
                const auto changed = integrations::set_autostart(index == 0, integrations::executable_path());
                if(!changed) throw std::runtime_error(changed.message);
            });
            return result::success;
        };
        rows.push_back(std::move(login));
        return rows;
    });
}

// ---------------------------------------------------------------- Local Profiles
export std::unique_ptr<menu> profiles(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    auto tree = std::make_shared<live_tree>(loader);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree] { return guarded([&] {
        desktop::Library library;
        std::vector<live_row> rows;
        rows.push_back(live_row::action(tr("Create New User"), {}, "theme/icon_newuser.png", [shell, tree] {
            ask(shell, tree, "User Name", tr("New User"), [](std::string value) {
                desktop::Library library;
                fs::path baseline;
                if(const auto* configured = std::getenv("OPENXMB_CONFIG"); configured && *configured) baseline = configured;
                if(baseline.empty()) baseline = library.config_path(library.active_profile().id);
                static_cast<void>(library.create_profile(std::move(value), baseline));
            });
        }));
        const auto active = library.active_profile().id;
        for(const auto& profile : library.profiles()) {
            auto row = live_row::folder(profile.name, profile.id == active ? tr("Current User") : std::string{},
                image_or(profile.avatar, "theme/icon_user.png"), [shell, tree, id = profile.id] { return guarded([&] {
                desktop::Library library;
                const auto profile = find_by_id(library.profiles(), id);
                std::vector<live_row> rows;
                if(library.active_profile().id != id)
                    rows.push_back(live_row::action(tr("Switch to This User"), {}, "theme/icon_user.png", [shell, id] {
                        desktop::Library library;
                        shell->switch_profile(library.switch_profile(id));
                    }));
                rows.push_back(value_row(shell, tree, tr("User Name"), profile.name, "User Name", [id](std::string value) {
                    desktop::Library library; auto p = find_by_id(library.profiles(), id); p.name = std::move(value); library.update_profile(p);
                }));
                rows.push_back(value_row(shell, tree, tr("Avatar Image"), text_of(profile.avatar.filename()), "Avatar image file", [id](std::string value) {
                    desktop::Library library; auto p = find_by_id(library.profiles(), id); p.avatar = path_of(value); library.update_profile(p);
                }));
                rows.push_back(live_row::action(tr("Delete"), tr("The user's data is archived. One user is always kept."), "theme/icon_setting_item.png", [shell, tree, id] {
                    confirm(shell, tree, tr("Delete"), tr("Delete this user? Their data will be archived."), [shell, id] {
                        desktop::Library library;
                        const bool was_active = library.active_profile().id == id;
                        library.remove_profile(id);
                        shell->leave_submenu();
                        if(was_active) shell->switch_profile(library.config_path(library.active_profile().id));
                    });
                }));
                return rows;
            }); });
            row.keep_colour = !profile.avatar.empty();
            rows.push_back(std::move(row));
        }
        return rows;
    }); });
}

// ---------------------------------------------------------------- Custom Sections
export std::unique_ptr<menu> custom_sections(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    auto tree = std::make_shared<live_tree>(loader);
    auto changed = std::make_shared<bool>(false);
    auto* resources = &loader;
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree, changed, resources] { return guarded([&] {
        desktop::Library library;
        std::vector<live_row> rows;
        rows.push_back(live_row::action(tr("Add Section"), tr("A new category for one of your folders."), "icon_files_folder.png", [shell, tree, changed] {
            ask(shell, tree, "Section Name", tr("My Section"), [shell, tree, changed](std::string title) {
                ask(shell, tree, "Section folder", {}, [changed, title](std::string folder) {
                    desktop::CustomSection section; section.title = title; section.folder = path_of(folder);
                    desktop::Library{}.save_section(section); *changed = true;
                });
            });
        }));
        for(const auto& section : library.custom_sections()) {
            const auto id = section.id;
            auto row = live_row::folder(section.title, text_of(section.folder), image_or(section.icon, "icon_files_folder.png"),
                [shell, tree, changed, id, resources] { return guarded([&] {
                    const auto section = find_by_id(desktop::Library{}.custom_sections(), id);
                    const auto edit = [id, changed](auto set) { return [id, changed, set](std::string value) {
                        desktop::Library library; auto s = find_by_id(library.custom_sections(), id); set(s, std::move(value)); library.save_section(s); *changed = true;
                    }; };
                    std::vector<live_row> rows;
                    live_row open{tr("Open"), text_of(section.folder), "icon_files_folder.png"};
                    open.nested = [shell, section, resources]() -> std::unique_ptr<menu> {
                        return make_simple<files_menu>(section.title, section.icon.empty() ? config::CONFIG.asset_directory / "icons/icon_files_folder.png" : section.icon,
                            *resources, shell, section.folder, *resources, files_menu_profile::generic);
                    };
                    rows.push_back(std::move(open));
                    rows.push_back(value_row(shell, tree, tr("Name"), section.title, "Section Name", edit([](auto& s, std::string v) { s.title = std::move(v); })));
                    rows.push_back(value_row(shell, tree, tr("Folder"), text_of(section.folder), "Section folder", edit([](auto& s, std::string v) { s.folder = path_of(v); })));
                    rows.push_back(value_row(shell, tree, tr("Icon"), text_of(section.icon.filename()), "Section icon image file", edit([](auto& s, std::string v) { s.icon = path_of(v); })));
                    rows.push_back(live_row::action(tr("Delete"), tr("The folder and its files are kept."), "theme/icon_setting_item.png", [shell, tree, id, changed] {
                        confirm(shell, tree, tr("Delete"), tr("Delete this section? The folder and its files are kept."), [shell, id, changed] {
                            desktop::Library{}.remove_section(id); *changed = true; shell->leave_submenu();
                        });
                    }));
                    return rows;
                }); });
            row.keep_colour = !section.icon.empty();
            rows.push_back(std::move(row));
        }
        return rows;
    }); }, {}, [shell, changed] { if(std::exchange(*changed, false)) shell->queue_menu_reload(); });
}

// ---------------------------------------------------------------- Game Library
namespace {
std::vector<live_row> runner_rows(app::shell* shell, const tree_ptr& tree) {
    std::vector<live_row> rows;
    for(const auto& runner : desktop::discover_runners(desktop::runner_options_from_preferences(config::CONFIG.preferences))) {
        const auto key = "runner." + runner.id + ".path";
        rows.push_back(value_row(shell, tree, runner.name, runner ? text_of(runner.executable) : runner.message,
            runner.name + " (leave empty to find it automatically)", [key](std::string value) {
                if(!value.empty() && !fs::is_regular_file(path_of(value))) throw std::runtime_error(tr("Choose an existing program file, or leave it empty to find it automatically."));
                const auto previous = config::CONFIG.preferences;
                if(value.empty()) config::CONFIG.preferences.erase(key); else config::CONFIG.preferences[key] = std::move(value);
                if(!config::CONFIG.save_config_checked()) { config::CONFIG.preferences = previous; throw std::runtime_error(tr("The setting could not be saved.")); }
            }, "theme/icon_game_setting.png"));
    }
    return rows;
}
std::vector<live_row> game_rows(app::shell* shell, const tree_ptr& tree, const std::shared_ptr<bool>& changed, const std::string& id) {
    const auto game = find_by_id(desktop::Library{}.games(), id);
    const auto field = [shell, tree, changed, id](std::string title, std::string value, std::string keyboard,
                                                  std::function<void(desktop::Game&, std::string)> set) {
        return value_row(shell, tree, std::move(title), std::move(value), std::move(keyboard), [id, changed, set](std::string text) {
            desktop::Library library; auto g = find_by_id(library.games(), id); set(g, std::move(text)); library.save_game(std::move(g)); *changed = true;
        });
    };
    std::vector<live_row> rows;
    rows.push_back(live_row::action(tr("Start"), {}, "theme/icon_game.png", [shell, game] { static_cast<void>(shell->launch_game(game)); }));
    rows.push_back(field(tr("Title"), game.title, "Game title", [](auto& g, std::string v) { g.title = std::move(v); }));
    {
        static constexpr std::array<std::string_view, 8> names{"native", "rpcs3", "pcsx2", "steam", "retroarch", "dolphin", "duckstation", "ppsspp"};
        auto runner = live_row::action(tr("Runner"), game.runner.empty() ? "native" : game.runner, "theme/icon_game_setting.png", {});
        runner.act = [shell, tree, changed, id, current = game.runner](action input) {
            if(input != action::ok) return result::unsupported;
            const auto found = std::ranges::find(names, current.empty() ? std::string_view{"native"} : std::string_view{current});
            choose(shell, tree, std::vector<std::string>(names.begin(), names.end()), found == names.end() ? 0U : static_cast<unsigned>(found - names.begin()), [id, changed](unsigned index) {
                desktop::Library library; auto g = find_by_id(library.games(), id); g.runner = std::string(names.at(index)); library.save_game(std::move(g)); *changed = true;
            });
            return result::success;
        };
        rows.push_back(std::move(runner));
    }
    rows.push_back(field(game.runner == "steam" ? tr("Steam App ID") : tr("Game Content"), text_of(game.content), "Game content file or Steam app ID",
        [](auto& g, std::string v) { g.content = path_of(v); }));
    if(game.runner == "retroarch")
        rows.push_back(field(tr("Libretro Core"), text_of(game.core), "Core file or name (leave empty to choose by file type)", [](auto& g, std::string v) { g.core = path_of(v); }));
    rows.push_back(field(tr("Executable"), text_of(game.executable), "Executable file or command", [](auto& g, std::string v) { g.executable = path_of(v); }));
    rows.push_back(field(tr("Launch Arguments"), desktop::format_arguments(game.arguments), "Arguments (quote values containing spaces)",
        [](auto& g, std::string v) { g.arguments = desktop::parse_arguments(v); }));
    rows.push_back(field(tr("Working Folder"), text_of(game.working_directory), "Working folder", [](auto& g, std::string v) { g.working_directory = path_of(v); }));
    rows.push_back(field(tr("Description"), game.description, "Description", [](auto& g, std::string v) { g.description = std::move(v); }));
    rows.push_back(field(tr("Genre"), game.genre, "Genre", [](auto& g, std::string v) { g.genre = std::move(v); }));
    rows.push_back(field(tr("Developer"), game.developer, "Developer", [](auto& g, std::string v) { g.developer = std::move(v); }));
    rows.push_back(field(tr("Release Year"), game.year ? std::to_string(game.year) : std::string{}, "Release year", [](auto& g, std::string v) {
        const auto year = v.empty() ? 0 : std::stoi(v);
        if(year < 0 || year > 9999) throw std::runtime_error(tr("Enter a year from 0 to 9999."));
        g.year = year;
    }));
    rows.push_back(field(tr("Category"), game.category, "Category name", [](auto& g, std::string v) { g.category = std::move(v); }));
    {
        auto favourite = live_row::action(tr("Favourite"), on_off(game.favorite), "theme/icon_setting_item.png", {});
        favourite.act = [shell, tree, changed, id, on = game.favorite](action input) {
            if(input != action::ok) return result::unsupported;
            choose(shell, tree, {tr("On"), tr("Off")}, on ? 0U : 1U, [id, changed](unsigned index) {
                desktop::Library library; auto g = find_by_id(library.games(), id); g.favorite = index == 0; library.save_game(std::move(g)); *changed = true;
            });
            return result::success;
        };
        rows.push_back(std::move(favourite));
    }
    rows.push_back(field(tr("Icon Image"), text_of(game.icon.filename()), "Icon image file", [](auto& g, std::string v) { g.icon = path_of(v); }));
    rows.push_back(field(tr("Background Image"), text_of(game.background.filename()), "Background image file", [](auto& g, std::string v) { g.background = path_of(v); }));
    rows.push_back(field(tr("Preview Video"), text_of(game.preview.filename()), "Preview video file", [](auto& g, std::string v) { g.preview = path_of(v); }));
    rows.push_back(field(tr("Preview Music"), text_of(game.music.filename()), "Preview music file", [](auto& g, std::string v) { g.music = path_of(v); }));
    rows.push_back(live_row::action(tr("Artwork"), tr("Images from the game, your own files or SteamGridDB."), "theme/icon_photo.png", [shell, game] { shell->show_game_artwork(game); }));
    rows.push_back(live_row::action(tr("Delete"), tr("The game's files are kept."), "theme/icon_setting_item.png", [shell, tree, changed, id] {
        confirm(shell, tree, tr("Delete"), tr("Remove this game from the library? Its files are kept."), [shell, changed, id] {
            desktop::Library{}.remove_game(id); *changed = true; shell->leave_submenu();
        });
    }));
    return rows;
}
} // namespace

export std::unique_ptr<menu> game_library(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    auto tree = std::make_shared<live_tree>(loader);
    auto changed = std::make_shared<bool>(false);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree, changed] { return guarded([&] {
        desktop::Library library;
        std::vector<live_row> rows;
        rows.push_back(live_row::folder(tr("Game Runners"), tr("Emulators found on this computer."), "theme/icon_game_setting.png",
            [shell, tree] { return guarded([&] { return runner_rows(shell, tree); }); }));
        rows.push_back(live_row::folder(tr("Game Folders"), tr("Folders searched for games. Games are never moved."), "icon_files_folder.png",
            [shell, tree, changed] { return guarded([&] {
                std::vector<live_row> rows;
                rows.push_back(value_row(shell, tree, tr("Add Folder"), {}, "Game folder", [](std::string value) { desktop::Library{}.add_game_root(path_of(value)); }, "icon_files_folder.png"));
                rows.push_back(live_row::action(tr("Add RPCS3 Folders"), tr("Adds the game folders of the installed RPCS3."), "icon_files_folder.png", [shell] {
                    const auto roots = desktop::rpcs3_game_roots(discovery_options().rpcs3_executable);
                    if(roots.empty()) { notice(shell, tr("Game Folders"), tr("No RPCS3 data folder was found. Add your game folder yourself.")); return; }
                    desktop::Library library;
                    for(const auto& root : roots) library.add_game_root(root);
                }));
                for(const auto& root : desktop::Library{}.game_roots()) {
                    rows.push_back(live_row::action(text_of(root.filename()), text_of(root), "icon_files_folder.png", [shell, tree, root] {
                        confirm(shell, tree, tr("Delete"), tr("Stop searching this folder for games?"), [root] { desktop::Library{}.remove_game_root(root); });
                    }));
                }
                return rows;
            }); }));
        rows.push_back(live_row::action(tr("Search for Games"), tr("Looks through your game folders. Nothing is started."), "theme/icon_update.png", [shell, changed] {
            const auto added = desktop::Library{}.scan_games(discovery_options());
            *changed = *changed || added > 0;
            notice(shell, tr("Search for Games"), std::to_string(added) + " " + tr("games were added."));
        }));
        rows.push_back(live_row::action(tr("Add Game"), tr("Choose a program, its arguments and its artwork."), "theme/icon_game.png", [shell, tree, changed] {
            ask(shell, tree, "Game title", tr("New Game"), [changed](std::string title) {
                desktop::Game game; game.title = std::move(title); desktop::Library{}.save_game(std::move(game)); *changed = true;
            });
        }));
        for(const auto& game : library.games()) {
            auto row = live_row::folder(game.title, game.platform, image_or(game.icon, "theme/icon_game.png"),
                [shell, tree, changed, id = game.id] { return guarded([&] { return game_rows(shell, tree, changed, id); }); });
            row.keep_colour = !game.icon.empty();
            rows.push_back(std::move(row));
        }
        return rows;
    }); }, {}, [shell, changed] { if(std::exchange(*changed, false)) shell->queue_menu_reload(); });
}

// ---------------------------------------------------------------- Friends and account
namespace {
std::vector<live_row> friend_rows(app::shell* shell, const tree_ptr& tree) {
    std::vector<live_row> rows;
    rows.push_back(value_row(shell, tree, tr("Add Friend"), tr("Kept on this computer only. Nothing is sent."), "Friend's name", [](std::string name) {
        desktop::Friend person; person.name = std::move(name); desktop::Library{}.save_friend(person);
    }, "theme/icon_addfriend.png"));
    for(const auto& person : desktop::Library{}.friends()) {
        const auto id = person.id;
        rows.push_back(live_row::folder(person.name, person.status, "theme/icon_friend.png", [shell, tree, id] { return guarded([&] {
            const auto person = find_by_id(desktop::Library{}.friends(), id);
            const auto edit = [id](auto set) { return [id, set](std::string value) {
                desktop::Library library; auto f = find_by_id(library.friends(), id); set(f, std::move(value)); library.save_friend(f);
            }; };
            std::vector<live_row> rows;
            rows.push_back(value_row(shell, tree, tr("Name"), person.name, "Friend's name", edit([](auto& f, std::string v) { f.name = std::move(v); })));
            rows.push_back(value_row(shell, tree, tr("Status"), person.status, "Status", edit([](auto& f, std::string v) { f.status = std::move(v); })));
            auto presence = live_row::action(tr("Presence"), tr(person.present ? "Online" : "Offline"), "theme/icon_setting_item.png", {});
            presence.act = [shell, tree, id, present = person.present](action input) {
                if(input != action::ok) return result::unsupported;
                choose(shell, tree, {tr("Online"), tr("Offline")}, present ? 0U : 1U, [id](unsigned index) {
                    desktop::Library library; auto f = find_by_id(library.friends(), id); f.present = index == 0; library.save_friend(f);
                });
                return result::success;
            };
            rows.push_back(std::move(presence));
            rows.push_back(live_row::action(tr("Delete"), {}, "theme/icon_setting_item.png", [shell, tree, id] {
                confirm(shell, tree, tr("Delete"), tr("Delete this friend?"), [shell, id] { desktop::Library{}.remove_friend(id); shell->leave_submenu(); });
            }));
            return rows;
        }); }));
    }
    return rows;
}
} // namespace

export std::unique_ptr<menu> friends(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    auto tree = std::make_shared<live_tree>(loader);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree] { return guarded([&] { return friend_rows(shell, tree); }); });
}

export std::unique_ptr<menu> account(std::string name, fs::path icon, app::shell* shell, auroreengine::resource_loader& loader) {
    auto tree = std::make_shared<live_tree>(loader);
    return live_menu::root(std::move(name), std::move(icon), tree, [shell, tree] { return guarded([&] {
        const auto account = desktop::Library{}.account();
        const auto edit = [](auto set) { return [set](std::string value) {
            desktop::Library library; auto a = library.account(); set(a, std::move(value)); library.save_account(a);
        }; };
        std::vector<live_row> rows;
        rows.push_back(value_row(shell, tree, tr("Online ID"), account.display_name, "Online ID", edit([](auto& a, std::string v) { a.display_name = std::move(v); }), "theme/icon_accountmanage.png"));
        rows.push_back(value_row(shell, tree, tr("About Me"), account.biography, "About Me", edit([](auto& a, std::string v) { a.biography = std::move(v); })));
        rows.push_back(value_row(shell, tree, tr("Status"), account.status, "Status", edit([](auto& a, std::string v) { a.status = std::move(v); })));
        rows.push_back(value_row(shell, tree, tr("Avatar"), text_of(account.avatar.filename()), "Avatar image file", edit([](auto& a, std::string v) { a.avatar = path_of(v); }), image_or(account.avatar, "theme/icon_user.png")));
        rows.push_back(live_row::folder(tr("Friends"), tr("Kept on this computer only."), "theme/icon_friend.png", [shell, tree] { return guarded([&] { return friend_rows(shell, tree); }); }));
        rows.push_back(live_row::action(tr("Trophy Collection"), {}, "theme/icon_trophy.png", [shell] { shell->open_panel("trophies"); }));
        return rows;
    }); });
}

}
