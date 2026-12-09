/* XMBShell, a console-like desktop shell
 * Copyright (C) 2025 - JCM
 *
 * This file (or substantial portions of it) is derived from XMBShell:
 *   https://github.com/JnCrMx/xmbshell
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

#include <chrono>
#include <cstdint>
#include <span>
#include <tuple>
#include <vector>

export module openxmb.render:wave_renderer;

import auroreengine;
import :shaders;

import glm;
import spdlog;

namespace render {

struct push_constants {
    glm::vec4 color;
    float time;
};

void generate_grid(int N, std::vector<glm::vec3> &vertices, std::vector<uint16_t> &indices)
{
    for(int j=0; j<=N; ++j)
    {
        for(int i=0; i<=N; ++i)
        {
            float x = 2.0f*((float)i/(float)N)-1.0f;
            float y = 2.0f*((float)j/(float)N)-1.0f;
            float z = 0.0f;
            vertices.push_back(glm::vec3(x, y, z));
        }
    }

    for(int j=0; j<N; ++j)
    {
        for(int i=0; i<N; ++i)
        {
            int row1 = j * (N+1);
            int row2 = (j+1) * (N+1);

            // triangle 1
            indices.push_back(row1+i);
            indices.push_back(row1+i+1);
            indices.push_back(row2+i+1);

            // triangle 2
            indices.push_back(row1+i);
            indices.push_back(row2+i+1);
            indices.push_back(row2+i);
        }
    }
}

const static auto startTime = std::chrono::high_resolution_clock::now();

export class wave_renderer {
    public:
        static constexpr int grid_quality = 128;
        glm::vec3 waveColor = {0.5, 0.5, 0.5};
        float speed = 0.78f;
        bool paused=false;

        explicit wave_renderer(auroreengine::rhi::Device& device) : device(&device) {}
        ~wave_renderer() = default;

        void preload(std::span<const auroreengine::rhi::PassRef> passes)
        {
            namespace rhi = auroreengine::rhi;
            if(!pipeline) {
                std::vector<glm::vec3> vertices;
                std::vector<uint16_t> indices;
                generate_grid(grid_quality, vertices, indices);
                indexCount = indices.size();
                spdlog::debug("Grid made of {} vertices and {} indices", vertices.size(), indexCount);

                vertexBuffer = device->create_buffer(vertices.size()*sizeof(vertices[0]), rhi::BufferUsage::Vertex,
                    rhi::MemoryHint::CpuToGpuMapped, "Wave Renderer Vertices");
                vertexBuffer.write(0, vertices.data(), vertices.size()*sizeof(vertices[0]));
                indexBuffer = device->create_buffer(indices.size()*sizeof(indices[0]), rhi::BufferUsage::Index,
                    rhi::MemoryHint::CpuToGpuMapped, "Wave Renderer Indices");
                indexBuffer.write(0, indices.data(), indices.size()*sizeof(indices[0]));

                pipeline = device->create_pipeline({
                    .vertex = shaders::wave_renderer::vert(),
                    .fragment = shaders::wave_renderer::frag(),
                    .vertex_bindings = {{.binding = 0, .stride = sizeof(glm::vec3)}},
                    .vertex_attributes = {{.location = 0, .binding = 0, .format = rhi::VertexFormat::Float3}},
                    .push_constant_size = sizeof(push_constants),
                    .blend = {true, rhi::BlendFactor::One, rhi::BlendFactor::One, rhi::BlendOp::Add,
                              rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::OneMinusSrcAlpha, rhi::BlendOp::Add},
                    .debug_name = "Wave Renderer Pipeline",
                });
            }
            pipeline.prepare(passes);
        }

        void render(auroreengine::rhi::CommandList& cmd) {
            if(!pipeline) return;

            auto time = std::chrono::high_resolution_clock::now() - startTime;
            auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time);
            auto partialSeconds = std::chrono::duration<float>(time-seconds);

            cmd.bind_pipeline(pipeline);
            push_constants push{
                .color=glm::vec4(waveColor, 1.0),
                .time=paused?36.0F:(static_cast<float>(seconds.count()) + partialSeconds.count())*speed
            };
            cmd.push_constants(push);
            cmd.bind_vertex_buffer(0, vertexBuffer);
            cmd.bind_index_buffer(indexBuffer, auroreengine::rhi::IndexType::UInt16);
            cmd.draw_indexed(indexCount);
        }
    private:
        auroreengine::rhi::Device* device;
        unsigned int indexCount{};
        auroreengine::rhi::Buffer vertexBuffer;
        auroreengine::rhi::Buffer indexBuffer;
        auroreengine::rhi::Pipeline pipeline;
};

}
