// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PortStar: software rasterizer for the Stars Deluxe HD overlay display lists (SDXOVL3 v3).
// See stars_overlay_raster.h. Geometry ops only for now (no text/images/assets/art yet).

#include "video_core/stars_overlay_raster.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace VideoCore::Stars {

namespace {

struct Color {
    float r = 0, g = 0, b = 0, a = 0;
};

Color Unpack(u32 v) {
    return Color{static_cast<float>(v & 0xFF) / 255.0f, static_cast<float>((v >> 8) & 0xFF) / 255.0f,
                 static_cast<float>((v >> 16) & 0xFF) / 255.0f,
                 static_cast<float>((v >> 24) & 0xFF) / 255.0f};
}

Color Mix(const Color& a, const Color& b, float t) {
    return Color{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
                 a.a + (b.a - a.a) * t};
}

float Clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// 1/8 screen-pixel s16 field.
inline float F8(const u8* p, std::size_t at) {
    return static_cast<float>(S16(p, at)) / 8.0f;
}

// Signed distance to a rounded box (negative inside), in the box's units.
float RoundedBoxSdf(float px, float py, float cx, float cy, float hw, float hh, float radius) {
    const float r = std::min({radius, hw, hh});
    const float qx = std::fabs(px - cx) - (hw - r);
    const float qy = std::fabs(py - cy) - (hh - r);
    const float ax = std::max(qx, 0.0f);
    const float ay = std::max(qy, 0.0f);
    return std::sqrt(ax * ax + ay * ay) + std::min(std::max(qx, qy), 0.0f) - r;
}

float SegmentDistance(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax, vy = by - ay;
    const float wx = px - ax, wy = py - ay;
    const float len2 = vx * vx + vy * vy;
    float t = len2 > 0.0f ? (wx * vx + wy * vy) / len2 : 0.0f;
    t = Clamp01(t);
    const float dx = px - (ax + vx * t), dy = py - (ay + vy * t);
    return std::sqrt(dx * dx + dy * dy);
}

// OpScale: the whole layer drawn scaled around a pivot (screen coordinates).
struct Mapper {
    float sx = 1.0f, tx = 0.0f;
    float sy = 1.0f, ty = 0.0f;
    float X(float x) const { return x * sx + tx; }
    float Y(float y) const { return y * sy + ty; }
    float W(float w) const { return w * sx; }
    float H(float h) const { return h * sy; }
};

struct ClipShape {
    bool active = false;
    bool rounded = false;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, radius = 0;

    bool Inside(float x, float y) const {
        if (!active) {
            return true;
        }
        if (x < x0 || x >= x1 || y < y0 || y >= y1) {
            return false;
        }
        if (rounded && radius > 0.0f) {
            return RoundedBoxSdf(x, y, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (x1 - x0) * 0.5f,
                                 (y1 - y0) * 0.5f, radius) <= 0.0f;
        }
        return true;
    }
};

struct Ctx {
    u8* pixels = nullptr;
    int width = 0, height = 0;
    float scale = 3.0f; // output pixels per 400x240 unit
    float ox = 0.0f, oy = 0.0f;
    ClipShape base_clip;  // the layer's own box (or the wide box)
    ClipShape clip;       // base clip intersected with the active OpClip rectangle
    ClipShape extra_clip; // the active OpClip rectangle (intersected with base if both rounded)
    bool has_extra = false;
    Mapper map;
    Rasterizer::Stats* stats = nullptr;

    bool Clipped(float x, float y) const {
        if (!base_clip.Inside(x, y)) {
            return false;
        }
        if (has_extra && !extra_clip.Inside(x, y)) {
            return false;
        }
        return true;
    }
};

inline void BlendPixel(Ctx& c, int ix, int iy, const Color& col, float coverage) {
    float a = col.a * coverage;
    if (a <= 0.0f || ix < 0 || iy < 0 || ix >= c.width || iy >= c.height) {
        return;
    }
    if (a > 1.0f) {
        a = 1.0f;
    }
    u8* p = c.pixels + (static_cast<std::size_t>(iy) * c.width + ix) * 4;
    const float da = p[3] / 255.0f;
    const float out_a = a + da * (1.0f - a);
    if (out_a <= 0.0f) {
        return;
    }
    const float k = da * (1.0f - a);
    const float inv = 1.0f / out_a;
    const float r = (col.r * a + (p[0] / 255.0f) * k) * inv;
    const float g = (col.g * a + (p[1] / 255.0f) * k) * inv;
    const float b = (col.b * a + (p[2] / 255.0f) * k) * inv;
    p[0] = static_cast<u8>(std::lround(Clamp01(r) * 255.0f));
    p[1] = static_cast<u8>(std::lround(Clamp01(g) * 255.0f));
    p[2] = static_cast<u8>(std::lround(Clamp01(b) * 255.0f));
    p[3] = static_cast<u8>(std::lround(Clamp01(out_a) * 255.0f));
}

// Pixel-centre coverage of a shape given its signed distance (in space units; negative inside).
inline float Coverage(float sdf, float scale) {
    return Clamp01(0.5f - sdf * scale);
}

// Iterates the output pixels covered by a space-space box; fn(ix, iy, space_x, space_y).
template <typename Fn>
void ForEachPixel(Ctx& c, float x0, float y0, float x1, float y1, Fn&& fn) {
    int ix0 = static_cast<int>(std::floor(c.ox + x0 * c.scale)) - 1;
    int iy0 = static_cast<int>(std::floor(c.oy + y0 * c.scale)) - 1;
    int ix1 = static_cast<int>(std::ceil(c.ox + x1 * c.scale)) + 1;
    int iy1 = static_cast<int>(std::ceil(c.oy + y1 * c.scale)) + 1;
    ix0 = std::max(ix0, 0);
    iy0 = std::max(iy0, 0);
    ix1 = std::min(ix1, c.width - 1);
    iy1 = std::min(iy1, c.height - 1);
    for (int iy = iy0; iy <= iy1; ++iy) {
        const float sy = (static_cast<float>(iy) + 0.5f - c.oy) / c.scale;
        for (int ix = ix0; ix <= ix1; ++ix) {
            const float sx = (static_cast<float>(ix) + 0.5f - c.ox) / c.scale;
            fn(ix, iy, sx, sy);
        }
    }
}

// --- primitives (coordinates already mapped to the layer's 400x240 space) ---

void FillRoundedBox(Ctx& c, float x, float y, float w, float h, float radius, const Color& col) {
    if (w <= 0.0f || h <= 0.0f || col.a <= 0.0f) {
        return;
    }
    const float cx = x + w * 0.5f, cy = y + h * 0.5f, hw = w * 0.5f, hh = h * 0.5f;
    const float r = std::max(0.0f, radius);
    const float pad = 1.0f / c.scale + 0.01f;
    ForEachPixel(c, x - pad, y - pad, x + w + pad, y + h + pad, [&](int ix, int iy, float sx, float sy) {
        if (!c.Clipped(sx, sy)) {
            return;
        }
        const float sdf = RoundedBoxSdf(sx, sy, cx, cy, hw, hh, r);
        // Hard clip only where the clip is not rounded; AA everywhere else.
        const float cov = Coverage(sdf, c.scale);
        if (cov > 0.0f) {
            BlendPixel(c, ix, iy, col, cov);
        }
    });
}

void FillRoundedGradient(Ctx& c, float x, float y, float w, float h, float radius, const Color& top,
                         const Color& mid, const Color& bottom) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float cx = x + w * 0.5f, cy = y + h * 0.5f, hw = w * 0.5f, hh = h * 0.5f;
    const float r = std::max(0.0f, radius);
    const float pad = 1.0f / c.scale + 0.01f;
    ForEachPixel(c, x - pad, y - pad, x + w + pad, y + h + pad, [&](int ix, int iy, float sx, float sy) {
        if (!c.Clipped(sx, sy)) {
            return;
        }
        const float cov = Coverage(RoundedBoxSdf(sx, sy, cx, cy, hw, hh, r), c.scale);
        if (cov <= 0.0f) {
            return;
        }
        const float t = Clamp01((sy - y) / h);
        const Color col = t < 0.5f ? Mix(top, mid, t * 2.0f) : Mix(mid, bottom, (t - 0.5f) * 2.0f);
        BlendPixel(c, ix, iy, col, cov);
    });
}

void StrokeRoundedBox(Ctx& c, float x, float y, float w, float h, float radius, const Color& col,
                      float thickness) {
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f || col.a <= 0.0f) {
        return;
    }
    const float t = thickness;
    const float inner_x = x + t, inner_y = y + t;
    const float inner_w = w - 2.0f * t, inner_h = h - 2.0f * t;
    const float inner_r = std::max(0.0f, radius - t);
    const float outer_r = std::max(0.0f, radius);
    const float pad = 1.0f / c.scale + 0.01f;
    ForEachPixel(c, x - pad, y - pad, x + w + pad, y + h + pad, [&](int ix, int iy, float sx, float sy) {
        if (!c.Clipped(sx, sy)) {
            return;
        }
        const float outer = Coverage(RoundedBoxSdf(sx, sy, x + w * 0.5f, y + h * 0.5f, w * 0.5f,
                                                   h * 0.5f, outer_r), c.scale);
        if (outer <= 0.0f) {
            return;
        }
        float inner = 0.0f;
        if (inner_w > 0.0f && inner_h > 0.0f) {
            inner = Coverage(RoundedBoxSdf(sx, sy, inner_x + inner_w * 0.5f, inner_y + inner_h * 0.5f,
                                           inner_w * 0.5f, inner_h * 0.5f, inner_r), c.scale);
        }
        const float cov = Clamp01(outer - inner);
        if (cov > 0.0f) {
            BlendPixel(c, ix, iy, col, cov);
        }
    });
}

void DrawLine(Ctx& c, float x0, float y0, float x1, float y1, float width, const Color& col) {
    if (width <= 0.0f || col.a <= 0.0f) {
        return;
    }
    const float half = width * 0.5f;
    const float pad = half + 1.0f / c.scale + 0.01f;
    ForEachPixel(c, std::min(x0, x1) - pad, std::min(y0, y1) - pad, std::max(x0, x1) + pad,
                 std::max(y0, y1) + pad, [&](int ix, int iy, float sx, float sy) {
                     if (!c.Clipped(sx, sy)) {
                         return;
                     }
                     const float sdf = SegmentDistance(sx, sy, x0, y0, x1, y1) - half;
                     const float cov = Coverage(sdf, c.scale);
                     if (cov > 0.0f) {
                         BlendPixel(c, ix, iy, col, cov);
                     }
                 });
}

// Generic filled polygon (Path, Triangle), supersampled 3x3 inside the pixel.
void FillPolygon(Ctx& c, const float* pts, int count, const Color& col) {
    if (count < 3 || col.a <= 0.0f) {
        return;
    }
    float minx = pts[0], maxx = pts[0], miny = pts[1], maxy = pts[1];
    for (int i = 1; i < count; ++i) {
        minx = std::min(minx, pts[i * 2]);
        maxx = std::max(maxx, pts[i * 2]);
        miny = std::min(miny, pts[i * 2 + 1]);
        maxy = std::max(maxy, pts[i * 2 + 1]);
    }
    const float pad = 1.0f / c.scale + 0.01f;
    const auto inside = [&](float px, float py) {
        bool in = false;
        for (int i = 0, j = count - 1; i < count; j = i++) {
            const float xi = pts[i * 2], yi = pts[i * 2 + 1];
            const float xj = pts[j * 2], yj = pts[j * 2 + 1];
            if (((yi > py) != (yj > py)) &&
                (px < (xj - xi) * (py - yi) / (yj - yi) + xi)) {
                in = !in;
            }
        }
        return in;
    };
    ForEachPixel(c, minx - pad, miny - pad, maxx + pad, maxy + pad, [&](int ix, int iy, float sx,
                                                                          float sy) {
        if (!c.Clipped(sx, sy)) {
            return;
        }
        const float step = 1.0f / (c.scale * 3.0f);
        int hits = 0;
        for (int oy = 0; oy < 3; ++oy) {
            for (int ox = 0; ox < 3; ++ox) {
                const float px = sx + (ox - 1) * step;
                const float py = sy + (oy - 1) * step;
                if (inside(px, py)) {
                    ++hits;
                }
            }
        }
        if (hits > 0) {
            BlendPixel(c, ix, iy, col, static_cast<float>(hits) / 9.0f);
        }
    });
}

void DrawShadow(Ctx& c, float x, float y, float w, float h, float radius) {
    // Reference host: four rounded rects growing outwards, black 0x1E.
    const Color black{0.0f, 0.0f, 0.0f, 0x1E / 255.0f};
    for (int k = 4; k >= 1; --k) {
        const float g = k * 1.1f;
        FillRoundedBox(c, x - g, y + 2.5f - g, w + 2.0f * g, h + 2.0f * g, radius + g, black);
    }
}

void DrawStrips(Ctx& c, const u8* d, std::size_t size, const Mapper& m) {
    const bool columns = d[2] != 0;
    const int count = d[3];
    if (count <= 0 || 12 + count * 4 > static_cast<int>(size)) {
        return;
    }
    const float x = m.X(F8(d, 4)), y = m.Y(F8(d, 6)), w = m.W(F8(d, 8)), h = m.H(F8(d, 10));
    if (!columns && count >= 4 && w >= 4.0f) {
        // Vertical multi-stop gradient over the stacked rects.
        const float total_h = count * h;
        ForEachPixel(c, x, y, x + w, y + total_h, [&](int ix, int iy, float sx, float sy) {
            if (!c.Clipped(sx, sy)) {
                return;
            }
            const float t = Clamp01((sy - y) / total_h) * count - 0.5f;
            const int i0 = std::clamp(static_cast<int>(std::floor(t)), 0, count - 1);
            const int i1 = std::min(i0 + 1, count - 1);
            const float f = Clamp01(t - std::floor(t));
            const Color col = Mix(Unpack(U32(d, 12 + i0 * 4)), Unpack(U32(d, 12 + i1 * 4)), f);
            BlendPixel(c, ix, iy, col, 1.0f);
        });
    } else {
        for (int i = 0; i < count; ++i) {
            const Color col = Unpack(U32(d, 12 + i * 4));
            const float rx = columns ? x + i * w : x;
            const float ry = columns ? y : y + i * h;
            // No AA on strips, as in the reference host.
            ForEachPixel(c, rx, ry, rx + w, ry + h, [&](int ix, int iy, float sx, float sy) {
                if (sx >= rx && sx < rx + w && sy >= ry && sy < ry + h && c.Clipped(sx, sy)) {
                    BlendPixel(c, ix, iy, col, 1.0f);
                }
            });
        }
    }
}

} // namespace

Rasterizer::Rasterizer(int width, int height) {
    Resize(width, height);
}

void Rasterizer::Resize(int width, int height) {
    width_ = std::max(0, width);
    height_ = std::max(0, height);
    pixels_.assign(static_cast<std::size_t>(width_) * height_ * 4, 0);
    has_content_ = false;
}

void Rasterizer::Clear() {
    std::fill(pixels_.begin(), pixels_.end(), 0);
    has_content_ = false;
    stats_ = Stats{};
}

void Rasterizer::RenderLayers(const std::vector<const SlotState*>& layers, const PictureRect& picture) {
    stats_ = Stats{};
    if (width_ <= 0 || height_ <= 0 || picture.h <= 0) {
        return;
    }
    const float scale = static_cast<float>(picture.h) / 240.0f;
    const float ox = static_cast<float>(picture.x) + (static_cast<float>(picture.w) - 400.0f * scale) * 0.5f;
    const float oy = static_cast<float>(picture.y);

    for (const SlotState* layer : layers) {
        if (layer == nullptr || layer->commands.empty()) {
            continue;
        }
        ++stats_.layers;
        const std::vector<u8>& list = layer->commands;
        const ListInfo info = DescribeList(list);

        Ctx c;
        c.pixels = pixels_.data();
        c.width = width_;
        c.height = height_;
        c.scale = scale;
        c.ox = ox;
        c.oy = oy;
        c.stats = &stats_;

        // Base clip: the layer's box (rounded) or, when the list has OpWide, a box wide enough
        // for the whole 16:9 picture clipped only at the layer's top and bottom.
        c.base_clip.active = true;
        c.base_clip.x0 = info.has_wide ? -1000.0f : static_cast<float>(layer->x);
        c.base_clip.y0 = static_cast<float>(layer->y);
        c.base_clip.x1 = info.has_wide ? 1400.0f : static_cast<float>(layer->x + layer->w);
        c.base_clip.y1 = static_cast<float>(layer->y + layer->h);
        c.base_clip.rounded = !info.has_wide && layer->radius > 0;
        c.base_clip.radius = static_cast<float>(layer->radius);

        // OpScale (emitted first): the whole layer drawn scaled around a pivot.
        for (const u8* d = list.data(); d < list.data() + list.size() && std::size_t(d - list.data()) + 4 <= list.size();) {
            const u32 size = static_cast<u32>(d[1]) * 4;
            if (size < 4) {
                break;
            }
            if (d[0] == static_cast<u8>(Op::Scale) && size >= 12) {
                const int milli = U16(d, 2);
                if (milli >= 100 && milli <= 4000) {
                    const float s = static_cast<float>(milli) / 1000.0f;
                    const float px = F8(d, 4), py = F8(d, 6);
                    c.map.sx = s;
                    c.map.sy = s;
                    c.map.tx = px * (1.0f - s);
                    c.map.ty = py * (1.0f - s);
                }
                break;
            }
            d += size;
        }

        ForEachOp(list, [&](const OpView& v) {
            const u8* d = v.data;
            const u32 size = v.size;
            const Mapper& m = c.map;
            switch (static_cast<Op>(v.op)) {
            case Op::Wide:
                c.has_extra = false;
                break;
            case Op::Clip:
                c.has_extra = false;
                if (size >= 12) {
                    const int rr = d[2];
                    const float x = m.X(F8(d, 4)), y = m.Y(F8(d, 6));
                    const float w = m.W(F8(d, 8)), h = m.H(F8(d, 10));
                    c.extra_clip.active = true;
                    c.extra_clip.rounded = rr > 0;
                    c.extra_clip.radius = static_cast<float>(rr);
                    c.extra_clip.x0 = x;
                    c.extra_clip.y0 = y;
                    c.extra_clip.x1 = x + w;
                    c.extra_clip.y1 = y + h;
                    c.has_extra = true;
                }
                break;
            case Op::Scale:
                break;
            case Op::Shadow:
                if (size >= 12) {
                    ++stats_.shapes;
                    DrawShadow(c, m.X(F8(d, 4)), m.Y(F8(d, 6)), m.W(F8(d, 8)), m.H(F8(d, 10)),
                               F8(d, 2) * std::max(m.sx, 0.01f));
                }
                break;
            case Op::Gradient:
                if (size >= 24) {
                    ++stats_.shapes;
                    FillRoundedGradient(c, m.X(F8(d, 4)), m.Y(F8(d, 6)), m.W(F8(d, 8)), m.H(F8(d, 10)),
                                        F8(d, 2) * std::max(m.sx, 0.01f), Unpack(U32(d, 12)),
                                        Unpack(U32(d, 16)), Unpack(U32(d, 20)));
                }
                break;
            case Op::FillRect:
                if (size >= 16) {
                    ++stats_.shapes;
                    FillRoundedBox(c, m.X(F8(d, 4)), m.Y(F8(d, 6)), m.W(F8(d, 8)), m.H(F8(d, 10)),
                                   F8(d, 2) * std::max(m.sx, 0.01f), Unpack(U32(d, 12)));
                }
                break;
            case Op::StrokeRect:
                if (size >= 20) {
                    ++stats_.shapes;
                    StrokeRoundedBox(c, m.X(F8(d, 4)), m.Y(F8(d, 6)), m.W(F8(d, 8)), m.H(F8(d, 10)),
                                     F8(d, 2) * std::max(m.sx, 0.01f), Unpack(U32(d, 12)),
                                     m.W(F8(d, 16)));
                }
                break;
            case Op::Line:
                if (size >= 16) {
                    ++stats_.shapes;
                    DrawLine(c, m.X(F8(d, 4)), m.Y(F8(d, 6)), m.X(F8(d, 8)), m.Y(F8(d, 10)),
                             m.W(F8(d, 2)), Unpack(U32(d, 12)));
                }
                break;
            case Op::Triangle:
                if (size >= 20) {
                    ++stats_.shapes;
                    const float pts[6] = {m.X(F8(d, 4)), m.Y(F8(d, 6)), m.X(F8(d, 8)),
                                          m.Y(F8(d, 10)), m.X(F8(d, 12)), m.Y(F8(d, 14))};
                    FillPolygon(c, pts, 3, Unpack(U32(d, 16)));
                }
                break;
            case Op::Path: {
                const int n = S16(d, 2);
                if (n >= 3 && static_cast<u32>(8 + 4 * n) <= size) {
                    ++stats_.shapes;
                    std::vector<float> pts(static_cast<std::size_t>(n) * 2);
                    for (int i = 0; i < n; ++i) {
                        pts[i * 2] = m.X(F8(d, 8 + 4 * i));
                        pts[i * 2 + 1] = m.Y(F8(d, 10 + 4 * i));
                    }
                    FillPolygon(c, pts.data(), n, Unpack(U32(d, 4)));
                }
                break;
            }
            case Op::Strips:
                ++stats_.shapes;
                DrawStrips(c, d, size, m);
                break;
            case Op::Tag:
                // Tags drive motion/animations; nothing to draw by themselves (ignored for now).
                break;
            case Op::Font:
                break;
            case Op::Text:
            case Op::Text2:
            case Op::Image:
            case Op::Asset:
            case Op::Slice:
            case Op::Art:
            default:
                ++stats_.skipped; // not implemented yet
                break;
            }
            ++stats_.ops;
            return true;
        });
    }
    has_content_ = true;
}

} // namespace VideoCore::Stars
