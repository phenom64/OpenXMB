module;

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <openxmb/video_worker.hpp>

export module openxmb.render:video_background;

import auroreengine;
import :shaders;
export import :video_texture;
import openxmb.config;

namespace render {

export class video_background {
public:
    video_background(auroreengine::rhi::Device& device, auroreengine::window* window)
        : device(&device), window(window) {}

    ~video_background() {
        decoder.reset();
        try { wait_gpu(); } catch(...) {}
        texture.reset();
    }

    void preload(std::span<const auroreengine::rhi::PassRef> passes) {
        namespace rhi = auroreengine::rhi;
        if(!pipeline) {
            auto desc = rhi::SamplerDesc::linear_clamp();
            desc.mipmap_mode = rhi::MipmapMode::Nearest;
            desc.max_lod = 0.0F;
            sampler = device->create_sampler(desc);
            pipeline = device->create_pipeline({
                .vertex = shaders::video_background::vert(),
                .fragment = shaders::video_background::frag(),
                .bindings = {{.binding = 0, .type = rhi::BindingType::Texture, .stages = rhi::ShaderStage::Fragment}},
                .push_constant_size = sizeof(float) * 2,
                .push_constant_stages = rhi::ShaderStage::Fragment,
                .debug_name = "Video Background Pipeline",
            });
        }
        pipeline.prepare(passes);
    }

    void prepare(unsigned int count) {
        if(count == image_count) return;
        wait_gpu();
        image_count = count;
    }

    // set_path only posts a request. Opening files, decoding, seeking, and
    // repeating happen on the persistent worker, including path replacements.
    void set_path(const std::filesystem::path& value) {
        if(path == value && playlist.empty()) return;
        playlist.clear();
        playlist_index = 0;
        begin_path(value, false);
    }

    void set_playlist(const std::vector<std::filesystem::path>& values) {
        if(playlist == values) return;
        playlist = values;
        playlist_index = 0;
        begin_path(playlist.empty() ? std::filesystem::path{} : playlist.front(), false);
    }

    void set_active(bool value) {
        active = value;
        sync_decoder_pause();
    }

    void tick() {
        sync_decoder_pause();
        if(!decoder || !active) return;
        // Motion policy pauses decoding, not visibility. Keep the last rendered
        // image; a newly selected background may still produce its first frame.
        if(motion_paused && initialized && displayed_generation) {pending.reset();return;}
        if(!playlist.empty() && decoder->snapshot()->status == openxmb::video::state::ended) {
            playlist_index = (playlist_index + 1) % playlist.size();
            begin_path(playlist[playlist_index], true);
        }
        if(auto frame = decoder->take_frame()) pending = std::move(frame);
    }

    void prerender(auroreengine::rhi::CommandList& command, int frame) {
        tick();
        if(frame < 0 || static_cast<unsigned int>(frame) >= image_count) return;
        if(pending) {
            auto& picture = *pending;
            try {
                if(!texture) texture=std::make_unique<video_texture>(*device,true,[this] {wait_gpu();});
                if(!texture->upload(command,frame,image_count,picture)) return;
                upload_error.clear();
            } catch(const std::exception& exception) {upload_error=exception.what();pending.reset();return;}
            source_aspect = picture.aspect_ratio;
            initialized = true;
            displayed_generation = true;
            pending.reset();
        }
    }

    void render(auroreengine::rhi::CommandList& command) {
        const auto extent = command.extent();
        if(!active || !ready() || !texture || !pipeline || extent.width == 0 || extent.height == 0) return;
        float target_aspect = static_cast<float>(extent.width) / extent.height;
        std::array<float, 2> crop{1, 1};
        if(source_aspect > target_aspect) crop[0] = static_cast<float>(target_aspect / source_aspect);
        else crop[1] = static_cast<float>(source_aspect / target_aspect);
        command.set_viewport_scissor(extent);
        command.bind_pipeline(pipeline);
        command.bind_texture(0, texture->texture(), sampler);
        command.push_constants(crop);
        command.draw(3);
    }

    bool ready() const { return active && initialized && displayed_generation; }
    std::string error() const { if(!upload_error.empty()) return upload_error;return decoder ? decoder->snapshot()->error : std::string{}; }
    double position() const { return decoder ? decoder->snapshot()->position : 0; }
    double duration() const { return decoder ? decoder->snapshot()->info.duration : 0; }

private:
    auroreengine::rhi::Device* device;
    auroreengine::window* window = nullptr;
    std::filesystem::path path;
    std::vector<std::filesystem::path> playlist;
    std::size_t playlist_index = 0;
    std::unique_ptr<openxmb::video::worker> decoder;
    std::optional<openxmb::video::frame> pending;
    std::unique_ptr<video_texture> texture;
    std::string upload_error;
    auroreengine::rhi::Sampler sampler;
    auroreengine::rhi::Pipeline pipeline;
    unsigned int image_count = 0;
    bool active = true;
    bool motion_paused = false;
    std::optional<bool> decoder_paused;
    bool initialized = false;
    bool displayed_generation = false;
    double source_aspect = 1;

    void wait_gpu() { if(window) window->waitIdle(); }
    void sync_decoder_pause() {
        motion_paused=config::CONFIG.enabled("power.reduced.motion",false);
        const bool pause=!active||motion_paused;
        if(decoder&&(!decoder_paused||*decoder_paused!=pause)) {decoder->pause(pause);decoder_paused=pause;}
    }

    void begin_path(const std::filesystem::path& value, bool retain_frame) {
        path = value;
        if(!decoder) decoder = std::make_unique<openxmb::video::worker>();
        openxmb::video::options settings;
        settings.audio_output = false;
        settings.hardware_acceleration = config::CONFIG.preference("video.hardware",OPENXMB_HWACCEL_STR);
        settings.native_yuv=true;
        decoder->set_path(value, std::move(settings));
        decoder->set_repeat(playlist.size() <= 1);
        decoder_paused.reset();sync_decoder_pause();
        pending.reset();
        if(!retain_frame) displayed_generation = false;
    }


};

}
