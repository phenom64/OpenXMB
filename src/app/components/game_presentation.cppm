module;
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/preview_audio.hpp"
#include "openxmb/music/player.hpp"
#if OPENXMB_ENABLE_VIDEO_PLAYER
#include "openxmb/video_worker.hpp"
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

export module openxmb.app:game_presentation;
import auroreengine;
import glm;
#if OPENXMB_ENABLE_VIDEO_PLAYER
import openxmb.render;
#endif

namespace app {
namespace desktop = openxmb::desktop;
namespace fs = std::filesystem;
export class game_presentation {
private:
  auroreengine::resource_loader &loader;
  auroreengine::window *window{};
  std::shared_ptr<const desktop::Game> selected;
  std::string selection_key;
  std::chrono::steady_clock::time_point selected_at{};
  std::shared_ptr<auroreengine::texture> background;
  std::future<void> background_ready;
  std::shared_ptr<auroreengine::texture> loading_background, next_background;
  fs::path background_path, loading_path, next_path, attempted_path;
  float background_opacity{};
  std::chrono::steady_clock::time_point faded_at{std::chrono::steady_clock::now()};
  desktop::PreviewAudio audio;
  bool started{}, owns_duck{};
#if OPENXMB_ENABLE_VIDEO_PLAYER
  openxmb::video::worker movie;
  std::optional<openxmb::video::frame> pending;
  // Frames arrive as YUV planes and convert on the GPU; the menu shows the
  // movie as an ordinary texture, so each converted frame is copied into it.
  std::unique_ptr<render::video_texture> movie_surface;
  std::unique_ptr<auroreengine::texture> movie_texture;
  bool movie_current{};
  double movie_aspect{16.0 / 9.0};
#endif
public:
  explicit game_presentation(auroreengine::resource_loader &value)
      : loader(value) {}
  ~game_presentation() {
    stop();
    if (background_ready.valid()) background_ready.wait();
    try { wait_gpu(); } catch (...) {}
  }
  void wait_gpu() {
    if (window) window->waitIdle(); else loader.wait_idle();
  }
  void duck(bool enabled) {
    if (enabled) { openxmb::music::service().set_external_duck(true); owns_duck = true; }
    else if (owns_duck) { openxmb::music::service().set_external_duck(false); owns_duck = false; }
  }
  void stop() {
    audio.stop(); duck(false);
#if OPENXMB_ENABLE_VIDEO_PLAYER
    movie.set_path({}); pending.reset(); movie_current = false;
#endif
    selected.reset(); selection_key.clear(); started = false;
  }
  void choose(std::shared_ptr<const desktop::Game> game) {
    const std::string key = game ? game->id + '\n' + game->background.string() + '\n' + game->preview.string() + '\n' + game->music.string() : "";
    if (key == selection_key) return;
    stop(); selected = std::move(game); selection_key = key;
    selected_at = std::chrono::steady_clock::now();
    attempted_path.clear();
    if (next_background && (!selected || next_path != selected->background)) {
      next_background.reset(); next_path.clear();
    }
  }
  void tick(auroreengine::window *value) {
    window = value;
    const auto now=std::chrono::steady_clock::now();
    const float dt=std::max(0.0f,std::chrono::duration<float>(now-faded_at).count());
    faded_at=now;
    if (selected && !started && now - selected_at >= std::chrono::milliseconds(350)) {
      started = true;
      if (!selected->music.empty()) audio.set_path(selected->music, 0.45f);
#if OPENXMB_ENABLE_VIDEO_PLAYER
      if (!selected->preview.empty()) {
        openxmb::video::options options;
        options.hardware_acceleration = "off";
        options.native_yuv = true;
        options.audio_output = selected->music.empty();
        movie.set_path(selected->preview, options);
        movie.set_repeat(true);
        movie.set_volume(0.45f);
      }
#endif
    }
    // A loader request owns its destination until its future completes. A
    // changed selection never blocks on it and never displays a stale result.
    if (background_ready.valid() && background_ready.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
      bool loaded=false;
      try {background_ready.get();loaded=loading_background && loading_background->loaded && loading_background->width>1 && loading_background->height>1;}
      catch(...) {loaded=false;}
      if (loaded && selected && started && selected->background==loading_path) {
        next_background=std::move(loading_background);next_path=loading_path;
      } else loading_background.reset();
      loading_path.clear();
    }
    if (selected && started && !selected->background.empty() && selected->background!=background_path &&
        selected->background!=next_path && selected->background!=attempted_path && !background_ready.valid()) {
      attempted_path=selected->background;
      try {
        loading_background=std::make_shared<auroreengine::texture>(loader.make_texture());
        loading_path=selected->background;
        background_ready=loader.loadTexture(loading_background.get(),loading_path);
      } catch(...) {loading_background.reset();loading_path.clear();}
    }
    const bool show=selected && started && background && background->loaded &&
                    selected->background==background_path;
    // PIC1 cross-fades linearly in ~0.18 s both ways in RPCS3 firmware
    // captures of the PS3 game column (.workflow/beta4/ps3-motion).
    constexpr float fade_seconds=0.18f;
    background_opacity=std::clamp(background_opacity+(show?dt:-dt)/fade_seconds,0.0f,1.0f);
    if (background_opacity<=0.0f && background && !show) {
      // Submitted frames can still sample this texture after it disappears
      // from the current scene; retire once in-flight frames pass their fence.
      if (window) window->retire_after_flight(std::move(background));
      else { wait_gpu(); background.reset(); }
      background_path.clear();
    }
    if (!background && next_background) {
      if (selected && started && selected->background==next_path) {
        background=std::move(next_background);background_path=next_path;
      } else next_background.reset();
      next_path.clear();
    }
    if (!selected) return;
    audio.tick();
    bool audible = audio.active();
#if OPENXMB_ENABLE_VIDEO_PLAYER
    if (started && !selected->preview.empty()) {
      const auto snapshot = movie.snapshot();
      if (snapshot->ready && snapshot->status != openxmb::video::state::failed) {
        if (auto frame = movie.take_frame()) pending = std::move(frame);
        audible = audible || (selected->music.empty() && !snapshot->info.audio_tracks.empty());
      }
    }
#endif
    duck(audible);
  }
  void upload(auroreengine::rhi::CommandList &command, int frame, auroreengine::window *value) {
    window = value;
#if OPENXMB_ENABLE_VIDEO_PLAYER
    if (!pending) return;
    const auto &image = *pending;
    if (!movie_surface) movie_surface = std::make_unique<render::video_texture>(window->rhi(), true, [this] { wait_gpu(); });
    if (!movie_surface->upload(command, frame, window->swapchainImageCount, image)) return;
    if (!movie_texture || movie_texture->width != image.width || movie_texture->height != image.height) {
      wait_gpu(); movie_texture.reset();
      movie_texture = std::make_unique<auroreengine::texture>(loader.make_texture(image.width, image.height));
    }
    command.copy(movie_surface->target(), *movie_texture);
    movie_current = true;
    movie_aspect = image.aspect_ratio; pending.reset();
#else
    (void)command; (void)frame;
#endif
  }
  bool has_movie() const {
#if OPENXMB_ENABLE_VIDEO_PLAYER
    return selected && movie_texture && movie_current;
#else
    return false;
#endif
  }
  [[nodiscard]] float opacity() const { return background_opacity; }
  [[nodiscard]] bool background_ready_for_draw() const {return background && background->loaded && background_opacity>0.0f;}
  void draw_background(auroreengine::gui_renderer &r,float max_opacity=1.0f) {
    if (!background_ready_for_draw() || background->width<=0 || background->height<=0) return;
    const float screen=static_cast<float>(r.aspect_ratio);
    if (screen<=0) return;
    const float alpha = background_opacity * std::clamp(max_opacity, 0.0f, 1.0f);
    // PS3 PIC0.PNG foreground overlays (1000x560 transparent art like Gran Turismo 5)
    // composite cleanly in the bottom-right directly over the live XMB wave without
    // hiding the wave behind a full-screen dark scrim.
    const bool is_pic0 = (background_path.filename() == "PIC0.PNG" || background_path.filename() == "pic0.png") ||
                         (background->width == 1000 && background->height == 560);
    if (is_pic0) {
      const float scale = std::min(static_cast<float>(r.frame_size.width) / 1920.0f,
                                   static_cast<float>(r.frame_size.height) / 1080.0f);
      const float ox = (static_cast<float>(r.frame_size.width) - 1920.0f * scale) * 0.5f;
      const float oy = (static_cast<float>(r.frame_size.height) - 1080.0f * scale) * 0.5f;
      const float fh = static_cast<float>(r.frame_size.height);
      const float fw = static_cast<float>(r.frame_size.width);
      const float x = (ox + 740.0f * scale) / fw;
      const float y = (oy + 410.0f * scale) / fh;
      const float w = 1000.0f * scale / fh;
      const float h = 560.0f * scale / fh;
      r.draw_image(auroreengine::rhi::texture_ref(*background), x, y, w, h, {1, 1, 1, alpha});
      return;
    }
    const float image=static_cast<float>(background->width)/static_cast<float>(background->height);
    const float height=std::max(1.0f,screen/image),width=height*image;
    const float x=(1.0f-width/screen)*0.5f,y=(1.0f-height)*0.5f;
    r.draw_image(auroreengine::rhi::texture_ref(*background),x,y,width,height,{1,1,1,alpha});
    // Smooth horizontal PS3 readability vignette (darker behind left XMB text column,
    // fading seamlessly into crisp full-brightness hero art on the right)
    const glm::vec4 left_scrim{0.0f, 0.0f, 0.0f, 0.56f * alpha};
    const glm::vec4 right_scrim{0.0f, 0.0f, 0.0f, 0.22f * alpha};
    const std::array<auroreengine::simple_renderer::vertex_data, 4> scrim_quad{{
        {{0.0f, 0.0f}, left_scrim,  {0.0f, 0.0f}},
        {{1.0f, 0.0f}, right_scrim, {1.0f, 0.0f}},
        {{0.0f, 1.0f}, left_scrim,  {0.0f, 1.0f}},
        {{1.0f, 1.0f}, right_scrim, {1.0f, 1.0f}},
    }};
    r.draw_quad(scrim_quad);
  }
  [[nodiscard]] const auroreengine::texture* animated_icon(std::string_view identity) const {
#if OPENXMB_ENABLE_VIDEO_PLAYER
    return has_movie() && selected->id==identity ? movie_texture.get() : nullptr;
#else
    (void)identity; return nullptr;
#endif
  }
  void draw_movie(auroreengine::gui_renderer &r) {
#if OPENXMB_ENABLE_VIDEO_PLAYER
    if (!has_movie()) return;
    const float width = 0.25f * static_cast<float>(r.aspect_ratio);
    const float height = std::min(0.33f, width / static_cast<float>(std::max(0.1, movie_aspect)));
    r.draw_rect({0.665f, 0.275f}, {0.26f, height + 0.02f}, {0.0f, 0.0f, 0.0f, 0.65f});
    r.draw_image(auroreengine::rhi::texture_ref(*movie_texture), 0.67f, 0.285f, width, height);
#else
    (void)r;
#endif
  }
};

}
