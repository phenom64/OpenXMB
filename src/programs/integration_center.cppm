module;
#include "../localization/shell_locale.hpp"

#include "openxmb/integrations/desktop.hpp"
#include "openxmb/integrations/disc.hpp"
// The Windows (WebView2) and macOS (WKWebView) helpers implement the full
// command set: configuration, site-data clearing, shell menu suspension and
// page text-field editing. The Linux helper implements the basic subset.
#if defined(_WIN32) || defined(__APPLE__)
#define OPENXMB_RICH_BROWSER 1
#endif
#include "openxmb/photos/photo_library.hpp"
#include "../integrations/browser_freeze.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <cstring>
#include <future>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <stdexcept>
#include <utility>
#include <vector>

export module openxmb.app:integration_center;
import :choice_overlay;
import :component;
import :dialog_chrome;
import :info_table_overlay;
import :main;
import :message_overlay;
import :text_entry;
import :xmb_presentation;
import auroreengine;
import sdl2;
import glm;
import openxmb.utils;
import openxmb.config;

export namespace programs {

// Native shell presentation for desktop integrations and the optional web surface.
class integration_center : public app::component, public action_receiver, public app::event_receiver {
public:
    float typography_scale() const override { return 2.5F; }

    integration_center(std::string section, auroreengine::resource_loader& loader, std::string initial_url = {})
        : section_(std::move(section)), preferences_(openxmb::integrations::load_preferences()) {
        loader_=&loader;
        // Emulation, Disc Media and System Tools are nested XMB lists now
        // (menu::tools); this program is only the Internet Browser.
        section_ = "browser";
        {
            browser_icons_.load(loader,"theme/icon_browser");
            if(!initial_url.empty() && openxmb::integrations::validate_browser_url(initial_url)) {
                preferences_.browser_url = std::move(initial_url);
            } else {
                const auto homepage=browser_preference("browser.homepage","https://duckduckgo.com");
                if(openxmb::integrations::validate_browser_url(homepage)) preferences_.browser_url=homepage;
            }
        }
        rebuild_rows();
    }
    ~integration_center() override {
        if(shell_&&section_=="browser") shell_->set_blur_background(previous_blur_);
        // A started upload and any frame still sampling the snapshot must finish
        // before the texture is destroyed.
        if(snapshot_upload_.valid()) snapshot_upload_.wait();
        if(snapshot_texture_) try {shell_?shell_->get_window()->waitIdle():loader_->waitIdle();} catch(...) {}
        if (background_input_) sdl::SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "0");
        if (browser_.dedicated_window && browser_.process_id > 0)
            static_cast<void>(openxmb::integrations::close_browser(browser_));
    }
    result tick(app::shell* shell) override {
        shell_ = shell;
        const auto now = std::chrono::steady_clock::now();
        if(section_=="browser"&&!browser_started_) {
            browser_started_=true;
            if(!browser_blur_saved_) {previous_blur_=shell->get_blur_background();browser_blur_saved_=true;}
            shell->set_blur_background(true);
            const auto opened=openxmb::integrations::open_browser(preferences_.browser_url,browser_);message_=opened.message;
            browser_settings_signature_.clear();browser_clear_token_.clear();
            browser_edit_token_=0;
            browser_freeze_={};freeze_open_={};snapshot_ready_=false;
            snapshot_loaded_token_=snapshot_requested_token_=snapshot_failed_token_=0;
            if(opened&&browser_.dedicated_window) {sdl::SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS","1");background_input_=true;browser_controlling_=true;}
        }
        if(browser_.embedded_view) update_snapshot(shell);
        if(browser_.embedded_view&&now-page_updated_>std::chrono::milliseconds(browser_freeze_.capturing()?16:200)) {
            page_=openxmb::integrations::browser_page(browser_);page_updated_=now;
            sync_browser_settings();
            if(!page_.error.empty()) message_=page_.error;
            else if(!page_.status.empty()) message_=page_.status;
            if(page_.address_requested&&!browser_editing_) browser_text(true);
            if(page_.options_requested&&!browser_editing_&&!browser_options_open_) toggle_browser_options();
            if(page_.edit_requested&&page_.edit_token!=browser_edit_token_&&!browser_editing_&&!browser_options_open_) browser_editable();
        }
        if(browser_.embedded_view) service_freeze(now);
        const auto elapsed = std::clamp(std::chrono::duration<double>(now - input_updated_).count(), 0.0, 0.1);
        input_updated_ = now;
        if (browser_controlling_) {
            using namespace openxmb::integrations;
            // Radial deadzone with smooth rescaling prevents analog stick drift
            // from dragging the browser cursor when a stick rests off-centre.
            constexpr double kPointerDeadzone = 0.28;
            const double mag = std::hypot(pointer_axis_x_, pointer_axis_y_);
            if (mag > kPointerDeadzone) {
                const double scaled = (std::min(mag, 1.0) - kPointerDeadzone) / (1.0 - kPointerDeadzone);
                const double nx = (pointer_axis_x_ / mag) * scaled;
                const double ny = (pointer_axis_y_ / mag) * scaled;
                pointer_x_ = std::clamp(pointer_x_ + nx * elapsed * 0.85, 0.0, 1.0);
                pointer_y_ = std::clamp(pointer_y_ + ny * elapsed * 0.85, 0.0, 1.0);
                const auto moved = browser_input(browser_, {BrowserControl::pointer, pointer_x_, pointer_y_, {}});
                if (!moved) message_ = moved.message;
            }
            constexpr double kScrollDeadzone = 0.35;
            if (std::abs(scroll_axis_) > kScrollDeadzone && now - scrolled_ > std::chrono::milliseconds(100)) {
                const double sign = scroll_axis_ < 0.0 ? -1.0 : 1.0;
                const double scaled = (std::min(std::abs(scroll_axis_), 1.0) - kScrollDeadzone) / (1.0 - kScrollDeadzone);
                const auto scrolled = browser_input(browser_, {BrowserControl::scroll, 0, sign * scaled, {}});
                if (!scrolled) message_ = scrolled.message;
                scrolled_ = now;
            }
        } else {
            pointer_axis_x_ = pointer_axis_y_ = scroll_axis_ = 0.0;
        }
        if (browser_.process_id > 0) {
            if (const auto status = openxmb::integrations::process_exit_status(browser_.process_id); status) {
                if(browser_.embedded_view&&*status==0) return result::close;
                browser_.embedded_view=false;browser_controlling_=false;
                message_ = page_.error.empty()?"The browser exited unexpectedly. Reopen Internet Browser; check the WebView2 Runtime if this continues.":page_.error;
                browser_.process_id = -1;
                browser_.native_process.reset();
            }
        }
        if (browser_close_requested_) return result::close | result::back_sound;
        return result::success;
    }
    result on_event(const app::event& event) override {
        // The page is being captured for the overlay that is about to open.
        if(browser_freeze_.capturing()) return result::success;
        // A remapped Options action owns the event before any raw key/button
        // handling. Tab must open the shell menu rather than advance page focus.
        if(section_=="browser"&&event.action==action::options&&!browser_editing_) return on_action(action::options);
        if (browser_controlling_) {
            if (const auto* axis = event.get<app::events::joystick_axis>()) {
                if (axis->index == app::events::logical_joystick_index::left) {
                    const double mag = std::hypot(axis->x, axis->y);
                    if (mag <= 0.28) { pointer_axis_x_ = 0.0; pointer_axis_y_ = 0.0; }
                    else { pointer_axis_x_ = axis->x; pointer_axis_y_ = axis->y; }
                } else {
                    scroll_axis_ = std::abs(axis->y) <= 0.35 ? 0.0 : axis->y;
                }
                return result::success;
            }
            if (const auto* button = event.get<app::events::controller_button_down>()) {
                using Button = app::events::logical_controller_button;
                using Control = openxmb::integrations::BrowserControl;
                if (button->button == Button::leftshoulder) {
                    if (browser_.embedded_view) { static_cast<void>(openxmb::integrations::browser_view_command(browser_, "back")); return result::success | result::ok_sound; }
                    return send_control(Control::back);
                }
                if (button->button == Button::rightshoulder) {
                    if (browser_.embedded_view) { static_cast<void>(openxmb::integrations::browser_view_command(browser_, "forward")); return result::success | result::ok_sound; }
                    return send_control(Control::forward);
                }
                if (button->button == Button::rightstick) {
                    cycle_browser_zoom();
                    return result::success | result::ok_sound;
                }
                if (button->button == Button::start) { browser_text(true); return result::success; }
                if (button->button == Button::back) return send_control(Control::context_click);
                if (button->button == Button::a) { if (primary_down_) return result::success; primary_down_ = true; }
            }
            if (const auto* button = event.get<app::events::controller_button_up>(); button && button->button == app::events::logical_controller_button::a) {
                primary_down_ = false; return result::success;
            }
        }
        return on_action(event.action);
    }
    result on_action(action selected_action) override {
        if(section_=="browser"&&selected_action==action::options&&!browser_editing_) {toggle_browser_options();return result::success;}
        if(section_=="browser"&&!browser_controlling_&&(selected_action==action::options||selected_action==action::ok)) {
            if(selected_action==action::options) {
                if(browser_.process_id>0) browser_text(true);
                else edit("Address",preferences_.browser_url,[this](std::string value) {
                    value=openxmb::integrations::browser_address_url(value,browser_preference("browser.search","duckduckgo"));
                    if(const auto valid=openxmb::integrations::validate_browser_url(value);!valid) {message_=valid.message;return;}
                    preferences_.browser_url=std::move(value);browser_started_=false;
                });
            } else {
                if(browser_.process_id>0) {browser_controlling_=true;return send_control(openxmb::integrations::BrowserControl::tab);}
                browser_started_=false;
            }
            return result::success;
        }
        if (browser_info_ && selected_action == action::cancel) {
            browser_info_ = false;
            if(browser_.embedded_view) static_cast<void>(openxmb::integrations::browser_view_command(browser_,"show"));
            browser_controlling_ = browser_.process_id > 0;
            return result::success;
        }
        if (browser_controlling_) {
            using Control = openxmb::integrations::BrowserControl;
            switch (selected_action) {
            case action::cancel: {
                if(browser_.embedded_view) {
                    confirm_close_browser();
                    return result::success;
                }
                const auto returned = openxmb::integrations::browser_input(browser_, {Control::return_to_shell});
                message_ = returned.message; browser_controlling_ = false; pointer_axis_x_ = pointer_axis_y_ = scroll_axis_ = 0;
                return result::success;
            }
            case action::ok: return send_control(Control::click);
            case action::up: return send_control(Control::scroll, -1);
            case action::down: return send_control(Control::scroll, 1);
            case action::left: return send_control(Control::back);
            case action::right: return send_control(Control::forward);
            case action::extra: return send_control(Control::tab);
            default: return result::success;
            }
        }
        if (selected_action == action::cancel) return result::close | result::back_sound;
        if (browser_close_requested_) return result::close | result::back_sound;
        return result::success;
    }
    void render(auroreengine::gui_renderer& renderer, app::shell* shell) override {
        shell_ = shell;
        if(section_=="browser") {
            app::xmb_canvas c(renderer);
            // The native surface is hidden while an overlay is open; draw the
            // still image of the page where it was so the page stays visible.
            if(snapshot_ready_&&snapshot_texture_&&snapshot_texture_->loaded.load(std::memory_order_acquire)&&browser_freeze_.showing(std::chrono::steady_clock::now()))
                c.image(*snapshot_texture_,40,66,1840,968);
            // Slim PS3 Internet Browser top bar (64 px) and bottom status bar (44 px)
            // matching real PS3 1080p captures (single-line icon + title + URL top bar,
            // compact 44 px bottom strip with slim hover text & inline button hints).
            c.gradient(0,0,1920,64,{0.02F,0.02F,0.025F,0.62F},{0.05F,0.05F,0.06F,0.44F});
            c.rect(0,64,1920,1,{1,1,1,0.52F});
            c.gradient(0,1036,1920,44,{0.06F,0.06F,0.075F,0.58F},{0.03F,0.03F,0.04F,0.68F});
            c.rect(0,1036,1920,1,{1,1,1,0.50F});
            browser_icons_.draw(c,"theme/icon_browser",46,32,30,0.90F);
            const auto title=page_.title.empty()?std::string("Internet Browser"):page_.title.substr(0,52);
            app::dialog_chrome::dialog_shadowed_text(c,title,76,40,20,0.96F,0.0F,false);
            const float title_w=renderer.text_width_pixels(title,20.0F*c.scale*static_cast<float>(config::CONFIG.textScale))/c.scale;
            const auto shown_url=page_.url.empty()?preferences_.browser_url:page_.url;
            app::dialog_chrome::dialog_shadowed_text(c,shown_url.substr(0,118),76+title_w+26.0F,40,19,0.72F,0.0F,false);
            if(page_.loading) app::dialog_chrome::radar_spinner(c,1858.0F,32.0F,13.0F,app::xmb_canvas::animation_seconds(),0.92F);
            const auto footer=!page_.error.empty()?page_.error:!page_.status.empty()?page_.status:page_.hover;
            if(!footer.empty()) {
                app::dialog_chrome::dialog_shadowed_text(c,footer.substr(0,130),52,1064,18,0.84F,0.0F,false);
            }
            if(shell) {
                const float hint_size=18.0F;
                const float hint_y=1064.0F;
                const bool kbd = shell->get_controller_type() == "keyboard";
                const float bw = kbd ? 34.0F : 22.0F;
                const auto opt_lbl=::openxmb::localization::shell_locale::translate("Options");
                const auto exit_lbl=::openxmb::localization::shell_locale::translate("Exit");
                const float opt_w=renderer.text_width_pixels(opt_lbl,hint_size*c.scale*static_cast<float>(config::CONFIG.textScale))/c.scale;
                const float exit_w=renderer.text_width_pixels(exit_lbl,hint_size*c.scale*static_cast<float>(config::CONFIG.textScale))/c.scale;
                float hx=1872.0F-(bw+8.0F+exit_w+28.0F+bw+8.0F+opt_w);
                shell->render_inline_button(renderer,app::prompt_button::options,hx,hint_y,19.0F,0.92F);
                app::dialog_chrome::dialog_shadowed_text(c,opt_lbl,hx+bw+8.0F,hint_y,hint_size,0.90F,0.0F,false);
                hx+=bw+8.0F+opt_w+28.0F;
                shell->render_inline_button(renderer,app::prompt_button::cancel,hx,hint_y,19.0F,0.92F);
                app::dialog_chrome::dialog_shadowed_text(c,exit_lbl,hx+bw+8.0F,hint_y,hint_size,0.90F,0.0F,false);
            }
            if(browser_info_) {
                c.gradient(24,66,386,968,{0.06F,0.06F,0.06F,0.88F},{0.02F,0.02F,0.02F,0.94F});
                c.rect(410,66,1,968,{1,1,1,0.3F});
                c.text("Page Information",44,180,26,{1,1,1,0.9F});c.rect(44,200,320,1,{1,1,1,0.4F});
                c.text("Title",44,245,20,{1,1,1,0.55F});c.text(page_.title.substr(0,26),44,280,22);
                c.text("Address",44,335,20,{1,1,1,0.55F});
                for(std::size_t line=0;line<7&&line*27<page_.url.size();++line) c.text(page_.url.substr(line*27,27),44,370+line*30,19);
                c.text(::openxmb::localization::shell_locale::translate(page_.loading?"Loading page…":"Page loaded"),44,650,22,{1,1,1,0.75F});
            }
            if(!browser_.embedded_view && !browser_options_open_) {
                c.text(message_.empty()?::openxmb::localization::shell_locale::translate("Opening Internet Browser…"):message_,960,450,26,{1,1,1,1},0,true);
                render_controller_buttons(shell,renderer,0.5F,0.9F,std::array{std::pair{action::ok,std::string_view{"Open / Resume"}},std::pair{action::options,std::string_view{"Address"}},std::pair{action::cancel,std::string_view{"Back"}}});
            }
        }
    }
    bool is_opaque() const override { return true; }
private:
    void cycle_browser_zoom() {
        const double cur = std::strtod(browser_preference("browser.zoom", "1.0").c_str(), nullptr);
        const char* next = cur < 1.15 ? "1.25" : cur < 1.4 ? "1.5" : "1.0";
        config::CONFIG.preferences["browser.zoom"] = next;
        config::CONFIG.save_config();
        browser_settings_signature_.clear();
        sync_browser_settings();
        message_ = std::string("Zoom: ") + std::to_string(static_cast<int>(std::strtod(next, nullptr) * 100.0)) + "%";
    }
    void confirm_close_browser() {
        if (!shell_ || browser_editing_) return;
        browser_editing_ = true;
        browser_controlling_ = false;
        pointer_axis_x_ = pointer_axis_y_ = scroll_axis_ = 0;
        with_frozen_page([this] {
            shell_->emplace_overlay<app::message_overlay>(
                "",
                "Do you want to close the browser?",
                std::vector<std::string>{"Yes", "No"},
                [this](unsigned idx) {
                    browser_editing_ = false;
                    if (idx == 0) {
                        static_cast<void>(openxmb::integrations::close_browser(browser_));
                        browser_close_requested_ = true;
                    } else {
                        browser_controlling_ = browser_.process_id > 0;
                        if (browser_.embedded_view) static_cast<void>(openxmb::integrations::browser_view_command(browser_, "show"));
                    }
                },
                true,
                [this] {
                    browser_editing_ = false;
                    browser_controlling_ = browser_.process_id > 0;
                    if (browser_.embedded_view) static_cast<void>(openxmb::integrations::browser_view_command(browser_, "show"));
                });
        });
    }
    void toggle_browser_options() {
        if (!shell_) return;
        if (browser_options_open_) { close_browser_options(); return; }
        browser_options_open_ = true;
        browser_controlling_ = false;
        pointer_axis_x_ = pointer_axis_y_ = scroll_axis_ = 0;
        if (browser_.embedded_view) {
#ifdef OPENXMB_RICH_BROWSER
            dismiss_browser_edit_request();
            static_cast<void>(openxmb::integrations::browser_view_command(browser_, "menu"));
#endif
        }
        with_frozen_page([this] {
            using namespace openxmb::integrations;
            std::vector<std::string> labels{
                "Back", "Forward", "Refresh", "Home", "View", "Tools", "File", "Address Entry", "Exit"
            };
            auto resume_surface = [this] {
                browser_options_open_ = false;
                if (!browser_editing_ && !browser_info_ && !browser_close_requested_) {
                    browser_controlling_ = browser_.process_id > 0;
                    if (browser_.embedded_view) static_cast<void>(browser_view_command(browser_, "show"));
                }
            };
            auto* menu = shell_->emplace_overlay<app::choice_overlay>(
                std::move(labels), 0u,
                [this, resume_surface](unsigned idx) {
                    browser_options_open_ = false;
                    if (idx == 0) { message_ = browser_view_command(browser_, "back").message; resume_surface(); }
                    else if (idx == 1) { message_ = browser_view_command(browser_, "forward").message; resume_surface(); }
                    else if (idx == 2) { message_ = browser_view_command(browser_, "reload").message; resume_surface(); }
                    else if (idx == 3) { message_ = browser_view_command(browser_, "navigate", browser_preference("browser.homepage", "https://duckduckgo.com")).message; resume_surface(); }
                    else if (idx == 7) { browser_text(true); }
                    else if (idx == 8) { confirm_close_browser(); }
                    else { resume_surface(); }
                },
                resume_surface);
            menu->set_close_on_options(true);
            menu->set_first_baseline(276.0F);
#ifdef OPENXMB_RICH_BROWSER
            if (!page_.back) menu->set_item_disabled(0, true);
            if (!page_.forward) menu->set_item_disabled(1, true);
#endif
            menu->set_item_button(0, app::prompt_button::l1);
            menu->set_item_button(1, app::prompt_button::r1);
            menu->set_item_button(7, app::prompt_button::start);
            menu->set_item_button(8, app::prompt_button::cancel);

            // Cascading View sub-panel (Image 6)
            menu->set_sub_menu(4, app::choice_overlay::sub_menu{
                .items = {"Zoom In (+25%)", "Zoom Out (-25%)", "Reset Zoom (100%)", "Toggle On-Screen Keyboard"},
                .selected = 0,
                .on_select = [this, resume_surface](unsigned sidx) {
                    browser_options_open_ = false;
                    const double cur = std::strtod(browser_preference("browser.zoom", "1.0").c_str(), nullptr);
                    if (sidx == 0 || sidx == 1 || sidx == 2) {
                        const double next = sidx == 2 ? 1.0 : std::clamp(cur + (sidx == 0 ? 0.25 : -0.25), 0.5, 2.5);
                        config::CONFIG.preferences["browser.zoom"] = std::to_string(next);
                        config::CONFIG.save_config();
                        browser_settings_signature_.clear();
                        sync_browser_settings();
                    } else if (sidx == 3) {
                        const bool osk = browser_preference("input.osk", "On") == "On";
                        config::CONFIG.preferences["input.osk"] = osk ? "Off" : "On";
                        config::CONFIG.save_config();
                        browser_settings_signature_.clear();
                        sync_browser_settings();
                    }
                    resume_surface();
                }
            });

            // Cascading Tools sub-panel (Image 7)
            menu->set_sub_menu(5, app::choice_overlay::sub_menu{
                .items = {"Internet Search", "Set Current Page as Homepage", "Delete Cookies & Cache", "Enter Text"},
                .selected = 0,
                .on_select = [this, resume_surface](unsigned sidx) {
                    browser_options_open_ = false;
                    if (sidx == 0) {
                        browser_editing_ = true; browser_controlling_ = false;
                        shell_->emplace_overlay<app::text_entry_overlay>("Internet Search", std::string{},
                            [this](std::string query) {
                                const auto url = browser_address_url(query, browser_preference("browser.search", "DuckDuckGo"));
                                const auto sent = browser_view_command(browser_, "navigate", url); message_ = sent.message;
                                if (!sent) static_cast<void>(browser_view_command(browser_, "show"));
                                browser_editing_ = false; browser_controlling_ = true;
                            },
                            [this] { static_cast<void>(browser_view_command(browser_, "show")); browser_editing_ = false; browser_controlling_ = true; });
                    } else if (sidx == 1) {
                        if (!page_.url.empty() && validate_browser_url(page_.url)) {
                            config::CONFIG.preferences["browser.homepage"] = page_.url;
                            config::CONFIG.save_config();
                            message_ = "Homepage updated.";
                        }
                        resume_surface();
                    } else if (sidx == 2) {
                        const auto token = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
                        config::CONFIG.preferences["browser.clear_site_data"] = token;
                        config::CONFIG.save_config();
                        sync_browser_settings();
                        resume_surface();
                    } else if (sidx == 3) {
                        browser_text(false);
                    }
                }
            });

            // Cascading File sub-panel (Images 8-9)
            menu->set_sub_menu(6, app::choice_overlay::sub_menu{
                .items = {"Address Entry", "Page Information", "Refresh Page"},
                .selected = 0,
                .on_select = [this, resume_surface](unsigned sidx) {
                    browser_options_open_ = false;
                    if (sidx == 0) {
                        browser_text(true);
                    } else if (sidx == 1) {
                        std::vector<app::info_table_overlay::Row> rows{
                            {"Title", page_.title.empty() ? "Internet Browser" : page_.title},
                            {"Address", page_.url.empty() ? preferences_.browser_url : page_.url},
                            {"Zoom", browser_preference("browser.zoom", "1.0") + "x"},
                            {"Status", page_.loading ? "Loading page..." : "Loaded"},
                        };
                        shell_->emplace_overlay<app::info_table_overlay>("Page Information", std::move(rows));
                        resume_surface();
                    } else {
                        message_ = browser_view_command(browser_, "reload").message;
                        resume_surface();
                    }
                }
            });
        });
    }
    void close_browser_options(bool resume=true) {
        browser_options_open_=false;
        const bool keep_frozen = browser_info_ || !resume;
        browser_controlling_ = !keep_frozen && browser_.process_id > 0;
        if(!keep_frozen && browser_.embedded_view) static_cast<void>(openxmb::integrations::browser_view_command(browser_,"show"));
    }
    result browser_options_action(action selected) {
        if(selected==action::cancel||selected==action::options||selected==action::left) {close_browser_options();return result::success;}
        if(selected==action::up) browser_option_=(browser_option_+8)%9;
        if(selected==action::down) browser_option_=(browser_option_+1)%9;
        if(selected!=action::ok) return result::success;
        using namespace openxmb::integrations;
        const auto option=browser_option_;
#ifdef OPENXMB_RICH_BROWSER
        if((option==0&&!page_.back)||(option==1&&!page_.forward)) return result::success;
#endif
        if(option==7) {
            browser_info_=!browser_info_;
            close_browser_options(!browser_info_);
            return result::success;
        }
        close_browser_options(option!=4&&option!=5&&option!=6);
        if(option==0||option==1||option==2) {
            const auto sent=browser_view_command(browser_,option==0?"back":option==1?"forward":"reload");message_=sent.message;
        } else if(option==3) {
            const auto sent=browser_view_command(browser_,"navigate",browser_preference("browser.homepage","https://duckduckgo.com"));message_=sent.message;
        } else if(option==4||option==6) browser_text(option==4);
        else if(option==5) {
            browser_editing_=true;browser_controlling_=false;
            with_frozen_page([this] {
                shell_->emplace_overlay<app::text_entry_overlay>("Internet Search",std::string{},[this](std::string query) {
                    const auto url=browser_address_url(query,browser_preference("browser.search","DuckDuckGo"));
                    const auto sent=browser_view_command(browser_,"navigate",url);message_=sent.message;
                    if(!sent) static_cast<void>(browser_view_command(browser_,"show"));
                    browser_editing_=false;browser_controlling_=true;
                },[this] {static_cast<void>(browser_view_command(browser_,"show"));browser_editing_=false;browser_controlling_=true;});
            });
        } else if(option==8) {static_cast<void>(close_browser(browser_));return result::close;}
        if (browser_close_requested_) return result::close | result::back_sound;
        return result::success;
    }
    void render_browser_options(const app::xmb_canvas& c) {
        // Rendered over the frozen 1840x968 page snapshot so the XMB Options drawer
        // always sits above the web viewport on Windows, macOS, and Linux.
        c.gradient(1514,66,406,968,{0.08F,0.08F,0.08F,0.88F},{0.02F,0.02F,0.02F,0.95F});
        c.rect(1514,66,1,968,{1,1,1,0.3F});
        c.text("Internet Browser",1550,151,25,{1,1,1,0.72F});c.rect(1544,178,330,1,{1,1,1,0.3F});
        constexpr std::array<std::string_view,9> labels{"Back","Forward","Refresh","Home","Enter Address","Internet Search","Enter Text","Page Information","Exit"};
        for(std::size_t i=0;i<labels.size();++i) {
            const float y=245+static_cast<float>(i)*68;
            const bool focused=i==browser_option_;
            const bool unavailable=(i==0&&!page_.back)||(i==1&&!page_.forward);
            c.text(::openxmb::localization::shell_locale::translate(labels[i]),1570,y,focused?29:26,{1,1,1,unavailable?0.3F:focused?1.0F:0.65F},focused&&!unavailable?app::xmb_canvas::pulse():0);
            if(focused) {c.text("›",1536,y,30,{1,1,1,0.95F},app::xmb_canvas::pulse());c.gradient(1550,y+12,305,2,{1,1,1,0.35F},{1,1,1,0});}
        }
    }
    static std::string browser_preference(const std::string& key,const std::string& fallback={}) {
        const auto& values=config::CONFIG.preferences;
        const auto found=values.find(key);
        return found==values.end()?fallback:found->second;
    }
    void sync_browser_settings() {
#ifdef OPENXMB_RICH_BROWSER
        const auto zoom=browser_preference("browser.zoom","1.0");
        const auto downloads=browser_preference("browser.downloads");
        const auto options_key=browser_preference("key.options","43");
        const auto osk=browser_preference("input.osk","On");
        const auto signature=zoom+"\n"+downloads+"\n"+options_key+"\n"+osk;
        if(signature!=browser_settings_signature_) {
            try {
                std::size_t used{};const double factor=std::stod(zoom,&used);
                if(used!=zoom.size()||!std::isfinite(factor)||factor<0.25||factor>5) throw std::runtime_error("Zoom must be between 0.25 and 5.0");
                const auto sent=openxmb::integrations::browser_view_command(browser_,"configure",nlohmann::json{{"zoom",factor*100},{"downloads",downloads},{"options_scancode",std::stoi(options_key)},{"osk",osk=="On"}}.dump());
                if(sent) browser_settings_signature_=signature;else message_=sent.message;
            } catch(const std::exception& error) {message_=error.what();}
        }
        const auto clear=browser_preference("browser.clear_site_data");
        if(!clear.empty()&&clear!=browser_clear_token_) {
            const auto sent=openxmb::integrations::browser_view_command(browser_,"clear_site_data",clear);
            if(sent) browser_clear_token_=clear;else message_=sent.message;
        }
#endif
    }
    result send_control(openxmb::integrations::BrowserControl control, double scroll = 0) {
        const auto sent = openxmb::integrations::browser_input(browser_, {control, pointer_x_, scroll, {}});
        if (!sent) message_ = sent.message;
        if (browser_close_requested_) return result::close | result::back_sound;
        return result::success;
    }
    void browser_editable() {
        using namespace openxmb::integrations;
        const auto token=page_.edit_token;browser_edit_token_=token;
        if(!config::CONFIG.enabled("input.osk")) {
            static_cast<void>(browser_view_command(browser_,"edit",nlohmann::json{{"token",token},{"accepted",false}}.dump()));return;
        }
        if(!shell_||browser_.process_id<=0) return;
        browser_editing_=true;browser_controlling_=false;primary_down_=false;pointer_axis_x_=pointer_axis_y_=scroll_axis_=0;
        auto initial=page_.edit_password?std::string{}:page_.edit_value;
        auto title=page_.edit_password?std::string("Password"):page_.edit_label.empty()?std::string("Text"):page_.edit_label;
        with_frozen_page([this,token,initial=std::move(initial),title=std::move(title)] {
            shell_->emplace_overlay<app::text_entry_overlay>(title,initial,
                [this,token](std::string text) {finish_browser_edit(token,true,std::move(text));},
                [this,token] {finish_browser_edit(token,false,{});});
        });
    }
    void finish_browser_edit(std::uint64_t token,bool accepted,std::string text) {
        using namespace openxmb::integrations;
        const auto result=browser_view_command(browser_,"edit",nlohmann::json{{"token",token},{"accepted",accepted},{"text",std::move(text)}}.dump());
        message_=result.message;
        static_cast<void>(browser_view_command(browser_,"show"));
        browser_editing_=false;browser_controlling_=true;primary_down_=false;
    }
    // The page is a native surface that always paints above the Vulkan frame, so
    // an overlay opened while it is visible would be covered by it. Capture the
    // page, start drawing that still image, hide the surface, and only then
    // open the overlay (`open` may be empty). The page stays on screen throughout.
    void with_frozen_page(std::function<void()> open) {
        using namespace openxmb::integrations;
        if(!browser_.embedded_view||browser_.process_id<=0) {if(open) open();return;}
        freeze_open_=std::move(open);
        const auto now=std::chrono::steady_clock::now();
        auto step=browser_freeze_.begin(page_.snapshot_token,now);
        if(step==BrowserFreeze::Step::wait) {
            if(browser_view_command(browser_,"freeze")) page_updated_={};
            else {browser_freeze_.release(now);step=BrowserFreeze::Step::proceed;}
        }
        if(step==BrowserFreeze::Step::proceed) complete_freeze();
    }
    void complete_freeze() {
        using namespace openxmb::integrations;
        static_cast<void>(browser_view_command(browser_,"hide"));
        static_cast<void>(browser_input(browser_,{BrowserControl::return_to_shell}));
        auto open=std::move(freeze_open_);freeze_open_={};
        if(open) open();
    }
    void service_freeze(std::chrono::steady_clock::time_point now) {
        using Step=openxmb::integrations::BrowserFreeze::Step;
        if(browser_freeze_.capturing()) {
            const bool newer=page_.snapshot_token!=browser_freeze_.token();
            const bool settled=newer&&(!page_.snapshot_ok||snapshot_loaded_token_==page_.snapshot_token||snapshot_failed_token_==page_.snapshot_token);
            if(browser_freeze_.poll(page_.snapshot_token,settled,now)==Step::proceed) complete_freeze();
        } else if(browser_freeze_.frozen()&&!browser_editing_&&!browser_options_open_&&!browser_info_&&!freeze_open_) {
            // Whoever closed the overlay has asked the surface to show again.
            browser_freeze_.release(now);
        }
    }
    // Decode and upload each new page snapshot; the previous one is kept until
    // the new one is ready so a stale image is never mistaken for a fresh one.
    void update_snapshot(app::shell* shell) {
        namespace photos=openxmb::photos;
        if(snapshot_decode_.valid()&&snapshot_decode_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto decoded=snapshot_decode_.get();
                if(decoded.bitmap.width<=0||decoded.bitmap.height<=0) throw std::runtime_error("empty snapshot");
                auto pixels=std::make_shared<photos::Bitmap>(std::move(decoded.bitmap));
                snapshot_incoming_=std::make_shared<auroreengine::texture>(loader_->make_texture(pixels->width,pixels->height));
                snapshot_incoming_token_=decoded.token;
                snapshot_upload_=loader_->loadTexture(snapshot_incoming_.get(),auroreengine::LoaderFunction{
                    [pixels](std::uint8_t* destination,std::size_t capacity) {
                        if(pixels->rgba.size()>capacity) throw std::runtime_error("Snapshot exceeds texture upload limit");
                        std::memcpy(destination,pixels->rgba.data(),pixels->rgba.size());
                    }});
            } catch(const std::exception&) {snapshot_failed_token_=snapshot_requested_token_;}
        }
        if(snapshot_upload_.valid()&&snapshot_upload_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                snapshot_upload_.get();
                if(snapshot_incoming_&&snapshot_incoming_->loaded.load(std::memory_order_acquire)) {
                    if(snapshot_texture_) shell->get_window()->waitIdle();
                    snapshot_texture_=std::move(snapshot_incoming_);
                    snapshot_loaded_token_=snapshot_incoming_token_;snapshot_ready_=true;
                } else snapshot_failed_token_=snapshot_incoming_token_;
            } catch(const std::exception&) {snapshot_failed_token_=snapshot_incoming_token_;}
            snapshot_incoming_.reset();
        }
        if(page_.snapshot_ok&&page_.snapshot_token!=0&&page_.snapshot_token!=snapshot_requested_token_&&
           !snapshot_decode_.valid()&&!snapshot_upload_.valid()) {
            const auto path=openxmb::integrations::browser_snapshot_path(browser_);
            const auto token=snapshot_requested_token_=page_.snapshot_token;
            snapshot_decode_=std::async(std::launch::async,[path,token] {
                return decoded_snapshot{token,photos::load_bitmap(path)};
            });
        }
    }
    void dismiss_browser_edit_request() {
        if(!page_.edit_requested) return;
        browser_edit_token_=page_.edit_token;
        static_cast<void>(openxmb::integrations::browser_view_command(browser_,"edit",nlohmann::json{{"token",page_.edit_token},{"accepted",false}}.dump()));
    }
    void browser_text(bool address) {
        using namespace openxmb::integrations;
        if (!shell_ || browser_.process_id <= 0 || !browser_.dedicated_window) { message_ = "Open a dedicated browser window first."; return; }
        if(browser_.embedded_view) {
            if(!address&&page_.edit_requested) {browser_editable();return;}
            if(address) dismiss_browser_edit_request();
            browser_editing_=true;browser_controlling_=false;
            auto initial=address?(page_.url.empty()?preferences_.browser_url:page_.url):std::string{};
            with_frozen_page([this,address,initial=std::move(initial)] {
                shell_->emplace_overlay<app::text_entry_overlay>(address?"Address":"Text",initial,
                    [this,address](std::string value) {
                        if(address) value=browser_address_url(value,browser_preference("browser.search","duckduckgo"));
                        const auto result=openxmb::integrations::browser_view_command(browser_,address?"navigate":"text",value);message_=result.message;
                        if(address&&result) preferences_.browser_url=value;
                        if(!result) static_cast<void>(openxmb::integrations::browser_view_command(browser_,"show"));browser_editing_=false;browser_controlling_=true;
                    },[this] {static_cast<void>(openxmb::integrations::browser_view_command(browser_,"show"));browser_editing_=false;browser_controlling_=true;});
            });
            return;
        }
        const auto returned = browser_input(browser_, {BrowserControl::return_to_shell});
        if (!returned) { message_ = returned.message; return; }
        browser_controlling_ = false; pointer_axis_x_ = pointer_axis_y_ = scroll_axis_ = 0;
        edit(address ? "Browser address" : "Text for the focused browser field", address ? preferences_.browser_url : std::string{}, [this, address](std::string value) {
            if (address) {
                const auto valid = validate_browser_url(value);
                if (!valid) { message_ = valid.message; return; }
                const auto selected = browser_input(browser_, {BrowserControl::address_bar});
                if (!selected) { message_ = selected.message; return; }
                preferences_.browser_url = value; persist();
            }
            const auto typed = browser_input(browser_, {BrowserControl::text, 0, 0, std::move(value)});
            message_ = typed.message;
            if (typed) {
                if (address) message_ = browser_input(browser_, {BrowserControl::confirm}).message;
                browser_controlling_ = true;
            }
        });
    }
    void persist() {
        const auto saved = openxmb::integrations::save_preferences(preferences_);
        message_ = saved.message; rebuild_rows();
    }
    void edit(std::string title, std::string value, std::function<void(std::string)> accept) {
        shell_->push_overlay(std::make_unique<app::text_entry_overlay>(std::move(title), std::move(value), [this, accept = std::move(accept)](std::string changed) {
            accept(std::move(changed)); rebuild_rows();
        }));
    }
    void rebuild_rows() {}
    std::string section_, message_;
    openxmb::integrations::Preferences preferences_;
    openxmb::integrations::BrowserSession browser_;
    app::shell* shell_{};
    bool browser_controlling_{},background_input_{},primary_down_{},browser_started_{},browser_editing_{},previous_blur_{},browser_blur_saved_{},browser_options_open_{},browser_info_{},browser_close_requested_{};
    std::size_t browser_option_{};
    std::uint64_t browser_edit_token_{};
    app::media_icons browser_icons_;
    std::string browser_settings_signature_,browser_clear_token_;
    struct decoded_snapshot {std::uint64_t token{};openxmb::photos::Bitmap bitmap;};
    auroreengine::resource_loader* loader_{};
    openxmb::integrations::BrowserFreeze browser_freeze_;
    std::function<void()> freeze_open_;
    std::shared_ptr<auroreengine::texture> snapshot_texture_,snapshot_incoming_;
    std::future<decoded_snapshot> snapshot_decode_;
    std::future<void> snapshot_upload_;
    std::uint64_t snapshot_loaded_token_{},snapshot_requested_token_{},snapshot_failed_token_{},snapshot_incoming_token_{};
    bool snapshot_ready_{};
    openxmb::integrations::BrowserPage page_;
    std::chrono::steady_clock::time_point page_updated_{};
    double pointer_x_{0.5}, pointer_y_{0.5}, pointer_axis_x_{}, pointer_axis_y_{}, scroll_axis_{};
    std::chrono::steady_clock::time_point input_updated_{std::chrono::steady_clock::now()}, scrolled_{};
};
} // namespace programs
