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

#include <array>
#include <algorithm>
#include <charconv>
#include <fast_float/fast_float.h>
#include <openxmb/photos/photo_library.hpp>
#include <aurore/audio/one_shot.hpp>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <future>
#include <format>
#include <memory>
#include <ranges>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include <version>

// gettext
#include <libintl.h>
#include "../localization/shell_locale.hpp"
#include <ctime>
#include <SDL2/SDL.h>
#undef main
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
#include <SDL2/SDL_syswm.h>
#endif
#ifdef Status
// SDL_syswm.h pulls in Xlib.h on Linux, whose Status macro would rewrite openxmb::music::Status.
#undef Status
#endif
#ifdef _WIN32
#include <windows.h>
#include <SDL2/SDL_system.h>
#endif

#include <glm/vec2.hpp>

#include "openxmb/xmb/earth_geometry.hpp"
#include "openxmb/xmb/boot_pack.hpp"
#include "openxmb/xmb/boot_timeline.hpp"
#include "openxmb/xmb/gameboot_logo.hpp"
#include "openxmb/xmb/ps2_logo_intro.hpp"
#include "openxmb/xmb/ps2_logo_sound.hpp"
#include "openxmb/xmb/session_return_timeline.hpp"
#include "openxmb/xmb/background.hpp"
#include "openxmb/music/player.hpp"
#include "input_bindings.hpp"
#include "components/media_motion.hpp"
#include "../localization/font_selection.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "openxmb/desktop/api_secrets.hpp"
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/discs.hpp"
#include "openxmb/desktop/media_discs.hpp"
#include "openxmb/integrations/disc.hpp"
#include "openxmb/desktop/session.hpp"
#include "openxmb/desktop/discord_presence.hpp"
#include "openxmb/desktop/friends.hpp"
#include "openxmb/desktop/rpcs3_session.hpp"
#include "openxmb/desktop/trophy_watch.hpp"
#include "openxmb/desktop/trophy_sound.hpp"
#include "openxmb/xmb/trophy_notice.hpp"
#include "openxmb/desktop/runners.hpp"
#include "openxmb/desktop/youtube.hpp"
#include "openxmb/desktop/updater.hpp"
#include "openxmb/desktop/remote_play.hpp"
#include "openxmb/desktop/libretro_cores.hpp"
#include "openxmb/harness_clock.hpp"
#include "openxmb/desktop/steamgriddb.hpp"
#include "openxmb/desktop/steam.hpp"
#include "openxmb/desktop/async_job.hpp"
#include <atomic>
#include <set>
#include "openxmb/integrations/session_window.hpp"
#include "openxmb/integrations/xmb_overlay.hpp"
#include "openxmb/integrations/guide_takeover.hpp"
#include "openxmb/integrations/guide_input.hpp"
#include "openxmb/integrations/session_hotkey.hpp"
#include "openxmb/integrations/wayland_session.hpp"
#include "guide_timing.hpp"
#include "overlay_keys.hpp"
#include "components/dialog_text_layout.hpp"
#include "components/trophy_notice_view.hpp"
#include "openxmb/themes/library.hpp"
#include "openxmb/setup/model.hpp"
#include "openxmb/input/prompt.hpp"
#include "keyboard_glyphs.hpp"
#include <charconv>
#include "openxmb/xmb/firmware_wave.hpp"
#include "openxmb/xmb/status_bar.hpp"
#include "openxmb/xmb/catalog.hpp"
#include "openxmb/integrations/system_controls.hpp"
#if OPENXMB_ENABLE_VIDEO_PLAYER
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#endif
#include <map>

module openxmb.app;

import i18n;
import spdlog;
import auroreengine;
import glm;
import sdl2;
import openxmb.config;
import openxmb.constants;
import openxmb.render;
import openxmb.utils;
import openxmb.xmb.canyon_visualizer;
import openxmb.xmb.firmware_dialog_blur;
import openxmb.xmb.firmware_glass_icon_renderer;
import openxmb.xmb.firmware_wave_renderer;
import openxmb.xmb.gaia_visualizer;
import openxmb.xmb.monthly_background_renderer;
import :startup_overlay;
import :passcode_entry;
import :message_overlay;
import :info_table_overlay;
import :power_overlay;
import :progress_overlay;
import :programs;
import :theme_manager;
import :integration_center;
import :about;
import :desktop_settings;
import :initial_setup;
import :game_presentation;
import :youtube_setup;
import :system_update;
import :remote_play;
import :core_download;
import :gameboot_overlay;
import :session_return_overlay;
import :trophy_collection;
import :game_artwork;
import :session_xmb;
import :game_launch_settings;

using namespace mfk::i18n::literals;

namespace app
{
    namespace {
        std::string controller_prompt_family(sdl::GameController* controller) {
            if(!controller)return "keyboard";
            const auto type=sdl::GameControllerGetType(controller);
            if(type==sdl::GameControllerTypeValues::PS3||type==sdl::GameControllerTypeValues::PS4||type==sdl::GameControllerTypeValues::PS5)return "playstation";
            if(type==sdl::GameControllerTypeValues::XBOX360||type==sdl::GameControllerTypeValues::XBOXONE)return "xbox";
            const auto* raw=sdl::GameControllerName(controller);
            const std::string_view name=raw?raw:"";
            return name=="Steam Virtual Gamepad"||name=="Steam Controller"?"steam":"default";
        }
        void configure_shell_font(auroreengine::font_renderer& font,bool setup) {
            spdlog::debug("Preparing shell font '{}'; setup={}",config::CONFIG.fontPath.string(),setup);
            const auto& assets=config::CONFIG.asset_directory;
            std::vector<std::string> fallbacks;
            // Console Square draws basic Latin only; Play keeps accented
            // letters, currency and arrows in a matching console style.
            std::error_code same_error;
            if(std::filesystem::is_regular_file(config::CONFIG.fallback_font) &&
               !std::filesystem::equivalent(config::CONFIG.fontPath,config::CONFIG.fallback_font,same_error))
                fallbacks.push_back(config::CONFIG.fallback_font.string());
            for(const auto* name:{"fonts/NotoSans-Regular.ttf","fonts/NotoSansDevanagari-Regular.ttf","fonts/NotoSansCJK-Regular.ttc"}) {
                const auto path=assets/name;
                if(std::filesystem::is_regular_file(path))fallbacks.push_back(path.string());
            }
            font.set_fallback_fonts(std::move(fallbacks));
            font.set_preload_texts(setup?openxmb::localization::setup_font_texts(config::CONFIG.locale_directory):
                openxmb::localization::font_catalog_texts(config::CONFIG.locale_directory,config::CONFIG.language));
        }
    }
    struct shell::game_state {
        // interrupted: cancelled before finishing; retry_later: SteamGridDB was
        // rate limited, failing or unreachable. Neither consumes the attempt.
        struct ArtworkResult {std::filesystem::path root,icon,cover,background,logo;std::string profile,game_id;bool interrupted{},retry_later{};};
        openxmb::desktop::SessionManager sessions;
        openxmb::desktop::Rpcs3TrophyWatch trophy_watch;
        openxmb::desktop::TrophySound trophy_sound;
        static int audio_percent(const char* key) {
            const auto value=config::CONFIG.number(key,100);
            return std::isfinite(value)?static_cast<int>(std::clamp(value,0.0,100.0)):100;
        }
        std::optional<openxmb::desktop::Rpcs3SessionConfig> rpcs3_config;
        std::string rpcs3_session_id;
        void retire_rpcs3_config() {
            if(!rpcs3_config)return;
            const auto records=sessions.snapshot();
            const auto record=std::ranges::find_if(records,[&](const auto& value){return value.id==rpcs3_session_id;});
            // Shutdown/detached sessions may still use their private files.
            // Only a confirmed process exit authorizes storage retirement.
            if(record!=records.end()&&record->state==openxmb::desktop::SessionState::exited) {
                const auto cleaned=openxmb::desktop::cleanup_rpcs3_session(*rpcs3_config);
                if(!cleaned)spdlog::warn("RPCS3 private snapshot cleanup deferred: {}",cleaned.message);
            }
            rpcs3_config.reset();rpcs3_session_id.clear();
        }
        std::shared_ptr<const openxmb::desktop::Game> session_game;
        std::optional<openxmb::desktop::TrophyWatchSession> trophy_origin;
        std::uint64_t trophy_generation{};
        openxmb::xmb::TrophyNoticeQueue trophy_notices;
        // Artwork for the current notice only. A loaded image is destroyed
        // after a device idle; a load owns its texture until its future ends.
        struct NoticeArt {
            std::uint64_t serial{};std::unique_ptr<texture> image;std::future<void> ready;bool failed{};
            NoticeArt()=default;NoticeArt(const NoticeArt&)=delete;NoticeArt& operator=(const NoticeArt&)=delete;
            ~NoticeArt(){if(ready.valid())ready.wait();}
        };
        NoticeArt trophy_art;
        openxmb::integrations::GuideInput guide;
        openxmb::integrations::BackgroundGuideWatcher bg_guide;
        openxmb::integrations::SessionHotkey session_hotkey;
        GuideTiming guide_edges;
        std::string guide_session_id;
        std::chrono::steady_clock::time_point guide_probe_at{};
        std::unique_ptr<app::game_presentation> presentation;
        std::unique_ptr<app::session_xmb> overlay;
        // Frozen live game frame captured right before activating the In-Game XMB so
        // legacy D3D9 exclusive-fullscreen games (e.g. Half-Life 2) remain visible
        // behind the translucent smoked-glass overlay even if Windows minimises them.
        std::shared_ptr<texture> overlay_backdrop;
        std::future<void> overlay_backdrop_ready;
        // Passive host for trophy notices while the game owns focus; open only
        // while a notice is due so gameplay otherwise renders nothing.
        std::unique_ptr<app::session_xmb> notice;
        float notice_scale{1.0F};
        std::uint64_t notice_unavailable{};
        std::shared_ptr<std::vector<openxmb::integrations::OverlayInput>> overlay_input=std::make_shared<std::vector<openxmb::integrations::OverlayInput>>();
        bool overlay_dismiss{},overlay_return{},overlay_return_after_dismiss{};
        std::chrono::steady_clock::time_point overlay_opened_at{};
#ifdef _WIN32
        // Authoritative Windows XInput fallback while In-Game XMB overlay is
        // active and focused: if SDL drops controller events (e.g. minimised
        // SDL window, Steam Input mode change, or reconnect), direct XInput
        // polling still drives the overlay seamlessly. Deduplicated per button
        // and axis against real SDL events arriving in the same window.
        struct OverlayXInputFallback {
            struct XInputGamepad {
                WORD wButtons;
                BYTE bLeftTrigger;
                BYTE bRightTrigger;
                SHORT sThumbLX;
                SHORT sThumbLY;
                SHORT sThumbRX;
                SHORT sThumbRY;
            };
            struct XInputState {
                DWORD dwPacketNumber;
                XInputGamepad Gamepad;
            };
            using GetStateFn = DWORD(WINAPI*)(DWORD, XInputState*);
            HMODULE module{};
            GetStateFn get_state{};
            bool initialized{};
            bool primed{};
            WORD prev_buttons{};
            std::array<int16_t, 6> prev_axes{};
            std::array<std::chrono::steady_clock::time_point, 24> last_sdl_button{};
            std::array<std::chrono::steady_clock::time_point, 6> last_sdl_axis{};

            void ensure_loaded() noexcept {
                if(initialized) return;
                initialized = true;
                for(const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
                    module = LoadLibraryW(dll);
                    if(!module) continue;
                    get_state = reinterpret_cast<GetStateFn>(GetProcAddress(module, MAKEINTRESOURCEA(100)));
                    if(!get_state) get_state = reinterpret_cast<GetStateFn>(GetProcAddress(module, "XInputGetState"));
                    if(get_state) break;
                    FreeLibrary(module);
                    module = nullptr;
                }
            }
            void reset() noexcept {
                primed = false;
                prev_buttons = 0;
                prev_axes.fill(0);
            }
            ~OverlayXInputFallback() {
                if(module) FreeLibrary(module);
            }
        } overlay_xinput;
#endif
        std::chrono::steady_clock::time_point gameboot_topmost_at{};
        bool initial_focus_claimed{};
        struct PendingCapture {
            std::string session;openxmb::integrations::SessionWindowTarget target;
            std::chrono::steady_clock::time_point due,deadline;
            std::shared_ptr<openxmb::desktop::AsyncJob<openxmb::integrations::SessionCaptureResult>> job;
            // Wayland: no session window exists; the desktop portal captures the screen.
            bool portal{};
        };
        std::optional<PendingCapture> pending_capture;
        std::shared_ptr<std::atomic_bool> capture_worker_busy=std::make_shared<std::atomic_bool>(false);
        std::shared_ptr<const openxmb::desktop::Game> highlighted;
        std::future<openxmb::desktop::GameDiscovery> discovery;
        std::filesystem::path discovery_root;
        std::string discovery_profile;
        std::string discovery_runner_path;
        bool discovery_started = false;
        // Game discs currently in an optical drive. Probing a drive can block
        // while it spins up, so it is polled off the UI thread.
        std::future<std::vector<openxmb::desktop::InsertedDisc>> disc_scan;
        std::vector<openxmb::desktop::InsertedDisc> discs;
        std::chrono::steady_clock::time_point disc_scan_at{};
        // Audio CDs and video discs, polled alongside the game discs.
        std::future<std::vector<openxmb::desktop::MediaDisc>> media_scan;
        std::vector<openxmb::desktop::MediaDisc> media_discs;
        std::chrono::steady_clock::time_point media_scan_at{};
        bool toggle_requested{}, shell_is_session_xmb{}, launched_minimized{}, close_library_pending{}, screenshot_requested{};
        struct LaunchHandoff {
            std::string session;
            bool minimize{},focused{};
            std::chrono::steady_clock::time_point started,next_attempt{},hold_until{},covered_since{};
            bool placed{};  // on OpenXMB's display
            std::optional<bool> fills;  // it filled the display it opened on
            bool force_borderless_fullscreen{};  // strip emulator chrome and fill OpenXMB's display
        };
        std::optional<LaunchHandoff> launch_handoff;
        struct DeferredAppLaunch {
            openxmb::desktop::SessionDescriptor descriptor;
            std::vector<std::string> argv;
            std::filesystem::path cwd;
            openxmb::desktop::TrackingQuality tracking{openxmb::desktop::TrackingQuality::unknown};
            bool minimize{true};
            bool force_borderless_fullscreen{false};
            std::shared_ptr<const openxmb::desktop::Game> session_game{};
        };
        std::optional<DeferredAppLaunch> deferred_app_launch;
        bool gameboot_topmost{false};
        openxmb::desktop::AsyncJob<openxmb::desktop::YoutubeReleaseResult> youtube_update_job;
        std::string youtube_latest_tag;
        bool youtube_update_checked{false};
        bool youtube_update_prompted{false};
        openxmb::desktop::AsyncJob<openxmb::desktop::updater::UpdateCheckResult> system_update_job;
        std::chrono::steady_clock::time_point system_update_next_check{};
        std::string system_update_notified_version;
        std::string known_session_id, pending_notice, hotkey_setting;
        std::string quitting_session;
        std::optional<std::chrono::steady_clock::time_point> window_unavailable_since;
        std::filesystem::path photo_root;
        std::optional<openxmb::integrations::SessionWindowTarget> target;
        std::uintptr_t shell_handle{};
        bool hotkey_registered{};
        bool home_hotkey_registered{};
        std::chrono::steady_clock::time_point last_toggle_at{};
        std::optional<std::chrono::steady_clock::time_point> shell_focus_requested;
        openxmb::desktop::TrackingQuality tracking{openxmb::desktop::TrackingQuality::unknown};
        std::chrono::steady_clock::time_point window_probe_at{};
        openxmb::desktop::AsyncJob<ArtworkResult> artwork;
        std::set<std::string> artwork_attempted;
        std::chrono::steady_clock::time_point highlighted_at{},artwork_sweep_at{},artwork_backoff_until{};
        std::chrono::seconds artwork_backoff{};
        std::string artwork_scope; // "<library root>\n<profile>\n" of the last automatic attempt
        std::unique_ptr<openxmb::desktop::discord::RichPresence> discord;
        std::string discord_client_id;
        std::chrono::steady_clock::time_point discord_checked_at{};
        std::unique_ptr<openxmb::desktop::social::FriendsService> friends;
        std::chrono::steady_clock::time_point friends_checked_at{};
        std::optional<std::string> steam_user;
        std::filesystem::path friends_cache;
        bool steam_user_known=false;
        std::chrono::steady_clock::time_point steam_user_checked_at{};
        // The signed-in Steam user and the profile's friends cache, read from
        // disk on a worker once a minute.
        std::future<std::pair<std::optional<std::string>,std::filesystem::path>> steam_user_lookup;
    };
    struct shell::theme_state {
        std::shared_ptr<openxmb::themes::ThemeLibrary> library;
        std::optional<openxmb::themes::AppliedTheme> active;
        std::chrono::steady_clock::time_point started=std::chrono::steady_clock::now();
        openxmb::themes::AnimationFrame frame;
        double animation_seconds=0;
        std::chrono::steady_clock::time_point sampled=std::chrono::steady_clock::now();
        std::map<std::filesystem::path,std::unique_ptr<texture>> textures;
    };

    namespace {
        // OpenXMB's own clock: the computer's, unless the time was set by hand.
        std::chrono::system_clock::time_point shell_instant() {
            auto now=openxmb::xmb::wall_clock_now();
            if(!config::CONFIG.preference("system.timezone").empty()&&!config::CONFIG.enabled("system.clock.automatic"))
                now+=std::chrono::seconds{static_cast<std::int64_t>(std::clamp(config::CONFIG.number("system.clock.offset-seconds",0),-6311433600.0,6311433600.0))};
            return now;
        }
        std::optional<openxmb::setup::CivilTime> shell_civil_time() {
            const auto now=shell_instant();
            const auto zone_id=config::CONFIG.preference("system.timezone");
            if(!zone_id.empty()) {
                // Daylight Saving: "On" follows the zone's rules, "Summer"
                // keeps summer time (an hour ahead) and "Off" winter time.
                const auto daylight=config::CONFIG.preference("system.timezone.daylight","On");
                const int standard=static_cast<int>(std::clamp(config::CONFIG.number("system.timezone.standard-minutes",0),-720.0,840.0));
                const openxmb::setup::Zone zone{zone_id,{},standard+(daylight=="Summer"?60:0),true,true};
                return openxmb::setup::local_time(zone,now,daylight=="On");
            }
            const auto raw=std::chrono::system_clock::to_time_t(now);
            std::tm local{};
#if defined(_WIN32)
            if(localtime_s(&local,&raw)!=0)return {};
#else
            if(localtime_r(&raw,&local)==nullptr)return {};
#endif
            return openxmb::setup::CivilTime{local.tm_year+1900,local.tm_mon+1,local.tm_mday,local.tm_hour,local.tm_min,local.tm_sec};
        }

        inline constexpr float xmb_web_native_steady_wave_fill_alpha = 0.078F;

        bool truthy_environment_flag(const char* name) noexcept
        {
            const char* value = std::getenv(name);
            if(value == nullptr || value[0] == '\0') {
                return false;
            }
            const std::string_view text(value);
            return text != "0" && text != "false" && text != "FALSE" &&
                   text != "off" && text != "OFF" && text != "no" &&
                   text != "NO";
        }

        bool force_headless_startup_overlay() noexcept
        {
            return truthy_environment_flag("OPENXMB_HEADLESS_STARTUP");
        }

        events::logical_controller_button to_logical_button(sdl::GameControllerButton button)
        {
            return static_cast<events::logical_controller_button>(std::to_underlying(button));
        }

        events::logical_mouse_button to_logical_mouse_button(int button)
        {
            switch(button) {
                case SDL_BUTTON_LEFT:
                    return events::logical_mouse_button::left;
                case SDL_BUTTON_MIDDLE:
                    return events::logical_mouse_button::middle;
                case SDL_BUTTON_RIGHT:
                    return events::logical_mouse_button::right;
                case SDL_BUTTON_X1:
                    return events::logical_mouse_button::x1;
                case SDL_BUTTON_X2:
                    return events::logical_mouse_button::x2;
                default:
                    return events::logical_mouse_button::left;
            }
        }

        std::filesystem::path existing_asset_or_fallback(std::filesystem::path path, std::filesystem::path fallback)
        {
            std::error_code ec;
            if(std::filesystem::exists(path, ec) && !ec) {
                return path;
            }
            ec.clear();
            if(std::filesystem::exists(fallback, ec) && !ec) {
                return fallback;
            }
            return path;
        }

        [[nodiscard]] std::optional<double> fixed_seconds_from_environment(
            const char* name)
        {
            const char* value = std::getenv(name);
            if(value == nullptr || *value == '\0') {
                return std::nullopt;
            }

            const std::string_view text{value};
            double seconds{};
            const auto [end, error] = fast_float::from_chars(
                text.data(), text.data() + text.size(), seconds,
                fast_float::chars_format::general);
            if(error != std::errc{} || end != text.data() + text.size() ||
               !std::isfinite(seconds) || seconds < 0.0) {
                spdlog::warn(
                    "Ignoring invalid {} value '{}'; expected a finite non-negative number",
                    name, text);
                return std::nullopt;
            }
            return seconds;
        }

        [[nodiscard]] std::optional<double> fixed_wave_seconds_from_environment()
        {
            return fixed_seconds_from_environment("OPENXMB_FIXED_WAVE_SECONDS");
        }

        // Visual-harness preview: this many seconds after launch the background
        // behaves as if the music visualiser had opened, so the transition and
        // the visualiser can be captured without a track or a menu path.
        [[nodiscard]] std::optional<double> preview_music_seconds_from_environment()
        {
            return fixed_seconds_from_environment("OPENXMB_PREVIEW_MUSIC_SECONDS");
        }

        [[nodiscard]] std::optional<double> fixed_boot_seconds_from_environment()
        {
            return fixed_seconds_from_environment("OPENXMB_FIXED_BOOT_SECONDS");
        }

        [[nodiscard]] std::optional<double> fixed_gameboot_seconds_from_environment()
        {
            return fixed_seconds_from_environment("OPENXMB_FIXED_GAMEBOOT_SECONDS");
        }

        [[nodiscard]] std::optional<std::string> preview_visualizer_from_environment()
        {
            const char* value = std::getenv("OPENXMB_PREVIEW_VISUALIZER");
            if(value == nullptr || *value == '\0') return std::nullopt;
            std::string s{value};
            for(auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if(s == "wave") return std::string{"Wave"};
            if(s == "gaia" || s == "earth") return std::string{"Gaia"};
            if(s == "canyon") return std::string{"Canyon"};
            if(s == "off") return std::string{"Off"};
            return std::nullopt;
        }

        [[nodiscard]] std::optional<int> preview_visualizer_preset_from_environment()
        {
            const char* value = std::getenv("OPENXMB_PREVIEW_VISUALIZER_PRESET");
            if(value == nullptr || *value == '\0') return std::nullopt;
            try { return std::stoi(value); } catch(...) { return std::nullopt; }
        }

        [[nodiscard]] std::optional<openxmb::xmb::FirmwareScenePreset>
        firmware_scene_preset_from_environment()
        {
            const char* value = std::getenv("OPENXMB_FIRMWARE_SCENE");
            if(value == nullptr || *value == '\0') {
                return std::nullopt;
            }
            const std::string_view name{value};
            using P = openxmb::xmb::FirmwareScenePreset;
            if(name == "coldboot1") return P::coldboot1;
            if(name == "coldboot2") return P::coldboot2;
            if(name == "gameboot1") return P::gameboot1;
            if(name == "gameboot2") return P::gameboot2;
            if(name == "gameboot3") return P::gameboot3;
            if(name == "gameboot4") return P::gameboot4;
            if(name == "gameboot5") return P::gameboot5;
            if(name == "initial_setting") return P::initial_setting;
            if(name == "music_1") return P::music_1;
            if(name == "welcome_1") return P::welcome_1;
            if(name == "welcome_2") return P::welcome_2;
            if(name == "black") return P::black;
            if(name == "bright") return P::bright;
            spdlog::warn("Ignoring unknown OPENXMB_FIRMWARE_SCENE '{}'", name);
            return std::nullopt;
        }

        // Visual-harness input script: "seconds:step;seconds:step". A step is a
        // shell action (left, right, up, down, ok, cancel, options, extra), a
        // controller button (start, select, l1, r1) or a right-stick deflection
        // "rs=x,y". Used only for repeatable before/after captures.
        struct harness_step {
            double seconds{};
            std::string step;
        };

        [[nodiscard]] std::vector<harness_step> harness_steps_from_environment()
        {
            std::vector<harness_step> steps;
            const char* raw = std::getenv("OPENXMB_HARNESS_ACTIONS");
            if(raw == nullptr) {
                return steps;
            }
            std::string_view text{raw};
            while(!text.empty()) {
                const auto end = text.find(';');
                const auto entry = text.substr(0, end);
                text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
                const auto colon = entry.find(':');
                if(colon == std::string_view::npos) {
                    continue;
                }
                double seconds{};
                const auto [stop, error] = fast_float::from_chars(entry.data(), entry.data() + colon, seconds,
                    fast_float::chars_format::general);
                if(error != std::errc{} || stop != entry.data() + colon || seconds < 0.0) {
                    spdlog::warn("Ignoring invalid harness step '{}'", entry);
                    continue;
                }
                steps.push_back({seconds, std::string(entry.substr(colon + 1))});
            }
            std::ranges::stable_sort(steps, {}, &harness_step::seconds);
            return steps;
        }
    }

    void component::render_controller_buttons(app::shell* xmb, auroreengine::gui_renderer& renderer, float x, float y, std::span<const std::pair<::action, std::string_view>> buttons) const
    {
        const auto saved_scale = renderer.text_scale;
        renderer.text_scale /= std::max(1.0F, typography_scale());
        xmb->render_controller_buttons(renderer, x, y, buttons);
        renderer.text_scale = saved_scale;
    }

    shell::shell(window* window) : phase(window),theme(std::make_unique<theme_state>()),games(std::make_unique<game_state>())
    {
    }

    shell::~shell()
    {
        if(games && games->gameboot_topmost && win && win->win && !win->config.headless) {
            SDL_SetWindowAlwaysOnTop(win->win.get(), SDL_FALSE);
#ifdef _WIN32
            if(games->shell_handle)
                SetWindowPos(reinterpret_cast<HWND>(games->shell_handle), HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#endif
        }
        if(ps3GamebootLogoReady.valid()) {
            try {ps3GamebootLogoReady.wait();} catch(...) {}
        }
        if(ps2GamebootIntroReady.valid()) {
            try {ps2GamebootIntroReady.wait();} catch(...) {}
        }
        // Retire only confirmed exits; retained live-child storage survives.
        try {games->retire_rpcs3_config();} catch(...) {}
#ifdef _WIN32
        if(games->hotkey_registered) UnregisterHotKey(reinterpret_cast<HWND>(games->shell_handle),0x4f58);
        if(games->home_hotkey_registered) UnregisterHotKey(reinterpret_cast<HWND>(games->shell_handle),0x4f59);
        if(games->shell_handle) SDL_SetWindowsMessageHook(nullptr,nullptr);
#endif
        games.reset();
        openxmb::music::service().shutdown();
    }

    void shell::preload()
    {
        phase::preload();
        // Capped texture loads (texture_cache, low-memory devices) decode
        // straight to the reduced size where the format allows.
        loader->set_image_decoder([](std::span<const std::uint8_t> bytes, std::uint32_t edge)
                -> std::optional<auroreengine::decoded_image> {
            auto image = openxmb::photos::decode_scaled(bytes, static_cast<int>(edge));
            if(!image) return std::nullopt;
            return auroreengine::decoded_image{image->width, image->height, std::move(image->rgba)};
        });
        // Noninteractive captures must not consume a controller used by a
        // separate visible preview. Harness events are dispatched explicitly.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,win->config.headless?"0":"1");
        initial_setup_active=((!win->config.headless||config::CONFIG.freshSession)&&config::CONFIG.initialSetupRequired)||
            std::getenv("OPENXMB_SETUP_PAGE")||truthy_environment_flag("OPENXMB_FORCE_SETUP");
        font_render = std::make_unique<font_renderer>(config::CONFIG.fontPath.string(), 32, win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
        if(config::handheld_profile()) {
            font_render->set_atlas_size(1024, 1024);
        }
        try {
            wordmark_font_render = std::make_unique<font_renderer>(config::CONFIG.fallback_font.string(), 64, win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
            wordmark_font_render->set_atlas_size(512, 256);
            wordmark_font_render->set_max_glyphs(256);
            wordmark_font_render->set_preload_texts({"OpenXMB", "PLAYSTATION 3"});
        } catch(const std::exception& error) {
            spdlog::warn("Cannot load the wordmark font ({}); the gameboot uses the shell font", error.what());
            wordmark_font_render.reset();
        }
        image_render = std::make_unique<image_renderer>(win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
        image_render->set_mesh_batching(true);
        simple_render = std::make_unique<simple_renderer>(win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
#if OPENXMB_ENABLE_VIDEO_PLAYER
        video_background_render = std::make_unique<render::video_background>(win->rhi(), win);
#endif
        procedural_wave_render = std::make_unique<render::procedural_wave_renderer>(win->rhi());
        firmware_glass_icon_render =
            std::make_unique<openxmb::xmb::FirmwareGlassIconRenderer>(win->rhi());
        firmware_wave_render =
            std::make_unique<openxmb::xmb::FirmwareWaveRenderer>(win->rhi());
        {
            auto gaia_dir = config::CONFIG.asset_directory / "visualizers" / "gaia";
            if(!std::filesystem::exists(gaia_dir / "ground_0.jpg")) {
                const auto source_fallback = std::filesystem::path("assets/xmb/visualizers/gaia");
                if(std::filesystem::exists(source_fallback / "ground_0.jpg")) gaia_dir = source_fallback;
            }
            gaia_visualizer = std::make_unique<openxmb::xmb::GaiaVisualizer>(win->rhi(), gaia_dir);
            if(config::handheld_profile()) {
                gaia_visualizer->set_max_face_dimension(512);
            }
        }
        canyon_visualizer = std::make_unique<openxmb::xmb::CanyonVisualizer>(win->rhi());
        firmware_dialog_blur = std::make_unique<openxmb::xmb::FirmwareDialogBlur>(win->rhi());
        monthly_background_render =
            std::make_unique<openxmb::xmb::MonthlyBackgroundRenderer>(win->rhi());

        create_targets();
        backdrop_blur = std::make_unique<auroreengine::backdrop_blur>(win->rhi());

        configure_shell_font(*font_render,initial_setup_active);
        add_task(font_render->preload(loader, rhi_shell_passes(), nullptr, 0x20, 0x1ff));
        if(wordmark_font_render) add_task(wordmark_font_render->preload(loader, rhi_shell_passes(), nullptr, 0x20, 0x7f));
        image_render->preload(rhi_all_passes());
        simple_render->preload(rhi_all_passes());
#if OPENXMB_ENABLE_VIDEO_PLAYER
        video_background_render->preload(rhi_background_passes());
#endif
        try {
            const auto shell_pass = rhi_shell_passes();
            firmware_glass_icon_render->preload(shell_pass);
        } catch(const std::exception& error) {
            spdlog::error("Firmware glass icon pipeline initialization failed ({}); using engine fallback", error.what());
        }
        try {
            firmware_dialog_blur->preload();
        } catch(const std::exception& error) {
            spdlog::error("Firmware dialog blur initialization failed ({}); using the compute blur", error.what());
        }
        try {
            firmware_wave_render->preload(rhi_background_passes());
            firmware_wave_render->prepare({win->swapchainExtent.width, win->swapchainExtent.height});
        } catch(const std::exception& error) {
            firmware_wave_failed = true;
            spdlog::error("Firmware-wave Vulkan pipeline initialization failed ({}); falling back to procedural wave", error.what());
        }
        if(std::getenv("OPENXMB_FORCE_LEGACY_BACKGROUND")) firmware_wave_failed = true;
        // Fallback renderers (wave, procedural_wave, monthly_background),
        // GaiaVisualizer, and CanyonVisualizer initialize lazily on first use.

        if(config::CONFIG.backgroundType == config::config::background_type::image) {
            backgroundTexture = std::make_unique<texture>(loader->make_texture());
            loader->loadTexture(backgroundTexture.get(), config::CONFIG.backgroundImage);
        }
        iconGlassAmbientTexture = std::make_unique<texture>(loader->make_texture());
        iconGlassEnvironmentTexture = std::make_unique<texture>(loader->make_texture());
        const auto glass_environment_directory =
            config::CONFIG.asset_directory / "materials";
        loader->loadTexture(iconGlassAmbientTexture.get(),
                            glass_environment_directory / "icon_amb.png");
        loader->loadTexture(iconGlassEnvironmentTexture.get(),
                            glass_environment_directory / "texenv.png");
        config::CONFIG.addCallback("background-type", [this](const std::string&){
            if(config::CONFIG.backgroundType == config::config::background_type::image || config::CONFIG.backgroundType == config::config::background_type::video) {
                reload_background();
            } else {
                backgroundTexture.reset();
            }
        });
        config::CONFIG.addCallback("background-image", [this](const std::string&){
            if(config::CONFIG.backgroundType == config::config::background_type::image || config::CONFIG.backgroundType == config::config::background_type::video) {
                reload_background();
            } else {
                backgroundTexture.reset();
            }
        });
        config::CONFIG.addCallback("controller-type", [this](const std::string&){
            reload_button_icons();
        });
        config::CONFIG.addCallback("language", [this](const std::string&){
            reload_language();
        });
        config::CONFIG.addCallback("vsync", [this](const std::string&){
            spdlog::info("VSync changed to {}", config::CONFIG.vsync ? "on" : "off");
            win->config.preferredPresentMode = config::CONFIG.vsync ? auroreengine::rhi::PresentMode::FifoRelaxed : auroreengine::rhi::PresentMode::Mailbox;
            request_swapchain_rebuild();
        });

        reload_background();
        if(!background_only) {
            if(auto saved = theme_library()->active()) apply_theme(*saved);
            preload_fixed_components();
        }
    }

    void shell::create_targets()
    {
        namespace rhi = auroreengine::rhi;
        const rhi::Extent2D extent = win->present_extent();
        if(extent.width == 0 || extent.height == 0) return;
        const auto present_format = win->present_format();
        // The scene is written through a UNORM view (its shaders encode sRGB
        // themselves) and sampled through the presentation format.
        const auto storage = present_format == rhi::PixelFormat::BGRA8Srgb ? rhi::PixelFormat::BGRA8Unorm :
            present_format == rhi::PixelFormat::RGBA8Srgb ? rhi::PixelFormat::RGBA8Unorm : present_format;
        auto previous_present = std::move(present_target);
        auto previous_background = std::move(background_target);
        const bool depth = previous_background && previous_background.depth_ready();
        background_target = win->rhi().create_render_target({
            .extent = extent, .color_format = storage, .depth_format = rhi::PixelFormat::D32F,
            .samples = win->config.sampleCount,
            .sampled_format = storage != present_format ? present_format : rhi::PixelFormat::Undefined,
            .color_usage = rhi::TextureUsage::TransferSrc, .depth_on_demand = true,
            .debug_name = "XMB Shell Background"}, previous_background ? &previous_background : nullptr);
        // Depth is allocated only once a 3D theme draw has needed it.
        if(depth) win->rhi().ensure_depth(background_target);
        present_target = create_present_target({.samples = win->config.sampleCount,
            .share_msaa = win->config.sampleCount != rhi::SampleCount::e1 ? &background_target : nullptr,
            .debug_name = "XMB Shell"}, previous_present ? &previous_present : nullptr);
    }

    void shell::preload_fixed_components()
    {
        if(fixed_components_loaded) {
            return;
        }

        games->presentation=std::make_unique<app::game_presentation>(*loader);
        menu.preload(*loader);
        news.preload(*loader);

        if(!win->config.headless) {
            const auto sounds = config::CONFIG.asset_directory/"sounds";
            const auto theme = [&](const char* name) { return config::CONFIG.resolve_sound(sounds/name); };
            load_ui_sound(ui_cue::ok, {theme("ok.wav")}, false);
            if(!ui_sounds.has_cue(cue(ui_cue::ok))) spdlog::warn("sdl::mix::LoadWAV: {}", sdl::mix::GetError());
            // The stock ok.wav last, so the UI is never silent.
            load_ui_sound(ui_cue::question, {theme("NSE.questionMark.wav"), theme("NSE.questionMark.ogg"), sounds/"ok.wav"}, false);
            load_ui_sound(ui_cue::confirm, {theme("NSE.ui.Confirm.wav"), theme("NSE.ui.Confirm.ogg"), sounds/"ok.wav"}, false);
            load_ui_sound(ui_cue::cancel, {theme("NSE.ui.Cancel.wav"), theme("NSE.ui.Cancel.ogg"), sounds/"ok.wav"}, false);
            load_ui_sound(ui_cue::back, {theme("NSE.clicker.Cancel.wav"), theme("NSE.clicker.Cancel.ogg"), sounds/"ok.wav"}, false);
            // Only the Original soundscape has an error notification; with
            // Classic, errors open with the ordinary question sound.
            if(const auto error_file=config::CONFIG.soundscape_sound("error"))
                load_ui_sound(ui_cue::error, {*error_file}, false);
            // Triangle's options panel: Original's own sound, else the cursor's.
            if(const auto options_file=config::CONFIG.soundscape_sound("options"))
                load_ui_sound(ui_cue::options, {*options_file}, false);
        }

        reload_button_icons();

        cursorTexture = std::make_unique<texture>(loader->make_texture());
        loader->loadTexture(cursorTexture.get(), existing_asset_or_fallback(
            config::CONFIG.asset_directory/"icons/icon_cursor.png",
            config::CONFIG.asset_directory/"icons/icon_category_settings.png"));

        app::migrate_legacy_passcode();
        // Push startup splash overlay (plays jingle, fades text). Headless
        // runs keep their settled-scene default unless visual verification
        // explicitly opts into the real boot overlay.
        if(((!win->config.headless || config::CONFIG.freshSession) && config::CONFIG.initialSetupRequired) ||
           std::getenv("OPENXMB_SETUP_PAGE") || truthy_environment_flag("OPENXMB_FORCE_SETUP")) {
            begin_initial_setup();
        } else if(win->config.headless && truthy_environment_flag("OPENXMB_HEADLESS_GAMEBOOT")) {
            const char* brand_env = std::getenv("OPENXMB_PREVIEW_GAMEBOOT_BRAND");
            const auto brand = (brand_env && std::string_view(brand_env) == "ps3")
                ? openxmb::xmb::GamebootBrand::ps3
                : ((brand_env && std::string_view(brand_env) == "ps2")
                    ? openxmb::xmb::GamebootBrand::ps2_native
                    : ((brand_env && std::string_view(brand_env) == "psp")
                        ? openxmb::xmb::GamebootBrand::psp
                        : openxmb::xmb::GamebootBrand::openxmb));
            std::filesystem::path preview_content;
            if(const char* content_env = std::getenv("OPENXMB_PREVIEW_GAMEBOOT_CONTENT"); content_env && *content_env) {
                preview_content = std::filesystem::u8path(content_env);
            }
            start_gameboot(brand, {}, preview_content);
        } else if(!win->config.headless || force_headless_startup_overlay()) {
            shader_time_zero = std::chrono::steady_clock::now();
            startup_timeline.reset();
            // The sign-in screen appears when the intro would reveal the
            // XMB (see tick), not before: nothing of it shows during the
            // coldboot, and the XMB never appears ahead of it.
            signin_pending = app::sign_in_locked() && (!win->config.headless || truthy_environment_flag("OPENXMB_FORCE_SIGNIN"));
            emplace_overlay<app::startup_overlay>();
        }
        reload_trophy_sound();
        openxmb::desktop::updater::finalize_post_update_cleanup(config::CONFIG.exe_directory);
        // Headless visual harness previews for unified PS3 toast & System Update screens
        if(win->config.headless) {
            if(const char* toast_env = std::getenv("OPENXMB_PREVIEW_TOAST"); toast_env && *toast_env) {
                const std::string_view kind(toast_env);
                if(kind == "friend") {
                    static_cast<void>(games->trophy_notices.push_social({{}, "Marcus is now online.",
                        config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_friend.png")}));
                } else if(kind == "screenshot") {
                    static_cast<void>(games->trophy_notices.push_social({{}, "Screenshot saved",
                        config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/actions/screenshot.png")}));
                } else if(kind == "update") {
                    static_cast<void>(games->trophy_notices.push_social({{}, "A new system software update is available.",
                        config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_update.png")}));
                } else if(kind == "trophy") {
                    static_cast<void>(games->trophy_notices.push_social({"RPCS3 trophy earned", "The First Step",
                        config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_trophy.png")}));
                }
                games->trophy_notices.start(app::session_xmb::seconds() - 1.5);
            }
            if(const char* upd_env = std::getenv("OPENXMB_PREVIEW_UPDATE"); upd_env && *upd_env) {
                const std::string_view kind(upd_env);
                const auto upd_icon = config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_update.png");
                if(kind == "downloading") {
                    emplace_overlay<app::system_update_overlay>(app::system_update_overlay::PreviewSpec{
                        "0.4.0-beta.5", "Downloading...", 0.42, 5400000, 12800000});
                } else if(kind == "installing") {
                    emplace_overlay<app::system_update_overlay>(app::system_update_overlay::PreviewSpec{
                        "0.4.0-beta.5", "Installing...", 0.74, 0, 0});
                } else if(kind == "available") {
                    auto* dlg = emplace_overlay<app::message_overlay>(
                        "System Update",
                        "The latest version of the system software is 0.4.0-beta.5.\nData size: 12.2 MB (Delta update)\n\nDo you want to download and install this update?",
                        std::vector<std::string>{"Accept", "Cancel"});
                    dlg->set_icon(upd_icon);
                } else if(kind == "uptodate") {
                    auto* dlg = emplace_overlay<app::message_overlay>(
                        "System Update",
                        "The system software is up to date.\n\nThe latest version of the system software has already been installed.",
                        std::vector<std::string>{"OK"});
                    dlg->set_icon(upd_icon);
                }
            }
            if(const char* rp_env = std::getenv("OPENXMB_PREVIEW_REMOTEPLAY"); rp_env && *rp_env) {
                const std::string_view kind(rp_env);
                using RPView = app::remote_play_overlay::View;
                using RPHost = openxmb::desktop::remote_play::RemoteHost;
                if(kind == "hosts") {
                    emplace_overlay<app::remote_play_overlay>(app::remote_play_overlay::PreviewSpec{
                        RPView::hosts,
                        {
                            {"living-room", "Living Room Gaming PC", "192.168.1.42", true, true, {"OpenXMB", "Steam Big Picture", "Desktop"}},
                            {"studio", "Studio Workstation", "192.168.1.88", false, true, {}},
                        },
                        {}, {}, {}, -1.0, 0, 0, {}});
                } else if(kind == "pin") {
                    emplace_overlay<app::remote_play_overlay>(app::remote_play_overlay::PreviewSpec{
                        RPView::pairing, {}, "Studio Workstation", "4829", {}, -1.0, 0, 0, {}});
                } else if(kind == "apps") {
                    emplace_overlay<app::remote_play_overlay>(app::remote_play_overlay::PreviewSpec{
                        RPView::apps, {}, "Living Room Gaming PC", {}, {}, -1.0, 0, 0,
                        {"OpenXMB", "Steam Big Picture", "Desktop", "Elden Ring"}});
                } else if(kind == "install") {
                    emplace_overlay<app::remote_play_overlay>(app::remote_play_overlay::PreviewSpec{
                        RPView::installing, {}, {}, {}, "Downloading Moonlight...", 0.58, 31500000, 54000000, {}});
                }
            }
        }
        fixed_components_loaded = true;
    }

    void shell::prepare_frames(std::uint32_t imageCount)
    {
        font_render->set_target_extent({win->swapchainExtent.width, win->swapchainExtent.height});
        if(wordmark_font_render) wordmark_font_render->set_target_extent({win->swapchainExtent.width, win->swapchainExtent.height});
        image_render->set_target_extent({win->swapchainExtent.width, win->swapchainExtent.height});
        simple_render->set_target_extent({win->swapchainExtent.width, win->swapchainExtent.height});

        // recreateSwapchain has already idled the device. Targets are rebuilt
        // for the new extent; pipelines are prepared again only when a pass
        // layout changed (sample count, format or final layout).
        const auto previous_passes = rhi_all_passes();
        create_targets();
        if(rhi_all_passes() != previous_passes) {
            font_render->rebuild_pipelines(rhi_shell_passes());
            if(wordmark_font_render) wordmark_font_render->rebuild_pipelines(rhi_shell_passes());
            image_render->preload(rhi_all_passes());
            simple_render->preload(rhi_all_passes());
            if(monthly_background_ready) {
                try {
                    monthly_background_render->preload(rhi_background_passes());
                    monthly_background_failed = false;
                } catch(const std::exception& error) {
                    monthly_background_failed = true;
                    spdlog::error("Monthly-background Vulkan pipeline initialization failed ({}); using the safe clear-colour fallback", error.what());
                }
            }
#if OPENXMB_ENABLE_VIDEO_PLAYER
            video_background_render->preload(rhi_background_passes());
#endif
            if(procedural_wave_ready) procedural_wave_render->preload(rhi_background_passes());
            try {
                const auto shell_pass = rhi_shell_passes();
                firmware_glass_icon_render->preload(shell_pass);
            } catch(const std::exception& error) {
                spdlog::error("Firmware glass icon pipeline recreation failed ({})", error.what());
            }
            try {
                firmware_wave_render->preload(rhi_background_passes());
                // Visual-harness hook: exercise the monthly-background and
                // procedural-wave fallback path that firmware-wave failure uses.
                firmware_wave_failed = std::getenv("OPENXMB_FORCE_LEGACY_BACKGROUND") != nullptr;
            } catch(const std::exception& error) {
                firmware_wave_failed = true;
                spdlog::error("Firmware-wave Vulkan pipeline initialization failed ({}); falling back to procedural wave", error.what());
            }
            if(gaia_visualizer && gaia_visualizer->ready()) {
                try {
                    gaia_visualizer->preload(rhi_background_passes());
                    gaia_visualizer_failed = false;
                } catch(const std::exception& error) {
                    gaia_visualizer_failed = true;
                    spdlog::error("Gaia visualizer recreation failed ({})", error.what());
                }
            }
            if(canyon_visualizer_ready) {
                try {
                    canyon_visualizer->preload(rhi_background_passes());
                    canyon_visualizer_failed = false;
                } catch(const std::exception& error) {
                    canyon_visualizer_failed = true;
                    spdlog::error("Canyon visualizer recreation failed ({})", error.what());
                }
            }
        }
        if(firmware_wave_render && !firmware_wave_failed) {
            firmware_wave_render->prepare({win->swapchainExtent.width, win->swapchainExtent.height});
        }
        if(firmware_dialog_blur) firmware_dialog_blur->prepare({win->swapchainExtent.width, win->swapchainExtent.height});
#if OPENXMB_ENABLE_VIDEO_PLAYER
        video_background_render->prepare(imageCount);
#endif

    }

    void shell::ensure_background_depth() {
        if(background_target && !background_target.depth_ready()) win->rhi().ensure_depth(background_target);
    }

    void shell::reload_language() {
        try {
            const auto started=std::chrono::steady_clock::now();
            const std::string& lang = config::CONFIG.language;
            openxmb::localization::shell_locale::apply(lang, config::CONFIG.locale_directory);
            // Setup's translated strings and script fallbacks are already
            // resident. Rebuilding hidden menus or font pipelines stalls input.
            if(!initial_setup_active)reload_menu();
            const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
            spdlog::debug("Language '{}' applied in {:.3f} ms; setup={}, font resources retained",lang,elapsed,initial_setup_active);
        } catch(const std::exception& e) {
            spdlog::error("reload_language failed: {}", e.what());
        }
    }

    void shell::render_frame(auroreengine::rhi::CommandList& cmd, std::uint32_t frame)
    {
        tick();

        auto now = std::chrono::steady_clock::now();
        // The passive trophy host's framebuffer is only the banner: no shell
        // background, blur or dim, and a transparent clear.
        const bool passive_notice=games->notice&&games->notice->active();
        const bool composited=ingame_mode||passive_notice;

        if(theme->active && !theme->active->animation.empty()) {
            try {
                if(!config::CONFIG.enabled("power.reduced.motion",false))theme->animation_seconds+=std::chrono::duration<double>(now-theme->sampled).count();
                theme->sampled=now;
                const auto seconds=theme->animation_seconds;
                theme->frame = openxmb::themes::ThemeLibrary::sample_animation(*theme->active,
                    fixed_wave_seconds_from_environment().value_or(seconds));
                std::vector<std::filesystem::path> needed;
                if(!theme->frame.background.empty()) needed.push_back(theme->frame.background);
                for(const auto& layer : theme->frame.layers) needed.push_back(layer.image);
                for(const auto& draw : theme->frame.draws) needed.push_back(draw.image);
                for(const auto& path : needed) {
                    const auto ext=path.extension().string();
                    const bool video=ext==".mp4" || ext==".webm" || ext==".mkv" || ext==".mov" || ext==".avi";
#if OPENXMB_ENABLE_VIDEO_PLAYER
                    if(video && path==theme->frame.background) {
                        if(background_video_path!=path) { video_background_render->set_path(path); background_video_path=path; }
                        continue;
                    }
#endif
                    if(path.empty() || video || theme->textures.contains(path)) continue;
                    std::size_t bytes=0;
                    for(const auto& [key, value] : theme->textures) if(value->loaded) bytes+=static_cast<std::size_t>(value->width)*value->height*4;
                    if(theme->textures.size()>=128 || bytes>128u*1024u*1024u) {
                        win->waitIdle();
                        std::erase_if(theme->textures,[&](const auto& item) { return std::find(needed.begin(),needed.end(),item.first)==needed.end(); });
                        if(theme->textures.size()>=128) break;
                    }
                    auto image=std::make_unique<texture>(loader->make_texture());
                    loader->loadTexture(image.get(),path);
                    theme->textures.emplace(path,std::move(image));
                }
            } catch(const std::exception& error) { spdlog::warn("Theme animation failed: {}",error.what()); }
        }
#if OPENXMB_ENABLE_VIDEO_PLAYER
        const bool background_video_active=!background_video_path.empty() && !composited &&
            (config::CONFIG.backgroundType==config::config::background_type::video || theme->frame.background==background_video_path);
        video_background_render->set_active(background_video_active);
        video_background_render->tick();
#endif
        menu.prepare_icons();
        {
            auto& glyph_cmd = cmd;
            font_render->stage_glyphs(glyph_cmd);
            if(wordmark_font_render) wordmark_font_render->stage_glyphs(glyph_cmd);
        }
        if(games->presentation) { auto& upload_cmd = cmd; games->presentation->upload(upload_cmd,frame,win); }
#if OPENXMB_ENABLE_VIDEO_PLAYER
        {
            auto& rhi_cmd = cmd;
            video_background_render->prerender(rhi_cmd, frame);
        }
#endif
        {
            auto& overlay_cmd = cmd;
            for(auto& overlay : std::views::reverse(overlays)) {
                overlay->prerender(overlay_cmd, frame, this);
            }
        }
        {
            const auto wall_now = openxmb::xmb::wall_clock_now();
            auto themeColour = utils::xmb_resolve_theme_colour(wall_now);
            glm::vec3 baseThemeColour = themeColour.base_colour;
            const auto local_time = shell_civil_time().value_or(openxmb::setup::CivilTime{});
            const auto local_hour = static_cast<float>(local_time.hour) +
                static_cast<float>(local_time.minute) / 60.0F +
                static_cast<float>(local_time.second) / 3600.0F;
            const auto day_night_hour =
                utils::xmb_effective_day_night_hour(local_hour);
            const auto original_gradient =
                openxmb::xmb::resolve_background_gradient(
                    local_time.month-1, day_night_hour);
            const auto manual_gradient =
                openxmb::xmb::resolve_manual_background_gradient(
                    {themeColour.base_colour.r, themeColour.base_colour.g,
                     themeColour.base_colour.b},
                    day_night_hour);
            auto background_gradient = config::CONFIG.themeOriginalColour
                ? original_gradient
                : manual_gradient;
            // Startup shows the month's standard colour at full daylight and
            // hands over to the user's colour and time of day as the menu
            // reveals (boot.customise), rather than cutting to them.
            const auto boot = startup_sample();
            const auto startup_gradient =
                openxmb::xmb::resolve_background_gradient(local_time.month-1, 12.0F);
            const float customise = static_cast<float>(boot.customise);
            // xmb-web's Original background lets the calendar-driven gradient
            // carry the hue.  The captured ribbon and dust/glints stay close to
            // neutral silver/white so they read over every month instead of
            // forcing the older OpenXMB theme colour (which made the scene feel
            // stuck on June/cyan).
            const double launch_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-shader_time_zero).count();
            const auto preview_music=preview_music_seconds_from_environment();
            const auto preview_vis=preview_visualizer_from_environment();
            const bool preview_scene=(preview_music&&launch_seconds>=*preview_music)||preview_vis.has_value();
            const bool music_scene=preview_scene||std::any_of(overlays.begin(),overlays.end(),[](const auto& overlay){return overlay->music_background();});
            const bool reactive_scene=preview_scene||std::any_of(overlays.begin(),overlays.end(),[](const auto& overlay){return overlay->music_reactive();});
            const std::string visualizer_pref=preview_vis.value_or(config::CONFIG.preference("music.visualizer","Wave"));
            const bool vis_or_fading = reactive_scene || procedural_wave_render->music_mix() > 0.001F;
            // The Time Zone globe: through black from the background to the
            // Earth over ~1.1 s, gliding between places as the zone changes.
            {
                const auto stepped=std::chrono::steady_clock::now();
                const float dt=globe.stepped==std::chrono::steady_clock::time_point{}?0.0F
                    :std::clamp(std::chrono::duration<float>(stepped-globe.stepped).count(),0.0F,0.1F);
                globe.stepped=stepped;
                const bool reduced=config::CONFIG.enabled("power.reduced.motion",false);
                const float goal=globe.target?1.0F:0.0F;
                const float step=reduced?1.0F:dt/(globe.target?1.1F:1.4F);
                globe.mix=goal>globe.mix?std::min(goal,globe.mix+step):std::max(goal,globe.mix-step);
                if(globe.target) {
                    if(!globe.placed||reduced||globe.mix<0.4F) {globe.shown=*globe.target;globe.placed=true;}
                    else globe.shown=openxmb::xmb::approach(globe.shown,*globe.target,1.0-std::exp(-static_cast<double>(dt)*4.5));
                } else if(globe.mix<=0.0F) globe.placed=false;
            }
            const bool globe_wanted=globe.target||globe.mix>0.0F;
            if((globe_wanted||(vis_or_fading && visualizer_pref=="Gaia")) && gaia_visualizer && !gaia_visualizer->ready() && !gaia_visualizer_failed) {
                try {
                    gaia_visualizer->preload(rhi_background_passes());
                } catch(const std::exception& error) {
                    gaia_visualizer_failed = true;
                    spdlog::error("Gaia visualizer lazy initialization failed ({})", error.what());
                }
            }
            if(vis_or_fading && (visualizer_pref=="Canyon"||visualizer_pref=="Flow") && canyon_visualizer && !canyon_visualizer_ready && !canyon_visualizer_failed) {
                try {
                    canyon_visualizer->preload(rhi_background_passes());
                    canyon_visualizer_ready = true;
                } catch(const std::exception& error) {
                    canyon_visualizer_failed = true;
                    spdlog::error("Canyon visualizer lazy initialization failed ({})", error.what());
                }
            }
            const bool gaia_scene=vis_or_fading&&visualizer_pref=="Gaia"&&gaia_visualizer&&gaia_visualizer->ready()&&!gaia_visualizer_failed;
            const bool globe_scene=globe_wanted&&gaia_visualizer&&gaia_visualizer->ready()&&!gaia_visualizer_failed;
            if(gaia_scene || globe_scene) {
                gaia_last_used_ = std::chrono::steady_clock::now();
            } else if(gaia_visualizer && gaia_visualizer->ready() &&
                      gaia_last_used_.time_since_epoch().count() != 0 &&
                      std::chrono::steady_clock::now() - gaia_last_used_ > std::chrono::seconds(3)) {
                gaia_visualizer->unload(win);
                gaia_last_used_ = {};
            }
            const float globe_black=globe_scene?std::clamp(globe.mix/0.45F,0.0F,1.0F):0.0F;
            const float globe_earth=globe_scene?std::clamp((globe.mix-0.4F)/0.6F,0.0F,1.0F):0.0F;
            const auto ease=[](float v){return v*v*(3.0F-2.0F*v);};
            // The wave keeps running beneath the globe: stopping it while
            // covered made it restart its own fade on the way back.
            const bool canyon_scene=vis_or_fading&&(visualizer_pref=="Canyon"||visualizer_pref=="Flow")&&canyon_visualizer&&canyon_visualizer->ready()&&!canyon_visualizer_failed;
            const bool music_vis_off=reactive_scene&&visualizer_pref=="Off";
            const bool flow_scene=false;
            procedural_wave_render->flow_mode=false;
            procedural_wave_render->visualizer_time=-1.0F;
            // Preserve the departing scene's endpoint until its mix reaches
            // zero; switching endpoints on close made the ribbon jump first.
            if(music_scene)procedural_wave_render->music_vertical=reactive_scene?0.065F:0.34F;
            const auto& music_snapshot=openxmb::music::service().snapshot();
            bool reactive_audio=reactive_scene&&music_snapshot.status==openxmb::music::Status::playing&&!config::CONFIG.enabled("power.reduced.motion",false);
            auto spectrum=music_snapshot.spectrum;
            // OPENXMB_PREVIEW_MUSIC_BEAT feeds the preview a synthetic 120 BPM
            // track (kick, drifting mids and hats) for repeatable captures.
            if(preview_scene&&(std::getenv("OPENXMB_PREVIEW_MUSIC_BEAT")||preview_vis.has_value())) {
                const double beat_t = fixed_wave_seconds_from_environment().value_or(launch_seconds);
                const auto beat=std::fmod(beat_t*2.0,1.0);
                const auto kick=static_cast<float>(std::exp(-beat*5.5)*(0.65+0.35*std::sin(beat_t*0.4)));
                for(std::size_t i=0;i<spectrum.size();++i)
                    spectrum[i]=i<8?0.12F+0.48F*kick:i<16?static_cast<float>(0.22+0.12*std::sin(beat_t*1.3+i)):static_cast<float>(0.14+0.10*std::sin(beat_t*7.0+i));
                reactive_audio=true;
            }
            // Compute smoothed bass / mid / treble energy from the 24-band spectrum
            float raw_bass = 0.0F, raw_mid = 0.0F, raw_treble = 0.0F;
            if(reactive_audio) {
                for(std::size_t i = 0; i < 6; ++i) raw_bass += spectrum[i];
                for(std::size_t i = 6; i < 15; ++i) raw_mid += spectrum[i];
                for(std::size_t i = 15; i < 24; ++i) raw_treble += spectrum[i];
                raw_bass /= 6.0F;
                raw_mid /= 9.0F;
                raw_treble /= 9.0F;
            }
            // About 65 ms to follow the song, at any frame rate.
            const double music_dt = std::clamp(launch_seconds - music_smooth_seconds, 0.0, 0.1);
            music_smooth_seconds = launch_seconds;
            const float smooth_k = static_cast<float>(1.0 - std::exp(-music_dt * 15.0));
            music_bass_smooth += (raw_bass - music_bass_smooth) * smooth_k;
            music_mid_smooth += (raw_mid - music_mid_smooth) * smooth_k;
            music_treble_smooth += (raw_treble - music_treble_smooth) * smooth_k;
            procedural_wave_render->set_music_signal(spectrum,reactive_audio,music_snapshot.generation);
            procedural_wave_render->set_music_mode(music_scene && !music_vis_off);
            const float music_mix=music_vis_off ? 0.0F : (preview_vis.has_value() ? 1.0F : procedural_wave_render->music_mix());
            background_gradient.music_mix=music_mix;
            if(flow_scene) {background_gradient.top_rgb={0,0,0};background_gradient.bottom_rgb={0,0,0};background_gradient.music_mix=0;}
            glm::vec3 effect_color=glm::mix(
                glm::vec3(startup_gradient.bottom_rgb[0],startup_gradient.bottom_rgb[1],startup_gradient.bottom_rgb[2]),
                glm::vec3(background_gradient.bottom_rgb[0],background_gradient.bottom_rgb[1],background_gradient.bottom_rgb[2]),customise);
            effect_color=glm::mix(glm::min(effect_color*1.6F,glm::vec3(1.0F)),glm::vec3(1.0F),0.35F);
            // The boot wave emerges neutral silver on black and takes on the
            // theme tint as the background exposes.
            if(boot.background_active)
                effect_color=glm::mix(glm::vec3(0.82F),effect_color,std::clamp(static_cast<float>(boot.background_exposure_top),0.0F,1.0F));
            const glm::vec3 original_effect_tint=glm::mix(effect_color,glm::vec3(192.0F/255,108.0F/255,200.0F/255),music_mix);
            // On the still-black screen the boot wave is about half as bright
            // as once the background exposes (RPCS3 boot).
            const float original_effect_brightness = static_cast<float>(boot.wave_gain)*
                (boot.background_active?0.45F+0.55F*std::clamp(static_cast<float>(boot.background_exposure_top),0.0F,1.0F):1.0F);
            const bool can_render_monthly_background =
                (music_scene||music_mix>0.001F||config::CONFIG.backgroundType ==
                    config::config::background_type::original) &&
                monthly_background_render->pipelines_ready() &&
                !monthly_background_failed;
            // Always tint the background clear colour (for both Original and Classic)
            auto color = auroreengine::rhi::ClearValue::rgba(0.0f, 0.0f, 0.0f, 1.0f);
            if(!can_render_monthly_background) {
                glm::vec3 c = themeColour.shaded_colour;
                color = auroreengine::rhi::ClearValue::rgba(c.r, c.g, c.b, 1.0f);
            }
            if(passive_notice) color = auroreengine::rhi::ClearValue::rgba(0.0f, 0.0f, 0.0f, 0.0f);
            else if(ingame_mode) {
                const float visibility=games->overlay&&games->overlay->active()?games->overlay->motion().opacity:1.0F;
                float scrim = 0.65f;
#ifdef _WIN32
                // Legacy D3D9 exclusive-fullscreen games (e.g. Half-Life 2) auto-minimize
                // when Windows activates the overlay; use an opaque clear so the desktop
                // and taskbar behind them NEVER bleed through (if we captured the live game
                // frame before opening, it is drawn right over this clear inside the pass).
                if(games->target && IsIconic(reinterpret_cast<HWND>(games->target->handle))) {
                    scrim = 1.0f;
                }
#endif
                color = auroreengine::rhi::ClearValue::rgba(0.025f, 0.025f, 0.032f, scrim*visibility);
            }
            // Original draws the firmware's silk wave ribbon with sparkles;
            // Classic draws the exact same firmware silk wave ribbon without sparkles.
            const bool classic_background = config::CONFIG.backgroundType == config::config::background_type::wave;
            const bool use_custom_music_vis = !composited && (gaia_scene || canyon_scene) && music_mix > 0.001F;
            const bool custom_music_vis_opaque = use_custom_music_vis && music_mix >= 0.999F;
            // The firmware wave keeps drawing while a gameboot is black: the
            // shell's window can show behind a launched app without the
            // gameboot over it, and skipping the wave there fell back to the
            // old procedural wave.
            const bool use_firmware_original =
                !composited && !custom_music_vis_opaque &&
                (config::CONFIG.backgroundType == config::config::background_type::original || classic_background) &&
                !flow_scene &&
                firmware_wave_render && firmware_wave_render->ready() && !firmware_wave_failed;
            firmware_background_drawn_ = use_firmware_original || use_custom_music_vis;
            openxmb::xmb::FirmwareWaveRenderInput fw_input{};
            // Glass icons follow the hour's ICONS.mnu whatever the background.
            glass_scene_icons = openxmb::xmb::resolve_firmware_scene(day_night_hour).icons;
            if(use_firmware_original) {
                fw_input.month_zero_based = local_time.month - 1;
                fw_input.day_of_month = local_time.day;
                fw_input.local_hour = day_night_hour;
                fw_input.wave_seconds = config::CONFIG.enabled("power.reduced.motion", false)
                    ? 0.0
                    : fixed_wave_seconds_from_environment().value_or(launch_seconds);
                fw_input.waves_enabled = procedural_wave_render->waves_enabled;
                fw_input.sheet_shading = false;
                fw_input.particles_enabled = !classic_background &&
                    !config::CONFIG.enabled("power.reduced.motion", false) &&
                    procedural_wave_render->particles_enabled;
                fw_input.use_custom_colour = !config::CONFIG.themeOriginalColour;
                fw_input.custom_colour = {baseThemeColour.r, baseThemeColour.g, baseThemeColour.b};
                fw_input.ribbon_gain = original_effect_brightness;
                fw_input.particle_gain = original_effect_brightness;
                fw_input.boot_active = boot.background_active;
                fw_input.boot_exposure_top = static_cast<float>(boot.background_exposure_top);
                fw_input.boot_exposure_bottom = static_cast<float>(boot.background_exposure_bottom);

                // Resolve firmware scene override (env preset > gameboot swoop > initial_setting > coldboot > music_1)
                std::optional<double> gameboot_elapsed = fixed_gameboot_seconds_from_environment();
                openxmb::xmb::BootStyle gameboot_style = openxmb::xmb::BootStyle::standard;
                if(const char* env_gb = std::getenv("OPENXMB_GAMEBOOT_STYLE"); env_gb && *env_gb) {
                    gameboot_style = openxmb::xmb::resolve_boot_pack(
                        openxmb::xmb::BootPackKind::gameboot, env_gb,
                        {config::CONFIG.asset_directory, openxmb::integrations::user_data_directory()}).style;
                }
                if(!gameboot_elapsed) {
                    // The launch sequence owns the clock; after gameboot5 the
                    // scene simply holds while the overlay stays up.
                    for(const auto& overlay : overlays)
                        if(const auto* boot = dynamic_cast<const app::gameboot_overlay*>(overlay.get())) {
                            gameboot_elapsed = boot->elapsed();
                            gameboot_style = boot->style();
                        }
                }

                std::optional<openxmb::xmb::SessionReturnSample> session_return;
                for(const auto& overlay : overlays)
                    if(const auto* back = dynamic_cast<const app::session_return_overlay*>(overlay.get()))
                        session_return = back->sample();

                // After a skipped warning the menu is up before the wave has
                // settled, so whatever comes next starts from where it is.
                const bool music_wave = (music_scene && !music_vis_off && !gaia_scene && !canyon_scene) ||
                                        (!gaia_scene && !canyon_scene && music_mix > 0.001F);
                const bool prototype_coldboot = coldboot_pack().style == openxmb::xmb::BootStyle::prototype_090;
                const bool settling = prototype_coldboot && coldboot_wave_seconds >= 0.0 &&
                                      boot.shape_seconds < openxmb::xmb::kPrototypeSettledSeconds;
                const auto home_scene = [&] {
                    return settling ? openxmb::xmb::resolve_firmware_coldboot_scene_prototype_090(
                                          boot.elapsed_seconds, day_night_hour, boot.shape_seconds)
                                    : openxmb::xmb::resolve_firmware_scene(day_night_hour);
                };

                if(const auto env_preset = firmware_scene_preset_from_environment()) {
                    fw_input.use_scene_override = true;
                    fw_input.scene_override = openxmb::xmb::resolve_firmware_preset(*env_preset, day_night_hour);
                    fw_input.boot_active = false;
                    fw_input.ribbon_gain = 1.0F;
                    fw_input.particle_gain = 1.0F;
                    if(*env_preset == openxmb::xmb::FirmwareScenePreset::music_1 ||
                       *env_preset == openxmb::xmb::FirmwareScenePreset::welcome_1 ||
                       *env_preset == openxmb::xmb::FirmwareScenePreset::welcome_2 ||
                       *env_preset == openxmb::xmb::FirmwareScenePreset::initial_setting ||
                       *env_preset == openxmb::xmb::FirmwareScenePreset::coldboot1 ||
                       *env_preset == openxmb::xmb::FirmwareScenePreset::coldboot2 ||
                       *env_preset == openxmb::xmb::FirmwareScenePreset::black) {
                        fw_input.use_custom_colour = false;
                    }
                } else if(gameboot_elapsed) {
                    fw_input.use_scene_override = true;
                    const auto base_tod = home_scene();
                    fw_input.boot_active = false;
                    fw_input.ribbon_gain = 1.0F;
                    fw_input.particle_gain = 1.0F;
                    const double gt = *gameboot_elapsed;
                    if(gameboot_style == openxmb::xmb::BootStyle::prototype_090) {
                        fw_input.scene_override = openxmb::xmb::resolve_firmware_gameboot_scene_prototype_090(
                            gt, base_tod);
                    } else {
                        fw_input.scene_override = openxmb::xmb::resolve_firmware_gameboot_scene(
                            gt, base_tod);
                        // Retail PS3 gameboot bottom-right XMB colour underglow (AF5V8y78yGk @ 0:20.0):
                        // retains a soft pool of the active XMB colour in the bottom-right corner
                        // as the ribbon clears out, fading cleanly to pure black as the logo blooms.
                        if(gt >= 0.18 && gt <= 1.45) {
                            const double in_u = std::clamp((gt - 0.18) / 0.32, 0.0, 1.0);
                            const double out_u = std::clamp((gt - 0.62) / 0.83, 0.0, 1.0);
                            const float env = static_cast<float>((in_u * in_u * (3.0 - 2.0 * in_u)) *
                                                                 (1.0 - out_u * out_u * (3.0 - 2.0 * out_u)));
                            const glm::vec3 underglow_rgb = config::CONFIG.themeOriginalColour
                                ? glm::vec3(background_gradient.bottom_rgb[0], background_gradient.bottom_rgb[1], background_gradient.bottom_rgb[2])
                                : glm::vec3(baseThemeColour.r, baseThemeColour.g, baseThemeColour.b);
                            fw_input.corner_glow = {underglow_rgb.r, underglow_rgb.g, underglow_rgb.b, env * 0.52F};
                            fw_input.corner_geom = {0.82F, 0.96F, 1.25F, 1.72F};
                        }
                    }
                } else if(session_return) {
                    // Back from a game: black, then sparkles, then the ribbon
                    // as the sky exposes.
                    fw_input.use_scene_override = true;
                    fw_input.scene_override = openxmb::xmb::resolve_firmware_return_scene(
                        session_return->sky, day_night_hour);
                    fw_input.boot_active = false;
                    fw_input.ribbon_gain = static_cast<float>(session_return->ribbon);
                    fw_input.particle_gain = static_cast<float>(session_return->sparkles);
                    if(session_return->sky < 0.5) fw_input.use_custom_colour = false;
                } else if(initial_setup_active) {
                    fw_input.use_scene_override = true;
                    fw_input.scene_override = openxmb::xmb::resolve_firmware_preset(
                        openxmb::xmb::FirmwareScenePreset::initial_setting, day_night_hour);
                    fw_input.boot_active = false;
                    fw_input.use_custom_colour = false;
                    fw_input.ribbon_gain = 1.0F;
                    fw_input.particle_gain = 1.0F;
                } else if(boot.background_active || boot.customise < 0.999 || (settling && !music_wave)) {
                    fw_input.restart_wave = coldboot_wave_seconds < 0.0 || boot.elapsed_seconds < coldboot_wave_seconds;
                    coldboot_wave_seconds = boot.elapsed_seconds;
                    fw_input.use_scene_override = true;
                    fw_input.scene_override = prototype_coldboot
                        ? openxmb::xmb::resolve_firmware_coldboot_scene_prototype_090(boot.elapsed_seconds, day_night_hour, boot.shape_seconds)
                        : openxmb::xmb::resolve_firmware_coldboot_scene(boot.elapsed_seconds, day_night_hour);
                    fw_input.boot_active = false;
                    // resolve_firmware_coldboot_scene already drives ribbon_colour3/4 from 0..1;
                    // keep ribbon_gain = 1.0 so early coldboot frames are not double-attenuated.
                    fw_input.ribbon_gain = 1.0F;
                    fw_input.particle_gain = static_cast<float>(boot.wave_gain);
                    if(boot.customise < 0.5) {
                        fw_input.use_custom_colour = false;
                    }
                } else if(music_wave) {
                    fw_input.use_scene_override = true;
                    const auto tod_scene = home_scene();
                    auto music_scene_params = openxmb::xmb::resolve_firmware_preset(
                        openxmb::xmb::FirmwareScenePreset::music_1, day_night_hour);
                    const float mix_t = std::clamp(music_mix, 0.0F, 1.0F);
                    // Smoothly ramp live FFT reactivity in with mix_t so the XMB -> Music glide never jerks
                    if(reactive_audio && mix_t > 0.01F) {
                        const float b = music_bass_smooth * mix_t;
                        const float m = music_mid_smooth * mix_t;
                        const float tr = music_treble_smooth * mix_t;
                        // Light only: moving the shape on a beat makes the whole ribbon jump.
                        music_scene_params.brightness *= (1.0F + 0.28F * m + 0.18F * tr);
                        music_scene_params.glare_level *= (1.0F + 0.22F * b + 0.14F * tr);
                        music_scene_params.particles.glare *= (1.0F + 0.65F * tr);
                    }
                    fw_input.scene_override = openxmb::xmb::blend_firmware_scenes(
                        tod_scene, music_scene_params, mix_t);
                    // Ease HDR bloom threshold & exposure in quadratically AFTER bg0 fades into the
                    // darker royal-violet sky so daytime XMB skies never flash overexposed mid-crossfade!
                    const float hdr_t = mix_t * mix_t;
                    fw_input.scene_override.exposure = tod_scene.exposure + (music_scene_params.exposure - tod_scene.exposure) * hdr_t;
                    fw_input.scene_override.glare_thresh = tod_scene.glare_thresh + (music_scene_params.glare_thresh - tod_scene.glare_thresh) * hdr_t;
                    fw_input.scene_override.glare_level = tod_scene.glare_level + (music_scene_params.glare_level - tod_scene.glare_level) * hdr_t;
                    fw_input.bg1_blend = mix_t;
                }

                if(fw_input.use_scene_override) glass_scene_icons = fw_input.scene_override.icons;
                auto& rhi_cmd = cmd;
                firmware_wave_render->prerender(rhi_cmd, fw_input);
            }
            if(!composited && (gaia_scene || globe_scene)) {
                auto& rhi_cmd = cmd;
                gaia_visualizer->ensure_uploaded(rhi_cmd);
            }
            const bool use_bg_depth = theme->active && !composited &&
                std::ranges::any_of(theme->frame.draws, [](const auto& draw) { return draw.depth; });
            if(use_bg_depth) ensure_background_depth();
            const std::array background_clears{color, auroreengine::rhi::ClearValue::depth_stencil(1.0F, 0)};
            image_render->setOutputEncoded(true);
            cmd.begin_pass(background_target, background_clears, use_bg_depth && background_target.depth_ready());

            if(composited && ingame_mode && games->overlay_backdrop &&
               games->overlay_backdrop->loaded.load(std::memory_order_acquire)) {
#ifdef _WIN32
                const bool target_minimized = games->target && IsIconic(reinterpret_cast<HWND>(games->target->handle));
                if(target_minimized) {
                    const float visibility = games->overlay && games->overlay->active() ? games->overlay->motion().opacity : 1.0F;
                    gui_renderer backdrop_gui(cmd, frame, {win->swapchainExtent.width, win->swapchainExtent.height}, font_render.get(), image_render.get(), simple_render.get());
                    const float aspect = static_cast<float>(backdrop_gui.aspect_ratio);
                    backdrop_gui.draw_image(auroreengine::rhi::texture_ref(*games->overlay_backdrop), 0.0F, 0.0F, aspect, 1.0F,
                                            {1.0F, 1.0F, 1.0F, visibility});
                    backdrop_gui.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, 0.58F * visibility});
                }
#endif
            }
            if(!composited) {
                const double vis_time = config::CONFIG.enabled("power.reduced.motion", false)
                    ? 0.0
                    : fixed_wave_seconds_from_environment().value_or(launch_seconds);
                const int preset_env = preview_visualizer_preset_from_environment().value_or(
                    visualizer_preset_offset + static_cast<int>(vis_time / 26.0));
                if(use_firmware_original) {
                    auto& rhi_cmd = cmd;
                    firmware_wave_render->render(rhi_cmd, fw_input);
                }
                if(gaia_scene && music_mix > 0.001F) {
                    openxmb::xmb::GaiaRenderInput gi{};
                    gi.time_seconds = vis_time;
                    gi.bass = music_bass_smooth;
                    gi.mid = music_mid_smooth;
                    gi.treble = music_treble_smooth;
                    gi.preset_index = preview_visualizer_preset_from_environment().value_or(visualizer_preset_offset);
                    gi.orbit_yaw_offset = gaia_orbit_yaw;
                    gi.orbit_pitch_offset = gaia_orbit_pitch;
                    gi.fade_alpha = std::clamp(music_mix, 0.0F, 1.0F);
                    auto& rhi_cmd = cmd;
                    gaia_visualizer->render(rhi_cmd, gi);
                } else if(canyon_scene && music_mix > 0.001F) {
                    openxmb::xmb::CanyonRenderInput ci{};
                    ci.time_seconds = vis_time;
                    ci.spectrum = spectrum;
                    ci.bass = music_bass_smooth;
                    ci.mid = music_mid_smooth;
                    ci.treble = music_treble_smooth;
                    ci.preset_index = preset_env;
                    ci.fade_alpha = std::clamp(music_mix, 0.0F, 1.0F);
                    auto& rhi_cmd = cmd;
                    canyon_visualizer->render(rhi_cmd, ci);
                } else if(!use_firmware_original && (music_scene||music_mix>0.001F||config::CONFIG.backgroundType == config::config::background_type::original||classic_background)) {
                    if(can_render_monthly_background) {
                        if(!monthly_background_ready) {
                            try {
                                monthly_background_render->preload(rhi_background_passes());
                                monthly_background_ready = true;
                            } catch(const std::exception& error) {
                                monthly_background_failed = true;
                                spdlog::error("Monthly-background lazy init failed ({})", error.what());
                            }
                        }
                        if(monthly_background_ready && !monthly_background_failed) {
                            try {
                                const std::array boot_background{
                                    static_cast<float>(boot.background_exposure_top),
                                    static_cast<float>(boot.background_exposure_bottom),
                                    customise,
                                    boot.background_active ? 1.0F : 0.0F,
                                };
                                auto& rhi_cmd = cmd;
                                monthly_background_render->render(
                                    rhi_cmd,
                                    background_gradient, boot_background, &startup_gradient);
                            } catch(const std::exception& error) {
                                monthly_background_failed = true;
                                spdlog::error(
                                    "Monthly-background rendering failed ({}); using the safe clear-colour fallback",
                                    error.what());
                            }
                        }
                    }
                    if(!procedural_wave_ready) {
                        procedural_wave_render->preload(rhi_background_passes());
                        procedural_wave_ready = true;
                    }
                    const bool prev_particles = procedural_wave_render->particles_enabled;
                    if(classic_background) procedural_wave_render->particles_enabled = false;
                    auto& rhi_cmd = cmd;
                    procedural_wave_render->render(
                        rhi_cmd,
                        original_effect_tint, original_effect_brightness,
                        static_cast<float>(config::CONFIG.enabled("power.reduced.motion",false)?36.0:fixed_wave_seconds_from_environment().value_or(boot.wave_boot_time_seconds)));
                    procedural_wave_render->particles_enabled = prev_particles;

                }
                else if(config::CONFIG.backgroundType == config::config::background_type::image) {
                    if(backgroundTexture) {
                        auto& rhi_cmd = cmd;
                        image_render->renderImageSized(rhi_cmd, *backgroundTexture,
                            0.0f, 0.0f,
                            static_cast<int>(win->swapchainExtent.width),
                            static_cast<int>(win->swapchainExtent.height)
                        );
                    }
                }
            }

#if OPENXMB_ENABLE_VIDEO_PLAYER
            if(background_video_active) { auto& rhi_cmd = cmd; video_background_render->render(rhi_cmd); }
#endif
            if(theme->active && !composited) {
                gui_renderer theme_gui(cmd, frame, {win->swapchainExtent.width, win->swapchainExtent.height},font_render.get(),image_render.get(),simple_render.get());
                auto& theme_cmd = theme_gui.commands();
                if(const auto it=theme->textures.find(theme->frame.background);it!=theme->textures.end() && it->second->loaded)
                    image_render->renderImageSized(theme_cmd,*it->second,0,0,win->swapchainExtent.width,win->swapchainExtent.height);
                for(const auto& layer : theme->frame.layers) {
                    const auto it=theme->textures.find(layer.image);
                    if(it!=theme->textures.end() && it->second->loaded)
                        image_render->renderImageSized(theme_cmd,*it->second,layer.x,layer.y,
                            layer.width*win->swapchainExtent.width,layer.height*win->swapchainExtent.height,glm::vec4(1,1,1,layer.opacity));
                }
                for(const auto& draw : theme->frame.draws) {
                    const auto it=theme->textures.find(draw.image);
                    if(it==theme->textures.end() || !it->second->loaded) continue;
                    std::vector<image_renderer::textured_vertex> vertices;
                    vertices.reserve(draw.vertices.size());
                    for(const auto& v:draw.vertices) vertices.push_back({{v.x,v.y,v.z,v.w},{v.u,v.v},{v.color[0],v.color[1],v.color[2],v.color[3]}});
                    theme_gui.draw_textured_triangles(*it->second,vertices,draw.additive,draw.depth);
                }
            }
            if(globe_scene && !composited && globe_black>0.001F) {
                openxmb::xmb::GaiaRenderInput gi{};
                gi.time_seconds = config::CONFIG.enabled("power.reduced.motion", false) ? 0.0 : launch_seconds;
                gi.fade_alpha = ease(globe_black);
                gi.exposure_scale = ease(globe_earth);
                openxmb::xmb::GaiaGeoView geo{};
                geo.focus = openxmb::xmb::earth_direction(globe.shown);
                geo.sun = openxmb::xmb::earth_direction(openxmb::xmb::subsolar_point(shell_instant()));
                // The value list sits on the right; the place sits left of it.
                geo.screen_x = -0.36F;
                gi.geo = geo;
                auto& rhi_cmd = cmd;
                gaia_visualizer->render(rhi_cmd, gi);
            }
            if(games->presentation && !composited) {
                gui_renderer game_gui(cmd, frame, {win->swapchainExtent.width, win->swapchainExtent.height},font_render.get(),image_render.get(),simple_render.get());
                // Pressing X on a game fades its art out with the crossbar,
                // so the gameboot plays over the wave.
                float game_art = 1.0F;
                for(const auto& overlay : overlays)
                    if(dynamic_cast<const app::gameboot_overlay*>(overlay.get())) game_art = std::min(game_art, overlay->menu_visibility());
                    else if(const auto* back = dynamic_cast<const app::session_return_overlay*>(overlay.get()))
                        game_art = std::min(game_art, static_cast<float>(back->sample().art));
                games->presentation->draw_background(game_gui, game_art);
            }
            cmd.end_pass();
            image_render->setOutputEncoded(false);
        }
        double blur_background_progress = utils::progress(now, last_blur_background_change, blur_background_transition_duration);
        const auto startup_blur_radius = std::max(0.0f, startup_background_blur_px);
        const bool use_startup_blur_background = startup_blur_radius > 0.05f;
        const bool opaque_scene=std::any_of(overlays.begin(),overlays.end(),[](const auto& overlay){return overlay->is_opaque();});
        const auto menu_blur_radius = background_only||passive_notice ? 0.0F : media_motion::backdrop(menu.background_blur_px(),opaque_scene);
        const auto menu_dim_alpha = background_only||passive_notice ? 0.0F : media_motion::backdrop(menu.background_dim_alpha(),opaque_scene);
        const bool use_menu_blur_background = menu_blur_radius > 0.05F;
        const bool use_blur_background = !passive_notice && !ingame_mode && (blur_background || blur_background_progress < 1.0 ||
            use_startup_blur_background || use_menu_blur_background);
        auroreengine::rhi::TextureRef composited_background = background_target.color();
        // Dialogs blur the frame the way the PS3 does (glutils ScreenCopy ->
        // ConeFilter x4 -> BlurOutput), LOD rising to the firmware's 3.822 as
        // the dialog fades in. Startup and menu blurs keep the compute path.
        const float modal_blur = static_cast<float>(blur_background ? blur_background_progress : 1.0 - blur_background_progress);
        const float other_blur_radius = std::max(startup_blur_radius,
            menu_blur_radius * static_cast<float>(win->swapchainExtent.height) / 1080.0F);
        const bool use_firmware_dialog_blur = use_blur_background && modal_blur > 0.0F &&
            modal_blur * 20.0F >= other_blur_radius && firmware_dialog_blur && firmware_dialog_blur->ready();
        if(use_firmware_dialog_blur) {
            static bool logged_dialog_blur=false;
            if(!std::exchange(logged_dialog_blur,true)) spdlog::debug("Using the firmware dialog blur");
            auto& rhi_cmd = cmd;
            composited_background = firmware_dialog_blur->render(rhi_cmd, background_target.color(),
                openxmb::xmb::FirmwareDialogBlur::kDialogLod * modal_blur);
        } else if(use_blur_background) {
            // Startup, menu and non-firmware modal blurs: a Gaussian backdrop
            // blur at the strongest source's radius.
            const int modalRadius = static_cast<int>(20 * (blur_background ? blur_background_progress : (1.0 - blur_background_progress)));
            const int startupRadius = static_cast<int>(std::round(startup_blur_radius));
            const int menuRadius = static_cast<int>(std::round(
                menu_blur_radius * static_cast<float>(win->swapchainExtent.height) / 1080.0F));
            const int targetRadius = std::max({modalRadius, startupRadius, menuRadius});
            auto& rhi_cmd = cmd;
            composited_background = backdrop_blur->render(rhi_cmd, background_target.color(),
                {win->swapchainExtent.width, win->swapchainExtent.height}, targetRadius);
        }
        {
            // The present pass leaves each image ready for presentation.
            cmd.begin_pass(present_target, frame, auroreengine::rhi::ClearValue::rgba(0.0f, 0.0f, 0.0f, 0.0f));

            const auto dim_setting=config::CONFIG.preference("power.dim","Off");
            const double dim_seconds=dim_setting=="1 minute"?60:dim_setting=="5 minutes"?300:dim_setting=="10 minutes"?600:0;
            const bool dimmed=dim_seconds>0&&std::chrono::duration<double>(std::chrono::steady_clock::now()-last_activity).count()>dim_seconds;
            const float brightness=std::clamp(static_cast<float>(config::CONFIG.number("display.brightness",1))*(dimmed?0.3F:1.0F),0.0F,1.2F);
            gui_renderer ctx(cmd, frame, {win->swapchainExtent.width, win->swapchainExtent.height}, font_render.get(), image_render.get(), simple_render.get());
            image_render->renderImageSized(ctx.commands(), composited_background,
                0.0f, 0.0f, static_cast<int>(win->swapchainExtent.width), static_cast<int>(win->swapchainExtent.height),glm::vec4(brightness,brightness,brightness,1.0F));
            if(menu_dim_alpha > 0.001F) {
                ctx.draw_rect(glm::vec2{0.0F, 0.0F}, glm::vec2{1.0F, 1.0F},
                    glm::vec4{0.0F, 0.0F, 0.0F, menu_dim_alpha});
            }
            const auto glass_amb_view =
                iconGlassAmbientTexture && iconGlassAmbientTexture->loaded
                    ? auroreengine::rhi::texture_ref(*iconGlassAmbientTexture)
                    : auroreengine::rhi::TextureRef{};
            const auto glass_env_view =
                iconGlassEnvironmentTexture && iconGlassEnvironmentTexture->loaded
                    ? auroreengine::rhi::texture_ref(*iconGlassEnvironmentTexture)
                    : auroreengine::rhi::TextureRef{};
            image_render->setGlassBackground(composited_background);
            image_render->setGlassMaterial(glass_amb_view, glass_env_view);
            if(firmware_glass_icon_render && firmware_glass_icon_render->ready()) {
                firmware_glass_icon_render->begin_frame(cmd, composited_background, glass_amb_view, glass_env_view);
                firmware_glass_icon_render->set_scene_icons(glass_scene_icons);
                openxmb::xmb::FirmwareGlassIconRenderer::set_active(firmware_glass_icon_render.get());
            } else {
                openxmb::xmb::FirmwareGlassIconRenderer::set_active(nullptr);
            }

            if(!background_only) {
                render_gui(ctx);
            }

            cmd.end_pass();
        }
        // This frame was recorded against the current swapchain; a rebuild
        // asked for while recording it happens before the next acquire (the
        // engine submits and presents this frame first).
        if(std::exchange(swapchain_rebuild_pending, false)) {
            if(const auto samples = std::exchange(pending_sample_count, std::nullopt)) win->config.sampleCount = *samples;
            win->swapchainDirty = true;
        }
    }

    void shell::request_swapchain_rebuild(std::optional<auroreengine::rhi::SampleCount> samples) {
        if(win->config.headless || win->config.workaround_no_swapchain) {
            win->waitIdle();
            if(samples) win->config.sampleCount = *samples;
            win->recreateSwapchain();
            return;
        }
        if(samples) pending_sample_count = samples;
        swapchain_rebuild_pending = true;
    }

    void shell::render_gui(gui_renderer& renderer) {
        renderer.text_color = glm::vec4(config::CONFIG.textColor, 1.0F);
        renderer.text_scale = static_cast<float>(config::CONFIG.textScale);
        // Applying persisted settings here also covers a profile with no active
        // imported theme. Unchanged parameters preserve the sampler's history.
        if(procedural_wave_render) {
            static const void* previous_renderer = nullptr;
            static decltype(config::CONFIG.waveParameters) previous_parameters;
            if(previous_renderer != procedural_wave_render.get() || previous_parameters != config::CONFIG.waveParameters) {
                procedural_wave_render->reset_parameters();
                for(const auto& [group, parameters] : config::CONFIG.waveParameters)
                    for(const auto& [key, number] : parameters) procedural_wave_render->set_parameter(group, key, number);
                previous_renderer = procedural_wave_render.get();
                previous_parameters = config::CONFIG.waveParameters;
            }
            procedural_wave_render->waves_enabled = config::CONFIG.wavesEnabled;
            procedural_wave_render->particles_enabled = config::CONFIG.particlesEnabled&&!config::CONFIG.enabled("power.reduced.motion",false);
            procedural_wave_render->particle_color = config::CONFIG.particleColor;
        }
        // One compact banner for every surface. Coordinates are framebuffer
        // pixels of the current target extent; scale maps 1080p typography.
        const float notice_alpha=games->trophy_notices.opacity(app::session_xmb::seconds(),config::CONFIG.enabled("power.reduced.motion",false));
        const auto draw_trophy_notice=[&](float x,float y,float w,float h,float scale,bool fit_width) {
            const auto* entry=games->trophy_notices.current();
            if(!entry||notice_alpha<=0.0F)return;
            const auto& earned=entry->event.achievement;
            const auto& art=games->trophy_art;
            auto icon=entry->social?entry->social->icon:earned.icon;
            if(!entry->social&&icon.empty())icon=config::CONFIG.resolve_icon(config::CONFIG.asset_directory/"icons/theme/icon_trophy.png");
            const bool art_slot=art.serial==entry->serial&&!icon.empty()&&!art.failed;
            // loaded is read only after the upload future has ended.
            const texture* const image=art_slot&&art.image&&!art.ready.valid()&&art.image->loaded?art.image.get():nullptr;
            if(entry->social) {
                const trophy_notice_view::Notice<texture,glm::vec4> notice{entry->social->label,{},{1,1,1,notice_alpha},entry->social->title,art_slot,image};
                float draw_x=x,draw_w=w;
                if(fit_width) {
                    const float right=x+w;
                    draw_w=trophy_notice_view::preferred_width(renderer,notice,h,scale,w*0.64F,w*1.12F);
                    draw_x=std::max(0.0F,right-draw_w);
                }
                trophy_notice_view::draw(renderer,notice,notice_alpha,draw_x,y,draw_w,h,scale);
                return;
            }
            const auto label=::openxmb::localization::shell_locale::translate("RPCS3 trophy earned");
            const auto grade=::openxmb::localization::shell_locale::translate(trophy_detail::grade(earned.grade));
            const trophy_notice_view::Notice<texture,glm::vec4> notice{label,grade,trophy_detail::grade_colour(earned.grade,notice_alpha),earned.title,art_slot,image};
            float draw_x=x,draw_w=w;
            if(fit_width) {
                const float right=x+w;
                draw_w=trophy_notice_view::preferred_width(renderer,notice,h,scale,w*0.64F,w*1.12F);
                draw_x=std::max(0.0F,right-draw_w);
            }
            trophy_notice_view::draw(renderer,notice,notice_alpha,draw_x,y,draw_w,h,scale);
        };
        if(games->notice&&games->notice->active()) {
            // The passive host's framebuffer is exactly the unified PS3 toast banner.
            draw_trophy_notice(0,0,static_cast<float>(renderer.frame_size.width),static_cast<float>(renderer.frame_size.height),games->notice_scale,false);
            return;
        }
        const bool session_transition=ingame_mode&&games->overlay&&games->overlay->active();
        if(session_transition) {
            const auto motion=games->overlay->motion();
            renderer.push_color(glm::vec4(motion.opacity));
            renderer.push_zoom(motion.zoom);
        }
        bool render_menu = true;
        unsigned int overlay_begin = 0;
        bool has_overlay = !overlays.empty();
        bool top_is_message = has_overlay && (dynamic_cast<app::message_overlay*>(overlays.back().get()) != nullptr);
        bool top_uses_shell_fade = has_overlay && overlays.back()->do_fade_in();

        if(has_overlay) {
            for(int i=static_cast<int>(overlays.size())-1; i >= 0; i--) {
                if(overlays[i]->is_opaque()) {
                    overlay_begin = i;
                    render_menu = false;
                    break;
                }
            }
        }

        auto now = std::chrono::steady_clock::now();
        // TODO: somehow fix this.... god this is gonna be a huge mess
        double overlay_progress = utils::progress(now, overlay_fade_time, overlay_transition_duration);
        double dir_progress = overlay_fade_direction == transition_direction::in ? overlay_progress : 1.0 - overlay_progress;
        bool overlay_transition = overlay_progress < 1.0;
        // Consider fade-out of a message overlay (stored as old_overlay) as part of the transition too
        bool fading_out_message = (!has_overlay && overlay_transition && old_overlay && (dynamic_cast<app::message_overlay*>(old_overlay.get()) != nullptr));
        // If a message overlay is appearing/disappearing, still render menu during transition
        // The crossbar cross-fade belongs to the first message over the menu
        // only. A message stacked on another opaque screen (Information ->
        // icon chooser, name prompt -> result) must not reveal the crossbar,
        // and the screen left behind when the top one closes stays as it is.
        const bool opaque_below_top = has_overlay &&
            std::any_of(overlays.begin(), overlays.end() - 1, [](const auto& overlay) { return overlay->is_opaque(); });
        const bool shell_fade_transition = overlay_transition && top_uses_shell_fade &&
            overlay_fade_direction == transition_direction::in && !opaque_below_top;
        bool allow_menu = render_menu || ((top_is_message || fading_out_message) && shell_fade_transition);
        if(preview_visualizer_from_environment().has_value()) allow_menu = false;
        if(allow_menu){
            const float startup_reveal = static_cast<float>(startup_sample().ui_reveal);
            renderer.push_color(glm::vec4(startup_reveal));
            if(shell_fade_transition || fading_out_message) {
                // Fade UI to transparency: scale RGB and A together by (1 - progress)
                float s = 1.0f - static_cast<float>(dir_progress);
                renderer.push_color(glm::vec4(s, s, s, s));
            }
            // Quick zoom via gui_renderer helper so viewport/scissor are applied per draw
            const bool pushed_zoom = (top_is_message || fading_out_message) && overlay_fade_zoom < 0.999F;
            if(pushed_zoom) {
                float scale = static_cast<float>(glm::mix(1.0, static_cast<double>(overlay_fade_zoom), dir_progress));
                renderer.push_zoom(scale);
            }
            // A keyboard opened over the crossbar (Internet Search) makes the
            // menu recede and fade while the wave and clock stay unchanged.
            // Captured once: icons ~10% smaller about the screen centre and
            // roughly a third as opaque.
            const float recede = render_menu && has_overlay ? overlays.back()->menu_recede() : 0.0F;
            const float visibility = render_menu && has_overlay ? std::clamp(overlays.back()->menu_visibility(), 0.0F, 1.0F) : 1.0F;
            const bool scaled_menu = recede > 0.0F || visibility < 1.0F;
            if(scaled_menu) {
                renderer.push_color(glm::vec4((1.0F - 0.65F * recede) * visibility));
                if(!pushed_zoom) renderer.push_zoom(1.0F - 0.1F * recede);
            }
            // Render the entire XMB UI (menu + time + news) within the zoom scope
            float menu_glass_alpha = startup_reveal;
            if(shell_fade_transition || fading_out_message) {
                menu_glass_alpha *= (1.0f - static_cast<float>(dir_progress));
            }
            if(scaled_menu) {
                menu_glass_alpha *= (1.0F - 0.65F * recede) * visibility;
            }
            if(firmware_glass_icon_render) firmware_glass_icon_render->set_color_scale(menu_glass_alpha);
            menu.render(renderer);
            if(firmware_glass_icon_render) firmware_glass_icon_render->set_color_scale(1.0F);
            if(scaled_menu) {
                if(!pushed_zoom) renderer.pop_zoom();
                renderer.pop_color();
            }

            const auto text_color = renderer.text_color;
            renderer.text_color = glm::vec4(1.0F);
            // The clock box disappeared while an options or choice panel was
            // open (Users > Triangle and Settings > Colour captures).
            const float clock_alpha = (has_choice_overlay() ? 0.0F : 1.0F - menu.options_visibility()) * visibility;
            renderer.push_color(glm::vec4(config::CONFIG.clockColor, clock_alpha));
            if(!render_status_clock(renderer)) {
                static bool status_bar_time_warning_logged = false;
                if(!status_bar_time_warning_logged) {
                    spdlog::warn(
                        "The local civil time is unavailable; hiding the XMB status bar clock");
                    status_bar_time_warning_logged = true;
                }
            }

            renderer.pop_color();
            renderer.text_color = text_color;
            // The reference root scene has no legacy placeholder ticker.
            if(pushed_zoom) renderer.pop_zoom();
            if(shell_fade_transition || fading_out_message) {
                renderer.pop_color();
            }
            renderer.pop_color();

        }

        if(games->trophy_notices.started()&&overlays.empty()&&!old_overlay) {
            const auto width=static_cast<float>(renderer.frame_size.width),height=static_cast<float>(renderer.frame_size.height);
            const auto& frame=openxmb::xmb::trophy_notice_frame;
            draw_trophy_notice(width*frame.x,height*frame.y,width*frame.width,height*frame.height,std::min(width/1920.0F,height/1080.0F),true);
        }
        bool enable_cursor = false;
        for(unsigned int i=overlay_begin; i < overlays.size(); i++) {
            renderer.text_scale = static_cast<float>(config::CONFIG.textScale) * overlays[i]->typography_scale();
            if(i == overlays.size()-1 && shell_fade_transition &&
               !(overlay_fade_direction == transition_direction::in && overlays[i]->staged_entrance())) {
                renderer.push_color(glm::mix(glm::vec4(0.0), glm::vec4(1.0), dir_progress));
                overlays[i]->render(renderer, this);
                renderer.pop_color();
            } else {
                overlays[i]->render(renderer, this);
            }
            enable_cursor = overlays[i]->enable_cursor();
        }
        if(!allow_menu && has_overlay && overlays[overlay_begin]->show_status_bar()) {
            const auto overlay_text_scale = renderer.text_scale;
            renderer.text_scale = static_cast<float>(config::CONFIG.textScale);
            renderer.push_color(glm::vec4(config::CONFIG.clockColor,1.0F));
            static_cast<void>(render_status_clock(renderer));
            renderer.pop_color();
            renderer.text_scale = overlay_text_scale;
        }
        if(overlay_transition && overlay_fade_direction == transition_direction::out &&
           old_overlay && old_overlay->do_fade_out()) {
            renderer.push_color(glm::mix(glm::vec4(0.0), glm::vec4(1.0), dir_progress));
            renderer.text_scale = static_cast<float>(config::CONFIG.textScale) * old_overlay->typography_scale();
            old_overlay->render(renderer, this);
            renderer.pop_color();
        } else if(old_overlay) {
            // Fade-out finished; if it was a message overlay, drop background blur now
            if(dynamic_cast<app::message_overlay*>(old_overlay.get()) != nullptr) {
                set_blur_background(false);
            }
            // Earlier submitted frames can still sample the retiring overlay's
            // icon/artwork textures after its fade has finished on the CPU.
            win->retire_after_flight(std::move(old_overlay));
        }

        renderer.text_scale = static_cast<float>(config::CONFIG.textScale);
        if(enable_cursor && std::chrono::steady_clock::now()-cursor_active_at < std::chrono::seconds(2)) {
            constexpr float cursor_size = 0.05f;
            if(cursorTexture && cursorTexture->loaded) {
                renderer.draw_image(*cursorTexture,
                    cursor_position.x - (cursor_size/2.0f)/renderer.aspect_ratio,
                    cursor_position.y - cursor_size/2.0f,
                    cursor_size, cursor_size);
            } else {
                renderer.draw_rect(glm::vec2{
                        cursor_position.x - (cursor_size/6.0f)/renderer.aspect_ratio,
                        cursor_position.y - cursor_size/6.0f
                    },
                    glm::vec2{(cursor_size/3.0f)/renderer.aspect_ratio, cursor_size/3.0f},
                    glm::vec4{1.0f, 1.0f, 1.0f, 0.85f});
            }
        }

        if(session_transition){renderer.pop_zoom();renderer.pop_color();}
        float debug_y = 0.0;
        if(config::CONFIG.showFPS) {
            renderer.draw_text("FPS: {:.2f}"_(win->currentFPS), 0, debug_y, 0.05f, glm::vec4(0.7f, 0.7f, 0.7f, 1.0f));
            debug_y += 0.025f;
        }
        if(config::CONFIG.showMemory) {
            const auto memory = win->rhi().memory_budget();
            constexpr double mb = 1024.0*1024.0;
            auto u = static_cast<double>(memory.usage)/mb;
            auto b = static_cast<double>(memory.budget)/mb;
            renderer.draw_text("Video Memory: {:.2f}/{:.2f} MB"_(u, b), 0, debug_y, 0.05f, glm::vec4(0.7f, 0.7f, 0.7f, 1.0f));
            debug_y += 0.025f;
        }
    }


    std::shared_ptr<openxmb::themes::ThemeLibrary> shell::theme_library() {
        const auto directory = config::CONFIG.profileConfigPath.empty()
            ? openxmb::integrations::user_data_directory() / "themes"
            : config::CONFIG.profileConfigPath.parent_path() / "themes";
        if(!theme->library || theme->library->root() != directory) {
            theme->library = std::make_shared<openxmb::themes::ThemeLibrary>(directory);
            theme->library->set_baseline(nlohmann::json::parse(config::CONFIG.shell_snapshot()));
        }
        return theme->library;
    }

    void shell::reload_menu() {
        if(!fixed_components_loaded) return;
        win->waitIdle();
        menu.preload(*loader);
    }

    void shell::highlight_game(std::shared_ptr<const openxmb::desktop::Game> game) {
        if(!game || !games->highlighted || game->id!=games->highlighted->id) {
            games->highlighted_at=std::chrono::steady_clock::now();
            games->artwork.cancel();
        }
        games->highlighted=std::move(game);
    }

    const texture* shell::game_preview_icon(std::string_view identity) const {
        return games->presentation ? games->presentation->animated_icon(identity) : nullptr;
    }

    result shell::launch_game(const openxmb::desktop::Game& game) {
        if(!openxmb::desktop::steam_game_is_playable(game))return result::success;
        if(games->sessions.active_session() || games->deferred_app_launch) {
            emplace_overlay<app::message_overlay>("Game running", "Quit the current game before starting another.", std::vector<std::string>{"OK"});
            return result::success;
        }
#ifdef _WIN32
        if(!win->config.headless && game.runner == "steam" && config::CONFIG.preference("guide.takeover.prompted").empty()) {
            const auto status = openxmb::integrations::inspect_guide_takeover();
            if(status.needs_setup()) {
                auto game_copy = game;
                emplace_overlay<app::message_overlay>(
                    "",
                    "Use the Guide / PS button for In-Game XMB in Steam games? OpenXMB will disable Xbox Game Bar and Steam's Guide button and overlay (saving a backup), then launch your game.",
                    std::vector<std::string>{"Not Now", "Enable & Launch"},
                    [this, game_copy = std::move(game_copy)](unsigned index) {
                        config::CONFIG.preferences["guide.takeover.prompted"] = index == 1 ? "enabled" : "dismissed";
                        config::CONFIG.save_config();
                        if(index == 1) {
                            const auto applied = openxmb::integrations::apply_guide_takeover(true);
                            spdlog::info("Guide button takeover: {}", applied.message);
                        }
                        static_cast<void>(launch_game(game_copy));
                    });
                return result::success;
            }
        }
#endif
        try {
            games->retire_rpcs3_config();
            openxmb::desktop::Library library;
            openxmb::desktop::SessionDescriptor descriptor;
            descriptor.identity=game.id; descriptor.title=game.title;
            descriptor.provider=game.platform.empty()?"native":game.platform;
            const auto launch_target=openxmb::desktop::launch_game_target(game);
            const auto plan=openxmb::desktop::plan_game_launch(launch_target,openxmb::desktop::runner_options_from_preferences(config::CONFIG.preferences));
            if(!plan&&!plan.missing_core.empty()) {offer_libretro_cores({plan.missing_core},plan.message);return result::success;}
            if(!plan) throw std::runtime_error(plan.message);
            descriptor.runner=plan.runner;
            descriptor.profile_directory=library.active_directory();
            std::filesystem::path profile_directory;
            descriptor.tracking=plan.tracking;
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
            if(game.runner=="steam" && game.launch_override.mode==openxmb::desktop::GameLaunchMode::provider) {
                openxmb::desktop::ProviderObservationSpec observation;
                observation.executable=game.launch_override.executable;
                observation.installation_directory=game.game_directory.empty()?game.working_directory:game.game_directory;
                const auto id_text=game.content.generic_string();
                const auto id=std::from_chars(id_text.data(),id_text.data()+id_text.size(),observation.steam_app_id);
                if(id.ec==std::errc{}&&id.ptr==id_text.data()+id_text.size()&&observation.steam_app_id&&(!observation.executable.empty()||!observation.installation_directory.empty()))
                    descriptor.observation=std::move(observation);
            }
#endif
            auto arguments=plan.arguments;
            std::map<std::string,std::string> environment;
            std::vector<std::uintptr_t> inherited_handles;
            std::optional<openxmb::desktop::Rpcs3SessionConfig> rpcs3_config;
            if(plan.runner=="rpcs3") {
                profile_directory=std::filesystem::canonical(descriptor.profile_directory);
                openxmb::desktop::Rpcs3SessionRequest request;
                request.executable=std::filesystem::u8path(arguments.front());
                request.private_directory=profile_directory/
                    ("rpcs3-session-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
                const auto user=config::CONFIG.preference("trophies.rpcs3.user");
                if(!user.empty())request.user_id=user;
                request.foreground_input_only=true;
                request.title_id=game.title_id;
                const auto prepared=openxmb::desktop::prepare_rpcs3_session(request);
                if(prepared) {
                    rpcs3_config=*prepared.config;
                    if(!rpcs3_config->warm_cache_directory.empty())spdlog::debug("RPCS3 managed session reuses its original recompiler cache");
                    else if(!rpcs3_config->cache_fallback_reason.empty())spdlog::warn("RPCS3 managed cache fallback: {}",rpcs3_config->cache_fallback_reason);
                    environment=rpcs3_config->environment_overrides;
                    inherited_handles=rpcs3_config->inherited_handles;
                    arguments.insert(arguments.begin()+1,rpcs3_config->arguments.begin(),rpcs3_config->arguments.end());
                } else if(openxmb::desktop::rpcs3_session_native_fallback(prepared.error)) {
                    spdlog::warn("RPCS3 managed session unavailable; native confirmation remains: {}",prepared.message);
                } else throw std::runtime_error(prepared.message);
            }
            const auto brand=openxmb::xmb::resolve_gameboot_brand(plan.runner,game.platform);
            const bool minimize_on_launch = config::CONFIG.preference("games.launch","Minimise")=="Minimise";
            // Fast emulators like PPSSPP boot and start audio in <1 s, which
            // would bleed over the 2.6 s PSP gameboot. Defer spawning until
            // the gameboot finishes and fades to black, just like YouTube.
            if(plan.runner=="ppsspp") {
                games->rpcs3_config.reset();
                games->rpcs3_session_id.clear();
                games->trophy_watch.set_session({});games->trophy_origin.reset();
                games->trophy_sound.stop();games->trophy_notices.clear();
                games->photo_root=config::CONFIG.pictures_path();
                games->close_library_pending=true;
                games->shell_is_session_xmb=false;
                if(games->presentation) games->presentation->stop();
                games->highlighted.reset();
                if(!openxmb::desktop::is_inserted_disc_game(game)) {
                    try { library.mark_played(game.id); }
                    catch(const std::exception& error) { spdlog::warn("Game started, but library history could not be saved: {}",error.what()); }
                }
                games->launched_minimized=false;
                games->deferred_app_launch = game_state::DeferredAppLaunch{
                    std::move(descriptor), std::move(arguments), plan.working_directory,
                    plan.tracking, minimize_on_launch, true,
                    std::make_shared<const openxmb::desktop::Game>(game)};
                start_gameboot(brand,{},game.content);
                return result::success;
            }
            const auto launched=games->sessions.launch(std::move(descriptor),arguments,plan.working_directory,environment,inherited_handles);
            if(!launched) throw std::runtime_error(launched.message);
            if(rpcs3_config)static_cast<void>(openxmb::desktop::retain_rpcs3_session(*rpcs3_config));
            games->rpcs3_config=std::move(rpcs3_config);
            games->rpcs3_session_id=games->rpcs3_config?launched.session_id:std::string{};
            games->session_game=std::make_shared<const openxmb::desktop::Game>(game);
            games->trophy_watch.set_session({});games->trophy_origin.reset();
            games->trophy_sound.stop();games->trophy_notices.clear();
            if(games->rpcs3_config&&!game.game_directory.empty()) {
                games->trophy_origin=openxmb::desktop::TrophyWatchSession{++games->trophy_generation,launched.session_id,
                    profile_directory,game.game_directory,
                    games->rpcs3_config->dev_hdd0,games->rpcs3_config->user_id};
                games->trophy_watch.set_session(games->trophy_origin);
            }
            games->known_session_id=launched.session_id;queue_menu_reload();
            games->tracking=plan.tracking;
            games->photo_root=config::CONFIG.pictures_path();
            games->close_library_pending=true;
            games->shell_is_session_xmb=false;
            if(games->presentation) games->presentation->stop();
            games->highlighted.reset();
            // Inserted discs are transient entries; the session journal keeps their history.
            if(!openxmb::desktop::is_inserted_disc_game(game)) {
                try { library.mark_played(game.id); }
                catch(const std::exception& error) { spdlog::warn("Game started, but library history could not be saved: {}",error.what()); }
            }
            games->launched_minimized=false;
            games->launch_handoff=game_state::LaunchHandoff{launched.session_id,
                minimize_on_launch,false,std::chrono::steady_clock::now(),
                {},{},{},false,std::nullopt,false};
            std::filesystem::path rpcs3_hint;
            if(games->rpcs3_config) rpcs3_hint=games->rpcs3_config->dev_hdd0.parent_path();
            else if(plan.runner=="rpcs3"&&!arguments.empty()) rpcs3_hint=std::filesystem::u8path(arguments.front()).parent_path();
            start_gameboot(brand,rpcs3_hint,game.content);
            return result::success;
        } catch(const std::exception& error) {
            emplace_overlay<app::message_overlay>("Cannot start game",error.what(),std::vector<std::string>{"OK"});
            return result::success;
        }
    }

    bool shell::launch_pending() const {
        return games && (games->launch_handoff.has_value() || games->deferred_app_launch.has_value());
    }

    void shell::start_session_return(bool held) {
        const auto now=std::chrono::steady_clock::now();
        for(auto& overlay : overlays)
            if(auto* back=dynamic_cast<app::session_return_overlay*>(overlay.get())) {
                if(!held) back->release(now);
                return;
            }
        emplace_overlay<app::session_return_overlay>(now,held);
    }
    std::shared_ptr<texture> shell::ensure_ps3_gameboot_logo(const std::filesystem::path& rpcs3_hint) {
        if(ps3GamebootLogoTexture) return ps3GamebootLogoTexture;
        if(!loader) return {};
        std::vector<std::filesystem::path> roots;
        if(const char* override_rco = std::getenv("OPENXMB_PS3_GAMEBOOT_RCO"); override_rco && *override_rco)
            roots.emplace_back(std::filesystem::u8path(override_rco));
        if(!rpcs3_hint.empty()) roots.push_back(rpcs3_hint);
        const auto configured_exe = config::CONFIG.preference("runner.rpcs3.path");
        std::filesystem::path rpcs3_exe;
        if(!configured_exe.empty()) {
            rpcs3_exe = std::filesystem::u8path(configured_exe);
            if(rpcs3_exe.has_parent_path()) roots.push_back(rpcs3_exe.parent_path());
        }
        for(const auto& game_root : openxmb::desktop::rpcs3_game_roots(rpcs3_exe)) {
            if(game_root.has_parent_path()) {
                roots.push_back(game_root.parent_path());
                if(game_root.parent_path().has_parent_path())
                    roots.push_back(game_root.parent_path().parent_path());
            }
        }
        const auto rco = openxmb::xmb::find_ps3_gameboot_rco(roots);
        if(!rco) {
            spdlog::debug("PS3 gameboot logo: no local custom_render_plugin.rco found; using text fallback");
            return {};
        }
        auto decoded = openxmb::xmb::load_ps3_gameboot_logo_from_rco_file(*rco);
        if(!decoded) {
            spdlog::warn("PS3 gameboot logo: could not decode ps3logo from {}", rco->string());
            return {};
        }
        try {
            auto tex = std::make_shared<texture>(loader->make_texture(decoded->width, decoded->height));
            auto rgba = std::make_shared<std::vector<std::uint8_t>>(std::move(decoded->rgba));
            ps3GamebootLogoReady = loader->loadTexture(tex.get(), [rgba](std::uint8_t* dst, std::size_t cap) {
                std::memcpy(dst, rgba->data(), std::min(cap, rgba->size()));
            });
            ps3GamebootLogoTexture = std::move(tex);
            spdlog::info("PS3 gameboot logo loaded ({}x{}) from {}", decoded->width, decoded->height, rco->string());
            return ps3GamebootLogoTexture;
        } catch(const std::exception& error) {
            spdlog::warn("PS3 gameboot logo upload failed: {}", error.what());
            return {};
        }
    }

    namespace {
    // Reads the PS2LOGO program from the user's BIOS, renders the intro and
    // uploads one texture per frame. A named function object, not a lambda:
    // see "Start async jobs with a named function object".
    struct render_ps2_intro_job {
        resource_loader* loader;
        std::vector<std::shared_ptr<texture>> frames;
        std::shared_ptr<texture> wordmark;
        openxmb::xmb::Ps2LogoScreenFit fit;
        std::uint32_t width{}, height{};
        float wordmark_width{}, wordmark_height{};
        std::filesystem::path pcsx2;
        std::shared_ptr<std::atomic<bool>> done;
        void operator()() const {
            // Tells the gameboot to stop waiting for the frames, loaded or not.
            struct mark_done { const std::shared_ptr<std::atomic<bool>>& flag; ~mark_done() { if(flag) flag->store(true, std::memory_order_release); } } finish{done};
            try {
                const auto dirs = openxmb::desktop::pcsx2_data_directories(pcsx2);
                const auto bios_path = openxmb::xmb::find_ps2_bios(dirs);
                if(!bios_path) {
                    spdlog::info("PS2 gameboot: no PS2 BIOS found, showing the disc logo without the BIOS intro");
                    return;
                }
                std::ifstream in(*bios_path, std::ios::binary);
                const std::vector<std::uint8_t> bios((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                const auto program = openxmb::xmb::extract_ps2_logo_program(bios);
                const auto vectors = program ? openxmb::xmb::parse_ps2_logo_vectors(*program) : std::nullopt;
                if(!vectors) {
                    spdlog::warn("PS2 gameboot: no logo animation in {}", bios_path->filename().string());
                    return;
                }
                const auto render_start = std::chrono::steady_clock::now();
                auto rendered = std::make_shared<openxmb::xmb::Ps2LogoIntroFrames>(
                    openxmb::xmb::render_ps2_logo_intro(*vectors, fit, width, height));
                spdlog::info("PS2 gameboot intro rendered at {}x{} in {} ms", rendered->width, rendered->height,
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - render_start).count());
                std::vector<std::future<void>> uploads;
                // The wordmark first: it replaces the disc's logo image, which
                // stays on screen until this texture has loaded.
                auto word = std::make_shared<openxmb::xmb::Ps2WordmarkImage>(
                    openxmb::xmb::render_ps2_wordmark(*vectors, wordmark_width, wordmark_height));
                if(wordmark && word->width == wordmark->width && word->height == wordmark->height)
                    uploads.push_back(loader->loadTexture(wordmark.get(), [word](std::uint8_t* dst, std::size_t cap) {
                        std::memcpy(dst, word->rgba.data(), std::min(cap, word->rgba.size()));
                    }));
                if(rendered->frames.size() != frames.size()) {
                    for(auto& upload : uploads) upload.wait();
                    return;
                }
                for(std::size_t i = 0; i < frames.size(); ++i)
                    uploads.push_back(loader->loadTexture(frames[i].get(), [rendered, i](std::uint8_t* dst, std::size_t cap) {
                        std::memcpy(dst, rendered->frames[i].data(), std::min(cap, rendered->frames[i].size()));
                        std::vector<std::uint8_t>{}.swap(rendered->frames[i]);
                    }));
                for(auto& upload : uploads) upload.wait();
            } catch(const std::exception& error) {
                spdlog::warn("PS2 gameboot intro failed: {}", error.what());
            }
        }
    };
    }

    void shell::start_gameboot(openxmb::xmb::GamebootBrand brand, const std::filesystem::path& rpcs3_hint, const std::filesystem::path& content_path) {
        // PS1 and PS2 launches show no PlayStation 3 or OpenXMB logo, only the
        // Original gameboot's wave, sparkles and underglow before the console's
        // own logo, so they always use the Standard pack whatever is chosen
        // for other launches.
        const auto pack = openxmb::xmb::gameboot_is_emulator_native(brand)
            ? openxmb::xmb::resolve_boot_pack(openxmb::xmb::BootPackKind::gameboot, "Standard", {})
            : boot_pack(openxmb::xmb::BootPackKind::gameboot);
        std::shared_ptr<texture> logo;
        std::vector<std::shared_ptr<texture>> intro;
        std::shared_ptr<texture> ps2_wordmark;
        std::shared_ptr<std::atomic<bool>> ps2_intro_done;
        std::vector<std::shared_ptr<texture>> psp_video;
        double psp_fps = 29.97;
        std::optional<std::vector<std::uint8_t>> psp_audio_wav;
        if(brand == openxmb::xmb::GamebootBrand::ps3 && !pack.branded) {
            logo = ensure_ps3_gameboot_logo(rpcs3_hint);
        } else if(brand == openxmb::xmb::GamebootBrand::psp && loader) {
            std::vector<std::filesystem::path> psp_roots;
            if(const char* env_pmf = std::getenv("OPENXMB_PSP_GAMEBOOT_PMF"); env_pmf && *env_pmf)
                psp_roots.emplace_back(std::filesystem::u8path(env_pmf));
            const std::string ppsspp_pref = config::CONFIG.preference("runner.ppsspp.path");
            for(const auto& d : openxmb::desktop::ppsspp_data_directories(
                    std::filesystem::path(std::u8string(ppsspp_pref.begin(), ppsspp_pref.end()))))
                psp_roots.push_back(d);
            // Decode genuine Sony tex_psp_logo from opening_plugin.rco beside gameboot.pmf
            if(const auto opening_rco = openxmb::xmb::find_psp_opening_rco(psp_roots)) {
                if(auto decoded = openxmb::xmb::load_psp_gameboot_logo_from_rco_file(*opening_rco)) {
                    auto pixels = std::make_shared<std::vector<std::uint8_t>>(std::move(decoded->rgba));
                    auto tex = std::make_shared<texture>(loader->make_texture(
                        static_cast<int>(decoded->width), static_cast<int>(decoded->height)));
                    auto upload = loader->loadTexture(tex.get(), [pixels](std::uint8_t* dst, std::size_t cap) {
                        std::memcpy(dst, pixels->data(), std::min(cap, pixels->size()));
                    });
                    upload.wait();
                    logo = std::move(tex);
                    spdlog::info("PSP gameboot decoded tex_psp_logo ({}x{}) from {}",
                                 decoded->width, decoded->height, opening_rco->string());
                }
            }
#if OPENXMB_ENABLE_VIDEO_PLAYER
            if(const auto pmf = openxmb::xmb::find_psp_gameboot_pmf(psp_roots)) {
                AVFormatContext* fmt = nullptr;
                const auto pmf_utf8 = pmf->u8string();
                const std::string pmf_path(pmf_utf8.begin(), pmf_utf8.end());
                if(avformat_open_input(&fmt, pmf_path.c_str(), nullptr, nullptr) == 0 && fmt) {
                    if(avformat_find_stream_info(fmt, nullptr) >= 0) {
                        const int vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
                        if(vidx >= 0) {
                            AVStream* st = fmt->streams[vidx];
                            if(st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0)
                                psp_fps = av_q2d(st->avg_frame_rate);
                            const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
                            AVCodecContext* ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
                            if(ctx && avcodec_parameters_to_context(ctx, st->codecpar) >= 0 && avcodec_open2(ctx, codec, nullptr) >= 0) {
                                SwsContext* sws = sws_getContext(ctx->width, ctx->height, ctx->pix_fmt,
                                                                 ctx->width, ctx->height, AV_PIX_FMT_RGBA,
                                                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
                                AVPacket* pkt = av_packet_alloc();
                                AVFrame* frame = av_frame_alloc();
                                std::vector<std::future<void>> uploads;
                                if(sws && pkt && frame && ctx->width > 0 && ctx->height > 0) {
                                    while(av_read_frame(fmt, pkt) >= 0 && psp_video.size() < 90U) {
                                        if(pkt->stream_index == vidx && avcodec_send_packet(ctx, pkt) >= 0) {
                                            while(avcodec_receive_frame(ctx, frame) >= 0 && psp_video.size() < 90U) {
                                                auto rgba = std::make_shared<std::vector<std::uint8_t>>(
                                                    static_cast<std::size_t>(ctx->width) * static_cast<std::size_t>(ctx->height) * 4U);
                                                uint8_t* dst_planes[4]{rgba->data(), nullptr, nullptr, nullptr};
                                                int dst_stride[4]{ctx->width * 4, 0, 0, 0};
                                                sws_scale(sws, frame->data, frame->linesize, 0, ctx->height, dst_planes, dst_stride);
                                                auto tex = std::make_shared<texture>(loader->make_texture(ctx->width, ctx->height));
                                                uploads.push_back(loader->loadTexture(tex.get(), [rgba](std::uint8_t* dst, std::size_t cap) {
                                                    std::memcpy(dst, rgba->data(), std::min(cap, rgba->size()));
                                                }));
                                                psp_video.push_back(std::move(tex));
                                            }
                                        }
                                        av_packet_unref(pkt);
                                    }
                                    for(auto& u : uploads) u.wait();
                                    spdlog::info("PSP gameboot decoded {} frames ({}x{} @ {:.2f} fps) from {}",
                                                 psp_video.size(), ctx->width, ctx->height, psp_fps, pmf_path);
                                }
                                if(frame) av_frame_free(&frame);
                                if(pkt) av_packet_free(&pkt);
                                if(sws) sws_freeContext(sws);
                            }
                            if(ctx) avcodec_free_context(&ctx);
                        }
                    }
                    avformat_close_input(&fmt);
                }
                // Decode authentic PSP ATRAC3+ audio from gameboot.pmf MPEG-PS private stream 1 (0xBD).
                {
                    std::error_code ec;
                    const auto fsize = std::filesystem::file_size(*pmf, ec);
                    if(!ec && fsize >= 0x800U && fsize <= 8U * 1024U * 1024U) {
                        std::ifstream in(*pmf, std::ios::binary);
                        std::vector<std::uint8_t> raw(static_cast<std::size_t>(fsize));
                        if(in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size())) &&
                           std::memcmp(raw.data(), "PSMF", 4) == 0) {
                            const std::uint32_t stream_off =
                                (static_cast<std::uint32_t>(raw[8]) << 24) |
                                (static_cast<std::uint32_t>(raw[9]) << 16) |
                                (static_cast<std::uint32_t>(raw[10]) << 8) |
                                static_cast<std::uint32_t>(raw[11]);
                            std::vector<std::uint8_t> at3;
                            for(std::size_t pos = stream_off; pos + 9U < raw.size(); ) {
                                if(raw[pos] == 0x00U && raw[pos + 1] == 0x00U &&
                                   raw[pos + 2] == 0x01U && raw[pos + 3] == 0xBDU) {
                                    const std::uint16_t pes_len =
                                        static_cast<std::uint16_t>((static_cast<std::uint16_t>(raw[pos + 4]) << 8) | raw[pos + 5]);
                                    const std::size_t hdr_len = raw[pos + 8];
                                    const std::size_t payload_start = pos + 9U + hdr_len;
                                    const std::size_t payload_end = std::min(raw.size(), pos + 6U + pes_len);
                                    if(payload_start + 4U < payload_end && raw[payload_start] == 0x00U) {
                                        at3.insert(at3.end(),
                                                   raw.begin() + static_cast<std::ptrdiff_t>(payload_start + 4U),
                                                   raw.begin() + static_cast<std::ptrdiff_t>(payload_end));
                                    }
                                    pos = payload_end;
                                } else {
                                    ++pos;
                                }
                            }
                            if(at3.size() >= 16U && at3[0] == 0x0FU && at3[1] == 0xD0U) {
                                const int frame_bytes = ((((static_cast<int>(at3[2]) & 0x03) << 8) | static_cast<int>(at3[3])) + 1) * 8;
                                const AVCodec* acodec = avcodec_find_decoder(AV_CODEC_ID_ATRAC3P);
                                AVCodecContext* actx = acodec ? avcodec_alloc_context3(acodec) : nullptr;
                                if(actx && frame_bytes > 0) {
                                    actx->sample_rate = 44100;
                                    av_channel_layout_default(&actx->ch_layout, 2);
                                    actx->block_align = frame_bytes;
                                    if(avcodec_open2(actx, acodec, nullptr) >= 0) {
                                        AVPacket* apkt = av_packet_alloc();
                                        AVFrame* aframe = av_frame_alloc();
                                        std::vector<std::int16_t> pcm;
                                        if(apkt && aframe) {
                                            for(std::size_t off = 0; off + 8U + static_cast<std::size_t>(frame_bytes) <= at3.size(); ) {
                                                if(at3[off] != 0x0FU || at3[off + 1] != 0xD0U) { ++off; continue; }
                                                const int fb = ((((static_cast<int>(at3[off + 2]) & 0x03) << 8) | static_cast<int>(at3[off + 3])) + 1) * 8;
                                                if(fb != frame_bytes || off + 8U + static_cast<std::size_t>(fb) > at3.size()) break;
                                                apkt->data = at3.data() + off + 8U;
                                                apkt->size = fb;
                                                if(avcodec_send_packet(actx, apkt) >= 0) {
                                                    while(avcodec_receive_frame(actx, aframe) >= 0) {
                                                        const int ch = std::min(2, aframe->ch_layout.nb_channels);
                                                        for(int s = 0; s < aframe->nb_samples; ++s) {
                                                            for(int c = 0; c < 2; ++c) {
                                                                const int sc = std::min(c, ch - 1);
                                                                float v = 0.0F;
                                                                if(aframe->format == AV_SAMPLE_FMT_FLTP)
                                                                    v = reinterpret_cast<const float*>(aframe->data[sc])[s];
                                                                else if(aframe->format == AV_SAMPLE_FMT_FLT)
                                                                    v = reinterpret_cast<const float*>(aframe->data[0])[s * ch + sc];
                                                                else if(aframe->format == AV_SAMPLE_FMT_S16P)
                                                                    v = static_cast<float>(reinterpret_cast<const std::int16_t*>(aframe->data[sc])[s]) / 32768.0F;
                                                                else if(aframe->format == AV_SAMPLE_FMT_S16)
                                                                    v = static_cast<float>(reinterpret_cast<const std::int16_t*>(aframe->data[0])[s * ch + sc]) / 32768.0F;
                                                                const float clamped = std::clamp(v, -1.0F, 1.0F);
                                                                pcm.push_back(static_cast<std::int16_t>(std::lround(clamped * 32767.0F)));
                                                            }
                                                        }
                                                    }
                                                }
                                                off += 8U + static_cast<std::size_t>(fb);
                                            }
                                        }
                                        if(aframe) av_frame_free(&aframe);
                                        if(apkt) av_packet_free(&apkt);
                                        if(!pcm.empty()) {
                                            const std::uint32_t data_bytes = static_cast<std::uint32_t>(pcm.size() * sizeof(std::int16_t));
                                            const std::uint32_t riff_size = 36U + data_bytes;
                                            const std::uint32_t sample_rate = static_cast<std::uint32_t>(actx->sample_rate > 0 ? actx->sample_rate : 44100);
                                            const std::uint16_t channels = 2U;
                                            const std::uint16_t bits = 16U;
                                            const std::uint32_t byte_rate = sample_rate * channels * (bits / 8U);
                                            const std::uint16_t block_align = static_cast<std::uint16_t>(channels * (bits / 8U));
                                            std::vector<std::uint8_t> wav(44U + data_bytes);
                                            auto put32 = [&](std::size_t o, std::uint32_t v) {
                                                wav[o] = static_cast<std::uint8_t>(v & 0xFFU);
                                                wav[o + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFU);
                                                wav[o + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFFU);
                                                wav[o + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFFU);
                                            };
                                            auto put16 = [&](std::size_t o, std::uint16_t v) {
                                                wav[o] = static_cast<std::uint8_t>(v & 0xFFU);
                                                wav[o + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFU);
                                            };
                                            std::memcpy(wav.data(), "RIFF", 4);
                                            put32(4, riff_size);
                                            std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
                                            put32(16, 16U);
                                            put16(20, 1U);
                                            put16(22, channels);
                                            put32(24, sample_rate);
                                            put32(28, byte_rate);
                                            put16(32, block_align);
                                            put16(34, bits);
                                            std::memcpy(wav.data() + 36, "data", 4);
                                            put32(40, data_bytes);
                                            std::memcpy(wav.data() + 44, pcm.data(), data_bytes);
                                            psp_audio_wav = std::move(wav);
                                            spdlog::info("PSP gameboot decoded ATRAC3+ audio ({} samples @ {} Hz) from {}",
                                                         pcm.size() / 2U, sample_rate, pmf_path);
                                        }
                                    }
                                }
                                if(actx) avcodec_free_context(&actx);
                            }
                        }
                    }
                }
            }
#endif
        } else if(brand == openxmb::xmb::GamebootBrand::ps2_native && !content_path.empty() && loader) {
            // Decrypt the genuine PlayStation 2 disc logo directly from sector 0..13
            // of the user's PS2 ISO so the real PlayStation 2 logo plays cleanly on
            // pure black (no Sony Computer Entertainment towers) while PCSX2 fast-boots!
            try {
                if(auto decoded = openxmb::xmb::load_ps2_gameboot_logo_from_iso(content_path)) {
                    // The BIOS intro (smoke morphing into the wordmark), drawn
                    // from the vector keyframes in the user's own BIOS. Frames
                    // stay unloaded when no BIOS is configured.
                    const bool pal = decoded->height > 264U;
                    const openxmb::xmb::Ps2LogoScreenFit fit = pal ? openxmb::xmb::Ps2LogoScreenFit{0.621F, 0.138F}
                                                                   : openxmb::xmb::Ps2LogoScreenFit{0.6135F, 0.121F};
                    // Both are drawn from the BIOS vectors at the screen's own
                    // resolution: the intro frames up to 1080 lines, the wordmark
                    // pixel for pixel (see ps2_logo_intro.hpp).
                    const std::uint32_t screen_height = std::max(1U, win->swapchainExtent.height);
                    const std::uint32_t intro_w = openxmb::xmb::ps2_intro_width(screen_height), intro_h = openxmb::xmb::ps2_intro_height(screen_height);
                    for(std::size_t i = 0; i < openxmb::xmb::kPs2IntroFrameCount; ++i)
                        intro.push_back(std::make_shared<texture>(loader->make_texture(static_cast<int>(intro_w), static_cast<int>(intro_h))));
                    const float picture = static_cast<float>(screen_height) * (4.0F / 3.0F);
                    const float word_w = picture * fit.ink_width, word_h = static_cast<float>(screen_height) * fit.ink_height;
                    ps2_wordmark = std::make_shared<texture>(loader->make_texture(
                        static_cast<int>(std::ceil(word_w)) + 2 * static_cast<int>(openxmb::xmb::kPs2WordmarkPad),
                        static_cast<int>(std::ceil(word_h)) + 2 * static_cast<int>(openxmb::xmb::kPs2WordmarkPad)));
                    const std::string pcsx2_pref = config::CONFIG.preference("runner.pcsx2.path");
                    ps2GamebootIntroReady = std::async(std::launch::async, render_ps2_intro_job{
                        loader, intro, ps2_wordmark, fit, intro_w, intro_h, word_w, word_h,
                        std::filesystem::path(std::u8string(pcsx2_pref.begin(), pcsx2_pref.end())),
                        ps2_intro_done = std::make_shared<std::atomic<bool>>(false)});
                    auto tex = std::make_shared<texture>(loader->make_texture(decoded->width, decoded->height));
                    auto rgba = std::make_shared<std::vector<std::uint8_t>>(std::move(decoded->rgba));
                    ps3GamebootLogoReady = loader->loadTexture(tex.get(), [rgba](std::uint8_t* dst, std::size_t cap) {
                        std::memcpy(dst, rgba->data(), std::min(cap, rgba->size()));
                    });
                    spdlog::info("PS2 disc logo decrypted ({}x{}) from {}", decoded->width, decoded->height, content_path.filename().string());
                    logo = std::move(tex);
                }
            } catch(const std::exception& error) {
                spdlog::warn("PS2 disc logo load failed ({}): {}", content_path.string(), error.what());
            }
        } else if(!openxmb::xmb::gameboot_is_emulator_native(brand) && !pack.logo_path.empty() && loader) {
            logo = load_boot_logo(pack.logo_path);
        }
        emplace_overlay<app::gameboot_overlay>(std::chrono::steady_clock::now(), brand, std::move(logo), pack, std::move(intro),
                                               std::move(ps2_wordmark), std::move(ps2_intro_done), std::move(psp_video), psp_fps,
                                               std::move(psp_audio_wav));
    }

    std::vector<openxmb::desktop::InsertedDisc> shell::inserted_discs() const {
        return games->discs;
    }

    void shell::eject_game_disc(const openxmb::desktop::Game& game) {
        const auto found=std::ranges::find_if(games->discs,[&](const auto& disc) {return disc.game.id==game.id;});
        if(found==games->discs.end()) {
            emplace_overlay<app::message_overlay>("Eject","The disc is no longer in the drive.",std::vector<std::string>{"OK"});
            return;
        }
        // The medium may be the running game's own data; never pull it away.
        if(const auto active=games->sessions.active_session(); active && active->descriptor.identity==game.id) {
            emplace_overlay<app::message_overlay>("Eject","Quit the game before ejecting its disc.",std::vector<std::string>{"OK"});
            return;
        }
        const auto target=found->volume.root.empty()?found->volume.device:found->volume.root;
        const auto ejected=openxmb::integrations::eject_disc(target);
        if(!ejected) emplace_overlay<app::message_overlay>("Eject",ejected.message,std::vector<std::string>{"OK"});
        else games->disc_scan_at={};
    }

    std::vector<openxmb::desktop::MediaDisc> shell::inserted_media_discs() const {
        return games->media_discs;
    }

    void shell::play_media_disc(const openxmb::desktop::MediaDisc& disc) {
        using openxmb::desktop::MediaDiscKind;
        openxmb::integrations::DiscInfo info;
        info.label=disc.title;
        info.mount_point=disc.volume.root;
        if(disc.kind==MediaDiscKind::audio_cd) {
            info.kind=openxmb::integrations::DiscKind::audio_cd;
            // Linux players address the raw drive; Windows and macOS use the volume.
#if defined(_WIN32) || defined(__APPLE__)
            info.path=disc.volume.root.empty()?disc.volume.device:disc.volume.root;
#else
            info.path=disc.volume.device.empty()?disc.volume.root:disc.volume.device;
#endif
        } else {
            info.path=disc.volume.root.empty()?disc.volume.device:disc.volume.root;
            const auto probed=openxmb::integrations::probe_disc(info.path);
            info.kind=disc.kind==MediaDiscKind::blu_ray?openxmb::integrations::DiscKind::blu_ray:openxmb::integrations::DiscKind::dvd_video;
            info.representative_stream=probed.representative_stream;
        }
        const auto launched=openxmb::integrations::play_disc(info);
        if(!launched) emplace_overlay<app::message_overlay>(disc.kind==MediaDiscKind::audio_cd?"Audio CD":"Disc",
            launched.message.empty()?"The disc could not be played.":launched.message,std::vector<std::string>{"OK"});
    }

    void shell::eject_media_disc(const openxmb::desktop::MediaDisc& disc) {
        const auto ejected=openxmb::integrations::eject_disc(disc.volume.root.empty()?disc.volume.device:disc.volume.root);
        if(!ejected) emplace_overlay<app::message_overlay>("Eject",ejected.message,std::vector<std::string>{"OK"});
        else games->media_scan_at={};
    }

    void shell::show_game_information(const openxmb::desktop::Game& game) {
        const auto history = games->sessions.history(openxmb::desktop::Library{}.active_directory(), game.id);
        std::string format_label = game.platform.empty() ? "PC" : game.platform;
        if(game.runner == "rpcs3") format_label = "PlayStation 3 (PS3)";
        else if(game.runner == "pcsx2") format_label = "PlayStation 2 (PS2)";
        else if(game.runner == "duckstation") format_label = "PlayStation (PS)";
        else if(game.runner == "ppsspp") format_label = "PlayStation Portable (PSP)";
        else if(game.runner == "steam") format_label = "Steam";

        std::string size_str = "-";
        {
            std::error_code ec;
            const auto target = !game.content.empty() ? game.content : game.game_directory;
            if(!target.empty() && std::filesystem::is_regular_file(target, ec) && !ec) {
                const auto bytes = std::filesystem::file_size(target, ec);
                if(!ec) {
                    if(bytes >= (1ull << 30)) size_str = std::to_string(bytes / (1ull << 30)) + "." + std::to_string(((bytes % (1ull << 30)) * 10) / (1ull << 30)) + " GB";
                    else if(bytes >= (1ull << 20)) size_str = std::to_string(bytes / (1ull << 20)) + " MB";
                    else size_str = std::to_string((bytes + 1023) / 1024) + " KB";
                }
            }
        }

        const std::string game_id = game.id;
        std::vector<app::info_table_overlay::Row> rows{
            {"Title", game.title},
            {"Album", game.category.empty() ? "-" : game.category, true, "Album",
             [this, game_id](std::string new_album) {
                 try {
                     openxmb::desktop::Library lib;
                     auto all = lib.games();
                     for(auto& g : all) {
                         if(g.id == game_id) {
                             g.category = std::move(new_album);
                             lib.save_game(std::move(g));
                             queue_menu_reload();
                             break;
                         }
                     }
                 } catch(...) {}
             }},
            {"Format", format_label},
            {"Title ID", game.title_id.empty() ? "-" : game.title_id},
            {"Runner", game.runner.empty() ? "Native" : game.runner},
            {"Size", size_str},
            {"Play Time", std::to_string(history.total_playtime_ms / 60000) + " min"},
            {"Sessions", std::to_string(game.play_count)},
        };
        if(history.provider_observed_playtime_ms) {
            rows.push_back({"Steam Time", std::to_string(history.provider_observed_playtime_ms / 60000) + " min"});
        }
        if(!game.content.empty()) {
            const auto u8 = game.content.filename().u8string();
            rows.push_back({"File", std::string(u8.begin(), u8.end())});
        }
        auto* info = emplace_overlay<app::info_table_overlay>("", std::move(rows));
        if(!game.icon.empty()) info->set_preview_icon(game.icon);
        info->set_marquee_note("Select Album and press Enter to organise this title in the Game column. Press Back to return to XMB.");
    }
    void shell::show_game_artwork(const openxmb::desktop::Game& game) {
        emplace_overlay<app::game_artwork>(*loader,game);
    }

    void shell::show_game_launch_settings(const openxmb::desktop::Game& game) {
        emplace_overlay<app::game_launch_settings>(game);
    }

    result shell::launch_application(std::string identity,std::string title,const std::vector<std::string>& argv,const std::filesystem::path& cwd,std::string runner,openxmb::desktop::TrackingQuality tracking) {
        if(has_running_session() || games->deferred_app_launch) {
            emplace_overlay<app::message_overlay>("Application running","Quit the current game or app before starting another.",std::vector<std::string>{"OK"});return result::success;
        }
        try {
            games->retire_rpcs3_config();
            openxmb::desktop::Library library;
            openxmb::desktop::SessionDescriptor descriptor;
            descriptor.identity=std::move(identity);descriptor.title=std::move(title);descriptor.provider="application";
            descriptor.runner=std::move(runner);descriptor.profile_directory=library.active_directory();
            descriptor.kind=openxmb::desktop::SessionKind::application;descriptor.tracking=tracking;
            games->trophy_watch.set_session({});games->trophy_origin.reset();
            games->trophy_sound.stop();games->trophy_notices.clear();
            games->rpcs3_config.reset();games->session_game.reset();
            games->photo_root=config::CONFIG.pictures_path();games->highlighted.reset();
            if(games->presentation)games->presentation->stop();
            games->shell_is_session_xmb=false;games->close_library_pending=true;
            games->launched_minimized=false;
            // Defer spawning fast apps (e.g. YouTube) until the gameboot animation
            // reaches anim_gameboot_Finished (2.8 s) so the app never cuts across
            // the wordmark or bleeds audio over the gameboot cue.
            games->deferred_app_launch=game_state::DeferredAppLaunch{std::move(descriptor),argv,cwd,tracking};
            start_gameboot(openxmb::xmb::GamebootBrand::openxmb);
        } catch(const std::exception& error) {emplace_overlay<app::message_overlay>("Cannot start application",error.what(),std::vector<std::string>{"OK"});}
        return result::success;
    }

    void shell::open_youtube() {
        openxmb::desktop::YoutubeDetectionOptions options;
        options.data_root=openxmb::desktop::default_data_root();options.search_defaults=!config::CONFIG.freshSession;
        const auto override=config::CONFIG.preference("youtube.executable");
        if(!override.empty())options.executable_override=std::filesystem::u8path(override);
        const auto detected=openxmb::desktop::detect_youtube(options);
        const auto yt_icon = config::CONFIG.asset_directory / "icons/services/youtube.png";
        auto launch_now = [this](const openxmb::desktop::YoutubeApplication& app) {
            auto arguments=app.arguments;
            if(const auto* profile=std::getenv("OPENXMB_HARNESS_YOUTUBE_PROFILE");profile&&*profile)
                arguments.emplace_back("--portable="+std::string(profile));
            static_cast<void>(launch_application("youtube","YouTube",arguments,app.executable.parent_path(),"youtube",app.tracking));
        };
        if(detected) {
            if(detected.value->managed && !games->youtube_latest_tag.empty() &&
               !detected.value->version.empty() && games->youtube_latest_tag != detected.value->version &&
               !games->youtube_update_prompted && !win->config.headless) {
                games->youtube_update_prompted = true;
                auto app_copy = *detected.value;
                auto* dlg = emplace_overlay<app::message_overlay>(
                    "YouTube",
                    "An update is available for this application (" + games->youtube_latest_tag + ").\nDo you want to install it now?",
                    std::vector<std::string>{"Yes", "No"},
                    [this, root = options.data_root, app_copy = std::move(app_copy), launch_now](unsigned index) {
                        if(index == 0) emplace_overlay<app::youtube_setup>(root);
                        else launch_now(app_copy);
                    });
                dlg->set_icon(yt_icon);
                return;
            }
            launch_now(*detected.value);
            return;
        }
        if(openxmb::desktop::youtube_arch()==openxmb::desktop::YoutubeArch::unknown) {
            auto* err = emplace_overlay<app::message_overlay>("YouTube","A supported YouTube app was not found, and automatic installation is not available for this processor.",std::vector<std::string>{"OK"});
            err->set_icon(yt_icon);
            return;
        }
        auto* dlg = emplace_overlay<app::message_overlay>(
            "YouTube",
            "To use this feature, you must download and install YouTube.\nDo you want to download it now?",
            std::vector<std::string>{"Yes", "No"},
            [this, root = options.data_root](unsigned index) {
                if(index == 0) emplace_overlay<app::youtube_setup>(root);
            });
        dlg->set_icon(yt_icon);
    }

    void shell::install_youtube() {
        const auto yt_icon = config::CONFIG.asset_directory / "icons/services/youtube.png";
        if(openxmb::desktop::youtube_arch() == openxmb::desktop::YoutubeArch::unknown) {
            auto* err = emplace_overlay<app::message_overlay>(
                "YouTube",
                "Automatic YouTube installation is not available for this processor.",
                std::vector<std::string>{"OK"});
            err->set_icon(yt_icon);
            return;
        }
        auto* dlg = emplace_overlay<app::message_overlay>(
            "YouTube",
            "Download and install the OpenXMB-managed YouTube application now?",
            std::vector<std::string>{"Yes", "No"},
            [this, root = openxmb::desktop::default_data_root()](unsigned index) {
                if(index == 0) emplace_overlay<app::youtube_setup>(root);
            });
        dlg->set_icon(yt_icon);
    }

    void shell::offer_libretro_cores(std::vector<std::string> names,std::string reason) {
        const auto target=openxmb::desktop::host_core_target();
        std::erase_if(names,[&](const std::string& name) {return openxmb::desktop::libretro_core_url(name,target).empty();});
        const auto game_icon = config::CONFIG.asset_directory / "icons/theme/icon_game.png";
        if(names.empty()) {
            auto* err = emplace_overlay<app::message_overlay>("Libretro Cores","The libretro buildbot has no downloadable core for this game on this system. Install a core in RetroArch or choose one in Game Settings.",std::vector<std::string>{"OK"});
            err->set_icon(game_icon);
            return;
        }
        std::string list;
        for(const auto& name:names)list+=(list.empty()?"":", ")+openxmb::desktop::libretro_core_base_name(name);
        auto text=reason.empty()?std::string{} : ::openxmb::localization::shell_locale::translate(reason)+"\n\n";
        text+=std::vformat(::openxmb::localization::shell_locale::translate("Do you want to download and install {} now?"),std::make_format_args(list));
        auto* dlg = emplace_overlay<app::message_overlay>("Libretro Cores",text,std::vector<std::string>{"Yes","No"},[this,names=std::move(names)](unsigned index) {
            if(index == 0) emplace_overlay<app::core_download>(names);
        });
        dlg->set_icon(game_icon);
    }
    void shell::update_libretro_cores() {
        const auto names=openxmb::desktop::installed_libretro_core_names(openxmb::desktop::managed_libretro_core_directory(),openxmb::desktop::host_core_target().platform);
        if(names.empty()) {
            emplace_overlay<app::message_overlay>("Update Cores","OpenXMB has not downloaded any cores yet. Choose Download Core on a game that needs one.",std::vector<std::string>{"OK"});
            return;
        }
        offer_libretro_cores(names,"Refresh the cores OpenXMB downloaded earlier to their latest builds.");
    }
    void shell::show_youtube_information() {
        openxmb::desktop::YoutubeDetectionOptions options;options.data_root=openxmb::desktop::default_data_root();options.search_defaults=!config::CONFIG.freshSession;
        const auto override=config::CONFIG.preference("youtube.executable");if(!override.empty())options.executable_override=std::filesystem::u8path(override);
        const auto detected=openxmb::desktop::detect_youtube(options);
        auto text=std::string(openxmb::desktop::youtube_information);
        if(detected)text+="\nVersion: "+(detected.value->version.empty()?std::string{"Unknown"}:detected.value->version);
        else text+="\nNot installed";
        emplace_overlay<app::message_overlay>("YouTube",text,std::vector<std::string>{"OK"});
    }

    bool shell::shell_obscured() const {
        if(win->config.headless)return false;
        if(SDL_GetWindowFlags(win->win.get())&(SDL_WINDOW_MINIMIZED|SDL_WINDOW_HIDDEN))return true;
#ifdef _WIN32
        if(!games->shell_handle)return !input_focused();
        const auto self=reinterpret_cast<HWND>(games->shell_handle);
        const HWND front=GetForegroundWindow();
        if(!front||front==self||IsIconic(front)||!IsWindowVisible(front))return false;
        // The desktop and taskbar sit behind everything when focused.
        std::array<char,32> cls{};
        GetClassNameA(front,cls.data(),static_cast<int>(cls.size()));
        for(const std::string_view behind:{"Progman","WorkerW","Shell_TrayWnd","Shell_SecondaryTrayWnd"})
            if(behind==cls.data())return false;
        RECT ours{},theirs{},overlap{};
        if(!GetWindowRect(self,&ours)||!GetWindowRect(front,&theirs))return false;
        if(!IntersectRect(&overlap,&ours,&theirs))return false;
        const auto area=[](const RECT& r){return static_cast<long long>(r.right-r.left)*(r.bottom-r.top);};
        // Mostly covered counts as hidden; a dialog or terminal over part
        // of the XMB leaves the rest of it on screen and animating.
        return area(ours)>0&&area(overlap)*10>=area(ours)*9;
#else
        return !input_focused();
#endif
    }

    bool shell::input_focused() const {
        if(win->config.headless)return true;
        if(games->overlay && games->overlay->active())return games->overlay->focused();
#ifdef _WIN32
        // Restoring Vulkan presentation can leave SDL's cached focus flag set
        // until its next window event. Use the actual foreground owner so a
        // Guide/shortcut immediately after dismissal opens the XMB again.
        if(games->shell_handle)return GetForegroundWindow()==reinterpret_cast<HWND>(games->shell_handle);
#endif
        return (SDL_GetWindowFlags(win->win.get())&SDL_WINDOW_INPUT_FOCUS)!=0;
    }
    bool shell::has_running_session() const { return games->sessions.active_session().has_value(); }
    openxmb::desktop::social::FriendsService* shell::friends_service() const { return games->friends.get(); }
    bool shell::session_is_application() const {
        const auto active=games->sessions.active_session();
        return active && active->descriptor.kind==openxmb::desktop::SessionKind::application;
    }
    std::string shell::session_title() const {
        const auto active=games->sessions.active_session();
        return active?active->descriptor.title:std::string{};
    }
    void shell::toggle_session_xmb() {
        const auto now = std::chrono::steady_clock::now();
        if(now - games->last_toggle_at < std::chrono::milliseconds(250)) {
            return;
        }
        games->last_toggle_at = now;
        games->toggle_requested = true;
    }
    void shell::save_session_screenshot() { spdlog::debug("Session screenshot requested");games->screenshot_requested=true; }
    void shell::quit_session() {
        const auto active=games->sessions.active_session();
        if(!active) return;
        if(active->awaiting_observation){static_cast<void>(games->sessions.quit(active->id));return;}
        if(!active->capabilities.graceful_close) {
            emplace_overlay<app::message_overlay>("Session unavailable","This launcher does not expose the running application. Return to the application to quit it safely.",std::vector<std::string>{"OK"});return;
        }
        const auto title=active->descriptor.kind==openxmb::desktop::SessionKind::application?"Quit App":"Quit Game";
        emplace_overlay<app::message_overlay>(title,"Quit "+active->descriptor.title+"?",std::vector<std::string>{"No","Yes"},[this,id=active->id](unsigned index) {
            if(!index)return;
            const auto stopped=games->sessions.quit(id);
            if(!stopped) games->pending_notice=stopped.message;
            else {games->quitting_session=id;start_session_return(true);}
        });
    }

    void shell::after_events() {
        if(std::exchange(input_prompt_refresh,false))reload_button_icons();
        const auto shell_focused=[&] {return input_focused();};
        if(!win->config.headless && !shell_focused()) {
            last_controller_axis_input={};controller_axis_position={};cursor_joystick_delta={};button_timing.clear();held_scancodes.fill(false);
        }
        const auto close_notice=[&] {
            if(!games->notice || !games->notice->active())return;
            if(const auto closed=games->notice->close();!closed)spdlog::warn("Trophy notice presentation could not close: {}",closed.message);
        };
        // Every return to a focusable XMB or normal window first retires the
        // passive host, whose offscreen presentation would otherwise persist.
        const auto close_overlay=[&] {
            close_notice();
            if(games->overlay && games->overlay->active()) {
                const auto closed=games->overlay->close();
                if(!closed) {games->pending_notice=closed.message;return false;}
            }
            if(games->overlay_backdrop_ready.valid()) games->overlay_backdrop_ready.wait();
            if(games->overlay_backdrop) { win->waitIdle(); games->overlay_backdrop.reset(); }
            games->overlay_input->clear();games->overlay_dismiss=false;games->overlay_return=false;games->overlay_return_after_dismiss=false;
            set_ingame_mode(false);games->shell_is_session_xmb=false;held_scancodes.fill(false);button_timing.clear();
            return true;
        };
        const auto force_shell_foreground = [&] {
            SDL_RestoreWindow(win->win.get());
            SDL_RaiseWindow(win->win.get());
#ifdef _WIN32
            if(games->shell_handle) {
                const HWND hwnd = reinterpret_cast<HWND>(games->shell_handle);
                ShowWindow(hwnd, SW_RESTORE);
                BringWindowToTop(hwnd);
                const HWND fg = GetForegroundWindow();
                const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
                const DWORD my_tid = GetCurrentThreadId();
                const bool attached = fg_tid && fg_tid != my_tid && AttachThreadInput(fg_tid, my_tid, TRUE) != FALSE;
                SetForegroundWindow(hwnd);
                SetActiveWindow(hwnd);
                SetFocus(hwnd);
                if(attached) AttachThreadInput(fg_tid, my_tid, FALSE);
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
                SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            }
#endif
        };
        const auto restore_shell=[&] {
            // Restore & cover the fullscreen shell BEFORE closing the translucent
            // overlay so the Windows taskbar never flashes between them.
            force_shell_foreground();
            if(!close_overlay())return;
            games->shell_is_session_xmb=shell_focused();
            if(!games->shell_is_session_xmb) games->shell_focus_requested=std::chrono::steady_clock::now();
        };
        // Monitor bounds in the UI thread's native window-coordinate space.
        const auto game_monitor=[&](const openxmb::integrations::SessionWindowTarget& target)->std::optional<openxmb::integrations::OverlayBounds> {
#ifdef _WIN32
            MONITORINFO info{};info.cbSize=sizeof(info);
            const auto monitor=MonitorFromWindow(reinterpret_cast<HWND>(target.handle),MONITOR_DEFAULTTONEAREST);
            if(GetMonitorInfoW(monitor,&info))
                return openxmb::integrations::OverlayBounds{info.rcMonitor.left,info.rcMonitor.top,
                    static_cast<unsigned>(info.rcMonitor.right-info.rcMonitor.left),static_cast<unsigned>(info.rcMonitor.bottom-info.rcMonitor.top)};
#elif defined(__linux__) || defined(__APPLE__)
            // X11 root pixels and macOS global top-left points both match
            // SDL display bounds.
            if(const auto client=openxmb::integrations::session_window_bounds(target)) {
                const auto center_x=client->x+static_cast<int>(client->width/2),center_y=client->y+static_cast<int>(client->height/2);
                for(int display=0;display<SDL_GetNumVideoDisplays();++display) {
                    SDL_Rect bounds{};
                    if(SDL_GetDisplayBounds(display,&bounds)==0&&center_x>=bounds.x&&center_x<bounds.x+bounds.w&&center_y>=bounds.y&&center_y<bounds.y+bounds.h)
                        return openxmb::integrations::OverlayBounds{bounds.x,bounds.y,static_cast<unsigned>(bounds.w),static_cast<unsigned>(bounds.h)};
                }
            }
#else
            static_cast<void>(target);
#endif
            return std::nullopt;
        };
        if(games->shell_focus_requested) {
            const auto current_active = games->sessions.active_session();
            if(shell_focused()) {games->shell_is_session_xmb=true;games->shell_focus_requested.reset();}
            else if(std::chrono::steady_clock::now()-*games->shell_focus_requested>std::chrono::seconds(1)) {
                games->shell_focus_requested.reset();
                if(current_active) {
                    games->pending_notice="Your system did not give OpenXMB focus. Select its window using the system window switcher.";
                }
            }
        }
        auto active=games->sessions.active_session();
        // Wayland sessions expose no window to find, focus or capture. When the
        // compositor offers wlr-layer-shell, the in-game XMB is a layer surface and
        // screenshots go through xdg-desktop-portal; GNOME (no layer-shell) keeps
        // switching to the XMB window.
        const auto wayland_ready=[&] {
#ifdef __linux__
            return active&&!active->window&&!win->config.headless&&
                (active->descriptor.tracking==openxmb::desktop::TrackingQuality::direct_child||active->descriptor.tracking==openxmb::desktop::TrackingQuality::provider_observed)&&
                openxmb::integrations::wayland_overlay_available();
#else
            return false;
#endif
        };
        // The compositor picks the output; the frame uses the shell's display.
        const auto wayland_monitor=[&]()->std::optional<openxmb::integrations::OverlayBounds> {
            SDL_Rect bounds{};
            if(SDL_GetDisplayBounds(std::max(0,SDL_GetWindowDisplayIndex(win->win.get())),&bounds)==0&&bounds.w>0&&bounds.h>0)
                return openxmb::integrations::OverlayBounds{bounds.x,bounds.y,static_cast<unsigned>(bounds.w),static_cast<unsigned>(bounds.h)};
            return std::nullopt;
        };
        const auto overlay_monitor=[&]()->std::optional<openxmb::integrations::OverlayBounds> {
            if(games->target)return game_monitor(*games->target);
            return wayland_ready()?wayland_monitor():std::nullopt;
        };
        if(games->trophy_origin) {
            const auto selected_user=config::CONFIG.preference("trophies.rpcs3.user");
            bool current=active&&active->id==games->trophy_origin->session_id&&
                (selected_user.empty()||selected_user==games->trophy_origin->rpcs3_user_id);
            auto events=games->trophy_watch.take_events();
            if(current&&!events.empty())try {
                current=std::filesystem::canonical(openxmb::desktop::Library{}.active_directory())==games->trophy_origin->profile_directory&&
                    (selected_user.empty()||selected_user==games->trophy_origin->rpcs3_user_id);
            } catch(const std::exception&) {current=false;}
            if(!current) {
                games->trophy_watch.set_session({});games->trophy_origin.reset();
                games->trophy_sound.stop();games->trophy_notices.clear();
                if(!active){games->retire_rpcs3_config();games->session_game.reset();}
            } else for(auto& event:events) {
                static_cast<void>(games->trophy_notices.push(std::move(event),*games->trophy_origin));
            }
        } else if(!active) {games->retire_rpcs3_config();games->session_game.reset();}
        // This optional native listener supplements SDL while another process
        // owns focus. Runtime absence keeps the existing shortcut/SDL path.
        if(!win->config.headless && active) {
            const auto now=std::chrono::steady_clock::now();
            if(games->guide_session_id!=active->id) {
                games->guide.stop();games->bg_guide.stop();games->guide_edges.reset();games->guide_session_id=active->id;games->guide_probe_at={};
            }
            if(!games->bg_guide.running()) {
                if(games->bg_guide.start())spdlog::debug("Background XInput/HID Guide listener registered for session");
            }
            if(!games->guide.running() && now>=games->guide_probe_at) {
                if(games->guide.start())spdlog::debug("Native Guide listener registered for session");
                games->guide_probe_at=now+std::chrono::seconds(2);
            }
            for(const auto& edge:games->guide.drain()) {
                const bool accepted=games->guide_edges.edge(GuideTiming::Source::native,edge.pressed,edge.steady_timestamp_us);
                spdlog::debug("Guide event: source=native pressed={} accepted={}",edge.pressed,accepted);
                if(accepted)toggle_session_xmb();
            }
            for(const auto& edge:games->bg_guide.drain()) {
                const bool accepted=games->guide_edges.edge(GuideTiming::Source::background,edge.pressed,edge.steady_timestamp_us);
                spdlog::debug("Guide event: source=bg_xinput_hid pressed={} accepted={}",edge.pressed,accepted);
                if(accepted)toggle_session_xmb();
            }
        } else if(!games->guide_session_id.empty()) {
            games->guide.stop();games->bg_guide.stop();games->guide_edges.reset();games->guide_session_id.clear();
        }
        if(active && active->descriptor.kind==openxmb::desktop::SessionKind::application && active->descriptor.runner=="youtube" && active->descriptor.tracking!=openxmb::desktop::TrackingQuality::direct_child &&
           std::chrono::steady_clock::now()-games->window_probe_at>std::chrono::milliseconds(100)) {
            games->window_probe_at=std::chrono::steady_clock::now();
            if(const auto target=openxmb::integrations::find_session_window(active->process_id))
                if(games->sessions.confirm_application_window(active->id,*target)) {games->target=target;games->tracking=openxmb::desktop::TrackingQuality::direct_child;active=games->sessions.active_session();}
        }
        if(active) {
            games->tracking=active->descriptor.tracking;
            games->target=active->window;
        }
        menu.refresh_session_entries(bool(active),active&&active->descriptor.kind==openxmb::desktop::SessionKind::application,
            active?std::string_view(active->descriptor.title):std::string_view{});
        const auto identity=active?active->id:std::string{};
        if(identity!=games->known_session_id) {
            const bool ended=!games->known_session_id.empty() && identity.empty();
            games->known_session_id=identity;
            games->quitting_session.clear();games->window_unavailable_since.reset();
            if(!active)games->target.reset();queue_menu_reload();
            if(ended) {
                games->pending_capture.reset();
                if(!win->config.headless) restore_shell();
                else close_overlay();
                games->shell_is_session_xmb=false;games->launched_minimized=false;
                start_session_return();
            }
        }
#ifdef _WIN32
        if(!win->config.headless && !games->shell_handle) {
            SDL_SysWMinfo info{};SDL_VERSION(&info.version);
            if(SDL_GetWindowWMInfo(win->win.get(),&info) && info.subsystem==SDL_SYSWM_WINDOWS) {
                games->shell_handle=reinterpret_cast<std::uintptr_t>(info.info.win.window);
                SDL_SetWindowsMessageHook([](void* context,void* hwnd,unsigned message,Uint64 parameter,Sint64) {
                    auto* host=static_cast<shell*>(context);
                    if(message==WM_HOTKEY && (parameter==0x4f58 || parameter==0x4f59) && reinterpret_cast<std::uintptr_t>(hwnd)==host->games->shell_handle) {
                        spdlog::debug("In-game XMB keyboard shortcut received (id=0x{:x})", static_cast<unsigned>(parameter));
                        host->toggle_session_xmb();
                    }
                },this);
                if(!games->initial_focus_claimed) {
                    games->initial_focus_claimed = true;
                    force_shell_foreground();
                }
            }
        }
        const auto chord=active?config::CONFIG.preference("session.hotkey","Ctrl+Shift+F1"):std::string{};
        const bool want_home_secondary = active && chord != "Home";
        if(games->shell_handle && chord!=games->hotkey_setting) {
            const auto hwnd=reinterpret_cast<HWND>(games->shell_handle);
            if(games->hotkey_registered) UnregisterHotKey(hwnd,0x4f58);
            games->hotkey_registered=false;games->hotkey_setting=chord;
            if(!chord.empty()) {
                unsigned mods = MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT;
                unsigned key = VK_F1;
                if(chord=="Ctrl+Shift+F2")key=VK_F2;
                else if(chord=="Ctrl+Shift+F3")key=VK_F3;
                else if(chord=="Ctrl+Shift+F4")key=VK_F4;
                else if(chord=="Home") { mods = MOD_NOREPEAT; key = VK_HOME; }
                games->hotkey_registered=RegisterHotKey(hwnd,0x4f58,mods,key)!=FALSE;
                if(!games->hotkey_registered) {
                    spdlog::warn("RegisterHotKey(0x4f58, '{}') failed with Windows error {}", chord, GetLastError());
                    games->pending_notice="The In-Game XMB shortcut is already in use. Choose another shortcut in Game Settings. Guide may also work when the system allows it.";
                } else {
                    spdlog::debug("Registered In-Game XMB shortcut '{}' (id=0x4f58)", chord);
                }
            }
        }
        if(games->shell_handle && want_home_secondary != games->home_hotkey_registered) {
            const auto hwnd = reinterpret_cast<HWND>(games->shell_handle);
            if(games->home_hotkey_registered) {
                UnregisterHotKey(hwnd, 0x4f59);
                games->home_hotkey_registered = false;
            }
            if(want_home_secondary) {
                games->home_hotkey_registered = RegisterHotKey(hwnd, 0x4f59, MOD_NOREPEAT, VK_HOME) != FALSE;
                if(!games->home_hotkey_registered) {
                    spdlog::debug("Secondary Home shortcut (id=0x4f59) unavailable (Windows error {})", GetLastError());
                } else {
                    spdlog::debug("Registered secondary Home shortcut (id=0x4f59)");
                }
            }
        }
#endif
#if defined(__linux__) || defined(__APPLE__)
        if(!win->config.headless && !games->shell_handle) {
            SDL_SysWMinfo info{};SDL_VERSION(&info.version);
#ifdef __APPLE__
            // NSWindow*, used to compare the shell with the session window.
            if(SDL_GetWindowWMInfo(win->win.get(),&info)&&info.subsystem==SDL_SYSWM_COCOA)
                games->shell_handle=reinterpret_cast<std::uintptr_t>(info.info.cocoa.window);
#elif defined(OPENXMB_ENABLE_X11) && defined(SDL_VIDEO_DRIVER_X11)
            if(SDL_GetWindowWMInfo(win->win.get(),&info)&&info.subsystem==SDL_SYSWM_X11)
                games->shell_handle=static_cast<std::uintptr_t>(info.info.x11.window);
#endif
        }
        const auto chord=active&&!win->config.headless?config::CONFIG.preference("session.hotkey","Ctrl+Shift+F1"):std::string{};
        if(chord!=games->hotkey_setting) {
            games->session_hotkey.stop();games->hotkey_setting=chord;
            if(!chord.empty()) {
                openxmb::integrations::Result registered;
                if(chord=="Home") {
                    registered=games->session_hotkey.configure_home();
                } else {
                    unsigned function_key=1;
                    if(chord=="Ctrl+Shift+F2")function_key=2;
                    else if(chord=="Ctrl+Shift+F3")function_key=3;
                    else if(chord=="Ctrl+Shift+F4")function_key=4;
                    registered=games->session_hotkey.configure(function_key);
                }
                if(!registered)games->pending_notice=registered.message;
            }
        }
        if(games->session_hotkey.take_presses()%2)toggle_session_xmb();
        if(const auto shortcut_error=games->session_hotkey.take_error();!shortcut_error.empty())games->pending_notice=shortcut_error+" The controller Guide button still opens the in-game XMB.";
#endif
        if(!win->config.headless && !games->youtube_update_checked) {
            games->youtube_update_checked = true;
            openxmb::desktop::YoutubeDetectionOptions options;
            options.data_root = openxmb::desktop::default_data_root();
            options.search_defaults = !config::CONFIG.freshSession;
            if(const auto detected = openxmb::desktop::detect_youtube(options);
               detected && detected.value->managed && !detected.value->version.empty() &&
               openxmb::desktop::youtube_arch() != openxmb::desktop::YoutubeArch::unknown) {
                games->youtube_update_job.start([](std::stop_token stop) {
                    using namespace openxmb::desktop;
                    const HttpTransport transport = [stop](HttpRequest req) {
                        req.timeout_seconds = 6;
                        req.progress = [stop, prev = req.progress](std::uint64_t d, std::uint64_t t) {
                            return !stop.stop_requested() && (!prev || prev(d, t));
                        };
                        return http_get(req);
                    };
                    return fetch_youtube_release(youtube_platform(), youtube_arch(), transport);
                });
            }
        }
        if(games->youtube_update_job.ready()) {
            try {
                if(const auto rel = games->youtube_update_job.get(); rel && rel.value && !rel.value->tag.empty())
                    games->youtube_latest_tag = rel.value->tag;
            } catch(...) {}
        }
        // Keep the shell temporarily always-on-top while the 3.2 s gameboot
        // animation plays so Steam popups or early windows cannot cut across
        // the wordmark, and fire any deferred fast app launch once gameboot
        // finishes (2.8 s) and fades to black.
        {
            const app::gameboot_overlay* active_boot = nullptr;
            for(const auto& overlay : overlays) {
                if(const auto* boot = dynamic_cast<const app::gameboot_overlay*>(overlay.get()))
                    active_boot = boot;
            }
            if(games->deferred_app_launch && (!active_boot || active_boot->ready_for_handoff())) {
                auto pending = std::move(*games->deferred_app_launch);
                games->deferred_app_launch.reset();
                try {
                    const bool is_youtube = pending.descriptor.runner == "youtube";
                    const auto launched = games->sessions.launch(std::move(pending.descriptor), pending.argv, pending.cwd);
                    if(!launched) throw std::runtime_error(launched.message);
                    games->session_game = std::move(pending.session_game);
                    games->known_session_id = launched.session_id;
                    games->tracking = pending.tracking;
                    const auto now_tp = std::chrono::steady_clock::now();
                    // Hold the black cover ~1.3 s for Electron apps (YouTube) so
                    // VacuumTube finishes painting its UI instead of flashing grey.
                    const auto hold_until = is_youtube ? (now_tp + std::chrono::milliseconds(1300)) : now_tp;
                    games->launch_handoff = game_state::LaunchHandoff{
                        launched.session_id, pending.minimize, false, now_tp, {}, hold_until, {},
                        false, std::nullopt, pending.force_borderless_fullscreen};
                    queue_menu_reload();
                } catch(const std::exception& error) {
                    games->pending_notice = std::string("Cannot start application: ") + error.what();
                }
            }
            const auto now_top = std::chrono::steady_clock::now();
            bool handoff_ready_to_reveal = false;
            if(games->launch_handoff) {
                const auto& h = *games->launch_handoff;
                const bool held_by_timer = now_top < h.hold_until;
                if(!held_by_timer && active && active->capabilities.focus && active->window) {
                    const bool covers = openxmb::integrations::session_window_covers(*active->window, games->shell_handle);
                    bool visible_non_iconic = true;
#ifdef _WIN32
                    const HWND th = reinterpret_cast<HWND>(active->window->handle);
                    visible_non_iconic = IsWindowVisible(th) != FALSE && IsIconic(th) == FALSE;
#endif
                    const bool windowed_fallback = (now_top - h.started) >= std::chrono::seconds(10) && visible_non_iconic;
                    handoff_ready_to_reveal = (h.placed && covers && visible_non_iconic) || windowed_fallback;
                }
            }
            // Stay topmost (covering desktop/taskbar/Steam popups with solid black) from
            // gameboot start all the way until the launched game's window is actually fullscreen,
            // capped at 15 s so an unexpected launcher can never trap the desktop under black.
            const bool handoff_topmost = games->launch_handoff && !handoff_ready_to_reveal &&
                (now_top - games->launch_handoff->started) < std::chrono::seconds(15);
            const bool want_topmost = !win->config.headless && win->win &&
                ((active_boot != nullptr && !active_boot->ready_for_handoff()) || handoff_topmost);
            if(want_topmost != games->gameboot_topmost ||
               (want_topmost && now_top - games->gameboot_topmost_at >= std::chrono::milliseconds(150))) {
                if(want_topmost != games->gameboot_topmost) {
                    SDL_SetWindowAlwaysOnTop(win->win.get(), want_topmost ? SDL_TRUE : SDL_FALSE);
                }
#ifdef _WIN32
                if(games->shell_handle) {
                    SetWindowPos(reinterpret_cast<HWND>(games->shell_handle),
                                 want_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
#endif
                games->gameboot_topmost = want_topmost;
                games->gameboot_topmost_at = now_top;
            }
        }
        // Keep the shell covering startup. Launch success identifies a process,
        // not a mapped, focused window. Only hand off to the session's validated
        // window, and minimise after its client actually covers the shell.
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
        if(games->launch_handoff&&!win->config.headless) {
            const auto now=std::chrono::steady_clock::now();
            auto& handoff=*games->launch_handoff;
            bool running=active&&active->id==handoff.session;
            if(!active) {
                // Forwarding apps (including YouTube) are promoted only after
                // their owned child creates a window. Retain the launch intent
                // during that nonexclusive startup phase; never adopt a PID.
                const auto records=games->sessions.snapshot();
                running=std::ranges::any_of(records,[&](const auto& record){
                    return record.id==handoff.session&&record.state==openxmb::desktop::SessionState::running;
                });
            }
            const bool gameboot_holding = (now < handoff.hold_until) || std::ranges::any_of(overlays, [](const auto& overlay) {
                const auto* boot = dynamic_cast<const app::gameboot_overlay*>(overlay.get());
                return boot != nullptr && !boot->ready_for_handoff();
            });
            if(!running)games->launch_handoff.reset();
            else if(!handoff.focused&&now-handoff.started>std::chrono::seconds(120)) {
                spdlog::warn("Launch handoff timed out for session '{}'; keeping the XMB visible",handoff.session);
                games->launch_handoff.reset();
                games->pending_notice="The application started, but its window is not ready. OpenXMB has stayed open.";
            } else if(!gameboot_holding&&active&&active->capabilities.focus&&active->window&&now>=handoff.next_attempt) {
                handoff.next_attempt=now+std::chrono::milliseconds(100);
                const auto& target=*active->window;
                // A game that opens on another display (an emulator restoring
                // its last position) follows OpenXMB to the one it is shown on.
                if(!handoff.placed && openxmb::integrations::place_session_window_with(target, games->shell_handle, handoff.fills, handoff.force_borderless_fullscreen))
                    handoff.placed = true;
                const bool covers = openxmb::integrations::session_window_covers(target, games->shell_handle);
                bool visible_non_iconic = true;
#ifdef _WIN32
                const HWND th = reinterpret_cast<HWND>(target.handle);
                visible_non_iconic = IsWindowVisible(th) != FALSE && IsIconic(th) == FALSE;
#endif
                if(covers && visible_non_iconic && handoff.covered_since.time_since_epoch().count() == 0) {
                    handoff.covered_since = now;
                }
                const bool settled_fullscreen = handoff.placed && covers && visible_non_iconic &&
                    (now - handoff.covered_since) >= std::chrono::milliseconds(200);
                const bool windowed_fallback = visible_non_iconic && (now - handoff.started) >= std::chrono::seconds(10);
                if(handoff.placed && openxmb::integrations::session_window_focused(target)) {
                    if(!handoff.focused)spdlog::info("Launch handoff: '{}' owns foreground on OpenXMB's display",active->descriptor.title);
                    handoff.focused=true;
                    if(!handoff.minimize)games->launch_handoff.reset();
                    else if(settled_fullscreen) {
                        SDL_MinimizeWindow(win->win.get());games->launched_minimized=true;
                        spdlog::info("Launch handoff: session covers XMB; shell minimised after focus transfer");
                        games->launch_handoff.reset();
                    }
                } else if(handoff.focused) {
                    // After a successful handoff, never take focus back from a
                    // window the user selected while the app was running.
                    games->launch_handoff.reset();
                } else if((handoff.placed && covers && visible_non_iconic) || windowed_fallback) {
                    // Drop topmost BEFORE handing off focus so OpenXMB never
                    // stays painted above the newly focused game window.
                    if(games->gameboot_topmost) {
                        if(win && win->win) SDL_SetWindowAlwaysOnTop(win->win.get(), SDL_FALSE);
#ifdef _WIN32
                        if(games->shell_handle) {
                            SetWindowPos(reinterpret_cast<HWND>(games->shell_handle), HWND_NOTOPMOST,
                                         0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        }
#endif
                        games->gameboot_topmost = false;
                    }
                    // Only transfer focus once the game window is placed on
                    // OpenXMB's display & visible/fullscreen (or after windowed fallback).
                    const auto requested=openxmb::integrations::request_session_window_focus(target);
                    if(openxmb::integrations::session_window_focused(target)) {
                        handoff.focused=true;
                        spdlog::info("Launch handoff: '{}' owns foreground after request",active->descriptor.title);
                    }
                    spdlog::info("Launch handoff focus request for '{}': {}",active->descriptor.title,requested.message);
                }
            }
        }
#else
        // Platforms without a native session-window adapter keep the shell
        // behind the OS-launched app. Do not manufacture a focus confirmation
        // or later report a working application as a timed-out window.
        games->launch_handoff.reset();
#endif
        if(active && games->overlay && games->overlay->active() && (!active->capabilities.focus || !active->window) && !wayland_ready()) {
            // Windows are destroyed before their owning process signals exit.
            // Allow normal/manual shutdown to settle before treating a missing
            // window as an unavailable compositor target.
            const auto now=std::chrono::steady_clock::now();
            if(!games->window_unavailable_since)games->window_unavailable_since=now;
            if(games->quitting_session==active->id || now-*games->window_unavailable_since>=std::chrono::seconds(1)) {
                const bool expected=games->quitting_session==active->id;
                restore_shell();
                if(!expected)games->pending_notice="The game window is no longer available. OpenXMB has returned to its normal window.";
            }
        } else games->window_unavailable_since.reset();
        if(games->overlay && games->overlay->active()) {
            if(const auto error=games->overlay->take_error();!error.empty()) {
                spdlog::warn("Transparent XMB unavailable: {}",error);
                restore_shell();queue_menu_reload();
                games->pending_notice="The transparent XMB is unavailable for this window. OpenXMB has switched to its normal window.";
            }
        }
        if(games->overlay && games->overlay->active() && (games->target || wayland_ready()) && games->overlay->display_changed()) {
            if(const auto bounds=overlay_monitor()) {
                if(const auto resized=games->overlay->resize(*bounds);!resized) {
                    spdlog::warn("Transparent XMB resize failed: {}",resized.message);
                    restore_shell();games->pending_notice=resized.message;
                }
            }
        }
        if(games->overlay && games->overlay->active()) {
            auto inputs=std::exchange(*games->overlay_input,{});
            for(const auto& input:inputs) {
                using enum openxmb::integrations::OverlayInputKind;
                if(input.kind==focus_lost && games->overlay &&
                   (games->overlay->focused() || !games->overlay->presented())) {
                    spdlog::debug("Ignoring a queued overlay focus-loss event during initial activation or after native focus was restored");
                    continue;
                }
#ifdef _WIN32
                if(input.kind==focus_lost && games->overlay &&
                   (std::chrono::steady_clock::now() - games->overlay_opened_at) < std::chrono::milliseconds(300)) {
                    const HWND fg = GetForegroundWindow();
                    DWORD fg_pid{};
                    if(fg) GetWindowThreadProcessId(fg, &fg_pid);
                    if(!fg || fg_pid == GetCurrentProcessId()) {
                        spdlog::debug("Ignoring transient self-process focus bounce during overlay activation");
                        continue;
                    }
                }
#endif
                if(input.kind==close || input.kind==focus_lost) {
                    spdlog::debug("In-game XMB dismissal: native event={}, focused={}",static_cast<unsigned>(input.kind),games->overlay&&games->overlay->focused());
                    games->overlay_dismiss=true;games->overlay_return=input.kind==close;continue;
                }
                if(input.kind==key_down || input.kind==key_up) {
                    SDL_Keycode code=SDLK_UNKNOWN;
#ifdef _WIN32
                    if(input.virtual_key>='A' && input.virtual_key<='Z')code=static_cast<SDL_Keycode>(input.virtual_key-'A'+'a');
                    else if(input.virtual_key>='0' && input.virtual_key<='9')code=static_cast<SDL_Keycode>(input.virtual_key);
                    else if(input.virtual_key>=VK_F1 && input.virtual_key<=VK_F12)code=SDLK_F1+static_cast<int>(input.virtual_key-VK_F1);
                    else switch(input.virtual_key) {
                        case VK_LEFT:code=SDLK_LEFT;break;case VK_RIGHT:code=SDLK_RIGHT;break;
                        case VK_UP:code=SDLK_UP;break;case VK_DOWN:code=SDLK_DOWN;break;
                        case VK_RETURN:code=(input.scan_code&0x100)?SDLK_KP_ENTER:SDLK_RETURN;break;
                        case VK_ESCAPE:code=SDLK_ESCAPE;break;case VK_TAB:code=SDLK_TAB;break;
                        case VK_SPACE:code=SDLK_SPACE;break;case VK_BACK:code=SDLK_BACKSPACE;break;
                        case VK_DELETE:code=SDLK_DELETE;break;case VK_INSERT:code=SDLK_INSERT;break;
                        case VK_HOME:code=SDLK_HOME;break;case VK_END:code=SDLK_END;break;
                        case VK_PRIOR:code=SDLK_PAGEUP;break;case VK_NEXT:code=SDLK_PAGEDOWN;break;
                        case VK_CAPITAL:code=SDLK_CAPSLOCK;break;
                        default:break;
                    }
#elif defined(__APPLE__)
                    code=macos_overlay_key(input.virtual_key);
#elif defined(__linux__)
                    code=x11_overlay_key(input.virtual_key);
#endif
                    if(code!=SDLK_UNKNOWN) {
                        SDL_Keysym key{};key.sym=code;key.scancode=SDL_GetScancodeFromKey(code);
#ifdef _WIN32
                        if(input.modifiers&MOD_CONTROL)key.mod|=KMOD_CTRL;
                        if(input.modifiers&MOD_SHIFT)key.mod|=KMOD_SHIFT;
                        if(input.modifiers&MOD_ALT)key.mod|=KMOD_ALT;
#elif defined(__APPLE__)
                        key.mod=macos_overlay_modifiers(input.modifiers);
#elif defined(__linux__)
                        key.mod=x11_overlay_modifiers(input.modifiers);
#endif
                        if(input.kind==key_down)this->key_down(key);else this->key_up(key);
                    }
                } else if(input.kind==mouse_move) {
                    dispatch(event{action::none,events::mouse_move{static_cast<float>(input.x)/win->swapchainExtent.width,
                        static_cast<float>(input.y)/win->swapchainExtent.height,0,0}});
                } else if(input.kind==mouse_down || input.kind==mouse_up) {
#ifdef _WIN32
                    const auto button=to_logical_mouse_button(input.virtual_key==VK_LBUTTON?SDL_BUTTON_LEFT:input.virtual_key==VK_RBUTTON?SDL_BUTTON_RIGHT:SDL_BUTTON_MIDDLE);
#else
                    const auto native_button=x11_overlay_button(input.virtual_key);
                    if(!native_button)continue;
                    const auto button=to_logical_mouse_button(native_button);
#endif
                    if(input.kind==mouse_down)dispatch(event{action::none,events::mouse_button_down{button}});
                    else dispatch(event{action::none,events::mouse_button_up{button}});
                }
            }
#ifdef _WIN32
            if(!win->config.headless && games->overlay->focused()) {
                auto& xi = games->overlay_xinput;
                xi.ensure_loaded();
                if(xi.get_state) {
                    WORD combined_buttons = 0;
                    std::array<int16_t, 6> combined_axes{};
                    bool any_connected = false;
                    for(DWORD slot = 0; slot < 4; ++slot) {
                        std::remove_reference_t<decltype(xi)>::XInputState st{};
                        if(xi.get_state(slot, &st) != ERROR_SUCCESS) continue;
                        any_connected = true;
                        combined_buttons |= st.Gamepad.wButtons;
                        auto pick_axis = [](int16_t cur, int16_t cand) -> int16_t {
                            return std::abs(static_cast<int>(cand)) > std::abs(static_cast<int>(cur)) ? cand : cur;
                        };
                        combined_axes[0] = pick_axis(combined_axes[0], st.Gamepad.sThumbLX);
                        const int flipped_ly = -static_cast<int>(st.Gamepad.sThumbLY);
                        const int flipped_ry = -static_cast<int>(st.Gamepad.sThumbRY);
                        combined_axes[1] = pick_axis(combined_axes[1], static_cast<int16_t>(std::clamp(flipped_ly, -32768, 32767)));
                        combined_axes[2] = pick_axis(combined_axes[2], st.Gamepad.sThumbRX);
                        combined_axes[3] = pick_axis(combined_axes[3], static_cast<int16_t>(std::clamp(flipped_ry, -32768, 32767)));
                        combined_axes[4] = std::max(combined_axes[4], static_cast<int16_t>(static_cast<int>(st.Gamepad.bLeftTrigger) * 128));
                        combined_axes[5] = std::max(combined_axes[5], static_cast<int16_t>(static_cast<int>(st.Gamepad.bRightTrigger) * 128));
                    }
                    if(any_connected) {
                        const auto now = std::chrono::steady_clock::now();
                        constexpr auto kSdlDedup = std::chrono::milliseconds(140);
                        if(!xi.primed) {
                            xi.prev_buttons = combined_buttons;
                            xi.prev_axes = combined_axes;
                            xi.primed = true;
                        } else {
                            struct BitMap { WORD mask; sdl::GameControllerButton btn; };
                            static constexpr std::array<BitMap, 14> kButtons{{
                                {0x0001, sdl::GameControllerButtonValues::DPAD_UP},
                                {0x0002, sdl::GameControllerButtonValues::DPAD_DOWN},
                                {0x0004, sdl::GameControllerButtonValues::DPAD_LEFT},
                                {0x0008, sdl::GameControllerButtonValues::DPAD_RIGHT},
                                {0x0010, sdl::GameControllerButtonValues::START},
                                {0x0020, sdl::GameControllerButtonValues::BACK},
                                {0x0040, sdl::GameControllerButtonValues::LEFTSTICK},
                                {0x0080, sdl::GameControllerButtonValues::RIGHTSTICK},
                                {0x0100, sdl::GameControllerButtonValues::LEFTSHOULDER},
                                {0x0200, sdl::GameControllerButtonValues::RIGHTSHOULDER},
                                {0x1000, sdl::GameControllerButtonValues::A},
                                {0x2000, sdl::GameControllerButtonValues::B},
                                {0x4000, sdl::GameControllerButtonValues::X},
                                {0x8000, sdl::GameControllerButtonValues::Y},
                            }};
                            const WORD changed = static_cast<WORD>(combined_buttons ^ xi.prev_buttons);
                            xi.prev_buttons = combined_buttons;
                            for(const auto& m : kButtons) {
                                if(!(changed & m.mask)) continue;
                                const auto idx = static_cast<std::size_t>(m.btn);
                                if(idx < xi.last_sdl_button.size() && (now - xi.last_sdl_button[idx]) < kSdlDedup) continue;
                                if(combined_buttons & m.mask) this->button_down(nullptr, m.btn);
                                else this->button_up(nullptr, m.btn);
                            }
                            static constexpr std::array<sdl::GameControllerAxis, 6> kAxes{{
                                sdl::GameControllerAxisValues::LEFTX,
                                sdl::GameControllerAxisValues::LEFTY,
                                sdl::GameControllerAxisValues::RIGHTX,
                                sdl::GameControllerAxisValues::RIGHTY,
                                sdl::GameControllerAxisValues::TRIGGERLEFT,
                                sdl::GameControllerAxisValues::TRIGGERRIGHT,
                            }};
                            for(std::size_t a = 0; a < kAxes.size(); ++a) {
                                const int delta = std::abs(static_cast<int>(combined_axes[a]) - static_cast<int>(xi.prev_axes[a]));
                                const bool crossed_zero = (std::abs(static_cast<int>(xi.prev_axes[a])) >= 4000 && std::abs(static_cast<int>(combined_axes[a])) < 4000);
                                if(delta < 1024 && !crossed_zero) continue;
                                xi.prev_axes[a] = combined_axes[a];
                                if((now - xi.last_sdl_axis[a]) < kSdlDedup) continue;
                                this->axis_motion(nullptr, kAxes[a], combined_axes[a]);
                            }
                        }
                    } else {
                        xi.reset();
                    }
                }
            } else {
                games->overlay_xinput.reset();
            }
#endif
        }
#ifdef _WIN32
        else {
            games->overlay_xinput.reset();
        }
#endif
        const bool toggle=std::exchange(games->toggle_requested,false);
        if(toggle)spdlog::debug("In-game XMB toggle: session={}, overlay={}, focused={}",bool(active),games->overlay && games->overlay->active(),shell_focused());
        if(toggle)games->pending_capture.reset();
        const bool dismiss=games->overlay_dismiss;
        const bool return_to_game=games->overlay_return || toggle;
        if((toggle || dismiss) && active && !win->config.headless) {
            if(games->overlay && games->overlay->active()) {
                if(toggle&&games->overlay->closing())games->overlay->reopen(config::CONFIG.enabled("power.reduced.motion",false));
                else {
                    games->overlay->dismiss(config::CONFIG.enabled("power.reduced.motion",false));
                    games->overlay_return_after_dismiss=return_to_game;
                }
                games->overlay_dismiss=false;games->overlay_return=false;
            } else if(!shell_focused()) {
                bool opened=false;
                // Promotion: the passive notice gives the offscreen presentation
                // to the interactive XMB, which keeps drawing the same notice.
                close_notice();
                if((active->capabilities.focus && active->window) || wayland_ready()) {
                    games->target=active->window;
                    if(wayland_ready() || (games->target && openxmb::integrations::validate_session_window(*games->target))) {
                        const auto overlay_bounds=overlay_monitor();
                        if(overlay_bounds) {
#ifdef _WIN32
                            // Capture a live single-frame snapshot of the game monitor BEFORE
                            // activating the overlay window so legacy D3D9 exclusive-fullscreen
                            // games (e.g. Half-Life 2) still appear behind the translucent
                            // smoked-glass In-Game XMB even when Windows minimises them.
                            if(games->overlay_backdrop_ready.valid()) games->overlay_backdrop_ready.wait();
                            if(games->overlay_backdrop) { win->waitIdle(); games->overlay_backdrop.reset(); }
                            if(active->descriptor.kind == openxmb::desktop::SessionKind::game &&
                               loader && overlay_bounds->width >= 64 && overlay_bounds->height >= 64 &&
                               overlay_bounds->width <= 7680 && overlay_bounds->height <= 4320) {
                                const int cw = static_cast<int>(overlay_bounds->width);
                                const int ch = static_cast<int>(overlay_bounds->height);
                                HDC screen_dc = GetDC(nullptr);
                                HDC mem_dc = screen_dc ? CreateCompatibleDC(screen_dc) : nullptr;
                                BITMAPINFO bmi{};
                                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                                bmi.bmiHeader.biWidth = cw;
                                bmi.bmiHeader.biHeight = -ch;
                                bmi.bmiHeader.biPlanes = 1;
                                bmi.bmiHeader.biBitCount = 32;
                                bmi.bmiHeader.biCompression = BI_RGB;
                                void* bits = nullptr;
                                HBITMAP dib = mem_dc ? CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
                                if(dib && bits) {
                                    HGDIOBJ prev = SelectObject(mem_dc, dib);
                                    if(BitBlt(mem_dc, 0, 0, cw, ch, screen_dc, overlay_bounds->x, overlay_bounds->y, SRCCOPY | CAPTUREBLT) != FALSE) {
                                        const auto* src = static_cast<const std::uint8_t*>(bits);
                                        const std::size_t pixel_count = static_cast<std::size_t>(cw) * static_cast<std::size_t>(ch);
                                        std::uint64_t luma_sum = 0;
                                        const std::size_t step = std::max<std::size_t>(1, pixel_count / 256);
                                        for(std::size_t i = 0; i < pixel_count; i += step) {
                                            luma_sum += src[i * 4 + 0] + src[i * 4 + 1] + src[i * 4 + 2];
                                        }
                                        if(luma_sum > 256 * 3) {
                                            auto rgba = std::make_shared<std::vector<std::uint8_t>>(pixel_count * 4);
                                            auto* dst = rgba->data();
                                            for(std::size_t i = 0; i < pixel_count; ++i) {
                                                dst[i * 4 + 0] = src[i * 4 + 2];
                                                dst[i * 4 + 1] = src[i * 4 + 1];
                                                dst[i * 4 + 2] = src[i * 4 + 0];
                                                dst[i * 4 + 3] = 255;
                                            }
                                            try {
                                                auto tex = std::make_shared<texture>(loader->make_texture(cw, ch));
                                                games->overlay_backdrop_ready = loader->loadTexture(tex.get(), [rgba](std::uint8_t* out, std::size_t cap) {
                                                    std::memcpy(out, rgba->data(), std::min(cap, rgba->size()));
                                                });
                                                games->overlay_backdrop = std::move(tex);
                                            } catch(const std::exception& err) {
                                                spdlog::debug("In-Game XMB backdrop capture upload skipped: {}", err.what());
                                            }
                                        }
                                    }
                                    SelectObject(mem_dc, prev);
                                }
                                if(dib) DeleteObject(dib);
                                if(mem_dc) DeleteDC(mem_dc);
                                if(screen_dc) ReleaseDC(nullptr, screen_dc);
                            }
#endif
                            if(!games->overlay)games->overlay=std::make_unique<app::session_xmb>(win);
                            set_ingame_mode(true);
                            const auto prepared=games->overlay->open(*overlay_bounds,
                                [queue=games->overlay_input](const openxmb::integrations::OverlayInput& input) {
                                    if(queue->size()<256)queue->push_back(input);
                                    else if(input.kind==openxmb::integrations::OverlayInputKind::focus_lost || input.kind==openxmb::integrations::OverlayInputKind::close) {
                                        queue->clear();queue->push_back(input);
                                    }
                                },config::CONFIG.enabled("power.reduced.motion",false),
                                openxmb::integrations::OverlayInteraction::interactive,games->target);
                            if(prepared) {
                                games->overlay_opened_at = std::chrono::steady_clock::now();
                                SDL_MinimizeWindow(win->win.get());games->shell_is_session_xmb=true;games->launched_minimized=true;
                                menu.refresh_session_entries(true,active->descriptor.kind==openxmb::desktop::SessionKind::application,active->descriptor.title);
                                menu.show_session(active->descriptor.kind==openxmb::desktop::SessionKind::application);opened=true;
                            } else {set_ingame_mode(false);spdlog::warn("Transparent XMB entry failed: {}",prepared.message);}
                        }
                    }
                }
                if(!opened) {restore_shell();queue_menu_reload();}
            } else if(active->capabilities.focus && active->window) {
                games->target=active->window;
                const auto focus=games->target?openxmb::integrations::focus_session_window(*games->target):openxmb::integrations::Result{false,"No unique window is available for this session. Switch to the game manually."};
                if(focus) {SDL_MinimizeWindow(win->win.get());games->shell_is_session_xmb=false;games->launched_minimized=true;}
                else games->pending_notice=focus.message;
            } else if(wayland_ready()) {
                // The compositor returns focus to the game when the XMB window leaves.
                SDL_MinimizeWindow(win->win.get());games->shell_is_session_xmb=false;games->launched_minimized=true;
            } else games->pending_notice="Return using your system's window switcher. Window control is unavailable for this session.";
        }
        if(games->overlay&&games->overlay->dismissal_finished()) {
            const bool return_focus=games->overlay_return_after_dismiss;
            if(close_overlay()&&return_focus&&games->target) {
#ifdef _WIN32
                if(IsIconic(reinterpret_cast<HWND>(games->target->handle))) {
                    ShowWindow(reinterpret_cast<HWND>(games->target->handle), SW_RESTORE);
                }
#endif
                const auto focused=openxmb::integrations::focus_session_window(*games->target);
                if(!focused){restore_shell();games->pending_notice=focused.message;}
            }
        }
        // RPCS3 trophy notices. A visible shell or in-game XMB draws the front
        // notice itself; otherwise a passive host shows it above the game
        // without focus or input. The host exists only while a notice is due,
        // so gameplay renders no OpenXMB frames once the queue drains.
        {
            games->trophy_sound.set_volume(game_state::audio_percent("audio.master"),game_state::audio_percent("audio.effects"));
            auto& notices=games->trophy_notices;
            const auto now=app::session_xmb::seconds();
            static_cast<void>(notices.expire(now));
            const auto* current=notices.current();
            const auto serial=current?current->serial:std::uint64_t{};
            auto& art=games->trophy_art;
            if(art.serial!=serial) {
                if(art.ready.valid())art.ready.wait();
                // Submitted frames may still sample the retiring artwork.
                if(art.image&&art.image->loaded) win->retire_after_flight(std::move(art.image));
                else art.image.reset();
                art.ready={};art.failed=false;art.serial=serial;
                auto icon=current?(current->social?current->social->icon:current->event.achievement.icon):std::filesystem::path{};
                if(current&&!current->social&&icon.empty())icon=config::CONFIG.resolve_icon(config::CONFIG.asset_directory/"icons/theme/icon_trophy.png");
                if(current&&!icon.empty()) {
                    std::error_code error;
                    if(std::filesystem::is_regular_file(icon,error)&&!error) {
                        try {art.image=std::make_unique<texture>(loader->make_texture());art.ready=loader->loadTexture(art.image.get(),icon);}
                        catch(const std::exception& failure) {art.image.reset();art.failed=true;spdlog::warn("Trophy artwork unavailable: {}",failure.what());}
                    } else art.failed=true;
                }
            } else if(art.ready.valid()&&art.ready.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                try {art.ready.get();} catch(const std::exception& failure) {art.failed=true;spdlog::warn("Trophy artwork unavailable: {}",failure.what());}
                if(art.failed||!art.image||!art.image->loaded){art.failed=true;art.image.reset();}
            }
            const bool shell_visible=win->config.headless||(games->overlay&&games->overlay->active())||shell_focused();
            const bool capture_busy=games->screenshot_requested||games->pending_capture.has_value();
            const bool passive_due=current&&!shell_visible&&!games->shell_focus_requested&&!capture_busy&&serial!=games->notice_unavailable;
            if(!passive_due)close_notice();
            if(current&&shell_visible&&overlays.empty()&&!old_overlay)notices.start(now);
            if(passive_due) {
                // An unavailable host drains its notice instead of holding it.
                const auto unavailable=[&](std::string_view reason) {
                    spdlog::warn("Passive notice unavailable: {}",reason);
                    close_notice();
                    games->notice_unavailable=serial;notices.start(now);
                };
                if(!games->notice||!games->notice->active()) {
                    std::optional<openxmb::integrations::OverlayBounds> monitor;
                    if(games->target&&openxmb::integrations::validate_session_window(*games->target))monitor=game_monitor(*games->target);
#ifdef _WIN32
                    if(!monitor&&games->shell_handle) {
                        MONITORINFO info{};info.cbSize=sizeof(info);
                        if(GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(games->shell_handle),MONITOR_DEFAULTTONEAREST),&info))
                            monitor=openxmb::integrations::OverlayBounds{info.rcMonitor.left,info.rcMonitor.top,
                                static_cast<unsigned>(info.rcMonitor.right-info.rcMonitor.left),static_cast<unsigned>(info.rcMonitor.bottom-info.rcMonitor.top)};
                    }
#else
                    if(SDL_Rect bounds{};!monitor&&SDL_GetDisplayBounds(std::max(0,SDL_GetWindowDisplayIndex(win->win.get())),&bounds)==0)
                        monitor=openxmb::integrations::OverlayBounds{bounds.x,bounds.y,static_cast<unsigned>(bounds.w),static_cast<unsigned>(bounds.h)};
#endif
                    const auto bounds=monitor?openxmb::xmb::trophy_notice_bounds(monitor->x,monitor->y,monitor->width,monitor->height):std::nullopt;
                    if(!bounds)unavailable("no monitor is available for the running session");
                    else {
                        if(!games->notice)games->notice=std::make_unique<app::session_xmb>(win);
                        games->notice_scale=bounds->scale;
                        const auto opened=games->notice->open({bounds->x,bounds->y,bounds->width,bounds->height},{},
                            config::CONFIG.enabled("power.reduced.motion",false),openxmb::integrations::OverlayInteraction::passive);
                        if(!opened)unavailable(opened.message);
                    }
                } else if(const auto error=games->notice->take_error();!error.empty())unavailable(error);
                else if(games->notice->display_changed())close_notice();
                else if(games->notice->presented())notices.start(now);
            }
            const bool notice_visible=shell_visible?(overlays.empty()&&!old_overlay):
                (games->notice&&games->notice->active()&&games->notice->presented());
            if(openxmb::xmb::trophy_notice_sound_ready(notices,games->trophy_origin,notice_visible,capture_busy,games->notice_unavailable))
                static_cast<void>(games->trophy_sound.play_once(serial));
            else if(!current||!games->trophy_origin||serial==games->notice_unavailable)games->trophy_sound.stop();
        }
        if(games->screenshot_requested&&games->overlay&&games->overlay->active()) {
            games->overlay->dismiss(config::CONFIG.enabled("power.reduced.motion",false));
            games->overlay_return_after_dismiss=true;
        } else if(std::exchange(games->screenshot_requested,false)) {
            if(games->capture_worker_busy->load()) {
                games->pending_notice="The previous screenshot is still finishing. Try again shortly.";
            } else if(!active || win->config.headless || !(wayland_ready() || (active->capabilities.capture && active->window))) {
                games->pending_notice="Screenshots require a live, identified application window.";
            } else if(wayland_ready()) {
                if(!close_overlay())return;
                games->target.reset();
                SDL_MinimizeWindow(win->win.get());
                // The overlay surface must be gone from the compositor before the
                // portal captures the desktop, which is then the game.
                game_state::PendingCapture request{active->id,{},std::chrono::steady_clock::now()+std::chrono::milliseconds(400),
                    std::chrono::steady_clock::now()+std::chrono::milliseconds(2500)};
                request.portal=true;
                games->pending_capture=std::move(request);
            } else {
                if(!close_overlay())return;
                games->target=active->window;
                const auto focused=openxmb::integrations::focus_session_window(*games->target);
                if(!focused) {restore_shell();games->pending_notice=focused.message;}
                else {
                    SDL_MinimizeWindow(win->win.get());
                    // Let the game's own event/render loop resume after focus.
                    // The XMB event loop stays responsive while the desktop settles.
                    games->pending_capture=game_state::PendingCapture{active->id,*games->target,
                        std::chrono::steady_clock::now()+std::chrono::milliseconds(100),
                        std::chrono::steady_clock::now()+std::chrono::milliseconds(2500)};
                }
            }
        }
        if(games->pending_capture && std::chrono::steady_clock::now()>=games->pending_capture->due) {
            if(games->pending_capture->job&&!games->pending_capture->job->ready()) {
                if(std::chrono::steady_clock::now()<games->pending_capture->deadline+std::chrono::milliseconds(2500))return;
                games->pending_capture->job->cancel();games->pending_capture.reset();
                restore_shell();games->pending_notice="The screenshot could not be captured in time. Try again shortly.";
                return;
            }
            const auto request=std::exchange(games->pending_capture,{});
            const auto current=games->sessions.active_session();
            if(!current || current->id!=request->session) {
                restore_shell();games->pending_notice="The session changed before the screenshot could be saved.";
            } else {
                openxmb::integrations::SessionCaptureResult captured;
                if(request->job) {
                    try {captured=request->job->get();}
                    catch(const std::exception& error){captured={openxmb::integrations::CaptureState::unavailable,error.what()};}
                } else {
                auto title=current->descriptor.title;
                for(auto& c:title)if(static_cast<unsigned char>(c)<32||std::string_view{"<>:\"/\\|?*"}.find(c)!=std::string_view::npos)c='_';
                if(title.size()>80){std::size_t end=80;while(end>0&&(static_cast<unsigned char>(title[end])&0xc0)==0x80)--end;title.resize(end);}
                while(!title.empty()&&(title.back()=='.'||title.back()==' '))title.pop_back();
                const auto folder=games->photo_root/"Screenshots"/std::filesystem::u8path((current->descriptor.kind==openxmb::desktop::SessionKind::application?"App - ":"Game - ")+title);
                static std::uint64_t serial{};
                const auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                const auto destination=folder/(std::to_string(stamp)+"-"+std::to_string(++serial)+".png");
                std::error_code folder_error;std::filesystem::create_directories(folder,folder_error);
                if(folder_error)captured={openxmb::integrations::CaptureState::unavailable,"Cannot create the screenshot folder: "+folder_error.message()};
                else {
                    auto pending=*request;
                    pending.job=std::make_shared<openxmb::desktop::AsyncJob<openxmb::integrations::SessionCaptureResult>>();
                    const auto busy=games->capture_worker_busy;busy->store(true);
                    try {
                        pending.job->start([target=request->target,portal=request->portal,destination,shell_handle=games->shell_handle,busy](std::stop_token cancellation) {
                            struct Completion {std::shared_ptr<std::atomic_bool> busy;~Completion(){busy->store(false);}} completion{busy};
                            if(portal)return openxmb::integrations::capture_portal_screenshot(destination,cancellation);
                            return openxmb::integrations::capture_session_window(target,destination,shell_handle,cancellation);
                        });
                        games->pending_capture=std::move(pending);return;
                    } catch(...) {busy->store(false);captured={openxmb::integrations::CaptureState::unavailable,"The screenshot worker could not start. Try again shortly."};}
                }
                }
                if(captured) {
                    const auto shot_icon=config::CONFIG.resolve_icon(config::CONFIG.asset_directory/"icons/actions/screenshot.png");
                    static_cast<void>(games->trophy_notices.push_social({{},::openxmb::localization::shell_locale::translate("Screenshot saved"),shot_icon}));
                    games->shell_is_session_xmb=false;games->launched_minimized=true;
                } else if(captured.state==openxmb::integrations::CaptureState::pending && std::chrono::steady_clock::now()<request->deadline) {
                    games->pending_capture=*request;
                    games->pending_capture->job.reset();
                    games->pending_capture->due=std::chrono::steady_clock::now()+std::chrono::milliseconds(50);
                } else {
                    spdlog::warn("Session screenshot unavailable: {}",captured.message);
                    restore_shell();games->pending_notice=captured.message;
                }
            }
        }
    }

    // Publishes the running game to Discord, like the console showing what a
    // friend is playing. Works for every runner OpenXMB launches, including
    // emulated games Discord cannot detect itself. IPC runs on the presence
    // worker; this only compares and hands over the wanted state once a second.
    void shell::tick_discord_presence() {
        const auto now=std::chrono::steady_clock::now();
        if(now<games->discord_checked_at)return;
        games->discord_checked_at=now+std::chrono::seconds(1);
        const std::string client_id=config::CONFIG.preference("social.discord.client_id",OPENXMB_DISCORD_CLIENT_ID);
        if(client_id.empty() || config::CONFIG.preference("social.discord.presence","On")=="Off") {games->discord.reset();return;}
        if(!games->discord || games->discord_client_id!=client_id) {
            games->discord.reset();
            games->discord=std::make_unique<openxmb::desktop::discord::RichPresence>(client_id);
            games->discord_client_id=client_id;
        }
        std::optional<openxmb::desktop::discord::Activity> activity;
        if(const auto active=games->sessions.active_session(); active && active->descriptor.kind==openxmb::desktop::SessionKind::game) {
            openxmb::desktop::discord::Activity a;
            a.details=active->descriptor.title;
            a.state=openxmb::desktop::discord::platform_label(active->descriptor.runner,active->descriptor.provider);
            a.start_unix_seconds=active->started_at;
            activity=std::move(a);
        }
        games->discord->publish(std::move(activity));
    }

    // Keeps the friends service pointed at the signed-in Steam account and the
    // key the user configured (read from the environment variable named in
    // social.steam.key_env, never stored in config.json).
    void shell::tick_friends() {
        const auto now=std::chrono::steady_clock::now();
        if(now<games->friends_checked_at)return;
        games->friends_checked_at=now+std::chrono::seconds(2);
        if(games->steam_user_lookup.valid()&&games->steam_user_lookup.wait_for(std::chrono::seconds{0})==std::future_status::ready) {
            try {std::tie(games->steam_user,games->friends_cache)=games->steam_user_lookup.get();} catch(...) {}
            games->steam_user_known=true;
        }
        if(now>=games->steam_user_checked_at&&!games->steam_user_lookup.valid()) {
            games->steam_user_checked_at=now+std::chrono::minutes(1);
            games->steam_user_lookup=std::async(std::launch::async,[] {
                std::pair<std::optional<std::string>,std::filesystem::path> found;
                try {found.first=openxmb::desktop::steam_signed_in_user();} catch(...) {}
                try {
                    openxmb::desktop::Library library;
                    found.second=library.root()/"cache"/"friends"/library.active_profile().id;
                } catch(...) {}
                return found;
            });
        }
        const auto variable=config::CONFIG.preference("social.steam.key_env","STEAM_WEB_API_KEY");
        std::string key;
        if(const char* value=variable.empty()?nullptr:std::getenv(variable.c_str()); value) key=value;
        // Capture harness: OPENXMB_FRIENDS_FIXTURE names a directory holding
        // friends.json (a GetPlayerSummaries response) and avatar images, so
        // screenshots can show a populated list without a Steam account.
        const char* fixture=std::getenv("OPENXMB_FRIENDS_FIXTURE");
        if(!games->friends) {
            if(fixture&&*fixture) {
                const std::filesystem::path dir(fixture);
                // friends_after.json, when present, is served from the second
                // refresh on, so captures can show a came-online notice.
                auto refreshes=std::make_shared<std::atomic<int>>(0);
                games->friends=std::make_unique<openxmb::desktop::social::FriendsService>([dir,refreshes](const openxmb::desktop::HttpRequest& request) {
                    openxmb::desktop::HttpResponse response;
                    const auto read=[](const std::filesystem::path& path) {std::ifstream in(path,std::ios::binary);return std::string((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());};
                    if(request.url.find("GetFriendList")!=std::string::npos)++*refreshes;
                    const auto file=*refreshes>1&&std::filesystem::exists(dir/"friends_after.json")?dir/"friends_after.json":dir/"friends.json";
                    const auto summaries=nlohmann::json::parse(read(file),nullptr,false);
                    response.success=true;response.status=200;
                    if(request.url.find("GetFriendList")!=std::string::npos) {
                        nlohmann::json list=nlohmann::json::array();
                        if(!summaries.is_discarded()) for(const auto& p:summaries["response"]["players"]) list.push_back({{"steamid",p["steamid"]}});
                        response.body=nlohmann::json{{"friendslist",{{"friends",list}}}}.dump();
                    } else if(request.url.find("GetPlayerSummaries")!=std::string::npos) {
                        response.body=summaries.is_discarded()?std::string{}:summaries.dump();
                    } else {
                        response.body=read(dir/std::filesystem::path(request.url).filename());
                    }
                    return response;
                },std::chrono::seconds(2));
            } else {
                games->friends=std::make_unique<openxmb::desktop::social::FriendsService>();
            }
        }
        if(!games->steam_user_known&&!(fixture&&*fixture)) {
            // Look again on the next frame rather than in two seconds.
            games->friends_checked_at=now;
            return;
        }
        openxmb::desktop::social::FriendsConfig wanted;
        wanted.api_key=fixture&&*fixture?std::string("fixture"):std::move(key);
        wanted.steam_id=fixture&&*fixture?std::string("76561190000000000"):games->steam_user.value_or(std::string{});
        wanted.cache=games->friends_cache;
        games->friends->configure(std::move(wanted));
        // Notifications: social.notifications is All, Messages Only or Off;
        // social.notifications.in_game Off holds them back while playing.
        const auto events=games->friends->take_events();
        const auto mode=config::CONFIG.preference("social.notifications","All");
        const bool playing=games->sessions.active_session().has_value();
        if(events.empty()||mode!="All"||(playing&&config::CONFIG.preference("social.notifications.in_game","On")=="Off"))return;
        const auto snapshot=games->friends->snapshot();
        const auto tr=[](std::string_view id){return ::openxmb::localization::shell_locale::translate(id);};
        for(const auto& event:events) {
            auto title=tr(event.kind==openxmb::desktop::social::EventKind::came_online?"{0} is now online.":"{0} started {1}.");
            if(const auto at=title.find("{0}");at!=std::string::npos)title.replace(at,3,event.name);
            if(const auto at=title.find("{1}");at!=std::string::npos)title.replace(at,3,event.game);
            std::filesystem::path icon;
            std::error_code icon_err;
            if(const auto found=snapshot.avatars.find(event.friend_id);
               found!=snapshot.avatars.end() && std::filesystem::is_regular_file(found->second,icon_err) && !icon_err)
                icon=found->second;
            else
                icon=config::CONFIG.resolve_icon(config::CONFIG.asset_directory/"icons/theme/icon_friend.png");
            // Single-line PS3 style notification ("Alex is now online." / "Alex started Elden Ring.")
            static_cast<void>(games->trophy_notices.push_social({{},std::move(title),std::move(icon)}));
        }
    }

    void shell::start_system_update() {
        const auto ch = openxmb::desktop::updater::parse_update_channel(
            config::CONFIG.preference("update.channel", "Default"));
        emplace_overlay<app::system_update_overlay>(ch);
    }

    void shell::request_quit() {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        SDL_PushEvent(&quit);
    }

    void shell::tick_games() {
        tick_discord_presence();
        tick_friends();
        // Silent background system update check: once after startup idle, then every 24h
        // when no game is running, respecting Settings -> System Update -> Automatic Updates.
        if(!win->config.headless && !games->sessions.active_session() &&
           config::CONFIG.preference("update.automatic", "Notify Only") != "Off") {
            const auto now_upd = std::chrono::steady_clock::now();
            if(games->system_update_next_check.time_since_epoch().count() == 0) {
                games->system_update_next_check = now_upd + std::chrono::seconds(12);
            }
            if(games->system_update_job.ready()) {
                try {
                    const auto res = games->system_update_job.get();
                    if(res.ok && res.update_available && res.release &&
                       res.release->version != games->system_update_notified_version) {
                        games->system_update_notified_version = res.release->version;
                        const auto icon = config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_update.png");
                        static_cast<void>(games->trophy_notices.push_social({
                            {},
                            ::openxmb::localization::shell_locale::translate("A new system software update is available."),
                            icon}));
                    }
                } catch(...) {}
                games->system_update_next_check = now_upd + std::chrono::hours(24);
            } else if(!games->system_update_job.running() && now_upd >= games->system_update_next_check) {
                games->system_update_next_check = now_upd + std::chrono::hours(24);
                const auto ch = openxmb::desktop::updater::parse_update_channel(
                    config::CONFIG.preference("update.channel", "Default"));
                games->system_update_job.start([ch](std::stop_token stop) {
                    using namespace openxmb::desktop;
                    updater::UpdateCheckOptions opts;
                    opts.channel = ch;
                    HttpTransport transport = [stop](const HttpRequest& req) {
                        HttpRequest r = req;
                        r.progress = [stop, prev = req.progress](std::uint64_t d, std::uint64_t t) {
                            return !stop.stop_requested() && (!prev || prev(d, t));
                        };
                        return http_get(r);
                    };
                    return updater::check_for_system_update(opts, transport);
                });
            }
        }
        // Discovery/import and full-menu texture rebuilds must not interrupt
        // an in-game frame or consume its entrance animation on the UI thread.
        if(games->sessions.active_session())return;
        if(games->artwork.ready()) {
            try {
                const auto result=games->artwork.get();
                // Space automatic requests from the end of the previous job, and
                // back off globally when SteamGridDB is limiting or unreachable so
                // the sweep neither hammers it nor burns every game's one attempt.
                const auto finished=std::chrono::steady_clock::now();
                games->artwork_sweep_at=std::max(games->artwork_sweep_at,finished+std::chrono::seconds(2));
                if(result.interrupted || result.retry_later) {
                    const auto root_bytes=result.root.u8string();
                    games->artwork_attempted.erase(std::string(root_bytes.begin(),root_bytes.end())+"\n"+result.profile+"\n"+result.game_id);
                }
                if(result.retry_later) {
                    games->artwork_backoff=std::clamp(games->artwork_backoff*2,std::chrono::seconds(60),std::chrono::seconds(15*60));
                    games->artwork_backoff_until=finished+games->artwork_backoff;
                    spdlog::info("Automatic artwork paused for {} s: SteamGridDB is rate limiting, failing or unreachable",games->artwork_backoff.count());
                } else if(!result.interrupted) games->artwork_backoff={};
                openxmb::desktop::Library current;
                if(current.root()==result.root && current.active_profile().id==result.profile) {
                    auto entries=current.games();
                    const auto found=std::ranges::find(entries,result.game_id,&openxmb::desktop::Game::id);
                    bool changed=false;
                    if(found!=entries.end()) {
                        const auto fill=[&](std::filesystem::path openxmb::desktop::Game::* field,const char* role,const auto& path) {
                            auto& value=*found;
                            if(!(value.*field).empty() || path.empty())return;
                            value.*field=path;value.automatic_artwork[role]=path;changed=true;
                        };
                        fill(&openxmb::desktop::Game::icon,"icon",result.icon);
                        fill(&openxmb::desktop::Game::cover,"cover",result.cover);
                        fill(&openxmb::desktop::Game::background,"background",result.background);
                        fill(&openxmb::desktop::Game::logo,"logo",result.logo);
                        if(changed) {current.save_game(std::move(*found));queue_menu_reload();}
                    }
                }
            } catch(const std::exception& error) {spdlog::warn("Automatic artwork could not be applied: {}",error.what());}
        }
        // Automatic SteamGridDB artwork: the highlighted game first, then an
        // idle sweep of the library. Steam titles match by app ID; others need
        // one exact normalised title. Each game is attempted once per run.
        if(!games->artwork.running() && overlays.empty() && !old_overlay && !games->sessions.active_session() &&
           config::CONFIG.enabled("artwork.steamgriddb.automatic",true)) {
            const auto now=std::chrono::steady_clock::now();
            const auto missing=[](const openxmb::desktop::Game& game) {return game.icon.empty() || game.background.empty() || game.logo.empty();};
            const auto variable=config::CONFIG.preference("artwork.steamgriddb.key_env","STEAMGRIDDB_API_KEY");
            const auto resolved_key=openxmb::desktop::resolve_api_key("steamgriddb", variable);
            const bool backing_off=now<games->artwork_backoff_until;
            // An already attempted highlighted game must not keep the scheduler
            // busy: that reopened the library every frame and starved the sweep.
            const bool highlighted_due=!backing_off && games->highlighted && missing(*games->highlighted) && now-games->highlighted_at>=std::chrono::milliseconds(350) &&
                (games->artwork_scope.empty() || !games->artwork_attempted.contains(games->artwork_scope+games->highlighted->id));
            const bool sweep_due=!backing_off && !highlighted_due && now>=games->artwork_sweep_at;
            if(!resolved_key.empty() && (highlighted_due || sweep_due) && games->artwork_attempted.size()<1024) {
                openxmb::desktop::Library library;
                const auto profile=library.active_profile().id;
                const auto root_bytes=library.root().u8string();
                games->artwork_scope=std::string(root_bytes.begin(),root_bytes.end())+"\n"+profile+"\n";
                const auto attempt_key=[&](const openxmb::desktop::Game& game) {return games->artwork_scope+game.id;};
                std::optional<openxmb::desktop::Game> chosen;
                if(highlighted_due && !games->artwork_attempted.contains(attempt_key(*games->highlighted)))chosen=*games->highlighted;
                else if(sweep_due) {
                    games->artwork_sweep_at=now+std::chrono::seconds(2);
                    for(const auto& game:library.games())
                        if(missing(game) && !games->artwork_attempted.contains(attempt_key(game))) {chosen=game;break;}
                    // Nothing left: look for newly imported games occasionally
                    // instead of re-reading the library every two seconds.
                    if(!chosen)games->artwork_sweep_at=now+std::chrono::seconds(30);
                }
                if(chosen) {
                    games->artwork_attempted.insert(attempt_key(*chosen));
                    const auto game=std::move(*chosen);const auto root=library.root();const std::string secret=resolved_key;
                    std::uint32_t steam_id{};
                    if(game.runner=="steam") {
                        const auto text=game.content.generic_string();
                        const auto parsed=std::from_chars(text.data(),text.data()+text.size(),steam_id);
                        if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size())steam_id=0;
                    }
                    games->artwork.start([game,root,profile,secret,steam_id](std::stop_token stop) {
                        using namespace openxmb::desktop;
                        game_state::ArtworkResult output;output.root=root;output.profile=profile;output.game_id=game.id;
                        HttpTransport transport=[stop](HttpRequest request) {request.progress=[stop](std::uint64_t,std::uint64_t) {return !stop.stop_requested();};return http_get(request);};
                        SteamGridDB provider(root/"cache/artwork"/profile,transport);
                        auto matched=provider.match({game.title,steam_id},secret);
                        // A Steam ID unknown to SteamGridDB may still have one exact title.
                        if(!matched && steam_id && !matched.retry_later && !stop.stop_requested())matched=provider.match({game.title,0},secret);
                        if(!matched || stop.stop_requested()) {
                            output.retry_later=matched.retry_later;output.interrupted=stop.stop_requested();
                            spdlog::debug("Automatic artwork for '{}': {}",game.title,matched.message);return output;
                        }
                        const auto id=matched.game.id;
                        const auto download=[&](SteamGridDBRole role) {
                            if(stop.stop_requested())return std::filesystem::path{};
                            const auto assets=provider.assets(id,role,secret);
                            if(assets.retry_later)output.retry_later=true;
                            if(!assets || assets.assets.empty() || stop.stop_requested())return std::filesystem::path{};
                            // Official results are score-ordered; the first static,
                            // role-valid asset is the community's preferred choice.
                            const auto selected=provider.select(id,assets.assets.front().id,role,{},SteamGridDBOverride::preserve_native,secret);
                            if(selected.retry_later)output.retry_later=true;
                            return selected?selected.path:std::filesystem::path{};
                        };
                        if(game.icon.empty() || game.cover.empty()) {
                            output.cover=download(SteamGridDBRole::horizontal_grid);
                            if(game.icon.empty())output.icon=output.cover;
                            if(game.icon.empty() && output.icon.empty())output.icon=download(SteamGridDBRole::icon);
                        }
                        if(game.background.empty())output.background=download(SteamGridDBRole::hero);
                        if(game.logo.empty())output.logo=download(SteamGridDBRole::logo);
                        if(stop.stop_requested()) {output.icon.clear();output.cover.clear();output.background.clear();output.logo.clear();output.interrupted=true;}
                        return output;
                    });
                }
            }
        }
        if(games->presentation) {
            // The return from a game keeps the selected game's art loaded so
            // it can fade back in behind the crossbar.
            const bool only_returning=std::all_of(overlays.begin(),overlays.end(),[](const auto& overlay){return dynamic_cast<const app::session_return_overlay*>(overlay.get())!=nullptr;});
            games->presentation->choose(only_returning && !old_overlay && !ingame_mode && !games->sessions.active_session() ? games->highlighted : nullptr);
            games->presentation->tick(win);
        }
        if(!fixed_components_loaded || setup_requested || config::CONFIG.initialSetupRequired) return;
        if(!win->config.headless) {
            if(games->disc_scan.valid() && games->disc_scan.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                try {
                    auto found=games->disc_scan.get();
                    const auto same=found.size()==games->discs.size() && std::equal(found.begin(),found.end(),games->discs.begin(),[](const auto& a,const auto& b) {
                        return a.game.id==b.game.id && a.game.content==b.game.content && a.volume.root==b.volume.root;
                    });
                    if(!same) {games->discs=std::move(found);queue_menu_reload();}
                } catch(const std::exception& error) { spdlog::warn("Optical drive scan: {}",error.what()); }
            }
            if(!games->disc_scan.valid() && std::chrono::steady_clock::now()-games->disc_scan_at>=std::chrono::seconds(3)) {
                games->disc_scan_at=std::chrono::steady_clock::now();
                games->disc_scan=std::async(std::launch::async,[] {return openxmb::desktop::discover_inserted_game_discs();});
            }
            if(games->media_scan.valid() && games->media_scan.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                try {
                    auto found=games->media_scan.get();
                    const auto same=found.size()==games->media_discs.size() && std::equal(found.begin(),found.end(),games->media_discs.begin(),[](const auto& a,const auto& b) {
                        return a.kind==b.kind && a.title==b.title && a.volume.root==b.volume.root && a.volume.device==b.volume.device && a.tracks.size()==b.tracks.size();
                    });
                    if(!same) {games->media_discs=std::move(found);queue_menu_reload();}
                } catch(const std::exception& error) { spdlog::warn("Optical media scan: {}",error.what()); }
            }
            if(!games->media_scan.valid() && std::chrono::steady_clock::now()-games->media_scan_at>=std::chrono::seconds(3)) {
                games->media_scan_at=std::chrono::steady_clock::now();
                games->media_scan=std::async(std::launch::async,[] {return openxmb::desktop::discover_media_discs();});
            }
        }
        const std::string configured_runner=config::CONFIG.preference("runner.rpcs3.path")
            + "\n" + config::CONFIG.preference("runner.pcsx2.path")
            + "\n" + config::CONFIG.preference("runner.duckstation.path");
        if(!games->discovery.valid() && configured_runner!=games->discovery_runner_path)games->discovery_started=false;
        if(games->discovery.valid() && games->discovery.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto found=games->discovery.get();
                openxmb::desktop::Library current;
                if(current.root()==games->discovery_root && current.active_profile().id==games->discovery_profile &&
                   configured_runner==games->discovery_runner_path) {
                    // Rebuild the menu only when the scan changed the library:
                    // a rebuild reloads every column, and most scans find the
                    // games already listed.
                    if(!found.empty()) {
                        const auto before=current.games();
                        static_cast<void>(current.import_games(found));
                        if(current.games()!=before)queue_menu_reload();
                    }
                } else games->discovery_started=false;
            } catch(const std::exception& error) { spdlog::warn("Automatic game discovery: {}",error.what()); }
        }
        if(!games->discovery_started && !win->config.headless &&
           config::CONFIG.preference("games.discovery.automatic","On")!="Off") {
            try {
                openxmb::desktop::Library current;
                games->discovery_root=current.root(); games->discovery_profile=current.active_profile().id;
                const auto roots=current.game_roots();
                openxmb::desktop::GameDiscoveryOptions options;
                options.rpcs3_executable=std::filesystem::u8path(config::CONFIG.preference("runner.rpcs3.path"));
                options.pcsx2_executable=std::filesystem::u8path(config::CONFIG.preference("runner.pcsx2.path"));
                options.duckstation_executable=std::filesystem::u8path(config::CONFIG.preference("runner.duckstation.path"));
                games->discovery_runner_path=configured_runner;
                games->discovery=std::async(std::launch::async,[roots,options] {return openxmb::desktop::discover_games(roots,options);});
                games->discovery_started=true;
            } catch(const std::exception& error) { spdlog::warn("Cannot start game discovery: {}",error.what()); }
        }
    }

    void shell::reload_theme_sounds() {
        // A sound missing from the new theme keeps the current one.
        const auto theme=[](const char* name){return config::CONFIG.resolve_sound(config::CONFIG.asset_directory/"sounds"/name);};
        load_ui_sound(ui_cue::ok,{theme("ok.wav")},true);
        load_ui_sound(ui_cue::confirm,{theme("NSE.ui.Confirm.wav"),theme("NSE.ui.Confirm.ogg"),theme("confirm.wav")},true);
        load_ui_sound(ui_cue::cancel,{theme("NSE.ui.Cancel.wav"),theme("NSE.ui.Cancel.ogg"),theme("cancel.wav")},true);
        load_ui_sound(ui_cue::back,{theme("NSE.clicker.Cancel.wav"),theme("NSE.clicker.Cancel.ogg"),theme("back.wav")},true);
        load_ui_sound(ui_cue::question,{theme("NSE.questionMark.wav"),theme("NSE.questionMark.ogg")},true);
        const auto error_file=config::CONFIG.soundscape_sound("error");
        load_ui_sound(ui_cue::error,{error_file.value_or(std::filesystem::path{})},false);
        const auto options_file=config::CONFIG.soundscape_sound("options");
        load_ui_sound(ui_cue::options,{options_file.value_or(std::filesystem::path{})},false);
    }
    void shell::reload_trophy_sound() {
        const auto result=games->trophy_sound.configure({config::CONFIG.preference("audio.trophy.mode","Off")=="User-supplied",
            config::CONFIG.preference("audio.trophy.file"),game_state::audio_percent("audio.master"),game_state::audio_percent("audio.effects")});
        if(result.status!=openxmb::desktop::TrophySound::CueStatus::off&&!result.ok())
            spdlog::warn("Trophy sound unavailable: {}",openxmb::desktop::TrophySound::describe(result.status));
    }
    namespace {
        // Sound Settings > Audio Output Channels. Automatic mixes for the
        // speakers the output reports (as Windows' speaker setup says).
        int wanted_audio_channels(const std::string& device) {
            const auto mode=config::CONFIG.preference("audio.channels","Automatic");
            if(mode=="Mono")return 1;
            if(mode=="Stereo")return 2;
            if(mode=="5.1 Surround")return 6;
            if(mode=="7.1 Surround")return 8;
            return openxmb::music::output_channels(device);
        }
    }
    bool shell::set_audio_device(const std::string& name) {
        // Settings is reached after closing foreground playback; retire the
        // background decoder before resetting the shared SDL mixer device.
        win->waitIdle();
        #if OPENXMB_ENABLE_VIDEO_PLAYER
        video_background_render.reset();
        #endif
        games->trophy_sound.device_will_close();
        const int channels=wanted_audio_channels(name);
        const bool changed=openxmb::music::service().set_output_device(name,channels);
        static_cast<void>(games->trophy_sound.prepare());
        if(changed) {active_audio_device=name;active_audio_channels=channels;}
        // Loaded sounds were converted to the old output's layout.
        if(fixed_components_loaded)reload_theme_sounds();
        #if OPENXMB_ENABLE_VIDEO_PLAYER
        video_background_render=std::make_unique<render::video_background>(win->rhi(),win);
        video_background_render->preload(rhi_background_passes());
        video_background_render->prepare(win->swapchainImageCount);
        #endif
        reload_background();return changed;
    }
    void shell::open_panel(const std::string& name) {
        if(name.starts_with("bind.")) {
            emplace_overlay<app::binding_capture>(name.substr(5));
        } else if(name == "licenses") {
            emplace_overlay<programs::licenses_screen>(*loader);
        } else if(name == "about") {
            emplace_overlay<programs::about_screen>(*loader);
        } else if(name == "themes") {
            emplace_overlay<programs::theme_manager>(*loader, theme_library(),
                [this](const openxmb::themes::AppliedTheme& value) { apply_theme(value); },
                [] { return nlohmann::json::parse(config::CONFIG.shell_snapshot()); });
        } else if(name == "settings") {
            menu.show_settings();
        } else if(name == "trophies") {
            emplace_overlay<app::trophy_collection>(*loader);
        } else if(name == "youtube") {
            open_youtube();
        } else if(name == "remoteplay") {
            open_remote_play();
        } else if(name == "browser") {
            open_browser_url({});
        } else {
            // Every other tool is a nested XMB list in its category.
            const auto tool = name == "runners" ? std::string("games") : name == "libretro" ? std::string("emulation") :
                name == "disc" ? std::string("discs") : name;
            if(!menu.open_tool(tool)) spdlog::warn("No XMB list for panel {}", name);
        }
    }
    void shell::open_browser_url(const std::string& url) {
        const auto open=[this,url] {
            if(url.empty())emplace_overlay<programs::integration_center>("browser", *loader);
            else emplace_overlay<programs::integration_center>("browser", *loader, url);
        };
        // Internet Browser Start Control (PS3 Security Settings).
        if(config::CONFIG.preference("security.browser.lock","Off")=="On")
            app::require_passcode(this,"Enter the passcode to start the Internet Browser.",open);
        else open();
    }

    void shell::open_remote_play() {
        emplace_overlay<app::remote_play_overlay>(*loader);
    }

    void shell::leave_submenu() { menu.leave_submenu(); }

    void shell::open_media(const std::filesystem::path& path) {
        const auto programs = programs::get_open_infos(path, programs::file_info(path));
        if(programs.empty()) {
            emplace_overlay<app::message_overlay>("Cannot open file", "No viewer is available for " + path.extension().string(), std::vector<std::string>{"OK"});
            return;
        }
        spdlog::info("Opening media: {} ({})", path.string(), programs.front().name);
        push_overlay(programs.front().create(path, *loader));
    }

    void shell::refresh_desktop_preferences() {
        reload_trophy_sound();
        desktop_preferences_applied=false;
        // Profile and reset callbacks run in input handling, before the engine
        // acquires a swapchain image. Rebuild here, never inside render/tick.
            if(const auto restored=auroreengine::rhi::sample_count_from_int(config::CONFIG.sampleCount);win->config.sampleCount!=restored) {
                if(win->supports_sample_count(restored)) request_swapchain_rebuild(restored);
                else {spdlog::warn("Restored MSAA level is unsupported; retaining active level");config::CONFIG.sampleCount=static_cast<int>(win->config.sampleCount);}
            }
    }

    void shell::reset_settings() {
        games->trophy_sound.stop();
        win->waitIdle();
        static_cast<void>(theme_library()->revert());
        theme->active.reset();theme->frame={};theme->textures.clear();theme->library.reset();
        config::CONFIG.reset_to_defaults();
        refresh_desktop_preferences();reload_background();reload_fonts();reload_menu();reload_button_icons();reload_theme_sounds();
        setup_requested = true;
    }

    void shell::set_globe_focus(std::optional<openxmb::xmb::GeoPoint> place) {
        globe.target=place;
    }

    void shell::open_power_overlay() {
        if(!overlays.empty() && dynamic_cast<app::power_overlay*>(overlays.back().get()) != nullptr) return;
        int port = guide_pill_port_;
        int bars = guide_pill_bars_;
        bool charging = guide_pill_charging_;
        if(win && !win->controllers.empty()) {
            auto* ctrl = win->controllers.begin()->second.get();
            if(ctrl) {
                const int idx = SDL_GameControllerGetPlayerIndex(ctrl);
                if(idx >= 0 && idx < 4) port = idx + 1;
                if(auto* joy = SDL_GameControllerGetJoystick(ctrl)) {
                    switch(SDL_JoystickCurrentPowerLevel(joy)) {
                        case SDL_JOYSTICK_POWER_FULL: bars = 3; charging = false; break;
                        case SDL_JOYSTICK_POWER_MEDIUM: bars = 2; charging = false; break;
                        case SDL_JOYSTICK_POWER_LOW: bars = 1; charging = false; break;
                        case SDL_JOYSTICK_POWER_EMPTY: bars = 0; charging = false; break;
                        case SDL_JOYSTICK_POWER_WIRED: bars = -1; charging = true; break;
                        default: bars = -1; charging = false; break;
                    }
                }
            }
        }
        emplace_overlay<app::power_overlay>(has_running_session(), port, bars, charging);
    }

    bool shell::render_status_clock(gui_renderer& renderer) {
        const auto local=shell_civil_time();
        if(!local)return false;
        openxmb::xmb::StatusBarCompanion companion{};
        const auto now = std::chrono::steady_clock::now();
        if(!win->config.headless) {
            if(power_polled_at_.time_since_epoch().count() == 0 ||
               now - power_polled_at_ > std::chrono::seconds(5)) {
                power_polled_at_ = now;
                const auto p = openxmb::integrations::query_system_power();
                cached_has_battery_ = p.has_battery && p.percent >= 0;
                cached_battery_percent_ = p.percent;
                cached_battery_charging_ = p.charging;
            }
        }
        if(cached_has_battery_) {
            companion.show_battery = true;
            companion.battery_percent = cached_battery_percent_;
            companion.battery_charging = cached_battery_charging_;
        }
        if(guide_pill_until_ > now) {
            const float remaining = std::chrono::duration<float>(guide_pill_until_ - now).count();
            companion.show_controller = true;
            companion.controller_opacity = std::clamp(remaining / 0.4F, 0.0F, 1.0F);
            companion.controller_port = guide_pill_port_;
            companion.controller_bars = guide_pill_bars_;
            companion.controller_charging = guide_pill_charging_;
        }
        status_bar_render.render(renderer,{local->day,local->month,local->hour,local->minute,local->second},1.0F,{},ingame_mode,companion);
        return true;
    }

    namespace {
    // The controller Initial Setup reports: the first SDL game controller,
    // else any joystick, else the keyboard.
    std::string setup_input_device() {
        const int count=SDL_NumJoysticks();
        for(int i=0;i<count;++i) if(SDL_IsGameController(i)) if(const char* name=SDL_GameControllerNameForIndex(i);name&&*name) return name;
        for(int i=0;i<count;++i) if(const char* name=SDL_JoystickNameForIndex(i);name&&*name) return name;
        return "Keyboard";
    }

    void populate_setup_choices(app::shell& shell,app::initial_setup_overlay& setup) {
        using openxmb::setup::Page;using openxmb::setup::make_choice;using openxmb::setup::ChoicePage;
        auto& model=setup.model();
        auto* win=shell.get_window();
        const auto current=[&shell](const std::string& key){return app::desktop_settings::value(key,&shell);};
        {
            ChoicePage page;
            std::vector<std::string> prompts{"auto","playstation","xbox","keyboard"},labels{"Automatic","PlayStation","Xbox","Keyboard"};
            if(current("controller.type")=="steam") {prompts.push_back("steam");labels.push_back("Steam");}
            page.choices.push_back(make_choice("controller.type","Button Prompts",prompts,current("controller.type"),labels));
            if(const auto guide=openxmb::integrations::inspect_guide_takeover();guide.supported)
                page.choices.push_back(make_choice("games.guide.takeover","Use Guide / PS Button for In-Game XMB",{"Off","On"},
                    guide.needs_setup()?"Off":"On",{},
                    "Lets the Guide button open OpenXMB instead of Game Bar or the Steam overlay. A backup is kept so it can be undone."));
            model.set_choices(Page::controller,std::move(page));
        }
        {
            ChoicePage page;
            if(const int displays=SDL_GetNumVideoDisplays();displays>1) {
                std::vector<std::string> indices,names;
                for(int i=0;i<displays;++i) {
                    indices.push_back(std::to_string(i));
                    const char* name=SDL_GetDisplayName(i);
                    names.push_back(std::to_string(i+1)+": "+(name&&*name?name:"Display"));
                }
                page.choices.push_back(make_choice("display.monitor","Display",indices,current("display.monitor"),names));
            }
            page.choices.push_back(make_choice("display.mode","Window Mode",{"Borderless","Fullscreen","Windowed"},current("display.mode")));
            page.choices.push_back(make_choice("vsync","VSync",{"On","Off"},current("vsync")));
            std::vector<std::string> samples{"1"},sample_labels{"Off"};
            if(!win->config.headless) {
                const auto supported=win->graphics_device().sample_counts;
                for(const int count:{2,4,8})
                    if(std::ranges::contains(supported,count)) {samples.push_back(std::to_string(count));sample_labels.push_back(std::to_string(count)+"x");}
            }
            page.choices.push_back(make_choice("samples","Anti-aliasing",samples,current("samples"),sample_labels));
            std::vector<std::string> devices{"System Default"};
            for(int i=0;i<SDL_GetNumAudioDevices(0);++i) if(const char* name=SDL_GetAudioDeviceName(i,0)) devices.emplace_back(name);
            page.choices.push_back(make_choice("audio.device","Audio Output Device",devices,current("audio.device")));
            // Interface fonts that ship with OpenXMB; a custom font stays listed.
            const auto& assets=config::CONFIG.asset_directory;
            std::vector<std::string> fonts,font_labels;
            const auto font_now=std::filesystem::u8path(current("theme.font")).lexically_normal();
            for(const auto& [file,label]:std::initializer_list<std::pair<const char*,const char*>>{
                    {"PreludeWGL-Medium.ttf","Prelude"},{"ConsoleSquare-Regular.otf","Console Square"},{"Play-Regular.ttf","Play"}}) {
                const auto path=(assets/file).lexically_normal();
                if(!std::filesystem::is_regular_file(path)) continue;
                fonts.push_back(path==font_now?current("theme.font"):path.string());font_labels.emplace_back(label);
            }
            if(!font_now.empty()&&std::ranges::find(fonts,current("theme.font"))==fonts.end()) {
                fonts.insert(fonts.begin(),current("theme.font"));font_labels.insert(font_labels.begin(),font_now.stem().string());
            }
            if(!fonts.empty()) page.choices.push_back(make_choice("theme.font","Interface Font",fonts,current("theme.font"),font_labels,
                "Initial Setup keeps Prelude. The chosen font applies when setup finishes."));
            model.set_choices(Page::display,std::move(page));
        }
        {
            ChoicePage page;
            page.choices.push_back(make_choice("games.discovery.automatic","Add Games to the Game Column",{"On","Off"},current("games.discovery.automatic"),{},
                "Games found in Steam and your emulators are added after setup. Nothing is installed or changed."));
            model.set_choices(Page::games,std::move(page));
        }
        {
            ChoicePage page;
            page.choices.push_back(make_choice("social.discord.presence","Discord Status",{"On","Off"},current("social.discord.presence"),{},
                "Shows the game you are playing on Discord. Discord Chat & Voice is ready in the Friends column."));
            page.choices.push_back(make_choice("update.channel","Update Channel",{"Default","Prerelease"},current("update.channel")));
            page.choices.push_back(make_choice("update.automatic","Automatic Updates",{"Notify Only","On","Off"},current("update.automatic")));
            model.set_choices(Page::online,std::move(page));
        }
        setup.set_input_probe(&setup_input_device);
        // What can be seen or heard changes as soon as it is chosen; the rest
        // waits for confirmation. Guide takeover and Sunshine change other
        // programs, so they are never applied early.
        setup.set_live_apply([&shell](const std::string& key,const std::string& value) {
            static constexpr std::array<std::string_view,5> live{"controller.type","display.mode","display.monitor","vsync","samples"};
            if(std::ranges::find(live,key)==live.end()) return;
            try {app::desktop_settings::apply_setting(&shell,key,value);}
            catch(const std::exception& error) {spdlog::warn("Initial Setup could not preview {}: {}",key,error.what());}
        });
        app::setup_probe::Inputs inputs;
        try {
            openxmb::desktop::Library library;
            inputs.roots=library.game_roots();
        } catch(const std::exception& error) {spdlog::warn("Initial Setup game scan: {}",error.what());}
        inputs.games.rpcs3_executable=std::filesystem::u8path(config::CONFIG.preference("runner.rpcs3.path"));
        inputs.games.pcsx2_executable=std::filesystem::u8path(config::CONFIG.preference("runner.pcsx2.path"));
        inputs.games.duckstation_executable=std::filesystem::u8path(config::CONFIG.preference("runner.duckstation.path"));
        inputs.runners=openxmb::desktop::runner_options_from_preferences(config::CONFIG.preferences);
        const auto exe=config::CONFIG.exe_directory/
#ifdef _WIN32
            "OpenXMB.exe";
#else
            "OpenXMB";
#endif
        inputs.exe=std::filesystem::exists(exe)?exe:config::CONFIG.exe_directory/"XMS.bin.exe";
        inputs.steam_key_variable=config::CONFIG.preference("social.steam.key_env","STEAM_WEB_API_KEY");
        if(inputs.steam_key_variable.empty()) inputs.steam_key_variable="STEAM_WEB_API_KEY";
        const char* key=std::getenv(inputs.steam_key_variable.c_str());
        inputs.steam_key_set=key&&*key;
        setup.start_probes(std::move(inputs));
        setup.open_requested_page();
    }

    void apply_setup_choices(app::shell& shell,const openxmb::setup::Draft& draft) {
        // Optional choices are applied only once the core settings are saved,
        // each through the same path as Settings. Unchanged values are left alone.
        for(const auto& [page,content]:draft.choices) {
            for(const auto& choice:content.choices) {
                if(choice.key=="games.guide.takeover") {
                    // Answering here means the first Steam launch need not ask.
                    config::CONFIG.preferences["guide.takeover.prompted"]=choice.value()=="On"?"enabled":"dismissed";
                    if(!choice.changed()) continue;
                    const auto result=choice.value()=="On"?openxmb::integrations::apply_guide_takeover(false)
                                                           :openxmb::integrations::restore_guide_takeover(false);
                    if(!result.success) spdlog::warn("Guide takeover: {}",result.message);
                    continue;
                }
                if(!choice.changed()) continue;
                try {
                    if(choice.key=="remoteplay.sunshine.add_app") {
                        if(choice.value()!="On") continue;
                        namespace rp=openxmb::desktop::remote_play;
                        const auto exe=config::CONFIG.exe_directory/
#ifdef _WIN32
                            "OpenXMB.exe";
#else
                            "OpenXMB";
#endif
                        const auto target=std::filesystem::exists(exe)?exe:config::CONFIG.exe_directory/"XMS.bin.exe";
                        std::string error;
                        if(const auto sunshine=rp::detect_sunshine(target);!sunshine.installed||!rp::add_openxmb_to_sunshine_apps(sunshine.apps_json,target,error))
                            spdlog::warn("Add OpenXMB to Sunshine: {}",error.empty()?"Sunshine is not installed.":error);
                        continue;
                    }
                    app::desktop_settings::apply_setting(&shell,choice.key,choice.value());
                } catch(const std::exception& error) {spdlog::warn("Initial Setup could not apply {}: {}",choice.key,error.what());}
            }
        }
        config::CONFIG.save_config();
    }
    }

    void shell::begin_initial_setup() {
        if(!initial_setup_active) {initial_setup_active=true;reload_fonts();}
        auto* setup=emplace_overlay<app::initial_setup_overlay>([this](const openxmb::setup::Draft& draft,const openxmb::setup::Zone& zone) {
            const auto previous_preferences=config::CONFIG.preferences;
            const auto previous_language=config::CONFIG.language;
            const auto previous_required=config::CONFIG.initialSetupRequired;
            auto& preferences=config::CONFIG.preferences;
            preferences["user.name"]=draft.user_name;
            preferences["system.region"]=draft.region;
            preferences["system.timezone"]=zone.id;
            preferences["system.timezone.cities"]=zone.cities;
            preferences["system.timezone.standard-minutes"]=std::to_string(zone.standard_minutes);
            preferences["system.timezone.daylight"]=draft.automatic_daylight?"On":"Off";
            preferences["system.clock.automatic"]=draft.automatic_time?"On":"Off";
            preferences["system.clock.offset-seconds"]=std::to_string(draft.clock_offset.count());
            config::CONFIG.setLanguage(draft.language);
            config::CONFIG.initialSetupRequired=false;
            if(!config::CONFIG.save_config_checked()) {
                config::CONFIG.preferences=previous_preferences;
                config::CONFIG.setLanguage(previous_language);
                config::CONFIG.initialSetupRequired=previous_required;
                throw std::runtime_error("Could not save OpenXMB settings. Check that the profile folder is writable, then try again.");
            }
            apply_setup_choices(*this,draft);
            setup_handoff_pending=true;
        });
        setup->preload(*loader,this);
        populate_setup_choices(*this,*setup);
    }

    void shell::switch_profile(const std::filesystem::path& path) {
        games->trophy_sound.stop();
        win->waitIdle();
        config::CONFIG.switch_profile(path);
        games->trophy_watch.set_session({});games->trophy_origin.reset();
        games->trophy_sound.stop();games->trophy_notices.clear();
        games->highlighted.reset();
        games->artwork.cancel();games->artwork_attempted.clear();
        if(games->presentation) games->presentation->stop();
        // Consume a pending result against its original profile before starting
        // another scan; no worker may write to the newly selected profile.
        if(!games->discovery.valid()) games->discovery_started=false;
        refresh_desktop_preferences();
        theme->library.reset(); theme->active.reset(); theme->textures.clear();
        config::CONFIG.themeIcons.clear(); config::CONFIG.themeSounds.clear();
        config::CONFIG.themeIntroText.clear(); config::CONFIG.themeIntroLogos.clear();
        if(auto saved = theme_library()->active()) apply_theme(*saved);
        else { reload_background(); reload_fonts(); reload_menu(); }
        reload_button_icons();reload_theme_sounds();
        setup_requested=config::CONFIG.initialSetupRequired;
    }

    void shell::apply_theme(const openxmb::themes::AppliedTheme& theme) {
        win->waitIdle();
        const auto previous_font = config::CONFIG.fontPath;
        auto value = theme.shell;
        const auto& source = theme.settings;
        const auto inherit = [&](const char* from, const char* to) {
            if(source.contains(from) && !source[from].is_null()) value[to] = source[from];
        };
        // Imported packs share validated style setters. Disabled components
        // retain the pre-theme baseline.
        if(theme.components.colors) {
            inherit("icon-color", "icon-color"); inherit("text-color", "text-color");
            inherit("clock-color", "clock-color"); inherit("particle-color", "particle-color");
            inherit("dotColor", "particle-color");
        }
        if(theme.components.icons) { inherit("icon-style", "icon-style"); inherit("icon-glass-refraction", "icon-glass-refraction"); }
        if(theme.components.font) inherit("font-size", "font-size");
        if(theme.components.background) {
            inherit("theme-waves-enabled", "theme-waves-enabled"); inherit("wavesEnabled", "theme-waves-enabled");
            inherit("theme-particles-enabled", "theme-particles-enabled"); inherit("dotsEnabled", "theme-particles-enabled");
        }
        std::unique_ptr<font_renderer> validated_font;
        if(value.contains("font-path")&&value["font-path"].is_string()) {
            const auto requested=value["font-path"].get<std::string>();
            const auto path=requested=="default"?config::CONFIG.fallback_font:std::filesystem::u8path(requested);
            if(path!=previous_font)try {
                if(!openxmb::localization::font_covers(path,u8""))throw std::runtime_error("Cannot load font face");
                validated_font=std::make_unique<font_renderer>(path.string(),32, win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
                configure_shell_font(*validated_font,initial_setup_active);
                validated_font->preload(loader, rhi_shell_passes(), nullptr,0x20,0x1ff).get();
            } catch(...) {
                // The library may have persisted its selection before handing
                // it to the renderer. Restore that selection on load failure.
                try {if(this->theme->active&&!this->theme->active->reverted)static_cast<void>(theme_library()->apply(this->theme->active->id,this->theme->active->components));else static_cast<void>(theme_library()->revert());}
                catch(const std::exception& error){spdlog::error("Could not restore the previous theme selection: {}",error.what());}
                throw;
            }
        }
        this->theme->active = theme;
        this->theme->frame = {};
        this->theme->started = std::chrono::steady_clock::now();
        this->theme->sampled=this->theme->started;this->theme->animation_seconds=0;
        this->theme->textures.clear();
        config::CONFIG.themeIcons = theme.icons;
        config::CONFIG.themeSounds = theme.sounds;
        config::CONFIG.themeIntroText = theme.intro_text;
        config::CONFIG.themeIntroLogos = theme.intro_logos;
        coldboot_pack_key_.clear();
        const auto text = [&](const char* key, auto&& setter) {
            if(value.contains(key) && value[key].is_string()) setter(value[key].get<std::string>());
        };
        text("background-image", [](const auto& v) { config::CONFIG.setBackgroundImage(v); });
        text("background-type", [](const auto& v) { config::CONFIG.setBackgroundType(v); });
        text("background-color", [](const auto& v) { config::CONFIG.setBackgroundColor(v); });
        text("wave-color", [](const auto& v) { config::CONFIG.setWaveColor(v); });
        text("theme-custom-colour", [](const auto& v) { config::CONFIG.setThemeCustomColour(v); });
        text("theme-colour-mode", [](const auto& v) { config::CONFIG.setThemeOriginalColour(v == "original"); });
        text("theme-day-night-mode", [](const auto& v) { config::CONFIG.setThemeDayNightMode(v); });
        text("font-path", [](const auto& v) { config::CONFIG.setFontPath(v); });
        text("icon-color", [](const auto& v) { config::CONFIG.setIconColor(v); });
        text("text-color", [](const auto& v) { config::CONFIG.setTextColor(v); });
        text("clock-color", [](const auto& v) { config::CONFIG.setClockColor(v); });
        text("particle-color", [](const auto& v) { config::CONFIG.setParticleColor(v == "auto" ? "#ffffff" : v); });
        if(value.contains("font-size") && value["font-size"].is_number()) config::CONFIG.setTextScale(value["font-size"].get<double>() / 100.0);
        if(value.contains("icon-glass-refraction") && value["icon-glass-refraction"].is_boolean()) config::CONFIG.setIconGlassRefraction(value["icon-glass-refraction"].get<bool>());
        text("icon-style", [](const auto& v) { config::CONFIG.setIconStyle(v); });
        if(value.contains("theme-waves-enabled") && value["theme-waves-enabled"].is_boolean()) config::CONFIG.setWavesEnabled(value["theme-waves-enabled"].get<bool>());
        if(value.contains("theme-particles-enabled") && value["theme-particles-enabled"].is_boolean()) config::CONFIG.setParticlesEnabled(value["theme-particles-enabled"].get<bool>());
        if(value.contains("wave-parameters") && value["wave-parameters"].is_object()) config::CONFIG.setWaveParameters(value["wave-parameters"].dump());
        else config::CONFIG.setWaveParameters("{}");
        procedural_wave_render->reset_parameters();
        for(const auto& [group, parameters] : config::CONFIG.waveParameters)
            for(const auto& [key, number] : parameters) procedural_wave_render->set_parameter(group, key, number);
        procedural_wave_render->waves_enabled = config::CONFIG.wavesEnabled;
        procedural_wave_render->particles_enabled = config::CONFIG.particlesEnabled&&!config::CONFIG.enabled("power.reduced.motion",false);
        procedural_wave_render->particle_color = config::CONFIG.particleColor;
        if(validated_font)font_render=std::move(validated_font);
        if(fixed_components_loaded) {
            const auto dir = config::CONFIG.asset_directory / "sounds";
            const auto theme = [&](const char* name) { return config::CONFIG.resolve_sound(dir/name); };
            load_ui_sound(ui_cue::ok, {theme("ok.wav")}, false);
            load_ui_sound(ui_cue::confirm, {theme("NSE.ui.Confirm.wav")}, false);
            load_ui_sound(ui_cue::back, {theme("NSE.clicker.Cancel.wav")}, false);
            load_ui_sound(ui_cue::cancel, {theme("NSE.ui.Cancel.wav")}, false);
            load_ui_sound(ui_cue::question, {theme("NSE.questionMark.wav")}, false);
            const auto error_file=config::CONFIG.soundscape_sound("error");
            load_ui_sound(ui_cue::error, {error_file.value_or(std::filesystem::path{})}, false);
            const auto options_file=config::CONFIG.soundscape_sound("options");
            load_ui_sound(ui_cue::options, {options_file.value_or(std::filesystem::path{})}, false);
            reload_menu();
        }
        config::CONFIG.save_config();
    }

    void shell::set_font_file(const std::string& value) {
        const auto path=value=="default"?config::CONFIG.fallback_font:std::filesystem::u8path(value);
        win->waitIdle();
        if(!openxmb::localization::font_covers(path,u8""))throw std::runtime_error("Cannot load font face");
        auto replacement=std::make_unique<font_renderer>(path.string(),32, win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
        configure_shell_font(*replacement,initial_setup_active);
        replacement->preload(loader, rhi_shell_passes(), nullptr,0x20,0x1ff).get();
        config::CONFIG.setFontPath(path.string());font_render=std::move(replacement);
    }
    void shell::reload_fonts() {
        win->waitIdle();
        auto replacement = std::make_unique<font_renderer>(config::CONFIG.fontPath.string(), 32, win->rhi(), auroreengine::rhi::Extent2D{win->swapchainExtent.width, win->swapchainExtent.height});
        configure_shell_font(*replacement,initial_setup_active);
        replacement->preload(loader, rhi_shell_passes(), nullptr, 0x20, 0x1ff).get();
        font_render = std::move(replacement);
    }

    void shell::reload_background() {
#if OPENXMB_ENABLE_VIDEO_PLAYER
        if(config::CONFIG.backgroundType == config::config::background_type::video) {
            background_video_path=config::CONFIG.backgroundImage;
            video_background_render->set_path(background_video_path);
            video_background_render->set_active(true);
        }
#endif
        if(config::CONFIG.backgroundType == config::config::background_type::image) {
            backgroundTexture = std::make_unique<texture>(loader->make_texture());
            loader->loadTexture(backgroundTexture.get(), config::CONFIG.backgroundImage);
        }
    }
    void shell::render_keycap_fallback(gui_renderer& renderer,float left,float centre,float width,float height,std::string_view label,float font,float alpha) {
        const float fw=static_cast<float>(renderer.frame_size.width),fh=static_cast<float>(renderer.frame_size.height);
        const float scale=std::min(fw/1920.0F,fh/1080.0F);
        auroreengine::simple_params shape{};shape.radius_px=3*scale;shape.edge_falloff_px=0.8F*scale;
        shape.edge_fill=0;shape.size_px={width,height};
        renderer.draw_rect({left/fw,(centre-height*0.5F)/fh},{width/fw,height/fh},{1,1,1,0.85F*alpha},shape);
        const auto metrics=renderer.text_line_metrics_pixels(font);
        renderer.draw_text_pixels(label,left+width*0.5F,centre+(metrics.x-metrics.y)*0.5F,font,{1,1,1,alpha},0.7F,0,true);
    }

    void shell::render_inline_button(gui_renderer& renderer, prompt_button btn,
                                     float left_logical, float baseline_logical,
                                     float size_logical, float alpha) {
        if(get_controller_type() == "none" || alpha <= 0.001F) return;
        const float fw = static_cast<float>(renderer.frame_size.width);
        const float fh = static_cast<float>(renderer.frame_size.height);
        const float scale = std::min(fw / 1920.0F, fh / 1080.0F);
        const float ox = (fw - 1920.0F * scale) * 0.5F;
        const float oy = (fh - 1080.0F * scale) * 0.5F;
        const float font = size_logical * scale * static_cast<float>(config::CONFIG.textScale);
        const float glyph = font * 0.96F;
        const float key_font = font * 0.66F;
        const auto metrics = renderer.text_line_metrics_pixels(font);
        const float left = ox + left_logical * scale;
        const float centre = oy + baseline_logical * scale - (metrics.x - metrics.y) * 0.5F;

        const texture* tex = nullptr;
        std::string_view label{};
        switch(btn) {
            case prompt_button::ok:
                tex = buttonTextures[std::to_underlying(action::ok)].get();
                label = button_labels[std::to_underlying(action::ok)];
                break;
            case prompt_button::cancel:
                tex = buttonTextures[std::to_underlying(action::cancel)].get();
                label = button_labels[std::to_underlying(action::cancel)];
                break;
            case prompt_button::extra:
                tex = buttonTextures[std::to_underlying(action::extra)].get();
                label = button_labels[std::to_underlying(action::extra)];
                break;
            case prompt_button::options:
                tex = buttonTextures[std::to_underlying(action::options)].get();
                label = button_labels[std::to_underlying(action::options)];
                break;
            case prompt_button::l1:
                tex = extraButtonTextures[0].get(); label = extra_button_labels[0]; break;
            case prompt_button::r1:
                tex = extraButtonTextures[1].get(); label = extra_button_labels[1]; break;
            case prompt_button::start:
                tex = extraButtonTextures[2].get(); label = extra_button_labels[2]; break;
            case prompt_button::select:
                tex = extraButtonTextures[3].get(); label = extra_button_labels[3]; break;
        }
        if(!label.empty()) {
            const float w = std::max(glyph, renderer.text_width_pixels(label, key_font) + 10.0F * scale);
            render_keycap_fallback(renderer, left, centre, w, glyph, label, key_font, alpha);
        } else if(tex && tex->loaded.load(std::memory_order_acquire) && tex->height > 0) {
            const float aspect = static_cast<float>(tex->width) / static_cast<float>(tex->height);
            const float w = glyph * aspect;
            renderer.draw_image(*tex, left / fw, (centre - glyph * 0.5F) / fh, w / fh, glyph / fh, {1, 1, 1, alpha});
        }
    }

    void shell::render_input_instruction(gui_renderer& renderer,std::string_view pattern,float x,float baseline,float size,float alpha) {
        if(get_controller_type()=="none")return;
        const auto translated=openxmb::localization::shell_locale::translate(pattern);
        const float fw=static_cast<float>(renderer.frame_size.width),fh=static_cast<float>(renderer.frame_size.height);
        const float scale=std::min(fw/1920.0F,fh/1080.0F),ox=(fw-1920*scale)*0.5F,oy=(fh-1080*scale)*0.5F;
        const float font=size*scale*static_cast<float>(config::CONFIG.textScale),glyph=font,key_font=font*0.68F;
        const auto metrics=renderer.text_line_metrics_pixels(font);
        const auto control_action=[](openxmb::input::PromptControl control) {
            using enum openxmb::input::PromptControl;
            switch(control){case up:return action::up;case down:return action::down;case left:return action::left;
                case right:return action::right;case ok:return action::ok;case cancel:return action::cancel;
                case extra:return action::extra;case options:return action::options;}
            return action::none;
        };
        struct Run {std::string_view text;action control;float width;};
        std::vector<std::vector<Run>> lines(1);std::vector<float> widths(1);
        const auto append=[&](Run run) {
            if(widths.back()+run.width>1760*scale&&!lines.back().empty()){lines.emplace_back();widths.push_back(0);}
            if(run.control==action::none&&run.text.find_first_not_of(' ')==run.text.npos&&lines.back().empty())return;
            widths.back()+=run.width;lines.back().push_back(run);
        };
        for(const auto& part:openxmb::input::prompt_parts(translated)) {
            if(part.control) {
                const auto control=control_action(*part.control);const auto& label=button_labels[std::to_underlying(control)];
                append({{},control,label.empty()?glyph*get_button_aspect(control):std::max(glyph,renderer.text_width_pixels(label,key_font)+10*scale)});
            } else {
                for(std::size_t start=0;start<part.text.size();) {
                    auto end=part.text.find(' ',start);if(end==part.text.npos)end=part.text.size();else ++end;
                    const auto word=part.text.substr(start,end-start);
                    append({word,action::none,renderer.text_width_pixels(word,font)});start=end;
                }
            }
        }
        for(std::size_t line=0;line<lines.size();++line) {
            float current=ox+x*scale-widths[line]*0.5F;
            const float y=oy+baseline*scale-static_cast<float>(lines.size()-line-1)*font*1.3F;
            for(const auto& run:lines[line]) {
                if(run.control==action::none)renderer.draw_text_pixels(run.text,current,y,font,{1,1,1,alpha},0.7F);
                else {
                    const auto index=std::to_underlying(run.control);const float centre=y-(metrics.x-metrics.y)*0.5F;
                    if(!button_labels[index].empty()) {
                        render_keycap_fallback(renderer,current,centre,run.width,glyph,button_labels[index],key_font,alpha);
                    } else if(const auto* icon=buttonTextures[index].get())
                        renderer.draw_image(*icon,current/fw,(centre-glyph*0.5F)/fh,run.width/fh,glyph/fh,{1,1,1,alpha});
                }
                current+=run.width;
            }
        }
    }

    void shell::reload_button_icons() {
        if(std::ranges::any_of(buttonTextures,[](const auto& icon){return bool(icon);}))win->waitIdle();
        const auto family=get_controller_type();
        for(std::size_t i=1;i<std::to_underlying(action::_length);++i) {
            button_labels[i].clear();buttonTextures[i].reset();if(family=="none")continue;
            const bool keyboard=family=="keyboard";const auto index=input_bindings::glyph_index(config::CONFIG.preferences,!keyboard,i-1);
            const auto code=input_bindings::read(config::CONFIG.preferences,!keyboard,i-1);
            if(keyboard) {
#ifdef __APPLE__
                constexpr bool mac=true;
#else
                constexpr bool mac=false;
#endif
                const auto stem=keyboard_glyphs::stem(code,mac);
                const auto asset=config::CONFIG.asset_directory/"icons/keyboard"/("icon-"+std::string(stem)+".svg");
                if(!stem.empty()&&std::filesystem::is_regular_file(asset)) {
                    buttonTextures[i]=std::make_unique<texture>(loader->make_texture());loader->loadTexture(buttonTextures[i].get(),asset);continue;
                }
            }
            if(family=="xbox") {
                const auto artwork=input_bindings::xbox_artwork(code);
                if(!artwork.empty()) {buttonTextures[i]=std::make_unique<texture>(loader->make_texture());loader->loadTexture(buttonTextures[i].get(),config::CONFIG.asset_directory/"icons/controller"/(std::string(artwork)+".png"));continue;}
            }
            if(index<0||family=="default"||keyboard) {
                if(keyboard)button_labels[i]=SDL_GetScancodeName(static_cast<SDL_Scancode>(code));
                else {switch(code){case 0:button_labels[i]="South";break;case 1:button_labels[i]="East";break;case 2:button_labels[i]="West";break;case 3:button_labels[i]="North";break;case 4:button_labels[i]=family=="playstation"?"Select":"View";break;case 6:button_labels[i]=family=="playstation"?"Start":"Menu";break;case 9:button_labels[i]=family=="playstation"?"L1":"LB";break;case 10:button_labels[i]=family=="playstation"?"R1":"RB";break;case 21:button_labels[i]=family=="playstation"?"L2":"LT";break;case 22:button_labels[i]=family=="playstation"?"R2":"RT";break;default:button_labels[i]="Button "+std::to_string(code);}}
                if(button_labels[i].empty())button_labels[i]="Key "+std::to_string(code);continue;
            }
            const auto name=input_bindings::actions[static_cast<std::size_t>(index)];
            const auto icon=config::CONFIG.asset_directory/"icons"/std::format("icon_button_{}_{}.png",family,name);
            buttonTextures[i]=std::make_unique<texture>(loader->make_texture());
            loader->loadTexture(buttonTextures[i].get(),icon);
        }
        // Populate auxiliary inline shortcut glyphs (L1/R1/START/SELECT) from
        // the active input family's real asset set (PlayStation / Xbox / Keyboard).
        for(std::size_t j=0;j<4;++j) { extraButtonTextures[j].reset(); extra_button_labels[j].clear(); }
        if(family != "none") {
            const auto try_load_extra = [&](std::size_t idx, const std::filesystem::path& path, std::string_view fallback) {
                std::error_code ec;
                if(!path.empty() && std::filesystem::is_regular_file(path, ec) && !ec) {
                    extraButtonTextures[idx] = std::make_unique<texture>(loader->make_texture());
                    loader->loadTexture(extraButtonTextures[idx].get(), path);
                } else {
                    extra_button_labels[idx] = std::string(fallback);
                }
            };
            if(family == "playstation") {
                try_load_extra(0, config::CONFIG.asset_directory/"icons/system/btn_mp_l1.png", "L1");
                try_load_extra(1, config::CONFIG.asset_directory/"icons/system/btn_mp_r1.png", "R1");
                try_load_extra(2, config::CONFIG.asset_directory/"icons/system/btn_mp_start.png", "START");
                try_load_extra(3, config::CONFIG.asset_directory/"icons/system/btn_mp_select.png", "SELECT");
            } else if(family == "xbox") {
                try_load_extra(0, config::CONFIG.asset_directory/"icons/controller/xbox_lb.png", "LB");
                try_load_extra(1, config::CONFIG.asset_directory/"icons/controller/xbox_rb.png", "RB");
                try_load_extra(2, config::CONFIG.asset_directory/"icons/controller/xbox_start.png", "Menu");
                try_load_extra(3, config::CONFIG.asset_directory/"icons/controller/xbox_back.png", "View");
            } else if(family == "keyboard") {
                try_load_extra(0, config::CONFIG.asset_directory/"icons/keyboard/icon-bracketleft.svg", "[");
                try_load_extra(1, config::CONFIG.asset_directory/"icons/keyboard/icon-bracketright.svg", "]");
                try_load_extra(2, config::CONFIG.asset_directory/"icons/keyboard/icon-l.svg", "L");
                try_load_extra(3, config::CONFIG.asset_directory/"icons/keyboard/icon-tab.svg", "Tab");
            } else {
                extra_button_labels = {"LB", "RB", "Start", "Select"};
            }
        }
    }
    std::string shell::get_controller_type() const {
        auto type = config::CONFIG.controllerType;
        if(type == "auto") {
            if(!input_prompt_family.empty())return input_prompt_family;
            if(win->controllers.empty()) {
                return "keyboard";
            }
            for(const auto& [id, controller] : win->controllers) {
                auto family=controller_prompt_family(controller.get());
                if(family!="default")return family;
            }
            return "default";
        }
        return type;
    }

    void shell::note_input_device(sdl::GameController* controller) {
        if(config::CONFIG.controllerType!="auto")return;
        auto family=controller_prompt_family(controller);
        if(family!=input_prompt_family) {input_prompt_family=std::move(family);input_prompt_refresh=true;}
    }

    void shell::tick() {
        games->close_library_pending=false;
        if(!games->pending_notice.empty() && input_focused()) {
            spdlog::debug("Session notice: {}",games->pending_notice);
            emplace_overlay<app::message_overlay>("Game Session",std::exchange(games->pending_notice,{}),std::vector<std::string>{"OK"});
        }
        tick_games();
        if(guide_hold_active_ && !guide_hold_triggered_ && !has_running_session()) {
            const auto held_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - guide_hold_started_).count();
            if(held_ms >= 750) {
                guide_hold_triggered_ = true;
                guide_pill_until_ = {};
                open_power_overlay();
            }
        }
        if(menu_reload_pending && overlays.empty() && !old_overlay && !games->sessions.active_session() &&
           !(games->overlay&&games->overlay->active())) {
            menu_reload_pending=false;
            reload_menu();
        }
        if(!desktop_preferences_applied) {
            desktop_preferences_applied=true;
            if(!win->config.headless) {
                if(!desktop_defaults_captured) {
                    desktop_defaults_captured=true;desktop_default_flags=SDL_GetWindowFlags(win->win.get())&(SDL_WINDOW_FULLSCREEN_DESKTOP|SDL_WINDOW_FULLSCREEN);
                    SDL_GetWindowPosition(win->win.get(),&desktop_default_x,&desktop_default_y);
                    SDL_GetWindowSize(win->win.get(),&desktop_default_width,&desktop_default_height);
                }
                if(const auto name=config::CONFIG.preference("system.name","OpenXMB system");!name.empty())SDL_SetWindowTitle(win->win.get(),name.c_str());
                const auto mode=config::CONFIG.forcedDisplayMode.empty()?config::CONFIG.preference("display.mode"):config::CONFIG.forcedDisplayMode;
                SDL_SetWindowFullscreen(win->win.get(),mode.empty()?desktop_default_flags:mode=="Windowed"?0:mode=="Borderless"?SDL_WINDOW_FULLSCREEN_DESKTOP:SDL_WINDOW_FULLSCREEN);
                const int forced_monitor=config::CONFIG.forcedDisplayIndex;
                if(forced_monitor<0&&config::CONFIG.preference("display.monitor").empty())SDL_SetWindowPosition(win->win.get(),desktop_default_x,desktop_default_y);
                if(config::CONFIG.preference("display.resolution").empty()){SDL_SetWindowDisplayMode(win->win.get(),nullptr);SDL_SetWindowSize(win->win.get(),desktop_default_width,desktop_default_height);}
                if(const auto monitor=config::CONFIG.preference("display.monitor");forced_monitor>=0||!monitor.empty()) {SDL_Rect bounds{};if(SDL_GetDisplayBounds(forced_monitor>=0?forced_monitor:static_cast<int>(config::CONFIG.number("display.monitor",0)),&bounds)==0)SDL_SetWindowPosition(win->win.get(),bounds.x,bounds.y);}
                if(const auto resolution=config::CONFIG.preference("display.resolution");!resolution.empty()) {const auto x=resolution.find('x');if(x!=std::string::npos)try{SDL_DisplayMode display{};display.w=std::stoi(resolution.substr(0,x));display.h=std::stoi(resolution.substr(x+1));if(display.w>0&&display.h>0){SDL_SetWindowDisplayMode(win->win.get(),&display);SDL_SetWindowSize(win->win.get(),display.w,display.h);}}catch(const std::exception&) {spdlog::warn("Ignoring invalid saved resolution");}}
                const auto requested_device=config::CONFIG.preference("audio.device");
                const auto wanted_device=requested_device=="System Default"?std::string{}:requested_device;
                if(wanted_device!=active_audio_device||wanted_audio_channels(wanted_device)!=active_audio_channels)set_audio_device(wanted_device);
            }
        }
        const bool focused=input_focused();
        if(!focused) {last_controller_axis_input={};controller_axis_position={};cursor_joystick_delta={};button_timing.clear();}
        const auto cap=config::CONFIG.maxFPS>10000?0:config::CONFIG.maxFPS;
        const bool overlay_active = games->overlay && games->overlay->active();
        if(overlay_active) {
            win->config.fpsLimit = cap > 0 ? std::min<int>(static_cast<int>(cap), 60) : 60;
        } else {
            win->config.fpsLimit = focused||!shell_obscured() ? cap : config::CONFIG.number("power.background.fps",30);
        }
        auto& player=openxmb::music::service();
        static bool focus_paused=false;
        if(!focused&&!config::CONFIG.enabled("audio.background")&&player.snapshot().status==openxmb::music::Status::playing) {player.pause();focus_paused=true;}
        if(focused&&focus_paused) {player.play();focus_paused=false;}
        const bool keep_awake=config::CONFIG.enabled("power.keep.awake")&&(player.snapshot().status==openxmb::music::Status::playing || std::any_of(overlays.begin(),overlays.end(),[](const auto& overlay){return overlay->keeps_awake();}));
        static bool awake=false;
        if(awake!=keep_awake) {awake=keep_awake;if(awake) SDL_DisableScreenSaver();else SDL_EnableScreenSaver();
#ifdef _WIN32
            SetThreadExecutionState(ES_CONTINUOUS|(awake?ES_DISPLAY_REQUIRED|ES_SYSTEM_REQUIRED:0));
#endif
        }
        player.set_output_gain(static_cast<float>(config::CONFIG.number("audio.master",100)*config::CONFIG.number("audio.music",100)/10000.0));
        player.set_background_enabled(config::CONFIG.enabled("music.background"));
        player.tick();
        if(background_only) {
            return;
        }

        if(!pending_panel.empty()) {
            const auto panel = std::exchange(pending_panel, {});
            open_panel(panel);
        }
        if(!pending_media.empty()) {
            const auto path = std::exchange(pending_media, {});
            open_media(path);
        }
        for(unsigned int i=0; i<2; i++) {
            if(last_controller_axis_input[i]) {
                auto time_since_input = std::chrono::duration<double>(std::chrono::steady_clock::now() - last_controller_axis_input_time[i]);
                if(time_since_input > std::chrono::milliseconds(static_cast<int>(config::CONFIG.number("input.repeat",180)))) {
                    auto [controller, dir] = *last_controller_axis_input[i];
                    dispatch<events::joystick_axis>(dir, i,
                        controller_axis_position[i].x,
                        controller_axis_position[i].y);
                    last_controller_axis_input_time[i] = std::chrono::steady_clock::now();
                }
            }
        }
        const double button_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if(const auto repeated=button_timing.repeat(button_seconds,config::CONFIG.number("input.repeat",180)/1000.0)) {
            for(std::size_t i=0;i<4;++i)if(static_cast<int>(*repeated)==input_bindings::read(config::CONFIG.preferences,true,i))dispatch(event{static_cast<action>(i+1),events::controller_button_down{to_logical_button(static_cast<sdl::GameControllerButton>(*repeated))}});
        }

        {
            static const auto harness_steps = harness_steps_from_environment();
            static std::size_t harness_next = 0;
            static const auto harness_started = std::chrono::steady_clock::now();
            static std::size_t harness_frame = 0;
            // Capture mode (OPENXMB_HARNESS_FRAME_SECONDS) paces the script by frame index, not wall-clock time.
            const auto harness_step_seconds = openxmb::harness::frame_seconds();
            const double harness_seconds = harness_step_seconds
                ? static_cast<double>(harness_frame++) * *harness_step_seconds
                : std::chrono::duration<double>(std::chrono::steady_clock::now() - harness_started).count();
            while(harness_next < harness_steps.size() && harness_steps[harness_next].seconds <= harness_seconds) {
                const std::string_view step = harness_steps[harness_next++].step;
                constexpr std::array<std::pair<std::string_view, action>, 8> actions{{
                    {"left", action::left}, {"right", action::right}, {"up", action::up}, {"down", action::down},
                    {"ok", action::ok}, {"cancel", action::cancel}, {"options", action::options}, {"extra", action::extra}}};
                constexpr std::array<std::pair<std::string_view, events::logical_controller_button>, 4> buttons{{
                    {"start", events::logical_controller_button::start}, {"select", events::logical_controller_button::back},
                    {"l1", events::logical_controller_button::leftshoulder}, {"r1", events::logical_controller_button::rightshoulder}}};
                if(step=="quit") {
                    SDL_Event quit{};quit.type=SDL_QUIT;SDL_PushEvent(&quit);
                } else if(step.starts_with("key-down=")||step.starts_with("key-up=")) {
                    const bool pressed=step.starts_with("key-down=");
                    const auto number=step.substr(pressed?9:7);unsigned scan{};
                    const auto parsed=std::from_chars(number.data(),number.data()+number.size(),scan);
                    if(parsed.ec==std::errc{}&&parsed.ptr==number.data()+number.size()&&scan<SDL_NUM_SCANCODES) {
                        SDL_Keysym key{};key.scancode=static_cast<SDL_Scancode>(scan);key.sym=SDL_GetKeyFromScancode(key.scancode);
                        if(pressed)key_down(key);else key_up(key);
                    }
                } else if(step.starts_with("axis=")) {
                    const auto comma=step.find(',');unsigned axis{};int value{};
                    if(comma!=std::string_view::npos) {
                        const auto a=std::from_chars(step.data()+5,step.data()+comma,axis);
                        const auto v=std::from_chars(step.data()+comma+1,step.data()+step.size(),value);
                        if(a.ec==std::errc{}&&a.ptr==step.data()+comma&&v.ec==std::errc{}&&v.ptr==step.data()+step.size()&&
                           axis<SDL_CONTROLLER_AXIS_MAX&&value>=-32768&&value<=32767)
                            axis_motion(nullptr,static_cast<sdl::GameControllerAxis>(axis),static_cast<int16_t>(value));
                    }
                } else if(step.starts_with("profile=")) {
                    switch_profile(std::filesystem::u8path(step.substr(8)));
                    break;
                } else if(step.starts_with("panel=")) {
                    queue_panel(std::string(step.substr(6)));
                } else if(step.starts_with("message=")) {
                    // Capture fixtures for the dialog chrome.
                    const auto kind=step.substr(8);
                    if(kind=="input") emplace_overlay<app::message_overlay>("Enter a name for the playlist.","")
                        ->set_text_field("Playlist Name","New Playlist",[](std::string){});
                    else if(kind=="install") {
                        auto* dlg = emplace_overlay<app::message_overlay>(
                            "YouTube",
                            "To use this feature, you must download and install YouTube.\nDo you want to download it now?",
                            std::vector<std::string>{"Yes","No"});
                        dlg->set_icon(config::CONFIG.asset_directory / "icons/services/youtube.png");
                    }
                    else if(kind=="yesno") emplace_overlay<app::message_overlay>("",
                        "Are you sure you want to delete this saved data?", std::vector<std::string>{"Yes","No"});
                    else emplace_overlay<app::message_overlay>("",
                        "The database on the system storage will be rebuilt.", std::vector<std::string>{"OK"});
                } else if(step.starts_with("progress=")) {
                    // Capture fixture for the progress chrome: a percentage or "busy".
                    struct fixed_progress final : app::progress_item {
                        double value;
                        explicit fixed_progress(double v) : value(v) {}
                        status init(std::string& message) override {message="Copying...";return status::running;}
                        status progress(double& progress, std::string& message) override {progress=value;message="Copying...";return status::running;}
                    };
                    const auto arg=step.substr(9);double percent=-100;
                    if(arg!="busy") fast_float::from_chars(arg.data(),arg.data()+arg.size(),percent);
                    emplace_overlay<app::progress_overlay>("Saved Data Utility",std::make_unique<fixed_progress>(percent/100.0));
                } else if(step=="gameboot") {
                    start_gameboot(openxmb::xmb::GamebootBrand::openxmb);
                } else if(step=="gameboot=ps3") {
                    start_gameboot(openxmb::xmb::GamebootBrand::ps3);
                } else if(step=="gameboot=psp") {
                    start_gameboot(openxmb::xmb::GamebootBrand::psp);
                } else if(step=="return") {
                    start_session_return();
                } else if(step=="in-game") {
                    set_ingame_mode(true);
                } else if(step=="power") {
                    guide_pill_port_ = 1;
                    guide_pill_bars_ = 3;
                    open_power_overlay();
                } else if(step=="guide-pill") {
                    guide_pill_port_ = 1;
                    guide_pill_bars_ = 2;
                    guide_pill_charging_ = false;
                    guide_pill_until_ = std::chrono::steady_clock::now() + std::chrono::seconds(60);
                } else if(step=="battery-pill") {
                    cached_has_battery_ = true;
                    cached_battery_percent_ = 84;
                    cached_battery_charging_ = false;
                } else if(step.starts_with("setting=")) {
                    openxmb::xmb::CatalogNode node{};
                    node.id = std::string(step.substr(8));
                    node.action_id = "desktop." + node.id;
                    node.persistence_key = node.id;
                    node.label_key = node.id;
                    app::desktop_settings::activate(this, node);
                } else if(step=="reset") {
                    reset_settings();
                } else if(step.starts_with("rs=")) {
                    const auto comma = step.find(',');
                    float x{}, y{};
                    if(comma != std::string_view::npos) {
                        fast_float::from_chars(step.data() + 3, step.data() + comma, x);
                        fast_float::from_chars(step.data() + comma + 1, step.data() + step.size(), y);
                    }
                    dispatch<events::joystick_axis>(action::none, events::logical_joystick_index::right, x, y);
                } else if(const auto it = std::ranges::find(actions, step, &std::pair<std::string_view, action>::first); it != actions.end()) {
                    dispatch<events::controller_button_down>(it->second, events::logical_controller_button::invalid);
                } else if(const auto button = std::ranges::find(buttons, step, &std::pair<std::string_view, events::logical_controller_button>::first); button != buttons.end()) {
                    dispatch<events::controller_button_down>(action::none, button->second);
                } else {
                    spdlog::warn("Ignoring unknown harness step '{}'", step);
                }
            }
        }
        for(unsigned int i=0; i<overlays.size(); i++) {
            auto res = overlays[i]->tick(this);
            if(res & result::close) {
                remove_overlay(i);
                i--;
            }
            handle(res);
        }
        if(std::exchange(setup_requested,false)) begin_initial_setup();
        if(signin_pending && startup_sample().ui_reveal > 0.0) {
            signin_pending = false;
            emplace_overlay<app::sign_in_overlay>();
        }
        if(std::exchange(setup_handoff_pending,false)) {
            initial_setup_active=false;
            reload_language();
            shader_time_zero=std::chrono::steady_clock::now();
            startup_timeline.reset();
            emplace_overlay<app::startup_overlay>();
        }
        if(!(games->overlay && games->overlay->active()))poll_mouse();
        tick_cursor();
    }

    double shell::startup_elapsed_seconds() const {
        if(win->config.headless && force_headless_startup_overlay()) {
            if(const auto fixed = fixed_boot_seconds_from_environment()) return *fixed;
        }
        const double elapsed = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - shader_time_zero).count();
        if(!config::CONFIG.enabled("startup.intro")) return elapsed+(config::CONFIG.enabled("startup.warning")?openxmb::xmb::BootMilestones::warning_in_seconds:openxmb::xmb::BootMilestones::customised_seconds);
        return elapsed + (win->config.headless && !force_headless_startup_overlay()
            ? openxmb::xmb::BootMilestones::customised_seconds : 0.0);
    }

    openxmb::xmb::BootPack shell::boot_pack(openxmb::xmb::BootPackKind kind) const {
        const bool coldboot = kind == openxmb::xmb::BootPackKind::coldboot;
        const std::string which = coldboot ? "coldboot" : "gameboot";
        auto& c = config::CONFIG;
        const char* style = std::getenv(coldboot ? "OPENXMB_COLDBOOT_STYLE" : "OPENXMB_GAMEBOOT_STYLE");
        auto pack = openxmb::xmb::resolve_boot_pack(kind,
            style && *style ? std::string(style) : c.preference("startup." + which + ".style", "Standard"),
            {c.asset_directory, openxmb::integrations::user_data_directory()});
        const auto text = c.themeIntroText.find(which);
        const auto logo = c.themeIntroLogos.find(which);
        const std::array<openxmb::xmb::BootBranding, 2> sources{{
            {c.preference("startup." + which + ".text"), std::filesystem::u8path(c.preference("startup." + which + ".logo"))},
            {text == c.themeIntroText.end() ? std::string{} : text->second,
             logo == c.themeIntroLogos.end() ? std::filesystem::path{} : logo->second},
        }};
        openxmb::xmb::apply_boot_branding(pack, kind, sources);
        return pack;
    }

    const openxmb::xmb::BootPack& shell::coldboot_pack() {
        auto& c = config::CONFIG;
        const auto theme_id = theme->active ? theme->active->id : std::string{};
        std::string key = "1";
        for(const auto& part : {c.preference("startup.coldboot.style"), c.preference("startup.coldboot.text"),
                                c.preference("startup.coldboot.logo"), theme_id}) (key += '\n') += part;
        if(key != coldboot_pack_key_) {
            coldboot_pack_ = boot_pack(openxmb::xmb::BootPackKind::coldboot);
            coldboot_pack_key_ = std::move(key);
        }
        return coldboot_pack_;
    }

    std::shared_ptr<texture> shell::load_boot_logo(const std::filesystem::path& path) {
        if(!loader) return {};
        try {
            int width{}, height{};
            std::vector<std::uint8_t> rgba;
            if(path.extension() == ".rco") {
                auto decoded = openxmb::xmb::load_ps3_gameboot_logo_from_rco_file(path);
                if(!decoded) return {};
                width = static_cast<int>(decoded->width);
                height = static_cast<int>(decoded->height);
                rgba = std::move(decoded->rgba);
            } else {
                auto decoded = openxmb::photos::load_logo(path);
                width = decoded.width;
                height = decoded.height;
                rgba = std::move(decoded.rgba);
            }
            auto pixels = std::make_shared<std::vector<std::uint8_t>>(std::move(rgba));
            auto logo = std::make_shared<texture>(loader->make_texture(width, height));
            loader->loadTexture(logo.get(), [pixels](std::uint8_t* dst, std::size_t cap) {
                std::memcpy(dst, pixels->data(), std::min(cap, pixels->size()));
            }).wait();
            return logo;
        } catch(const std::exception& error) {
            spdlog::warn("Intro logo load failed ({}): {}", path.string(), error.what());
            return {};
        }
    }

    openxmb::xmb::BootSample shell::startup_sample() {
        startup_timeline.set_prototype_090(coldboot_pack().style == openxmb::xmb::BootStyle::prototype_090);
        const auto elapsed=startup_elapsed_seconds();
        auto sample=startup_timeline.sample(elapsed);
        if(!config::CONFIG.enabled("startup.warning") && sample.warning_opacity>0) {static_cast<void>(startup_timeline.dismiss_warning(elapsed));sample=startup_timeline.sample(elapsed);}
        if(!config::CONFIG.enabled("startup.warning")) sample.warning_opacity=sample.warning_backdrop_blur_px=0.0;
        return sample;
    }

    void shell::dismiss_startup_warning(const event& input) {
        if(!startup_timeline.dismiss_warning(startup_elapsed_seconds())) return;
        if(const auto* button = input.get<events::controller_button_down>())
            startup_dismiss_button = button->button;
        if(const auto* key = input.get<events::key_down>())
            startup_dismiss_key = key->keycode;
        spdlog::debug("Startup warning dismissed");
    }

    void shell::dispatch(const event& event) {
        if(event.action!=action::none)spdlog::trace("Dispatch action={}, dialogs={}, closing={}, background={}",static_cast<unsigned>(event.action),overlays.size(),games->overlay&&games->overlay->closing(),background_only);
        if(games->overlay&&games->overlay->closing())return;
        if(event.action!=action::none||event.get<events::key_down>()||event.get<events::controller_button_down>()||event.get<events::mouse_move>()) last_activity=std::chrono::steady_clock::now();
        // A held dismissal must not auto-repeat into the revealed menu.
        if(startup_dismiss_button) {
            if(const auto* up = event.get<events::controller_button_up>();
               up && up->button == *startup_dismiss_button) {
                startup_dismiss_button.reset();
                return;
            }
            if(event.test<events::controller_button_down>([this](const auto& down) {
                return down.button == *startup_dismiss_button;
            })) return;
        }
        if(startup_dismiss_key) {
            if(const auto* up = event.get<events::key_up>();
               up && up->keycode == *startup_dismiss_key) {
                startup_dismiss_key.reset();
                return;
            }
            if(event.test<events::key_down>([this](const auto& down) {
                return down.keycode == *startup_dismiss_key;
            })) return;
        }
        if(background_only) {
            return;
        }
        // Option lists opened by Triangle close on Triangle (PS3 options menu).
        struct options_menu_marker {
            std::vector<std::unique_ptr<app::component>>& list; std::size_t first; bool active;
            ~options_menu_marker() {
                if(active) for(auto i=first;i<list.size();++i)
                    if(auto* panel=dynamic_cast<app::choice_overlay*>(list[i].get()))panel->set_close_on_options(true);
            }
        } options_marker{overlays,overlays.size(),event.action==action::options};

        for(int i=static_cast<int>(overlays.size())-1; i >= 0; i--) {
            auto& e = overlays[i];
            if(e->enable_cursor() && handle_cursor(event)) {
                return;
            }

            result res = result::unsupported;
            if(auto* recv = dynamic_cast<event_receiver*>(e.get())) {
                res = recv->on_event(event);
            } else if(auto* recv = dynamic_cast<action_receiver*>(e.get())) {
                res = recv->on_action(event.action);
            }

            if(res == result::unsupported) {
                if(auto* d = event.get<events::joystick_axis>()) {
                    if(auto* recv = dynamic_cast<joystick_receiver*>(e.get())) {
                        res = recv->on_joystick(static_cast<unsigned int>(d->index), d->x, d->y);
                    }
                } else if(auto* d = event.get<events::mouse_move>()) {
                    if(auto* recv = dynamic_cast<mouse_receiver*>(e.get())) {
                        res = recv->on_mouse_move(d->x, d->y);
                    }
                } else if(auto* d = event.get<events::mouse_scroll>()) {
                    if(auto* recv = dynamic_cast<mouse_receiver*>(e.get())) {
                        res = recv->on_mouse_scroll(d->x);
                    }
                }
            }

            if(res != result::unsupported) {
                if(res & result::close) {
                    remove_overlay(i);
                    i--;
                }
                handle(res);
                return;
            }
        }

        const auto menu_result=menu.on_action(event.action);
        if(firmware_wave_render && firmware_wave_render->ready() &&
           !(menu_result & result::unsupported)) {
            switch(event.action) {
                case action::left:  firmware_wave_render->inject_ui_wind(-1.0F,  0.0F, 1.0F); break;
                case action::right: firmware_wave_render->inject_ui_wind( 1.0F,  0.0F, 1.0F); break;
                case action::up:    firmware_wave_render->inject_ui_wind( 0.0F,  1.0F, 1.0F); break;
                case action::down:  firmware_wave_render->inject_ui_wind( 0.0F, -1.0F, 1.0F); break;
                default: break;
            }
        }
        if((menu_result & result::unsupported) && event.action==action::cancel && games->overlay && games->overlay->active()) {
            games->overlay_dismiss=true;games->overlay_return=true;return;
        }
        handle(menu_result);
    }

    void shell::poll_mouse()
    {
        int x = 0;
        int y = 0;
        std::uint32_t buttons = SDL_GetMouseState(&x, &y);
        glm::ivec2 position{x, y};

        const float width = static_cast<float>(std::max(1u, win->swapchainExtent.width));
        const float height = static_cast<float>(std::max(1u, win->swapchainExtent.height));
        const glm::vec2 normalized{
            glm::clamp(static_cast<float>(position.x) / width, 0.0f, 1.0f),
            glm::clamp(static_cast<float>(position.y) / height, 0.0f, 1.0f)
        };

        glm::ivec2 relative{0, 0};
        if(mouse_state_initialized) {
            relative = position - last_mouse_position;
        }

        if(!mouse_state_initialized || position != last_mouse_position) {
            dispatch(event{
                action::none,
                events::mouse_move{
                    normalized.x,
                    normalized.y,
                    static_cast<float>(relative.x) / width,
                    static_cast<float>(relative.y) / height
                }
            });
        }

        for(int button = SDL_BUTTON_LEFT; button <= SDL_BUTTON_X2; ++button) {
            const std::uint32_t mask = SDL_BUTTON(button);
            const bool was_down = (last_mouse_buttons & mask) != 0;
            const bool is_down = (buttons & mask) != 0;
            if(is_down && !was_down) {
                dispatch(event{
                    action::none,
                    events::mouse_button_down{to_logical_mouse_button(button)}
                });
            } else if(!is_down && was_down) {
                dispatch(event{
                    action::none,
                    events::mouse_button_up{to_logical_mouse_button(button)}
                });
            }
        }

        last_mouse_position = position;
        last_mouse_buttons = buttons;
        mouse_state_initialized = true;
    }

    void shell::tick_cursor()
    {
        const bool cursor_enabled = std::ranges::any_of(overlays, [](const auto& overlay) {
            return overlay->enable_cursor();
        });
        if(!cursor_enabled) {
            cursor_joystick_delta = glm::vec2{0.0f, 0.0f};
            return;
        }
        if(cursor_joystick_delta.x == 0.0f && cursor_joystick_delta.y == 0.0f) {
            return;
        }
        cursor_active_at=std::chrono::steady_clock::now();
        cursor_position = glm::clamp(cursor_position + cursor_joystick_delta, glm::vec2{0.0f}, glm::vec2{1.0f});
        dispatch<events::cursor_move>(action::none, cursor_position.x, cursor_position.y);
    }

    bool shell::handle_cursor(const event& event)
    {
        if(auto* d = event.get<events::mouse_move>()) {
            cursor_active_at=std::chrono::steady_clock::now();
            cursor_position = glm::vec2{d->x, d->y};
            dispatch<events::cursor_move>(action::none, cursor_position.x, cursor_position.y);
            return true;
        }
        if(auto* d = event.get<events::joystick_axis>()) {
            if(d->index == events::logical_joystick_index::right) {
                constexpr float controller_cursor_speed = 1.0f;
                cursor_joystick_delta = (glm::vec2{d->x, d->y} / 100.0f) * controller_cursor_speed;
                if(std::abs(d->x) < 0.1f) {
                    cursor_joystick_delta.x = 0.0f;
                }
                if(std::abs(d->y) < 0.1f) {
                    cursor_joystick_delta.y = 0.0f;
                }
                return true;
            }
        }
        return false;
    }

    void shell::handle(result result) {
        const auto& music=openxmb::music::service().snapshot();
        const float quiet=music.status==openxmb::music::Status::playing && config::CONFIG.enabled("audio.duck")?0.22F:1.0F;
        const int effect_volume=static_cast<int>(128*quiet*config::CONFIG.number("audio.master",100)*config::CONFIG.number("audio.effects",100)/10000.0);
        ui_sounds.set_volume(effect_volume);
        if(result & result::error_rumble) {
            if(config::CONFIG.controllerRumble) {
                for(const auto& [id, controller] : win->controllers) {
                    sdl::GameControllerRumble(controller.get(), 1000, 10000, 100);
                }
            }
        }
        if(result & result::ok_sound) {
            play_ui_sound(ui_cue::ok);
        }
        if(result & result::options_sound) {
            play_ui_sound(ui_sounds.has_cue(cue(ui_cue::options)) ? ui_cue::options : ui_cue::ok);
        }
        if(result & result::confirm_sound) play_ui_sound(ui_cue::confirm);
        if(result & result::cancel_sound) play_ui_sound(ui_cue::cancel);
        if(result & result::back_sound) play_ui_sound(ui_cue::back);
    }

    void shell::load_ui_sound(ui_cue id, std::initializer_list<std::filesystem::path> paths, bool keep_previous) {
        if(!ui_sounds.load_cue(cue(id), paths) && !keep_previous) ui_sounds.clear_cue(cue(id));
    }

    bool shell::play_ui_sound(ui_cue id) {
        const auto played = ui_sounds.play_one_shot({.cue = cue(id)});
        if(!played) {
            spdlog::debug("UI sound {} failed: {}", std::to_underlying(id), played.error().message);
            return false;
        }
        if(played->availability == aurore::audio::OneShotAvailability::unavailable && ui_sounds.has_cue(cue(id)))
            spdlog::debug("UI sound {} not played: {}", std::to_underlying(id), played->detail);
        return played->availability != aurore::audio::OneShotAvailability::unavailable;
    }

    void shell::key_up(sdl::Keysym key)
    {
        spdlog::trace("Key up: {}", key.sym);
        const auto scan=static_cast<unsigned>(std::to_underlying(key.scancode));if(scan<held_scancodes.size())held_scancodes[scan]=false;
        dispatch(event{
            action::none,
            events::key_up{static_cast<unsigned int>(std::to_underlying(key.scancode))}
        });
    }
    void shell::key_down(sdl::Keysym key) {
        note_input_device(nullptr);
        spdlog::trace("Key down: symbol={} scancode={}",key.sym,std::to_underlying(key.scancode));
        const auto scan=static_cast<unsigned>(std::to_underlying(key.scancode));
        const bool held=scan<held_scancodes.size()&&held_scancodes[scan];
        if(scan<held_scancodes.size())held_scancodes[scan]=true;
        const auto chord=config::CONFIG.preference("session.hotkey","Ctrl+Shift+F1");
        unsigned shortcut=SDL_SCANCODE_F1;
        bool chord_needs_mods = true;
        if(chord=="Ctrl+Shift+F2")shortcut=SDL_SCANCODE_F2;
        else if(chord=="Ctrl+Shift+F3")shortcut=SDL_SCANCODE_F3;
        else if(chord=="Ctrl+Shift+F4")shortcut=SDL_SCANCODE_F4;
        else if(chord=="Home") { shortcut=SDL_SCANCODE_HOME; chord_needs_mods = false; }
        const bool home_pressed = (scan == SDL_SCANCODE_HOME) && ((key.mod & (KMOD_CTRL | KMOD_ALT)) == 0);
        if(!held && has_running_session() &&
           ((scan==shortcut && (!chord_needs_mods || ((key.mod&KMOD_CTRL) && (key.mod&KMOD_SHIFT)))) || home_pressed)) {
            toggle_session_xmb();return;
        }
        for(std::size_t i=0;i<input_bindings::actions.size();++i) if(scan==static_cast<unsigned>(input_bindings::read(config::CONFIG.preferences,false,i))) {
            if(held&&i>=4)return;
            dispatch(event{static_cast<action>(i+1),events::key_down{scan}});return;
        }
        dispatch(event{action::none,events::key_down{scan}});
    }

    void shell::add_controller(sdl::GameController* controller)
    {
        if(config::CONFIG.controllerType == "auto") {
            input_prompt_family.clear();
            reload_button_icons();
        }
    }
    void shell::remove_controller(sdl::GameController* controller)
    {
        static_cast<void>(games->guide_edges.edge(GuideTiming::Source::sdl,false,static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count())));
        button_timing.clear();
        for(int code=0;code<SDL_CONTROLLER_BUTTON_MAX;++code)
            dispatch(event{action::none,events::controller_button_up{to_logical_button(static_cast<sdl::GameControllerButton>(code))}});
        for(const auto trigger:{events::logical_controller_button::lefttrigger,events::logical_controller_button::righttrigger})
            dispatch(event{action::none,events::controller_button_up{trigger}});
        if(config::CONFIG.controllerType == "auto") {
            input_prompt_family.clear();
            reload_button_icons();
        }
    }
    void shell::button_down(sdl::GameController* controller,sdl::GameControllerButton button) {
        // SDL can still deliver queued device events to an offscreen window.
        // Only explicit harness input (no device handle) belongs in captures.
        if(win->config.headless&&controller)return;
#ifdef _WIN32
        if(controller) {
            const auto idx = static_cast<std::size_t>(button);
            if(idx < games->overlay_xinput.last_sdl_button.size())
                games->overlay_xinput.last_sdl_button[idx] = std::chrono::steady_clock::now();
        }
#endif
        if(static_cast<int>(button)==SDL_CONTROLLER_BUTTON_GUIDE) {
            note_input_device(controller);
            if(has_running_session()) {
                // GameInput v0 uses ExclusiveForegroundGuideButton and does not fire while
                // another app owns focus; treat background SDL Guide events as background
                // source so DualSense/DS4/Switch/Xbox controllers still open In-Game XMB
                // even after a prior foreground GameInput Guide event.
                const auto source = input_focused() ? GuideTiming::Source::sdl : GuideTiming::Source::background;
                const bool accepted=games->guide_edges.edge(source,true,static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));
                spdlog::debug("Guide event: source=SDL({}) pressed=true accepted={}",input_focused()?"fg":"bg",accepted);
                if(accepted)toggle_session_xmb();
                return;
            }
            if(input_focused() && !guide_hold_active_) {
                guide_hold_active_ = true;
                guide_hold_triggered_ = false;
                guide_hold_started_ = std::chrono::steady_clock::now();
                if(controller) {
                    const int idx = SDL_GameControllerGetPlayerIndex(controller);
                    guide_pill_port_ = (idx >= 0 && idx < 4) ? (idx + 1) : 1;
                    if(auto* joy = SDL_GameControllerGetJoystick(controller)) {
                        switch(SDL_JoystickCurrentPowerLevel(joy)) {
                            case SDL_JOYSTICK_POWER_FULL: guide_pill_bars_ = 3; guide_pill_charging_ = false; break;
                            case SDL_JOYSTICK_POWER_MEDIUM: guide_pill_bars_ = 2; guide_pill_charging_ = false; break;
                            case SDL_JOYSTICK_POWER_LOW: guide_pill_bars_ = 1; guide_pill_charging_ = false; break;
                            case SDL_JOYSTICK_POWER_EMPTY: guide_pill_bars_ = 0; guide_pill_charging_ = false; break;
                            case SDL_JOYSTICK_POWER_WIRED: guide_pill_bars_ = -1; guide_pill_charging_ = true; break;
                            default: guide_pill_bars_ = -1; guide_pill_charging_ = false; break;
                        }
                    }
                }
            }
            return;
        }
        if(!input_focused())return;
        note_input_device(controller);
        const auto code=static_cast<unsigned>(button);
        const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        for(std::size_t i=0;i<input_bindings::actions.size();++i)if(static_cast<int>(button)==input_bindings::read(config::CONFIG.preferences,true,i)) {
            if(button_timing.press(code,i<4,seconds))dispatch(event{static_cast<action>(i+1),events::controller_button_down{to_logical_button(button)}});return;
        }
        if(button_timing.press(code,false,seconds))dispatch(event{action::none,events::controller_button_down{to_logical_button(button)}});
    }

    void shell::button_up(sdl::GameController* controller, sdl::GameControllerButton button)
    {
        if(win->config.headless&&controller)return;
#ifdef _WIN32
        if(controller) {
            const auto idx = static_cast<std::size_t>(button);
            if(idx < games->overlay_xinput.last_sdl_button.size())
                games->overlay_xinput.last_sdl_button[idx] = std::chrono::steady_clock::now();
        }
#endif
        spdlog::trace("Button up: {}", fmt::underlying(button));
        if(static_cast<int>(button)==SDL_CONTROLLER_BUTTON_GUIDE) {
            const auto ts = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            static_cast<void>(games->guide_edges.edge(GuideTiming::Source::sdl,false,ts));
            static_cast<void>(games->guide_edges.edge(GuideTiming::Source::background,false,ts));
            if(guide_hold_active_) {
                const bool was_tap = !guide_hold_triggered_ && !has_running_session();
                guide_hold_active_ = false;
                guide_hold_triggered_ = false;
                if(was_tap) {
                    // PS3 authentic behavior: tapping Guide on idle XMB briefly shows the
                    // top-right controller charge pill next to the clock bar.
                    guide_pill_until_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                }
            }
            return;
        }
        button_timing.release(static_cast<unsigned>(button));
        if(!input_focused())return;
        dispatch(event{action::none, events::controller_button_up{to_logical_button(button)}});
    }
    void shell::axis_motion(sdl::GameController* controller, sdl::GameControllerAxis axis, int16_t value)
    {
        if(win->config.headless&&controller)return;
#ifdef _WIN32
        if(controller) {
            const auto idx = static_cast<std::size_t>(axis);
            if(idx < games->overlay_xinput.last_sdl_axis.size())
                games->overlay_xinput.last_sdl_axis[idx] = std::chrono::steady_clock::now();
        }
#endif
        if(!input_focused()) {
            last_controller_axis_input={};controller_axis_position={};cursor_joystick_delta={};button_timing.clear();return;
        }
        spdlog::trace("Axis motion: {} {}", fmt::underlying(axis), value);
        if(std::abs(value)>=controller_axis_input_threshold)note_input_device(controller);

        if(axis==sdl::GameControllerAxisValues::TRIGGERLEFT||axis==sdl::GameControllerAxisValues::TRIGGERRIGHT) {
            const unsigned index=axis==sdl::GameControllerAxisValues::TRIGGERLEFT?0:1;
            if(const auto edge=button_timing.trigger(index,value)) {
                const auto button=static_cast<sdl::GameControllerButton>(21+index);
                if(*edge)button_down(controller,button);else button_up(controller,button);
            }
            return;
        }

        unsigned int stick_index = 0;
        float v = static_cast<float>(value) / std::numeric_limits<int16_t>::max();
        switch(axis) {
            case sdl::GameControllerAxisValues::LEFTX:
                stick_index = 0;
                controller_axis_position[0].x = v;
                break;
            case sdl::GameControllerAxisValues::LEFTY:
                stick_index = 0;
                controller_axis_position[0].y = v;
                break;
            case sdl::GameControllerAxisValues::RIGHTX:
                stick_index = 1;
                controller_axis_position[1].x = v;
                break;
            case sdl::GameControllerAxisValues::RIGHTY:
                stick_index = 1;
                controller_axis_position[1].y = v;
                break;
            default:
                break;
        }

        const auto default_dispatch = [&]() {
            dispatch<events::joystick_axis>(action::none, stick_index,
                controller_axis_position[stick_index].x,
                controller_axis_position[stick_index].y);
        };

        if(!config::CONFIG.controllerAnalogStick) {
            default_dispatch();
            return;
        }

        if(axis == sdl::GameControllerAxisValues::LEFTX || axis == sdl::GameControllerAxisValues::LEFTY) {
            unsigned int index = axis == sdl::GameControllerAxisValues::LEFTX ? 0 : 1;
            if(std::abs(value) < controller_axis_input_threshold) {
                last_controller_axis_input[index] = std::nullopt;
                last_controller_axis_input_time[index] = std::chrono::steady_clock::now();
                default_dispatch();
                return;
            }
            action dir = axis == sdl::GameControllerAxisValues::LEFTX  ? (value > 0 ? action::right : action::left)
                : (value > 0 ? action::down : action::up);
            if(last_controller_axis_input[index] && std::get<1>(*last_controller_axis_input[index]) == dir) {
                default_dispatch();
                return;
            }
            dispatch<events::joystick_axis>(dir, index,
                controller_axis_position[index].x,
                controller_axis_position[index].y);
            last_controller_axis_input[index] = std::make_tuple(controller, dir);
            last_controller_axis_input_time[index] = std::chrono::steady_clock::now();
        } else {
            default_dispatch();
        }
    }
}
