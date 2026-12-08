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
#pragma once

#include <openxmb/photos/photo_library.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace openxmb::photos::detail {
// The size an image is shown at when its longer edge is capped at edge
// (0 keeps it as it is).
std::pair<int,int> fit(int width,int height,int edge);

// Width and height from the file header alone, for PNG, GIF, BMP, WebP and
// JPEG; nothing for formats whose size needs a decoder to find.
std::optional<std::pair<int,int>> header_size(std::span<const std::uint8_t> bytes);

struct Decoded {
    std::optional<Bitmap> image;  // empty when the caller must fall back
    int source_width{},source_height{};
    bool too_large{};              // header exceeds the pixel limit
};
// Decodes JPEG, PNG and WebP at no more than edge pixels on the longer side
// without holding the full-size image.
Decoded decode_scaled(std::span<const std::uint8_t> bytes,int edge,std::uint64_t limit);
}
