module;
#include "openxmb/desktop/async_job.hpp"
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/remote_play.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "../../localization/shell_locale.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:remote_play;
import :component;
import :main;
import :xmb_presentation;
import :dialog_chrome;
import :message_overlay;
import :choice_overlay;
import :text_entry;
import auroreengine;
import glm;
import openxmb.config;
import openxmb.utils;

namespace app {
namespace remote_play_ui {
std::string tr(std::string_view key) {
  return ::openxmb::localization::shell_locale::translate(key);
}
std::filesystem::path icon_path() {
  return config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_remoteplay.png");
}
} // namespace remote_play_ui

// Authentic PS3 Remote Play overlay (Network -> Remote Play):
// - Offers one-click Moonlight download & install from GitHub Releases when absent
// - Lists saved/discovered Remote Play hosts (Paired / Not paired)
// - Runs `moonlight pair <host>` and displays the live 4-digit PIN in PS3 format
// - Lists paired host apps (`moonlight list <host>`) and launches streams as
//   full OpenXMB game sessions (gameboot, focus handoff, In-Game XMB, Quit Game)
export class remote_play_overlay final : public component, public action_receiver {
public:
  enum class View { install_prompt, installing, hosts, pairing, loading_apps, apps };

  struct PreviewSpec {
    View view{View::hosts};
    std::vector<openxmb::desktop::remote_play::RemoteHost> hosts;
    std::string active_host_name;
    std::string pin;
    std::string stage;
    double fraction{-1.0};
    std::uint64_t downloaded{}, total{};
    std::vector<std::string> apps;
  };

  explicit remote_play_overlay(auroreengine::resource_loader&) {
    namespace rp = openxmb::desktop::remote_play;
    moonlight_ = rp::detect_moonlight();
    if(auto fixture = rp::load_fixture_hosts_from_env()) {
      hosts_ = std::move(*fixture);
      view_ = View::hosts;
      return;
    }
    hosts_ = rp::load_saved_hosts(rp::default_hosts_store_path());
    if(!moonlight_.installed) {
      view_ = View::install_prompt;
    } else {
      view_ = View::hosts;
    }
  }

  explicit remote_play_overlay(PreviewSpec spec)
      : preview_(true), view_(spec.view), hosts_(std::move(spec.hosts)),
        active_host_name_(std::move(spec.active_host_name)),
        pin_(std::move(spec.pin)), stage_(std::move(spec.stage)),
        downloaded_(spec.downloaded), total_(spec.total), fraction_(spec.fraction),
        apps_(std::move(spec.apps)) {
    moonlight_.installed = (view_ != View::install_prompt && view_ != View::installing);
  }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  float fade_zoom() const override { return 1.0F; }

  result tick(shell* host) override {
    host_ = host;
    if(preview_) return result::success;
    if(closing_) return result::close;

    if(view_ == View::installing) {
      {
        std::lock_guard lock(transfer_->mutex);
        stage_ = transfer_->stage;
        downloaded_ = transfer_->downloaded;
        total_ = transfer_->total;
        fraction_ = transfer_->fraction;
      }
      if(install_job_.ready()) {
        try {
          const auto installed = install_job_.get();
          if(installed.ok) {
            moonlight_.installed = true;
            moonlight_.executable = installed.executable;
            view_ = View::hosts;
            auto* done = host->emplace_overlay<message_overlay>(
                remote_play_ui::tr("Remote Play"),
                remote_play_ui::tr("Download and installation complete.\nAdd a host PC running Sunshine to start Remote Play."),
                std::vector<std::string>{remote_play_ui::tr("OK")});
            done->set_icon(remote_play_ui::icon_path());
          } else {
            view_ = View::install_prompt;
            auto* err = host->emplace_overlay<message_overlay>(
                remote_play_ui::tr("Remote Play"), installed.error,
                std::vector<std::string>{remote_play_ui::tr("OK")});
            err->set_icon(remote_play_ui::icon_path());
          }
        } catch(...) {
          view_ = View::install_prompt;
        }
      }
    } else if(view_ == View::pairing) {
      {
        std::lock_guard lock(pair_state_->mutex);
        pin_ = pair_state_->pin;
      }
      if(pair_job_.ready()) {
        try {
          const auto res = pair_job_.get();
          if(res.ok) {
            if(active_host_index_ < hosts_.size()) {
              hosts_[active_host_index_].paired = true;
              hosts_[active_host_index_].online = true;
              static_cast<void>(openxmb::desktop::remote_play::save_hosts(
                  openxmb::desktop::remote_play::default_hosts_store_path(), hosts_));
            }
            view_ = View::hosts;
            auto* ok = host->emplace_overlay<message_overlay>(
                remote_play_ui::tr("Remote Play"),
                remote_play_ui::tr("Registration completed."),
                std::vector<std::string>{remote_play_ui::tr("OK")});
            ok->set_icon(remote_play_ui::icon_path());
          } else {
            view_ = View::hosts;
            auto* err = host->emplace_overlay<message_overlay>(
                remote_play_ui::tr("Remote Play"), res.message,
                std::vector<std::string>{remote_play_ui::tr("OK")});
            err->set_icon(remote_play_ui::icon_path());
          }
        } catch(...) {
          view_ = View::hosts;
        }
      }
    } else if(view_ == View::loading_apps) {
      if(apps_job_.ready()) {
        try {
          const auto res = apps_job_.get();
          if(res.ok) {
            apps_ = res.apps;
            app_cursor_ = 0;
            if(active_host_index_ < hosts_.size()) {
              hosts_[active_host_index_].paired = true;
              hosts_[active_host_index_].online = true;
              hosts_[active_host_index_].apps = apps_;
              static_cast<void>(openxmb::desktop::remote_play::save_hosts(
                  openxmb::desktop::remote_play::default_hosts_store_path(), hosts_));
            }
            view_ = View::apps;
          } else if(res.unpaired && active_host_index_ < hosts_.size()) {
            hosts_[active_host_index_].paired = false;
            start_pairing(active_host_index_);
          } else {
            view_ = View::hosts;
            auto* err = host->emplace_overlay<message_overlay>(
                remote_play_ui::tr("Remote Play"),
                res.error.empty() ? remote_play_ui::tr("Could not retrieve applications from the host.") : res.error,
                std::vector<std::string>{remote_play_ui::tr("OK")});
            err->set_icon(remote_play_ui::icon_path());
          }
        } catch(...) {
          view_ = View::hosts;
        }
      }
    }
    return result::success;
  }

  result on_action(action input) override {
    if(preview_) {
      if(input == action::cancel) { closing_ = true; return result::close; }
      return result::success;
    }

    if(view_ == View::install_prompt) {
      if(input == action::left || input == action::right) {
        prompt_choice_ = 1 - prompt_choice_;
        return result::success;
      }
      if(input == action::cancel) {
        closing_ = true;
        return result::close;
      }
      if(input == action::ok) {
        if(prompt_choice_ == 0) start_moonlight_install();
        else { closing_ = true; return result::close; }
        return result::success;
      }
      return result::unsupported;
    }

    if(view_ == View::installing) {
      if(input == action::cancel) {
        install_job_.cancel();
        view_ = View::install_prompt;
        return result::success;
      }
      return result::success;
    }

    if(view_ == View::pairing) {
      if(input == action::cancel) {
        pair_job_.cancel();
        view_ = View::hosts;
        return result::success;
      }
      return result::success;
    }

    if(view_ == View::loading_apps) {
      if(input == action::cancel) {
        apps_job_.cancel();
        view_ = View::hosts;
        return result::success;
      }
      return result::success;
    }

    if(view_ == View::apps) {
      if(input == action::cancel) {
        view_ = View::hosts;
        return result::success;
      }
      if(apps_.empty()) return result::success;
      if(input == action::up && app_cursor_ > 0) { --app_cursor_; return result::success; }
      if(input == action::down && app_cursor_ + 1 < apps_.size()) { ++app_cursor_; return result::success; }
      if(input == action::ok) {
        launch_stream(apps_[app_cursor_]);
        return result::success;
      }
      return result::unsupported;
    }

    // View::hosts: rows = [hosts...] + ["Add Host"]
    const std::size_t total_rows = hosts_.size() + 1;
    if(input == action::cancel) {
      closing_ = true;
      return result::close;
    }
    if(input == action::up && host_cursor_ > 0) { --host_cursor_; return result::success; }
    if(input == action::down && host_cursor_ + 1 < total_rows) { ++host_cursor_; return result::success; }
    if(input == action::ok) {
      if(host_cursor_ == hosts_.size()) {
        prompt_add_host();
        return result::success;
      }
      const auto& h = hosts_[host_cursor_];
      if(!h.paired) start_pairing(host_cursor_);
      else start_loading_apps(host_cursor_);
      return result::success;
    }
    if(input == action::options && host_cursor_ < hosts_.size() && host_) {
      const std::size_t idx = host_cursor_;
      const bool paired = hosts_[idx].paired;
      std::vector<std::string> opts{
          paired ? remote_play_ui::tr("Connect") : remote_play_ui::tr("Pair Device"),
          remote_play_ui::tr("Refresh"),
          remote_play_ui::tr("Delete"),
      };
      host_->emplace_overlay<choice_overlay>(std::move(opts), 0, [this, idx](unsigned choice) {
        if(idx >= hosts_.size()) return;
        if(choice == 0) {
          if(hosts_[idx].paired) start_loading_apps(idx);
          else start_pairing(idx);
        } else if(choice == 1) {
          start_loading_apps(idx);
        } else if(choice == 2) {
          hosts_.erase(hosts_.begin() + static_cast<std::ptrdiff_t>(idx));
          if(host_cursor_ >= hosts_.size() && host_cursor_ > 0) --host_cursor_;
          static_cast<void>(openxmb::desktop::remote_play::save_hosts(
              openxmb::desktop::remote_play::default_hosts_store_path(), hosts_));
        }
      });
      return result::success;
    }
    return result::unsupported;
  }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    const xmb_canvas c(renderer);
    c.rect(0, 0, 1920, 1080, {0, 0, 0, 0.24F});
    dialog_chrome::divider_frame(c, 1.0F);
    c.text(remote_play_ui::tr("Remote Play"), 180, 171, 35);

    if(view_ == View::install_prompt) {
      c.text(remote_play_ui::tr("Moonlight is required for Remote Play"), 960, 405, 32, {1, 1, 1, 1}, 0.0F, true);
      c.text(remote_play_ui::tr("To use this feature, you must download and install Moonlight."), 960, 470, 26, {1, 1, 1, 0.88F}, 0.0F, true);
      c.text(remote_play_ui::tr("Do you want to download it now?"), 960, 515, 26, {1, 1, 1, 0.88F}, 0.0F, true);

      const std::array<std::string, 2> labels{remote_play_ui::tr("Download"), remote_play_ui::tr("Cancel")};
      for(std::size_t i = 0; i < 2; ++i) {
        const float bx = i == 0 ? 840.0F : 1080.0F;
        const bool sel = (prompt_choice_ == i);
        if(sel) c.rect(bx - 96, 588, 192, 46, {1, 1, 1, 0.22F}, 23);
        c.text(labels[i], bx, 620, 27, {1, 1, 1, sel ? 1.0F : 0.72F}, sel ? 0.5F : 0.0F, true);
      }
      host->render_message_footer(renderer, std::array{
          std::pair{action::ok, remote_play_ui::tr("Enter")},
          std::pair{action::cancel, remote_play_ui::tr("Back")}}, 1.0F);
      return;
    }

    if(view_ == View::installing) {
      c.text(remote_play_ui::tr("Moonlight Remote Play"), 960, 412, 30, {1, 1, 1, 1}, 0.0F, true);
      std::optional<float> amount;
      std::string detail;
      if(fraction_ >= 0.0) amount = static_cast<float>(std::clamp(fraction_, 0.0, 1.0));
      else if(total_ > 0) amount = static_cast<float>(downloaded_) / static_cast<float>(total_);
      if(total_ > 0) {
        detail = std::to_string(downloaded_ / 1048576) + " / " + std::to_string((total_ + 1048575) / 1048576) + " MB";
      }
      dialog_chrome::progress_block(c, remote_play_ui::tr(stage_.empty() ? "Downloading Moonlight..." : stage_), amount, detail, 1.0F);
      c.text(remote_play_ui::tr("Please wait..."), 960, 700, 24, {1, 1, 1, 0.78F}, 0.0F, true);
      host->render_message_footer(renderer, std::array{std::pair{action::cancel, remote_play_ui::tr("Cancel")}}, 1.0F);
      return;
    }

    if(view_ == View::pairing) {
      const std::string heading = remote_play_ui::tr("Register Device") + (active_host_name_.empty() ? "" : (" — " + active_host_name_));
      c.text(heading, 960, 390, 30, {1, 1, 1, 1}, 0.0F, true);
      if(pin_.empty()) {
        dialog_chrome::progress_block(c, remote_play_ui::tr("Connecting to host..."), std::nullopt, {}, 1.0F);
      } else {
        c.text(remote_play_ui::tr("Enter the following number on the host PC:"), 960, 470, 26, {1, 1, 1, 0.90F}, 0.0F, true);
        c.rect(810, 515, 300, 96, {1, 1, 1, 0.14F}, 10);
        c.text(pin_, 960, 582, 58, {1, 1, 1, 1}, 0.6F, true);
        c.text(remote_play_ui::tr("Waiting for host confirmation..."), 960, 675, 24, {1, 1, 1, 0.78F}, 0.0F, true);
      }
      host->render_message_footer(renderer, std::array{std::pair{action::cancel, remote_play_ui::tr("Cancel")}}, 1.0F);
      return;
    }

    if(view_ == View::loading_apps) {
      c.text(active_host_name_, 960, 412, 30, {1, 1, 1, 1}, 0.0F, true);
      dialog_chrome::progress_block(c, remote_play_ui::tr("Loading applications..."), std::nullopt, {}, 1.0F);
      host->render_message_footer(renderer, std::array{std::pair{action::cancel, remote_play_ui::tr("Cancel")}}, 1.0F);
      return;
    }

    if(view_ == View::apps) {
      c.text(active_host_name_ + " — " + remote_play_ui::tr("Applications"), 240, 275, 28, {1, 1, 1, 0.92F});
      if(apps_.empty()) {
        c.text(remote_play_ui::tr("No applications found on this host."), 960, 520, 26, {1, 1, 1, 0.78F}, 0.0F, true);
      } else {
        const float start_y = 335.0F;
        const float row_h = 74.0F;
        const std::size_t max_vis = 7;
        const std::size_t first = app_cursor_ >= max_vis ? (app_cursor_ - max_vis + 1) : 0;
        for(std::size_t i = first; i < std::min(apps_.size(), first + max_vis); ++i) {
          const float y = start_y + static_cast<float>(i - first) * row_h;
          const bool sel = (i == app_cursor_);
          if(sel) c.rect(220, y - 42, 1480, 62, {1, 1, 1, 0.14F}, 6);
          c.text(apps_[i], 260, y, 28, {1, 1, 1, sel ? 1.0F : 0.78F}, sel ? 0.4F : 0.0F);
          c.text(remote_play_ui::tr("Stream via Moonlight"), 1430, y, 22, {1, 1, 1, sel ? 0.85F : 0.50F}, 0.0F, false);
        }
      }
      host->render_message_footer(renderer, std::array{
          std::pair{action::ok, remote_play_ui::tr("Start")},
          std::pair{action::cancel, remote_play_ui::tr("Back")}}, 1.0F);
      return;
    }

    // View::hosts
    c.text(remote_play_ui::tr("Select a host PC to connect via Moonlight"), 240, 275, 26, {1, 1, 1, 0.86F});
    const float start_y = 345.0F;
    const float row_h = 84.0F;
    const std::size_t total_rows = hosts_.size() + 1;
    const std::size_t max_vis = 6;
    const std::size_t first = host_cursor_ >= max_vis ? (host_cursor_ - max_vis + 1) : 0;
    for(std::size_t i = first; i < std::min(total_rows, first + max_vis); ++i) {
      const float y = start_y + static_cast<float>(i - first) * row_h;
      const bool sel = (i == host_cursor_);
      if(sel) c.rect(220, y - 46, 1480, 72, {1, 1, 1, 0.14F}, 6);
      if(i < hosts_.size()) {
        const auto& h = hosts_[i];
        c.text(h.name, 260, y - 4, 28, {1, 1, 1, sel ? 1.0F : 0.82F}, sel ? 0.4F : 0.0F);
        const std::string status = h.paired ? remote_play_ui::tr("Paired") : remote_play_ui::tr("Not paired");
        c.text(h.address + "  •  " + status, 260, y + 22, 21, {1, 1, 1, sel ? 0.85F : 0.58F});
      } else {
        c.text("+  " + remote_play_ui::tr("Add Host PC"), 260, y + 6, 28, {1, 1, 1, sel ? 1.0F : 0.80F}, sel ? 0.4F : 0.0F);
      }
    }
    host->render_message_footer(renderer, std::array{
        std::pair{action::ok, remote_play_ui::tr("Enter")},
        std::pair{action::options, remote_play_ui::tr("Options")},
        std::pair{action::cancel, remote_play_ui::tr("Back")}}, 1.0F);
  }

private:
  void start_moonlight_install() {
    view_ = View::installing;
    stage_ = "Checking Moonlight releases...";
    const auto transfer = transfer_;
    const auto managed_root = openxmb::integrations::user_data_directory() / "tools" / "moonlight";
    install_job_.start([managed_root, transfer](std::stop_token stop) {
      using namespace openxmb::desktop;
      HttpTransport transport = [stop](const HttpRequest& req) {
        HttpRequest r = req;
        r.progress = [stop, prev = req.progress](std::uint64_t d, std::uint64_t t) {
          return !stop.stop_requested() && (!prev || prev(d, t));
        };
        return http_get(r);
      };
      std::string err;
      const auto rel = remote_play::fetch_moonlight_release(
          remote_play::current_moonlight_platform(), remote_play::current_moonlight_arch(), transport, err);
      if(!rel) return remote_play::MoonlightInstallResult{false, {}, err};
      return remote_play::install_moonlight(managed_root, *rel, transport,
          [transfer, stop](std::string_view stage, std::uint64_t done, std::uint64_t total) {
            if(stop.stop_requested()) return false;
            std::lock_guard lock(transfer->mutex);
            transfer->stage = std::string(stage);
            transfer->downloaded = done;
            transfer->total = total;
            transfer->fraction = total > 0 ? static_cast<double>(done) / static_cast<double>(total) : -1.0;
            return true;
          });
    });
  }

  void prompt_add_host() {
    if(!host_) return;
    host_->emplace_overlay<text_entry_overlay>(
        remote_play_ui::tr("Host IP Address or Hostname"), "",
        [this](const std::string& addr) {
          if(addr.empty()) return;
          openxmb::desktop::remote_play::RemoteHost h;
          h.id = addr;
          h.name = addr;
          h.address = addr;
          h.paired = false;
          hosts_.push_back(std::move(h));
          host_cursor_ = hosts_.size() - 1;
          static_cast<void>(openxmb::desktop::remote_play::save_hosts(
              openxmb::desktop::remote_play::default_hosts_store_path(), hosts_));
          start_pairing(host_cursor_);
        });
  }

  void start_pairing(std::size_t idx) {
    if(idx >= hosts_.size()) return;
    active_host_index_ = idx;
    active_host_name_ = hosts_[idx].name;
    pin_.clear();
    {
      std::lock_guard lock(pair_state_->mutex);
      pair_state_->pin.clear();
    }
    view_ = View::pairing;
    const auto exe = moonlight_.executable;
    const auto addr = hosts_[idx].address;
    const auto state = pair_state_;
    pair_job_.start([exe, addr, state](std::stop_token stop) {
      return openxmb::desktop::remote_play::pair_moonlight_host(
          exe, addr,
          [state](const std::string& p) {
            std::lock_guard lock(state->mutex);
            state->pin = p;
          },
          [stop]() { return stop.stop_requested(); });
    });
  }

  void start_loading_apps(std::size_t idx) {
    if(idx >= hosts_.size()) return;
    active_host_index_ = idx;
    active_host_name_ = hosts_[idx].name;
    view_ = View::loading_apps;
    const auto exe = moonlight_.executable;
    const auto addr = hosts_[idx].address;
    apps_job_.start([exe, addr](std::stop_token) {
      return openxmb::desktop::remote_play::list_moonlight_apps(exe, addr);
    });
  }

  void launch_stream(const std::string& app_name) {
    if(!host_ || active_host_index_ >= hosts_.size() || !moonlight_.installed) return;
    namespace rp = openxmb::desktop::remote_play;
    const auto settings = rp::stream_settings_from_preferences(
        [](const std::string& k, const std::string& def) { return config::CONFIG.preference(k, def); });
    openxmb::desktop::Game stream_game;
    stream_game.id = "remoteplay:" + hosts_[active_host_index_].address + ":" + app_name;
    stream_game.title = app_name;
    stream_game.platform = "Remote Play";
    stream_game.runner = "custom";
    stream_game.executable = moonlight_.executable;
    stream_game.working_directory = moonlight_.executable.parent_path();
    stream_game.arguments = rp::build_moonlight_stream_args(hosts_[active_host_index_].address, app_name, settings);
    closing_ = true;
    static_cast<void>(host_->launch_game(stream_game));
  }

  struct Transfer {
    std::mutex mutex;
    std::string stage;
    std::uint64_t downloaded{}, total{};
    double fraction{-1.0};
  };
  struct PairState {
    std::mutex mutex;
    std::string pin;
  };

  shell* host_{};
  bool preview_{};
  bool closing_{};
  View view_{View::hosts};
  std::size_t prompt_choice_{0};
  std::size_t host_cursor_{0};
  std::size_t app_cursor_{0};
  std::size_t active_host_index_{0};
  openxmb::desktop::remote_play::MoonlightStatus moonlight_;
  std::vector<openxmb::desktop::remote_play::RemoteHost> hosts_;
  std::string active_host_name_;
  std::string pin_;
  std::string stage_;
  std::uint64_t downloaded_{}, total_{};
  double fraction_{-1.0};
  std::vector<std::string> apps_;
  std::shared_ptr<Transfer> transfer_ = std::make_shared<Transfer>();
  std::shared_ptr<PairState> pair_state_ = std::make_shared<PairState>();
  openxmb::desktop::AsyncJob<openxmb::desktop::remote_play::MoonlightInstallResult> install_job_;
  openxmb::desktop::AsyncJob<openxmb::desktop::remote_play::PairResult> pair_job_;
  openxmb::desktop::AsyncJob<openxmb::desktop::remote_play::AppListResult> apps_job_;
};

} // namespace app
