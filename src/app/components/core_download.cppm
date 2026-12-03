module;
#include "openxmb/desktop/async_job.hpp"
#include "openxmb/desktop/libretro_cores.hpp"
#include "../../localization/shell_locale.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:core_download;
import :component;
import :main;
import :xmb_presentation;
import :dialog_chrome;
import :message_overlay;
import auroreengine;
import glm;
import openxmb.utils;

namespace app {
namespace core_download_text {
inline std::string tr(std::string_view value) {return openxmb::localization::shell_locale::translate(value);}
// Progress stages arrive as "Downloading name (1/2)": only the leading word is translated.
inline std::string stage(std::string_view value) {
  const auto space=value.find(' ');
  return space==std::string_view::npos?tr(value):tr(value.substr(0,space))+std::string(value.substr(space));
}
} // namespace core_download_text
// Downloads (or refreshes) libretro cores into OpenXMB's own cores folder. It
// only ever starts from an explicit user choice, runs off the render thread and
// can be canceled; the previously installed copy survives any failure.
export class core_download final : public component, public action_receiver {
  struct Transfer {
    std::mutex mutex;
    std::string stage{"Preparing"};
    std::uint64_t downloaded{},total{};
  };
  std::shared_ptr<Transfer> transfer_=std::make_shared<Transfer>();
  openxmb::desktop::AsyncJob<openxmb::desktop::CoreBatchResult> job_;
  std::string stage_{"Preparing"};
  std::uint64_t downloaded_{},total_{};
  bool cancelled_{};
public:
  explicit core_download(std::vector<std::string> names) {
    const auto transfer=transfer_;
    job_.start([names=std::move(names),transfer](std::stop_token stop) {
      using namespace openxmb::desktop;
      const HttpTransport transport=[stop](HttpRequest request) {
        request.progress=[stop,previous=request.progress](std::uint64_t done,std::uint64_t total) {
          return !stop.stop_requested() && (!previous || previous(done,total));
        };
        return http_get(request);
      };
      return install_libretro_cores(managed_libretro_core_directory(),names,host_core_target(),transport,
        [transfer,stop](std::string_view stage,std::uint64_t done,std::uint64_t total) {
          if(stop.stop_requested())return false;
          std::lock_guard lock(transfer->mutex);transfer->stage=std::string(stage);transfer->downloaded=done;transfer->total=total;return true;
        });
    });
  }
  bool is_opaque() const override {return true;}
  bool do_fade_in() const override {return true;}
  bool do_fade_out() const override {return true;}
  float fade_zoom() const override {return 1.0F;}
  result tick(shell* host) override {
    if(cancelled_)return result::close;
    {std::lock_guard lock(transfer_->mutex);stage_=transfer_->stage;downloaded_=transfer_->downloaded;total_=transfer_->total;}
    if(job_.ready()) {
      try {
        const auto batch=job_.get();
        if(batch.cancelled)return result::close;
        std::string text;
        for(const auto& core:batch.done) {
          const auto& name=core.title.empty()?core.name:core.title;
          text+=(text.empty()?"":"\n")+std::vformat(core_download_text::tr("{} is ready."),std::make_format_args(name));
        }
        for(const auto& core:batch.failed)text+=(text.empty()?"":"\n")+(core.name.empty()?std::string("Core"):core.name)+": "+core_download_text::tr(core.error);
        if(batch.failed.empty())text+="\n"+core_download_text::tr("Choose the game again to start it.");
        host->queue_menu_reload();
        host->emplace_overlay<message_overlay>("Libretro Cores",text,std::vector<std::string>{"OK"});
      } catch(...) {host->emplace_overlay<message_overlay>("Libretro Cores","The download could not finish. Installed cores have been preserved.",std::vector<std::string>{"OK"});}
      return result::close;
    }
    return result::success;
  }
  result on_action(action input) override {
    if(input==action::cancel) {job_.cancel();cancelled_=true;return result::success;}
    return result::success;
  }
  void render(auroreengine::gui_renderer& renderer,shell* host) override {
    const xmb_canvas c(renderer);
    c.rect(0,0,1920,1080,{0,0,0,0.2F});dialog_chrome::divider_frame(c,1);
    c.text(core_download_text::tr("Libretro Cores"),180,171,35);
    c.text(core_download_text::tr("Downloading from the libretro buildbot"),960,420,32,{1,1,1,1},0,true);
    c.text(core_download_text::stage(stage_),960,485,25,{1,1,1,0.85F},0,true);
    c.rect(560,555,800,10,{0.15F,0.15F,0.15F,1},4);
    if(total_) {
      const auto amount=std::clamp(static_cast<float>(downloaded_)/static_cast<float>(total_),0.0F,1.0F);
      if(amount>0)c.rect(560,555,800*amount,10,{0.94F,0.94F,0.94F,1},4);
      const auto text=std::to_string(downloaded_/1048576)+" / "+std::to_string((total_+1048575)/1048576)+" MB";
      c.text(text,960,613,22,{1,1,1,0.72F},0,true);
    } else {
      const auto now=std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch()).count();
      const auto position=0.5F+0.5F*std::sin(now*2.0F);
      c.rect(560+position*640,555,160,10,{0.9F,0.9F,0.9F,1},4);
    }
    host->render_message_footer(renderer,std::array{std::pair{action::cancel,core_download_text::tr("Cancel")}},1);
  }
};
} // namespace app
