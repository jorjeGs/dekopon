// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stars Deluxe HD overlay (SDXOVL3, protocol v3) reader for Dekopon.
//
// The USUM One Screen / Stars Deluxe 3GX plugin exposes a display-list block in its own
// memory (0x07000000..0x07400000). When the host sets HostDraws in the block header, the
// plugin stops rasterising its HD menus inside the emulated 3DS and only records what each
// UI layer draws into one of the block's slots. The host reads those slots and draws them
// itself at display resolution.
//
// Reference protocol: stars-deluxe/plugin/Includes/UI/Record.hpp (upstream, GPL-3.0).
// This file is pure C++ (no emulator dependencies) so it can be unit-tested on the host.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace VideoCore::Stars {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s16 = std::int16_t;

inline constexpr char kMagic[8] = {'S', 'D', 'X', 'O', 'V', 'L', '3', 0};
inline constexpr u32 kProtocolVersion = 3;

// Where the 3GX plugin's memory lives inside the emulated process.
inline constexpr u32 kScanBase = 0x07000000;
inline constexpr u32 kScanSize = 0x00400000;

inline constexpr u32 kHeaderSize = 32;
inline constexpr u32 kSlotHeaderSize = 24;
inline constexpr u32 kMaxSlots = 16;
inline constexpr u32 kMinSlotBytes = 64;
inline constexpr u32 kMaxSlotBytes = 32768;
inline constexpr u32 kMaxBlockSize = kHeaderSize + kMaxSlots * kMaxSlotBytes;

// A presented layer stays on screen while the plugin keeps presenting it; the host hides it
// 150 ms after the last present, as the reference host does (SHOWN_MS).
inline constexpr u64 kShownMs = 150;

// Block header hostFlags bits (written by the host).
enum HostFlag : u32 {
    HostDraws = 1,
    HostCommandWaiting = 2,
    HostWatchesCommands = 4,
    HostTouchSpansPicture = 8,
    HostAspectFlag = 16,
    HostSlices = 32,
    HostFlyingMap = 64,
    HostWideFlag = 128,
    HostPelagoPlace = 256,
};

// Flags PortStar claims for now: only that the host draws the plugin UI. Bits such as
// HostTouchSpansPicture change how the plugin maps touches and are added later, with touch.
inline constexpr u32 kHostFlagsClaimed = HostDraws;

enum SlotFlag : u8 {
    SlotBuilding = 1,
    SlotOverflow = 2,
};

// Display-list commands (stars-deluxe/plugin/Includes/UI/Record.hpp).
enum class Op : u8 {
    FillRect = 1,   // s16 radius | x y | w h | colour
    StrokeRect = 2, // s16 radius | x y | w h | colour | s16 thickness
    Line = 3,       // s16 width | x0 y0 | x1 y1 | colour
    Triangle = 4,   // ax ay | bx by | cx cy | colour
    Text = 5,       // u8 font, u8 length | x y | w h | colour | outline | utf-8
    Image = 6,      // fmt, flags | dst x y w h | src x y w h | u32 address | w h stride | tint
    Clip = 7,       // radius | x y | w h
    Strips = 8,     // columns, count | x y | w h | colours
    Tag = 9,        // u16 id | u16 duration | kind | extra
    Font = 10,      // u32 FontInfo address
    Shadow = 11,    // s16 radius | x y | w h
    Gradient = 12,  // s16 radius | x y | w h | top | mid | bottom
    Art = 13,       // u16 art id | x y | w h | flags
    Scale = 14,     // u16 scale x1000 | pivot x y
    Path = 15,      // u16 points | colour | points...
    Asset = 16,     // mode, name length | x y w h | colour | insets | name
    Text2 = 17,     // flags, length | x baseline | box w | size | colours | weight/rim/drop/spacing | utf-8
    Wide = 18,      // header: list may draw across the whole 16:9 picture
    Slice = 19,     // alpha, name length | x y w h | src rect | name
};

inline constexpr u8 kText2Italic = 1;
inline constexpr u8 kText2Game = 2;
inline constexpr u8 kFontGame = 1;
inline constexpr u8 kFontLeft = 0x10;
inline constexpr u8 kFontRight = 0x20;
inline constexpr u8 kFontFit = 0x40;
inline constexpr u8 kFontReveal = 0x80;

enum TagKind : u8 {
    TagHpFill = 1,
    TagNumber = 2,
    TagPage = 3,
    TagGroup = 4,
};

enum PageMode : u8 {
    PageEnter = 1,
    PageFade = 2,
    PageInstant = 3,
};

inline constexpr u16 kArtTitle = 1;

inline constexpr u32 kArtLeaving = 1;
inline constexpr u32 kArtMenu = 2;
inline constexpr u32 kArtCard = 4;
inline constexpr u32 kArtSetup = 8;

// --- little-endian helpers (unaligned-safe) ---
inline u16 U16(const u8* p, std::size_t at) {
    return static_cast<u16>(p[at] | (p[at + 1] << 8));
}
inline u32 U32(const u8* p, std::size_t at) {
    return static_cast<u32>(p[at]) | (static_cast<u32>(p[at + 1]) << 8) |
           (static_cast<u32>(p[at + 2]) << 16) | (static_cast<u32>(p[at + 3]) << 24);
}
inline s16 S16(const u8* p, std::size_t at) {
    return static_cast<s16>(U16(p, at));
}

// Parsed block header.
struct BlockHeader {
    u32 version = 0;
    u32 host_flags = 0;
    u32 slots = 0;
    u32 slot_bytes = 0;
    u8 panel = 0;       // 0 off, 1 corner panel, 2 large right, 3 large centred, 4 flying map, 5 Pelago
    u8 touching = 0;    // the plugin's touch cursor is pressing
    s16 cursor_x = 0;   // bottom-screen pixels (320x240)
    s16 cursor_y = 0;
    u8 text_speed = 0;  // low 3 bits: 0 unknown, 1 Slow, 2 Normal, 3 Fast, 4 instant; high bits: recolour opt-outs
    u8 touch_block = 0; // 1: host must not pass screen touches to the game
    u32 size = 0;       // total bytes of the block: kHeaderSize + slots * slot_bytes
};

// Validates a block header; returns false when data is not a version-3 SDXOVL3 block.
bool ParseBlockHeader(const u8* data, std::size_t size, BlockHeader& out);

// One decoded command inside a layer's display list. 'data' points at the command start
// (op byte at data[0], size in 4-byte words at data[1]); 'size' is in bytes.
struct OpView {
    u8 op = 0;
    const u8* data = nullptr;
    u32 size = 0; // bytes, multiple of 4
};

// Walks a display list. Stops at a malformed command (size < 4 or past the end).
template <typename Fn>
void ForEachOp(const std::vector<u8>& list, Fn&& fn) {
    std::size_t at = 0;
    while (at + 4 <= list.size()) {
        const u32 size = static_cast<u32>(list[at + 1]) * 4;
        if (size < 4 || at + size > list.size()) {
            break;
        }
        if (!fn(OpView{list[at], list.data() + at, size})) {
            break;
        }
        at += size;
    }
}

struct ListInfo {
    u32 ops = 0;
    u32 bytes = 0;
    bool well_formed = true;
    bool has_wide = false;
    bool has_title_art = false;
    u32 title_flags = 0;
    std::array<u16, 32> histogram{};
};

// Summarises a display list (counts per op, malformed detection, OpWide / title art flags).
ListInfo DescribeList(const std::vector<u8>& list);

// State of one plugin slot (one UI layer) as tracked by the host.
struct SlotState {
    u32 seq = 0;
    u32 presents = 0;
    s16 x = 0, y = 0, w = 0, h = 0; // layer box in whole screen pixels (400x240 space)
    u16 radius = 0;                 // layer corner radius
    u8 level = 0;                   // stacking level: higher draws above lower
    u16 order = 0;                  // global counter at last present: later draws on top
    u64 last_present_ms = 0;
    bool present_seen = false;
    std::vector<u8> commands; // copy of the slot's display list (empty if never presented)

    bool Visible(u64 now_ms, u64 shown_ms = kShownMs) const {
        return present_seen && !commands.empty() && now_ms >= last_present_ms &&
               now_ms - last_present_ms < shown_ms;
    }
};

// Tracks the plugin's layers across the blocks read from emulated memory.
class Tracker {
public:
    void Reset();

    // Applies the bytes of a whole SDXOVL3 block. Returns true if anything changed
    // (a layer got a new list, or its visibility changed).
    bool Apply(const u8* block, std::size_t size, u64 now_ms);
    bool Apply(const std::vector<u8>& block, u64 now_ms) {
        return Apply(block.data(), block.size(), now_ms);
    }

    // Visibility pass to run every frame (even without a new block) so layers whose last
    // present is older than kShownMs disappear. Returns true if visibility changed.
    bool Tick(u64 now_ms);

    bool Valid() const { return valid_; }
    const BlockHeader& Header() const { return header_; }
    const std::vector<SlotState>& Slots() const { return slots_; }
    std::vector<const SlotState*> VisibleLayers(u64 now_ms) const;
    bool AnyVisible(u64 now_ms) const;
    bool Dirty() const { return dirty_; }
    void ClearDirty() { dirty_ = false; }
    u64 LastChangeMs() const { return last_change_ms_; }

private:
    bool UpdateVisibility(u64 now_ms);

    BlockHeader header_{};
    std::vector<SlotState> slots_;
    std::vector<bool> shown_;
    bool valid_ = false;
    bool dirty_ = false;
    u64 last_change_ms_ = 0;
};

} // namespace VideoCore::Stars
