// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stars Deluxe HD overlay (SDXOVL3, protocol v3) reader. See stars_overlay_reader.h.

#include "video_core/stars_overlay_reader.h"

#include <algorithm>
#include <cstring>

namespace VideoCore::Stars {

bool ParseBlockHeader(const u8* data, std::size_t size, BlockHeader& out) {
    if (data == nullptr || size < kHeaderSize) {
        return false;
    }
    if (std::memcmp(data, kMagic, sizeof(kMagic)) != 0) {
        return false;
    }
    const u32 version = U32(data, 8);
    const u32 slots = U32(data, 16);
    const u32 slot_bytes = U32(data, 20);
    if (version != kProtocolVersion || slots == 0 || slots > kMaxSlots ||
        slot_bytes < kMinSlotBytes || slot_bytes > kMaxSlotBytes) {
        return false;
    }
    const u64 total = static_cast<u64>(kHeaderSize) + static_cast<u64>(slots) * slot_bytes;
    if (total > kMaxBlockSize || total > size) {
        return false;
    }
    out = BlockHeader{};
    out.version = version;
    out.host_flags = U32(data, 12);
    out.slots = slots;
    out.slot_bytes = slot_bytes;
    out.panel = data[24];
    out.touching = data[25];
    out.cursor_x = S16(data, 26);
    out.cursor_y = S16(data, 28);
    out.text_speed = data[30];
    out.touch_block = data[31];
    out.size = static_cast<u32>(total);
    return true;
}

ListInfo DescribeList(const std::vector<u8>& list) {
    ListInfo info;
    info.bytes = static_cast<u32>(list.size());
    std::size_t at = 0;
    while (at + 4 <= list.size()) {
        const u8 op = list[at];
        const u32 size = static_cast<u32>(list[at + 1]) * 4;
        if (size < 4 || at + size > list.size()) {
            info.well_formed = false;
            break;
        }
        const u8* d = list.data() + at;
        ++info.ops;
        if (op < info.histogram.size()) {
            ++info.histogram[op];
        }
        if (op == static_cast<u8>(Op::Wide)) {
            info.has_wide = true;
        } else if (op == static_cast<u8>(Op::Art) && size >= 20 && U16(d, 2) == kArtTitle) {
            info.has_title_art = true;
            info.title_flags = U32(d, 12);
        }
        at += size;
    }
    if (at != list.size()) {
        info.well_formed = false; // trailing bytes shorter than a command header
    }
    return info;
}

void Tracker::Reset() {
    header_ = BlockHeader{};
    slots_.clear();
    shown_.clear();
    valid_ = false;
    dirty_ = false;
    last_change_ms_ = 0;
}

bool Tracker::Apply(const u8* block, std::size_t size, u64 now_ms) {
    BlockHeader hdr;
    if (!ParseBlockHeader(block, size, hdr)) {
        if (valid_) {
            // The block vanished or stopped being valid (game closed, plugin unloaded).
            Reset();
            dirty_ = true;
        }
        return false;
    }
    bool changed = false;
    if (!valid_ || header_.slots != hdr.slots) {
        slots_.assign(hdr.slots, SlotState{});
        shown_.assign(hdr.slots, false);
        changed = true;
    }
    header_ = hdr;
    valid_ = true;

    for (u32 i = 0; i < hdr.slots; ++i) {
        const u8* s = block + kHeaderSize + static_cast<std::size_t>(i) * hdr.slot_bytes;
        SlotState& layer = slots_[i];
        const u32 seq = U32(s, 0);
        const u32 presents = U32(s, 4);
        if (presents != layer.presents) {
            layer.presents = presents;
            layer.last_present_ms = now_ms;
            layer.present_seen = true;
            layer.level = s[21];
            layer.order = U16(s, 22);
        }
        const u8 flags = s[20];
        if (seq != layer.seq && (flags & SlotBuilding) == 0) {
            layer.seq = seq;
            layer.x = S16(s, 8);
            layer.y = S16(s, 10);
            layer.w = S16(s, 12);
            layer.h = S16(s, 14);
            layer.radius = U16(s, 16);
            const u32 used = std::min<u32>(U16(s, 18), hdr.slot_bytes - kSlotHeaderSize);
            layer.commands.assign(s + kSlotHeaderSize, s + kSlotHeaderSize + used);
            changed = true;
        }
    }
    changed = UpdateVisibility(now_ms) || changed;
    if (changed) {
        dirty_ = true;
        last_change_ms_ = now_ms;
    }
    return changed;
}

bool Tracker::Tick(u64 now_ms) {
    if (!valid_) {
        return false;
    }
    const bool changed = UpdateVisibility(now_ms);
    if (changed) {
        dirty_ = true;
        last_change_ms_ = now_ms;
    }
    return changed;
}

bool Tracker::UpdateVisibility(u64 now_ms) {
    bool changed = false;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        const bool now_shown = slots_[i].Visible(now_ms);
        if (now_shown != shown_[i]) {
            shown_[i] = now_shown;
            changed = true;
        }
    }
    return changed;
}

std::vector<const SlotState*> Tracker::VisibleLayers(u64 now_ms) const {
    std::vector<const SlotState*> out;
    if (!valid_) {
        return out;
    }
    for (const SlotState& layer : slots_) {
        if (layer.Visible(now_ms)) {
            out.push_back(&layer);
        }
    }
    // Same order as the reference host: higher level draws later (above); within a level,
    // the latest presented (higher order) draws on top.
    std::stable_sort(out.begin(), out.end(), [](const SlotState* a, const SlotState* b) {
        if (a->level != b->level) {
            return a->level < b->level;
        }
        return a->order < b->order;
    });
    return out;
}

bool Tracker::AnyVisible(u64 now_ms) const {
    if (!valid_) {
        return false;
    }
    for (const SlotState& layer : slots_) {
        if (layer.Visible(now_ms)) {
            return true;
        }
    }
    return false;
}

} // namespace VideoCore::Stars
