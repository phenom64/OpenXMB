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
#include "input_timing.hpp"
#include "../localization/shell_locale.hpp"
#include "openxmb/desktop/media_discs.hpp"
#include "openxmb/desktop/discs.hpp"
#include "openxmb/desktop/friends.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <initializer_list>
#include <utility>
#include <variant>
#include <vector>
#include <map>
namespace openxmb::themes { class ThemeLibrary; struct AppliedTheme; }
namespace openxmb::desktop { struct Game; enum class TrackingQuality; }

#include <glm/vec2.hpp>
#include "openxmb/xmb/boot_pack.hpp"
#include "openxmb/xmb/boot_timeline.hpp"
#include "openxmb/xmb/earth_geometry.hpp"
#include "openxmb/xmb/firmware_wave.hpp"
#include "openxmb/xmb/gameboot_logo.hpp"

export module openxmb.app:main;

import openxmb.render;
import openxmb.utils;
import openxmb.xmb.canyon_visualizer;
import openxmb.xmb.firmware_glass_icon_renderer;
import openxmb.xmb.firmware_dialog_blur;
import openxmb.xmb.firmware_wave_renderer;
import openxmb.xmb.gaia_visualizer;
import openxmb.xmb.monthly_background_renderer;
import openxmb.xmb.status_bar_renderer;
import auroreengine;
import glm;
import sdl2;

import :component;
import :choice_overlay;
import :main_menu;
import :message_overlay;
import :news_display;
import :progress_overlay;
import :startup_overlay;

namespace app
{
    export using clipboard = std::variant<
        std::string, std::function<std::string()>,
        std::function<bool(std::filesystem::path)>
    >;

    enum class transition_direction {
        in, out
    };

    using namespace auroreengine;
    export class shell : public phase, public input::keyboard_handler, public input::controller_handler
    {
        public:
            shell(window* window);
            ~shell();
            void preload() override;
            void prepare_frames(std::uint32_t image_count) override;
            void render_frame(auroreengine::rhi::CommandList& cmd, std::uint32_t frame) override;
            void tick();
            void after_events() override;
            openxmb::xmb::BootSample startup_sample();
            // The chosen intro pack with any text or logo from Settings or the theme.
            [[nodiscard]] openxmb::xmb::BootPack boot_pack(openxmb::xmb::BootPackKind kind) const;
            [[nodiscard]] const openxmb::xmb::BootPack& coldboot_pack();
            // Null, with a warning logged, when the file cannot be decoded.
            [[nodiscard]] std::shared_ptr<texture> load_boot_logo(const std::filesystem::path& path);
            void dismiss_startup_warning(const event& input);

            void key_up(sdl::Keysym key) override;
            void key_down(sdl::Keysym key) override;

            void add_controller(sdl::GameController* controller) override;
            void remove_controller(sdl::GameController* controller) override;
            void button_down(sdl::GameController* controller, sdl::GameControllerButton button) override;
            void button_up(sdl::GameController* controller, sdl::GameControllerButton button) override;
            void axis_motion(sdl::GameController* controller, sdl::GameControllerAxis axis, int16_t value) override;

            void reload_background();
            void reload_fonts();
            void set_font_file(const std::string& path);
            void reset_settings();
            void refresh_desktop_preferences();
            // Rebuilds the swapchain (optionally at a new MSAA level) safely
            // from anywhere, including tick() and overlays: the change is
            // handed to the engine after this frame's submit, and it rebuilds
            // before acquiring the next image. Headless runs rebuild at once.
            void request_swapchain_rebuild(std::optional<auroreengine::rhi::SampleCount> samples = std::nullopt);
            // Shows the real Earth behind the interface, turned to `place`
            // and lit as it is at OpenXMB's current time: the background fades
            // to black, then the Earth fades in. nullopt fades back again.
            void set_globe_focus(std::optional<openxmb::xmb::GeoPoint> place);
            void reload_button_icons();
            void reload_theme_sounds();
            void reload_language();
            void reload_menu();
            void queue_menu_reload() { menu_reload_pending = true; }
            void leave_submenu();
            void highlight_game(std::shared_ptr<const openxmb::desktop::Game> game);
            const texture* game_preview_icon(std::string_view identity) const;
            result launch_game(const openxmb::desktop::Game& game);
            // Game discs currently inserted (transient; not part of the library).
            std::vector<openxmb::desktop::InsertedDisc> inserted_discs() const;
            void eject_game_disc(const openxmb::desktop::Game& game);
            // Audio CDs and DVD-Video/Blu-ray discs currently inserted; they head the Music and Video columns.
            std::vector<openxmb::desktop::MediaDisc> inserted_media_discs() const;
            void play_media_disc(const openxmb::desktop::MediaDisc& disc);
            void eject_media_disc(const openxmb::desktop::MediaDisc& disc);
            result launch_application(std::string identity,std::string title,const std::vector<std::string>& argv,const std::filesystem::path& cwd,std::string runner,openxmb::desktop::TrackingQuality tracking);
            void open_youtube();
            void install_youtube();
            void show_youtube_information();
            void start_system_update();
            void request_quit();
            void open_power_overlay();
            void offer_libretro_cores(std::vector<std::string> names,std::string reason);
            void update_libretro_cores();
            void show_game_information(const openxmb::desktop::Game& game);
            void show_game_launch_settings(const openxmb::desktop::Game& game);
            void show_game_artwork(const openxmb::desktop::Game& game);
            bool input_focused() const;
            // True when the shell cannot be seen: minimised, or covered by
            // the foreground window (a game, a full-screen app). Losing focus
            // alone is not enough: Moonlight, a terminal or a second monitor
            // can hold focus while the XMB is in full view.
            bool shell_obscured() const;
            bool has_running_session() const;
            // Steam friends for the Friends column; null until a service exists.
            openxmb::desktop::social::FriendsService* friends_service() const;
            bool session_is_application() const;
            std::string session_title() const;
            void toggle_session_xmb();
            void quit_session();
            void save_session_screenshot();
            void open_panel(const std::string& name);
            void open_browser_url(const std::string& url);
            void open_remote_play();
            bool set_audio_device(const std::string& device);
            void reload_trophy_sound();
            std::string audio_device_name() const { return active_audio_device; }
            void open_media(const std::filesystem::path& path);
            void switch_profile(const std::filesystem::path& path);
            void apply_theme(const openxmb::themes::AppliedTheme& theme);
            std::shared_ptr<openxmb::themes::ThemeLibrary> theme_library();
            void queue_panel(std::string name) { pending_panel = std::move(name); }
            // True while a launched game has not yet taken over from the shell.
            [[nodiscard]] bool launch_pending() const;
            // Play, for the OpenXMB wordmark; null if the face failed to load.
            [[nodiscard]] font_renderer* wordmark_font() const { return wordmark_font_render.get(); }
            [[nodiscard]] resource_loader* resource_loader_ptr() const { return loader; }
            // Whether the last frame's background was the firmware wave.
            [[nodiscard]] bool firmware_background_drawn() const { return firmware_background_drawn_; }
            // Brings the XMB back from a finished game: black, sparkles, ribbon, crossbar, art.
            void start_session_return(bool held = false);
            // Plays the game launch sequence (wave swoop, particle burst, wordmark, cue).
            void start_gameboot(openxmb::xmb::GamebootBrand brand = openxmb::xmb::GamebootBrand::openxmb,
                                const std::filesystem::path& rpcs3_hint = {},
                                const std::filesystem::path& content_path = {});
            void queue_media(std::filesystem::path path) { pending_media = std::move(path); }

            void dispatch(const event& event);
            template<typename T, typename... Args>
            void dispatch(action action, Args&&... args) {
                dispatch(event{action, T{std::forward<Args>(args)...}});
            }
            void dispatch(action action) {
                dispatch(event{action, std::monostate{}});
            }
            void handle(result result);

            std::string get_controller_type() const;
            const texture* get_button_icon(action value) const { return buttonTextures[std::to_underlying(value)].get(); }
            float get_button_aspect(action value) const {
                const auto* icon=get_button_icon(value);
                return icon&&icon->loaded&&icon->height>0?static_cast<float>(icon->width)/icon->height:1.0F;
            }
            std::string get_button_label(action value) const { return button_labels[std::to_underlying(value)]; }
            void render_keycap_fallback(gui_renderer& renderer,float left,float centre,float width,float height,std::string_view label,float font,float alpha);
            void render_inline_button(gui_renderer& renderer, prompt_button btn, float left_logical, float baseline_logical, float size_logical, float alpha);
            void render_input_instruction(gui_renderer& renderer,std::string_view pattern,float x,float baseline,float size,float alpha);
            void render_controller_buttons(gui_renderer& renderer, float x, float y, std::ranges::range auto buttons) {
                const float fw=static_cast<float>(renderer.frame_size.width),fh=static_cast<float>(renderer.frame_size.height);
                const float scale=std::min(fw/1920.0F,fh/1080.0F),height=34*scale,gap=12*scale,spacing=64*scale;
                const float font=28*scale*static_cast<float>(config::CONFIG.textScale),key_font=19*scale;
                const auto glyph_width=[&](action a){const auto& label=button_labels[std::to_underlying(a)];return label.empty()?height*get_button_aspect(a):std::max(height,renderer.text_width_pixels(label,key_font)+14*scale);};
                float total=0;for(const auto& [a,text]:buttons)if(a!=action::none)total+=glyph_width(a)+gap+renderer.text_width_pixels(::openxmb::localization::shell_locale::translate(text),font)+spacing;
                if(total>0)total-=spacing;float current=x*fw-total*0.5F;
                const auto metrics=renderer.text_line_metrics_pixels(font);
                for(const auto& [a,text]:buttons) {
                    if(a==action::none)continue;const auto i=std::to_underlying(a);const auto width=glyph_width(a);
                    if(!button_labels[i].empty()) {
                        render_keycap_fallback(renderer,current,y*fh,width,height,button_labels[i],key_font,1);
                    } else if(auto* icon=buttonTextures[i].get())renderer.draw_image(*icon,current/fw,y-height/(2*fh),width/fh,height/fh);
                    renderer.draw_text_pixels(::openxmb::localization::shell_locale::translate(text),current+width+gap,y*fh+(metrics.x-metrics.y)*0.5F,font,{1,1,1,1},0.7F,0,false);
                    current+=width+gap+renderer.text_width_pixels(::openxmb::localization::shell_locale::translate(text),font)+spacing;
                }
            }

            // Message-screen hints use fixed slots rather than packed labels: in
            // the 1920x1080 captures the Cross glyph sat at x~735 and the Circle
            // glyph at x~1165 whatever the label ("Edit", "Enter"), at y~906. A lone
            // hint keeps its slot: the setup stills show Cross alone at x~735.
            void render_message_footer(gui_renderer& renderer, std::ranges::range auto buttons, float alpha) {
                const float fw=static_cast<float>(renderer.frame_size.width),fh=static_cast<float>(renderer.frame_size.height);
                const float scale=std::min(fw/1920.0F,fh/1080.0F),ox=(fw-1920.0F*scale)*0.5F,oy=(fh-1080.0F*scale)*0.5F;
                const float icon=22*scale,font=22*scale*static_cast<float>(config::CONFIG.textScale),key_font=15*scale;
                std::size_t count=0;for(const auto& [a,text]:buttons)if(a!=action::none)++count;
                constexpr std::array<float,2> pair_slots{735.0F,1165.0F};
                const auto metrics=renderer.text_line_metrics_pixels(font);
                const float centre_y=oy+906*scale;
                std::size_t slot=0;
                for(const auto& [a,text]:buttons) {
                    if(a==action::none)continue;
                    const float cx=ox+(count==2?pair_slots[slot]:count==1?pair_slots[a==action::cancel?1:0]:620.0F+slot*300.0F)*scale;
                    ++slot;
                    const auto i=std::to_underlying(a);
                    float label_x=cx+icon*0.5F+19*scale;
                    if(!button_labels[i].empty()) {
                        const float width=std::max(icon,renderer.text_width_pixels(button_labels[i],key_font)+12*scale);
                        render_keycap_fallback(renderer,cx-icon*0.5F,centre_y,width,icon,button_labels[i],key_font,alpha);
                        label_x=cx-icon*0.5F+width+19*scale;
                    } else if(auto* texture=buttonTextures[i].get()) {
                        const float width=icon*get_button_aspect(a);
                        renderer.draw_image(*texture,(cx-icon*0.5F)/fw,(centre_y-icon*0.5F)/fh,width/fh,icon/fh,{1,1,1,alpha});
                        label_x=cx-icon*0.5F+width+19*scale;
                    }
                    renderer.draw_text_pixels(::openxmb::localization::shell_locale::translate(text),label_x,centre_y+(metrics.x-metrics.y)*0.5F,font,{1,1,1,alpha},0.7F,0,false);
                }
            }

            auroreengine::window* get_window() const { return this->win; }

            void set_ingame_mode(bool ingame_mode) { this->ingame_mode = ingame_mode; }
            bool get_ingame_mode() const { return ingame_mode; }

            void set_background_only(bool background_only) {
                this->background_only = background_only;
                if(!this->background_only && !fixed_components_loaded) {
                    preload_fixed_components();
                }
            }
            bool get_background_only() const { return background_only; }

            void set_blur_background(bool blur) {
                if (blur == blur_background) return;
                blur_background = blur;
                last_blur_background_change = std::chrono::steady_clock::now();
            }
            bool get_blur_background() const { return blur_background; }
            void set_startup_background_blur_px(float blur_px) {
                startup_background_blur_px = std::max(0.0f, blur_px);
            }
            bool has_choice_overlay() const {
                for(const auto& overlay : overlays) {
                    if(dynamic_cast<app::choice_overlay*>(overlay.get()) != nullptr) {
                        return true;
                    }
                }
                return old_overlay &&
                    dynamic_cast<app::choice_overlay*>(old_overlay.get()) != nullptr;
            }

            app::component* push_overlay(std::unique_ptr<app::component>&& component) {
                auto ptr = component.get();
                overlays.emplace_back(std::move(component));
                overlay_transition_duration = ptr->fade_duration();
                overlay_fade_zoom = ptr->fade_zoom();

                if(ptr->do_fade_in()) {
                    overlay_fade_direction = transition_direction::in;
                    overlay_fade_time = std::chrono::steady_clock::now();
                } else {
                    overlay_fade_time = std::chrono::steady_clock::now() - overlay_transition_duration;
                }

                // Auto-enable background blur for modal message overlays + play question sound
                if(const auto* message = dynamic_cast<app::message_overlay*>(ptr); message != nullptr) {
                    set_blur_background(true);
                    play_ui_sound(message->is_error() && ui_sounds.has_cue(cue(ui_cue::error)) ? ui_cue::error : ui_cue::question);
                }
                return ptr;
            }
            template<typename T, typename... Args>
            T* emplace_overlay(Args&&... args) {
                auto p = std::make_unique<T>(std::forward<Args>(args)...);
                auto ptr = p.get();
                overlays.emplace_back(std::move(p));
                overlay_transition_duration = ptr->fade_duration();
                overlay_fade_zoom = ptr->fade_zoom();

                if(ptr->do_fade_in()) {
                    overlay_fade_direction = transition_direction::in;
                    overlay_fade_time = std::chrono::steady_clock::now();
                } else {
                    overlay_fade_time = std::chrono::steady_clock::now() - overlay_transition_duration;
                }

                if(const auto* message = dynamic_cast<app::message_overlay*>(ptr); message != nullptr) {
                    set_blur_background(true);
                    play_ui_sound(message->is_error() && ui_sounds.has_cue(cue(ui_cue::error)) ? ui_cue::error : ui_cue::question);
                }
                return ptr;
            }
            int cycle_visualizer_preset() {
                visualizer_preset_offset = (visualizer_preset_offset + 1) % 6;
                gaia_orbit_yaw = 0.0F;
                gaia_orbit_pitch = 0.0F;
                return visualizer_preset_offset;
            }
            void nudge_gaia_orbit(float dyaw, float dpitch) {
                gaia_orbit_yaw += dyaw;
                gaia_orbit_pitch = std::clamp(gaia_orbit_pitch + dpitch, -1.15F, 1.15F);
            }
            void remove_overlay(unsigned int index) {
                if(index >= overlays.size()) return;
                overlay_transition_duration = overlays[index]->fade_duration();
                overlay_fade_zoom = overlays[index]->fade_zoom();
                if(index == overlays.size()-1 && overlays[index]->do_fade_out()) {
                    overlay_fade_direction = transition_direction::out;
                    overlay_fade_time = std::chrono::steady_clock::now();
                    if(old_overlay) win->retire_after_flight(std::move(old_overlay));
                    old_overlay = std::move(overlays[index]);
                } else {
                    overlay_fade_time = std::chrono::steady_clock::now() - overlay_transition_duration;
                    win->retire_after_flight(std::move(overlays[index]));
                }
                overlays.erase(overlays.begin()+index);

                // Disable blur when no more message overlays are present (including fading old_overlay)
                auto has_msg = false;
                for(auto& ov : overlays) {
                    if(dynamic_cast<app::message_overlay*>(ov.get()) != nullptr) { has_msg = true; break; }
                }
                if(!has_msg) {
                    if(old_overlay && dynamic_cast<app::message_overlay*>(old_overlay.get()) != nullptr && overlay_fade_direction == transition_direction::out) {
                        // keep blur until fade-out completes
                    } else {
                        set_blur_background(false);
                    }
                }
            }

            void set_clipboard(clipboard&& clipboard) {
                this->clipboard = std::move(clipboard);
            }
            const std::optional<clipboard>& get_clipboard() const { return clipboard; }
        private:
            void begin_initial_setup();
            bool render_status_clock(gui_renderer& renderer);
            bool setup_requested = false;
            bool initial_setup_active = false;
            std::string input_prompt_family;
            bool input_prompt_refresh = false;
            void note_input_device(sdl::GameController* controller);
            bool setup_handoff_pending = false;
            bool swapchain_rebuild_pending = false;
            bool signin_pending = false;
            struct globe_view {
                std::optional<openxmb::xmb::GeoPoint> target;
                openxmb::xmb::GeoPoint shown{};
                bool placed = false;
                float mix = 0.0F; // 0 background .. 1 Earth, through black
                std::chrono::steady_clock::time_point stepped{};
            } globe;
            std::optional<auroreengine::rhi::SampleCount> pending_sample_count;

            // Monotonic timing for input and fades
            using time_point = std::chrono::time_point<std::chrono::steady_clock>;

            std::unique_ptr<font_renderer> font_render;
            std::unique_ptr<font_renderer> wordmark_font_render;
            bool firmware_background_drawn_ = false;
            std::unique_ptr<image_renderer> image_render;
            std::unique_ptr<simple_renderer> simple_render;
            std::unique_ptr<render::procedural_wave_renderer> procedural_wave_render;
            std::unique_ptr<openxmb::xmb::FirmwareGlassIconRenderer> firmware_glass_icon_render;
            std::unique_ptr<openxmb::xmb::FirmwareWaveRenderer> firmware_wave_render;
            std::unique_ptr<openxmb::xmb::GaiaVisualizer> gaia_visualizer;
            std::unique_ptr<openxmb::xmb::CanyonVisualizer> canyon_visualizer;
            std::unique_ptr<openxmb::xmb::FirmwareDialogBlur> firmware_dialog_blur;
            openxmb::xmb::FirmwareIconParams glass_scene_icons{};
            std::unique_ptr<openxmb::xmb::MonthlyBackgroundRenderer> monthly_background_render;
            openxmb::xmb::StatusBarRenderer status_bar_render;
            time_point guide_hold_started_{};
            bool guide_hold_active_{false};
            bool guide_hold_triggered_{false};
            time_point guide_pill_until_{};
            int guide_pill_port_{1};
            int guide_pill_bars_{-1};
            bool guide_pill_charging_{false};
            time_point power_polled_at_{};
            bool cached_has_battery_{false};
            int cached_battery_percent_{-1};
            bool cached_battery_charging_{false};
            bool monthly_background_failed{};
            bool monthly_background_ready{};
            bool procedural_wave_ready{};
            bool firmware_wave_failed{};
            double coldboot_wave_seconds{-1.0}; // last coldboot time drawn
            bool gaia_visualizer_failed{};
            bool canyon_visualizer_failed{};
            bool canyon_visualizer_ready{};
            int visualizer_preset_offset{0};
            float gaia_orbit_yaw{0.0F};
            float gaia_orbit_pitch{0.0F};
            std::chrono::steady_clock::time_point gaia_last_used_{};
            double music_smooth_seconds{0.0};
            float music_bass_smooth{0.0F};
            float music_mid_smooth{0.0F};
            float music_treble_smooth{0.0F};

            // The scene (background, plus depth for 3D theme draws) renders
            // offscreen; the blurs and the shell pass sample it. The shell pass
            // draws into the presentation images and shares the scene's MSAA
            // image.
            auroreengine::rhi::RenderTarget background_target;
            auroreengine::rhi::PresentTarget present_target;

            std::unique_ptr<auroreengine::backdrop_blur> backdrop_blur;

            std::unique_ptr<texture> backgroundTexture;
#if OPENXMB_ENABLE_VIDEO_PLAYER
            std::unique_ptr<render::video_background> video_background_render;
            std::filesystem::path background_video_path;
#endif
            // Keep JSON-heavy theme state out of the exported shell BMI.
            struct theme_state;
            std::unique_ptr<theme_state> theme;
            struct game_state;
            std::unique_ptr<game_state> games;
            bool menu_reload_pending = false;
            void tick_games();
            void tick_discord_presence();
            void tick_friends();
            std::string pending_panel;
            std::filesystem::path pending_media;
            main_menu menu{this};
            news_display news{this};
            std::array<std::unique_ptr<texture>, std::to_underlying(action::_length)> buttonTextures;
            std::array<std::string,std::to_underlying(action::_length)> button_labels;
            std::array<std::unique_ptr<texture>, 4> extraButtonTextures; // l1, r1, start, select
            std::array<std::string, 4> extra_button_labels;
            std::unique_ptr<texture> cursorTexture;
            std::unique_ptr<texture> iconGlassAmbientTexture;
            std::unique_ptr<texture> iconGlassEnvironmentTexture;
            std::shared_ptr<texture> ps3GamebootLogoTexture;
            std::future<void> ps3GamebootLogoReady;
            std::future<void> ps2GamebootIntroReady;
            std::shared_ptr<texture> ensure_ps3_gameboot_logo(const std::filesystem::path& rpcs3_hint);

            // UI navigation sounds, one cue per action.
            enum class ui_cue : std::uint64_t { ok = 1, question, error, options, confirm, cancel, back };
            auroreengine::mixer_one_shot_player ui_sounds;
            static auroreengine::mixer_one_shot_player::cue_id cue(ui_cue id) { return {std::to_underlying(id)}; }
            // Loads id from the first playable path; keep_previous leaves the
            // old sound when none plays, otherwise the cue goes silent.
            void load_ui_sound(ui_cue id, std::initializer_list<std::filesystem::path> paths, bool keep_previous);
            bool play_ui_sound(ui_cue id);

            std::chrono::steady_clock::time_point cursor_active_at{};
            glm::vec2 cursor_position{0.5f, 0.5f};
            glm::vec2 cursor_joystick_delta{0.0f, 0.0f};
            glm::ivec2 last_mouse_position{0, 0};
            std::uint32_t last_mouse_buttons = 0;
            bool mouse_state_initialized = false;
            void poll_mouse();
            void tick_cursor();
            bool handle_cursor(const event& event);

            bool fixed_components_loaded = false;
            // (Re)creates the scene and presentation targets for the current
            // swapchain; compatible passes carry over so pipelines stay valid.
            void create_targets();
            std::vector<auroreengine::rhi::PassRef> rhi_background_passes() const {
                return {background_target.color_pass(), background_target.depth_pass()};
            }
            std::vector<auroreengine::rhi::PassRef> rhi_shell_passes() const {
                return {present_target.pass()};
            }
            std::vector<auroreengine::rhi::PassRef> rhi_all_passes() const {
                auto passes = rhi_background_passes();
                passes.push_back(present_target.pass());
                return passes;
            }
            void preload_fixed_components();

            void render_gui(gui_renderer& renderer);
            void ensure_background_depth();

            // input handling
            constexpr static int controller_axis_input_threshold = 10000;
            std::array<glm::vec2, 2> controller_axis_position;
            std::array<time_point, 2> last_controller_axis_input_time;
            std::array<std::optional<std::tuple<sdl::GameController*, action>>, 2> last_controller_axis_input;
            constexpr static auto controller_axis_input_duration = std::chrono::milliseconds(200);

            time_point last_controller_button_input_time;
            std::optional<std::tuple<sdl::GameController*, sdl::GameControllerButton>> last_controller_button_input;
            constexpr static auto controller_button_input_duration = std::chrono::milliseconds(200);

            // state
            std::string active_audio_device;
            int active_audio_channels = 2;
            bool desktop_preferences_applied=false;
            bool desktop_defaults_captured=false;
            unsigned desktop_default_flags{};
            int desktop_default_x{},desktop_default_y{},desktop_default_width{},desktop_default_height{};
            std::array<bool,513> held_scancodes{};
            ButtonTiming button_timing;
            time_point last_activity=std::chrono::steady_clock::now();
            bool background_only = false;
            bool ingame_mode = false;

            bool blur_background = false;
            time_point last_blur_background_change;
            float startup_background_blur_px = 0.0f;

            std::vector<std::unique_ptr<app::component>> overlays;

            transition_direction overlay_fade_direction{};
            time_point overlay_fade_time;
            std::unique_ptr<app::component> old_overlay;

            std::optional<clipboard> clipboard;

            // transition duration constants
            constexpr static auto blur_background_transition_duration = std::chrono::milliseconds(500);
            // Slightly longer fade, PS3-like but still snappy
            std::chrono::milliseconds overlay_transition_duration{400};
            float overlay_fade_zoom = 0.85F;

            // Monotonic start time for shader time uniforms (avoid epoch-based float precision loss)
            time_point shader_time_zero { std::chrono::steady_clock::now() };
            openxmb::xmb::BootTimeline startup_timeline;
            openxmb::xmb::BootPack coldboot_pack_;
            std::string coldboot_pack_key_;
            std::optional<events::logical_controller_button> startup_dismiss_button;
            std::optional<unsigned int> startup_dismiss_key;
            double startup_elapsed_seconds() const;
    };
}
