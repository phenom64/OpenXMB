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
#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <chrono>
#include <string_view>
#include <span>
#include <tuple>
#include <vector>

#include "openxmb/xmb/procedural_wave.hpp"
#include "../music_response.hpp"
#include "../flow_scene.hpp"
#include "../flow_tempo.hpp"

export module openxmb.render:procedural_wave_renderer;

import auroreengine;
import :shaders;
import glm;

namespace render {

export class procedural_wave_renderer {
public:
    explicit procedural_wave_renderer(auroreengine::rhi::Device& device) : device_(&device) {}

    void preload(std::span<const auroreengine::rhi::PassRef> passes) {
        namespace rhi=auroreengine::rhi;
        if(!wavePipeline_) {
            rhi::PipelineDesc desc{
                .vertex=shaders::procedural_wave::vert(),
                .fragment=shaders::procedural_wave::frag(),
                .bindings={{.binding=0,.type=rhi::BindingType::UniformBuffer}},
                .push_constant_size=sizeof(Push),
                .blend=rhi::BlendState::alpha(),
                .debug_name="Procedural Ribbon",
            };
            wavePipeline_=device_->create_pipeline(desc);
            desc.depth_test=true;desc.depth_write=true;desc.depth_compare=rhi::CompareOp::Less;
            desc.debug_name="Flow Surface";
            flowPipeline_=device_->create_pipeline(desc);
            desc.depth_test=false;desc.depth_write=false;
            desc.blend.src_color=rhi::BlendFactor::One;desc.blend.dst_color=rhi::BlendFactor::One;
            desc.debug_name="Procedural Sparkles";
            particlePipeline_=device_->create_pipeline(std::move(desc));

            constexpr auto columns=openxmb::xmb::kProceduralWaveMeshColumns,rows=openxmb::xmb::kProceduralWaveMeshRows;
            static_assert(columns*rows<=65536);
            std::vector<std::uint16_t> indices;
            indices.reserve((columns-1)*(rows-1)*6);
            for(std::uint32_t row=0;row+1<rows;++row) for(std::uint32_t col=0;col+1<columns;++col) {
                const auto a=static_cast<std::uint16_t>(row*columns+col);
                const auto b=static_cast<std::uint16_t>(a+1),c=static_cast<std::uint16_t>(a+columns),d=static_cast<std::uint16_t>(c+1);
                indices.insert(indices.end(),{a,b,d,a,d,c});
            }
            indexCount_=static_cast<std::uint32_t>(indices.size());
            indexBuffer_=device_->create_buffer(indices.size()*sizeof(indices[0]),rhi::BufferUsage::Index,
                rhi::MemoryHint::CpuToGpuMapped,"Procedural Ribbon Indices");
            indexBuffer_.write(0,indices.data(),indices.size()*sizeof(indices[0]));
        }
        wavePipeline_.prepare(passes);
        flowPipeline_.prepare(passes);
        particlePipeline_.prepare(passes);
    }

    // The 6 MiB Flow surface grid is only built once the Flow visualiser is
    // first shown; the ribbon and dust never read it.
    void ensure_flow_indices() {
        if(flowIndexBuffer_) return;
        constexpr unsigned flow_grid=512;
        std::vector<std::uint32_t> flow_indices;
        flow_indices.reserve((flow_grid-1)*(flow_grid-1)*6);
        for(unsigned row=0;row+1<flow_grid;++row)for(unsigned col=0;col+1<flow_grid;++col) {
            const auto a=row*flow_grid+col,b=a+1,c=a+flow_grid,d=c+1;
            flow_indices.insert(flow_indices.end(),{a,b,d,a,d,c});
        }
        flowIndexCount_=static_cast<std::uint32_t>(flow_indices.size());
        flowIndexBuffer_=device_->create_buffer(flow_indices.size()*sizeof(flow_indices[0]),
            auroreengine::rhi::BufferUsage::Index,auroreengine::rhi::MemoryHint::CpuToGpuMapped,"Flow Surface Indices");
        flowIndexBuffer_.write(0,flow_indices.data(),flow_indices.size()*sizeof(flow_indices[0]));
    }

    void finish(int) noexcept {}

    bool set_parameter(std::string_view group,std::string_view key,float value) noexcept {
        if(group=="spline") {
            bool changed=false;
            const bool accepted=waveSettings_.set(key,value,&changed);
            if(changed) sampler_.reset_history();
            return accepted;
        }
        if(group!="particle" || !std::isfinite(value)) return false;
        if(key=="count") { particleSettings_.count=static_cast<std::uint32_t>(std::clamp(value,0.0F,4096.0F)); return true; }
        if(key=="opacity") particleSettings_.opacity=std::clamp(value,0.0F,1.0F);
        else if(key=="sizeBase") particleSettings_.sizeBase=std::clamp(value,0.0F,64.0F);
        else if(key=="sizeVar") particleSettings_.sizeVar=std::clamp(value,0.0F,64.0F);
        else if(key=="flowSpeed") particleSettings_.flowSpeed=std::clamp(value,-10.0F,10.0F);
        else if(key=="posY") particleSettings_.posY=std::clamp(value,-2.0F,2.0F);
        else if(key=="spreadY") particleSettings_.spreadY=std::clamp(value,0.0F,5.0F);
        else return false;
        return true;
    }
    void reset_parameters() noexcept { waveSettings_={}; particleSettings_={}; sampler_.reset_history(); }

    void set_music_mode(bool enabled) noexcept {
        const auto now=std::chrono::steady_clock::now();
        // Clamp per-frame delta to 1/30s so a song-load / decode hitch never teleports the glide.
        const float elapsed=std::clamp(std::chrono::duration<float>(now-music_updated_).count(),0.0F,0.033F);
        music_updated_=now;
        if(enabled!=music_target_) {music_target_=enabled;return;}
        const float target=music_target_?1.0F:0.0F;
        music_blend_+=std::clamp(target-music_blend_,-elapsed/kMusicGlideSeconds,elapsed/kMusicGlideSeconds);
    }
    // Quintic ease: the wave starts and settles its glide without a jolt.
    float music_mix() const noexcept {return music_blend_*music_blend_*music_blend_*(music_blend_*(music_blend_*6.0F-15.0F)+10.0F);}
    bool waves_enabled{true};
    bool particles_enabled{true};
    glm::vec3 particle_color{1.0F};
    glm::vec2 motion{};
    void set_music_signal(std::span<const float> spectrum,bool playing,std::uint64_t generation) {
        const auto now=std::chrono::steady_clock::now();
        const auto dt=std::chrono::duration<double>(now-response_updated_).count();response_updated_=now;
        response_.advance(spectrum,playing,dt);
        // The S wave swells with the music's loudness over a few beats rather
        // than jumping on each one.
        const float swell_rate=response_.energy>swell_?0.35F:1.4F;
        swell_+=(response_.energy-swell_)*(1.0F-std::exp(-static_cast<float>(std::clamp(dt,0.0,0.1))/swell_rate));
        flow_tempo_.advance(dt,response_.beat,response_.energy,playing,generation);
        flow_clock_.advance(dt,flow_tempo_.speed,generation);
    }
    bool flow_mode{};
    float music_vertical{-0.02F};
    float visualizer_time{-1};

    void render(auroreengine::rhi::CommandList& command,glm::vec3 tint,float brightness,float seconds) {
        const auto extent_=command.extent();
        if(!wavePipeline_ || extent_.width==0 || extent_.height==0) return;
        const float blend=music_mix();
        auto settings=waveSettings_;auto particles=particleSettings_;
        const auto toward=[blend](float value,float music){return value+(music-value)*blend;};
        // The one wave glides to the visualiser's height; the shaders grow its
        // swing, recolour it and thin the dust with the same blend.
        settings.posY=toward(settings.posY,music_vertical);
        particles.spreadY=toward(particles.spreadY,0.8F);
        seconds+=static_cast<float>(response_.extra_seconds);
        // The visualiser's light at the left end idles with a slow shimmer and
        // flares on beats.
        const float flare=0.55F+0.2F*std::sin(seconds*0.23F)+0.12F*std::sin(seconds*0.61F+1.0F)+
            response_.beat*0.9F+swell_*0.35F;
        sampler_.update(static_cast<double>(seconds)+36.0,settings,particles);
        const auto& data=sampler_.frame();
        command.set_viewport_scissor(extent_);
        command.bind_uniform_data(0,data.settings);
        Push push{glm::vec4(tint,1),glm::vec4(extent_.width,extent_.height,seconds+100.0F,std::max(0.0F,brightness)),
                  glm::vec4(glm::mix(particle_color,glm::vec3(1.0F,238.0F/255,252.0F/255),blend),1),glm::vec4(flow_mode?2.0F:0.0F,motion.x,motion.y,waves_enabled?1.0F:0.0F),glm::vec4(blend,response_.energy,flow_mode?1.0F:0.0F,swell_),glm::vec4(response_.bass,response_.mid,response_.treble,response_.beat),
                  // Outside Flow, the flow slot carries the visualiser's flare.
                  glm::vec4(flare,0,0,0), {}};
        if(flow_mode) {
            const auto travel=visualizer_time>=0?visualizer_time:flow_clock_.motion;
            const auto scene=visualizer_time>=0?visualizer_time:flow_clock_.scene;
            const auto camera=openxmb::render_detail::flow_camera(travel);
            push.flow=glm::vec4(travel,scene,camera.x,camera.z);
            push.camera_motion=glm::vec4(camera.yaw,camera.pitch,camera.roll,camera.heave);
            push.resolution_time_gain.z=100.0F+static_cast<float>(travel);
        }
        using auroreengine::rhi::IndexType;
        if(waves_enabled) {
            if(flow_mode) ensure_flow_indices();
            command.bind_pipeline(wavePipeline_);
            command.push_constants(push);
            if(flow_mode) {
                push.mode_motion.x=3;command.push_constants(push);command.draw(3);
                push.mode_motion.x=2;command.push_constants(push);
                command.bind_pipeline(flowPipeline_);
            }
            command.bind_index_buffer(flow_mode?flowIndexBuffer_:indexBuffer_,flow_mode?IndexType::UInt32:IndexType::UInt16);
            command.draw_indexed(flow_mode?flowIndexCount_:indexCount_);
        }
        if((flow_mode||particles_enabled) && particleSettings_.count>0) {
            push.mode_motion.x=1;
            if(flow_mode)push.mode_motion.w=0;
            command.bind_pipeline(particlePipeline_);
            command.push_constants(push);
            // In music mode one extra instance draws the left-end glow.
            const auto glow=!flow_mode&&blend>0.001F?1u:0u;
            command.draw(6,flow_mode?std::min(particles.count,96u):std::min(particles.count,4096u)+glow);
        }
    }

private:
    struct Push { glm::vec4 tint,resolution_time_gain,particle_tint,mode_motion,effect,audio,flow,camera_motion; };
    static_assert(sizeof(Push)==128);
    auroreengine::rhi::Device* device_;
    auroreengine::rhi::Pipeline wavePipeline_,particlePipeline_,flowPipeline_;
    auroreengine::rhi::Buffer indexBuffer_;
    std::uint32_t indexCount_{};
    auroreengine::rhi::Buffer flowIndexBuffer_;
    std::uint32_t flowIndexCount_{};
    openxmb::render_detail::MusicResponse response_;
    std::chrono::steady_clock::time_point response_updated_=std::chrono::steady_clock::now();
    openxmb::render_detail::FlowClock flow_clock_;
    openxmb::render_detail::FlowTempo flow_tempo_;
    static constexpr float kMusicGlideSeconds=1.4F;
    bool music_target_{};
    float music_blend_{},swell_{};
    std::chrono::steady_clock::time_point music_updated_=std::chrono::steady_clock::now();
    openxmb::xmb::ProceduralWaveSettings waveSettings_;
    openxmb::xmb::ProceduralParticleSettings particleSettings_;
    openxmb::xmb::ProceduralWaveSampler sampler_;
};

} // namespace render
