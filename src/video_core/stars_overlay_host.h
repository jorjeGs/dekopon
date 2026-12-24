// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PortStar: Dekopon-side glue for the Stars Deluxe HD overlay.
// Finds the plugin's SDXOVL3 block in the emulated process memory, tells the plugin that
// the host draws its UI (HostDraws) and feeds the block to the pure Tracker.
//
// NOT wired to the renderer yet: the CPU rasterizer (stars_overlay_raster) turns the
// visible layers into an RGBA image; the next step is compositing that image over the game
// picture in the Vulkan overlay pass.

#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "video_core/stars_overlay_reader.h"

namespace Core {
class System;
}

namespace Kernel {
class Process;
}

namespace VideoCore::Stars {

class Host {
public:
    // Forgets the block (call when a game stops).
    void Reset();

    // Call once per frame while a game is running (emulation/GPU thread). Looks for the
    // block (time-throttled scan), writes HostDraws, reads the block and applies it to the
    // tracker. Returns true when there is at least one visible layer to draw.
    bool Update(Core::System& system, u64 now_ms);

    const Tracker& GetTracker() const { return tracker_; }
    bool BlockFound() const { return found_ != 0; }
    u32 BlockAddress() const { return found_; }
    u32 BlockSize() const { return block_size_; }

private:
    u32 Probe(Core::System& system, const std::shared_ptr<Kernel::Process>& process, u32 addr) const;

    Tracker tracker_;
    u32 found_ = 0;
    u32 block_size_ = 0;
    u64 next_scan_ms_ = 0;
    std::vector<u8> buffer_;
};

} // namespace VideoCore::Stars
