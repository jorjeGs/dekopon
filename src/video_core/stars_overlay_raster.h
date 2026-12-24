// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PortStar: software rasterizer for the Stars Deluxe HD overlay display lists (SDXOVL3 v3).
// Draws the shapes of the plugin's UI layers into a host RGBA8 image that the renderer then
// composites over the game picture (or, on the Mac, a host test writes it to a PPM).
//
// Pure C++ (no emulator dependencies). First pass: geometry ops (rounded rects, strokes,
// gradients, lines, triangles, paths, strips, shadows, clips, OpScale, OpWide).
// Not yet: text (OpText / OpText2 / OpFont), images (OpImage), assets (OpAsset / OpSlice),
// title art (OpArt), tags/animations.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "video_core/stars_overlay_reader.h"

namespace VideoCore::Stars {

// Where the 16:9 top picture sits inside the output (same idea as the reference host's
// top_rect). The plugin draws in a 400x240 space scaled to the picture's height and centred.
struct PictureRect {
    int x = 0;
    int y = 0;
    int w = 1280;
    int h = 720;
};

class Rasterizer {
public:
    Rasterizer(int width, int height);

    void Resize(int width, int height);
    int Width() const { return width_; }
    int Height() const { return height_; }

    // Fills the image with transparent black and resets the per-frame statistics.
    void Clear();

    // Paints the given visible layers (in draw order: first = bottom) into the image.
    // The image is NOT cleared here; call Clear() first.
    void RenderLayers(const std::vector<const SlotState*>& layers, const PictureRect& picture);

    // Straight-alpha RGBA8 pixels (R at byte 0), width * height * 4 bytes.
    const std::vector<u8>& Pixels() const { return pixels_; }
    bool HasContent() const { return has_content_; }

    struct Stats {
        u32 layers = 0;
        u32 ops = 0;
        u32 shapes = 0;
        u32 skipped = 0; // ops not implemented yet (text, images, assets, art, tags...)
        bool overflow = false;
    };
    const Stats& LastStats() const { return stats_; }

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<u8> pixels_;
    bool has_content_ = false;
    Stats stats_;
};

} // namespace VideoCore::Stars
