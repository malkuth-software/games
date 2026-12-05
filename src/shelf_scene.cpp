#include "shelf_scene.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace games {

SceneRect SceneRect::united(SceneRect other) const {
    if (other.empty())
        return *this;
    if (empty())
        return other;
    return {std::min(x0, other.x0), std::min(y0, other.y0), std::max(x1, other.x1), std::max(y1, other.y1)};
}
SceneRect SceneRect::intersected(SceneRect other) const {
    const SceneRect out{std::max(x0, other.x0), std::max(y0, other.y0), std::min(x1, other.x1),
                        std::min(y1, other.y1)};
    return out.empty() ? SceneRect{} : out;
}

void SceneLayer::forget() {
    pixels.clear();
    pixels.shrink_to_fit();
    extents.clear();
    extents.shrink_to_fit();
    drawn = false;
}

void take_layer(SceneLayer& layer, std::span<const std::byte> pixels, std::size_t row_bytes, int width,
                int height) {
    const std::size_t columns = static_cast<std::size_t>(std::max(0, width));
    const std::size_t rows = static_cast<std::size_t>(std::max(0, height));
    layer.width = static_cast<int>(columns);
    layer.height = static_cast<int>(rows);
    layer.pixels.resize(columns * rows);
    layer.extents.assign(rows * 2U, 0);
    if (row_bytes < columns * 4U || pixels.size() < row_bytes * rows) {
        layer.drawn = false;
        return;
    }
    for (std::size_t y = 0; y < rows; ++y) {
        std::uint32_t* row = layer.pixels.data() + y * columns;
        std::memcpy(row, pixels.data() + y * row_bytes, columns * 4U);
        std::size_t first = 0;
        while (first < columns && (row[first] >> 24U) == 0U)
            ++first;
        std::size_t end = columns;
        while (end > first && (row[end - 1U] >> 24U) == 0U)
            --end;
        layer.extents[y * 2U] = static_cast<std::int32_t>(first);
        layer.extents[y * 2U + 1U] = static_cast<std::int32_t>(end);
    }
    layer.drawn = true;
}

std::uint32_t over_pixel(std::uint32_t destination, std::uint32_t source) {
    const std::uint32_t alpha = source >> 24U;
    if (alpha == 255U)
        return source;
    if (alpha == 0U)
        return destination;
    // Each byte of the destination times (255 - alpha) / 255, rounded, two bytes at once.
    const std::uint32_t keep = 255U - alpha;
    std::uint32_t red_blue = (destination & 0x00FF00FFU) * keep + 0x00800080U;
    red_blue = ((red_blue + ((red_blue >> 8U) & 0x00FF00FFU)) >> 8U) & 0x00FF00FFU;
    std::uint32_t alpha_green = ((destination >> 8U) & 0x00FF00FFU) * keep + 0x00800080U;
    alpha_green = (alpha_green + ((alpha_green >> 8U) & 0x00FF00FFU)) & 0xFF00FF00U;
    return source + (red_blue | alpha_green);
}

void lay_over(const SceneTarget& target, const SceneLayer& layer, int left, int top, SceneRect clip) {
    if (!layer.drawn)
        return;
    const SceneRect area = clip.intersected(target.bounds()).intersected(layer.bounds().moved(left - layer.x, top - layer.y));
    if (area.empty())
        return;
    const std::size_t columns = static_cast<std::size_t>(layer.width);
    for (int y = area.y0; y < area.y1; ++y) {
        const std::size_t row = static_cast<std::size_t>(y - top);
        // The row's visible pixels, in the target's columns, inside the area.
        const int first = std::max(area.x0, left + layer.extents[row * 2U]);
        const int end = std::min(area.x1, left + layer.extents[row * 2U + 1U]);
        if (first >= end)
            continue;
        const std::uint32_t* source = layer.pixels.data() + row * columns + static_cast<std::size_t>(first - left);
        std::uint32_t* out = target.pixels + static_cast<std::size_t>(y) * target.stride + static_cast<std::size_t>(first);
        const int count = end - first;
        for (int x = 0; x < count; ++x)
            out[x] = over_pixel(out[x], source[x]);
    }
}

void copy_area(const SceneTarget& target, const std::uint32_t* source, std::size_t source_stride, SceneRect area) {
    area = area.intersected(target.bounds());
    if (area.empty() || source == nullptr)
        return;
    const std::size_t bytes = static_cast<std::size_t>(area.x1 - area.x0) * 4U;
    for (int y = area.y0; y < area.y1; ++y) {
        const std::size_t row = static_cast<std::size_t>(y);
        std::memcpy(target.pixels + row * target.stride + static_cast<std::size_t>(area.x0),
                    source + row * source_stride + static_cast<std::size_t>(area.x0), bytes);
    }
}

void SceneFrames::reset(int width, int height) {
    width_ = width;
    height_ = height;
    damage_ = {};
    kept_ = {};
}

SceneRect SceneFrames::repair(const void* address, SceneRect damage) const {
    const SceneRect whole{0, 0, width_, height_};
    std::uint64_t held = 0;
    for (const Kept& kept : kept_)
        if (kept.address == address)
            held = kept.frame;
    if (held == 0 || frame_ - held >= history)
        return whole;
    SceneRect out = damage.intersected(whole);
    for (std::uint64_t n = held + 1U; n <= frame_; ++n)
        out = out.united(damage_[n % history]);
    return out;
}

void SceneFrames::published(const void* address, SceneRect damage) {
    ++frame_;
    damage_[frame_ % history] = damage.intersected(SceneRect{0, 0, width_, height_});
    // Its own place, else the oldest (an empty place holds frame 0).
    Kept* slot = &kept_[0];
    for (Kept& kept : kept_) {
        if (kept.address == address) {
            slot = &kept;
            break;
        }
        if (kept.frame < (*slot).frame)
            slot = &kept;
    }
    *slot = Kept{address, frame_};
}

SceneRect device_cover(double x, double y, double width, double height, double scale) {
    return {static_cast<int>(std::floor(x * scale)), static_cast<int>(std::floor(y * scale)),
            static_cast<int>(std::ceil((x + width) * scale)), static_cast<int>(std::ceil((y + height) * scale))};
}
} // namespace games
