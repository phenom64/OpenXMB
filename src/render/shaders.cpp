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

#include <array>
#include <cstdint>

module openxmb.render;

import auroreengine;

namespace render::shaders {

namespace wave_renderer {
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wc23-extensions"
    constexpr char vert_array[] = {
    #embed "shaders/wave.vert.blob"
    };
    constexpr char frag_array[] = {
    #embed "shaders/wave.frag.blob"
    };
    #pragma clang diagnostic pop

    auroreengine::rhi::ShaderBlob vert() { return auroreengine::rhi::shader<std::to_array(vert_array)>(); }
    auroreengine::rhi::ShaderBlob frag() { return auroreengine::rhi::shader<std::to_array(frag_array)>(); }
}

namespace procedural_wave {
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wc23-extensions"
    constexpr unsigned char vert_data[] = {
    #embed "shaders/procedural_wave.vert.blob"
    };
    constexpr unsigned char frag_data[] = {
    #embed "shaders/procedural_wave.frag.blob"
    };
    #pragma clang diagnostic pop
    auroreengine::rhi::ShaderBlob vert() { return auroreengine::rhi::shader<std::to_array(vert_data)>(); }
    auroreengine::rhi::ShaderBlob frag() { return auroreengine::rhi::shader<std::to_array(frag_data)>(); }
}

namespace video_background {
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wc23-extensions"
    constexpr unsigned char vert_data[] = {
    #embed "shaders/video_background.vert.blob"
    };
    constexpr unsigned char frag_data[] = {
    #embed "shaders/video_background.frag.blob"
    };
    #pragma clang diagnostic pop
    auroreengine::rhi::ShaderBlob vert() { return auroreengine::rhi::shader<std::to_array(vert_data)>(); }
    auroreengine::rhi::ShaderBlob frag() { return auroreengine::rhi::shader<std::to_array(frag_data)>(); }
}

}
