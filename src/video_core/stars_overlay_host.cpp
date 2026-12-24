// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PortStar: Dekopon-side glue for the Stars Deluxe HD overlay. See stars_overlay_host.h.

#include "video_core/stars_overlay_host.h"

#include <array>
#include <cstring>

#include "common/logging/log.h"
#include "core/core.h"
#include "core/hle/kernel/process.h"
#include "core/memory.h"

namespace VideoCore::Stars {

namespace {
// How often the block is searched while it has not been found yet (the plugin creates it
// when the game starts, a few seconds after boot).
constexpr u64 kRescanIntervalMs = 1000;
} // namespace

void Host::Reset() {
    tracker_.Reset();
    found_ = 0;
    block_size_ = 0;
    next_scan_ms_ = 0;
    buffer_.clear();
}

u32 Host::Probe(Core::System& system, const std::shared_ptr<Kernel::Process>& process, u32 addr) const {
    auto& memory = system.Memory();
    if (!memory.IsValidVirtualAddress(*process, addr) ||
        !memory.IsValidVirtualAddress(*process, addr + kHeaderSize - 1)) {
        return 0;
    }
    std::array<u8, kHeaderSize> header{};
    memory.ReadBlock(*process, addr, header.data(), header.size());
    BlockHeader parsed;
    // Pass the maximum block size as "available": ParseBlockHeader validates the header
    // fields and computes the total block size; the range check is done here.
    if (!ParseBlockHeader(header.data(), kMaxBlockSize, parsed) || parsed.size > kMaxBlockSize) {
        return 0;
    }
    if (!memory.IsValidVirtualAddress(*process, addr + parsed.size - 1)) {
        return 0;
    }
    return parsed.size;
}

bool Host::Update(Core::System& system, u64 now_ms) {
    if (!system.IsPoweredOn()) {
        if (tracker_.Valid() || found_ != 0) {
            Reset();
        }
        return false;
    }
    const auto process = system.Kernel().GetCurrentProcess();
    if (!process) {
        return false;
    }
    auto& memory = system.Memory();

    if (found_ != 0) {
        if ((block_size_ = Probe(system, process, found_)) == 0) {
            LOG_INFO(Frontend, "PortStar: bloque SDXOVL3 perdido (juego cerrado o plugin descargado)");
            found_ = 0;
            tracker_.Reset();
        }
    }
    if (found_ == 0) {
        if (now_ms < next_scan_ms_) {
            tracker_.Tick(now_ms);
            return tracker_.AnyVisible(now_ms);
        }
        next_scan_ms_ = now_ms + kRescanIntervalMs;
        std::array<u8, 0x1008> page{};
        for (u32 addr = kScanBase; addr < kScanBase + kScanSize && found_ == 0; addr += 0x1000) {
            if (!memory.IsValidVirtualAddress(*process, addr)) {
                continue;
            }
            const bool next = memory.IsValidVirtualAddress(*process, addr + 0x1007);
            page.fill(0);
            memory.ReadBlock(*process, addr, page.data(), next ? page.size() : 0x1000);
            for (u32 i = 0; i + sizeof(kMagic) <= page.size(); i += 4) {
                if (std::memcmp(page.data() + i, kMagic, sizeof(kMagic)) == 0) {
                    if (const u32 size = Probe(system, process, addr + i); size != 0) {
                        found_ = addr + i;
                        block_size_ = size;
                        LOG_INFO(Frontend, "PortStar: bloque SDXOVL3 encontrado en {:08X} ({} bytes)",
                                 found_, block_size_);
                        break;
                    }
                }
            }
        }
        if (found_ == 0) {
            tracker_.Tick(now_ms);
            return tracker_.AnyVisible(now_ms);
        }
    }

    buffer_.resize(block_size_);
    memory.ReadBlock(*process, found_, buffer_.data(), buffer_.size());
    // Tell the plugin the host draws its UI. Clear HostCommandWaiting like the reference host
    // does (no command file watcher yet); keep any other bits already set.
    const u32 flags = U32(buffer_.data(), 12);
    const u32 want = (flags | kHostFlagsClaimed) & ~static_cast<u32>(HostCommandWaiting);
    if (want != flags) {
        memory.Write32(*process, found_ + 12, want);
    }
    tracker_.Apply(buffer_.data(), buffer_.size(), now_ms);
    return tracker_.AnyVisible(now_ms);
}

} // namespace VideoCore::Stars
