#pragma once
// The shelf's scene (owner, 2026-12-05: the shelf is a composited scene that renders
// through to a surface, as the games do). The shelf draws its parts once into layers of
// premultiplied BGRA device pixels, and each frame lays them into a LiveSurface buffer:
// the fixed wall, header and ticket copied, the shelves and the boxes laid over them at
// the scroll. Only what changed since a buffer was last drawn is laid again. Nothing
// here knows GUI.Forms: ShelfView paints the layers and owns the surface.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
namespace games {

// A half-open rectangle of device pixels [x0, x1) x [y0, y1).
struct SceneRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    [[nodiscard]] bool empty() const {
        return x1 <= x0 || y1 <= y0;
    }
    [[nodiscard]] SceneRect united(SceneRect other) const;
    [[nodiscard]] SceneRect intersected(SceneRect other) const;
    [[nodiscard]] SceneRect moved(int dx, int dy) const {
        return empty() ? SceneRect{} : SceneRect{x0 + dx, y0 + dy, x1 + dx, y1 + dy};
    }
    [[nodiscard]] bool same(SceneRect other) const {
        return x0 == other.x0 && y0 == other.y0 && x1 == other.x1 && y1 == other.y1;
    }
};

// Pixels a frame is laid into: rows of `stride` words, `width` by `height`.
struct SceneTarget {
    std::uint32_t* pixels = nullptr;
    std::size_t stride = 0;
    int width = 0, height = 0;
    [[nodiscard]] SceneRect bounds() const {
        return {0, 0, width, height};
    }
};

// A part of the scene drawn once: premultiplied BGRA pixels whose top-left stands at
// (x, y) of its own space (the shelves' content for shelves and boxes), and for each row
// the extent of its pixels that are not transparent, so laying it skips the rest.
struct SceneLayer {
    int x = 0, y = 0, width = 0, height = 0;
    std::vector<std::uint32_t> pixels;
    std::vector<std::int32_t> extents; // per row: first and one past the last visible pixel
    bool drawn = false;
    [[nodiscard]] SceneRect bounds() const {
        return {x, y, x + width, y + height};
    }
    // Lets the pixels go (a layer far from the view); drawn again when wanted.
    void forget();
};

// Takes a painted picture into `layer` (rows of `row_bytes` bytes, `width` by `height`
// pixels) and finds each row's visible extent.
void take_layer(SceneLayer& layer, std::span<const std::byte> pixels, std::size_t row_bytes, int width,
                int height);
// One premultiplied pixel laid over another (source over).
[[nodiscard]] std::uint32_t over_pixel(std::uint32_t destination, std::uint32_t source);
// Lays `layer` over `target` with its top-left at (left, top) of the target, only inside
// `clip`.
void lay_over(const SceneTarget& target, const SceneLayer& layer, int left, int top, SceneRect clip);
// Copies `area` of `source` (the target's size, rows of `source_stride` words) into the
// target.
void copy_area(const SceneTarget& target, const std::uint32_t* source, std::size_t source_stride, SceneRect area);

// The ages of a surface's buffers, as EGL's buffer age: a buffer keeps the frame it was
// last given, so a frame drawn into it repairs this frame's damage and the damage of the
// frames it missed; a buffer not seen for `history` frames is drawn whole.
class SceneFrames {
  public:
    static constexpr std::size_t history = 8;
    static constexpr std::size_t buffers = 8;
    // A new size: every buffer is stale.
    void reset(int width, int height);
    // What the buffer at `address` must have drawn for a frame that changed `damage`.
    [[nodiscard]] SceneRect repair(const void* address, SceneRect damage) const;
    // The frame drawn into `address`, which changed `damage`, was published.
    void published(const void* address, SceneRect damage);
    [[nodiscard]] std::uint64_t frame() const {
        return frame_;
    }

  private:
    struct Kept {
        const void* address = nullptr;
        std::uint64_t frame = 0;
    };
    int width_ = 0, height_ = 0;
    std::uint64_t frame_ = 0;
    std::array<SceneRect, history> damage_{};
    std::array<Kept, buffers> kept_{};
};

// The device pixels a box in logical units covers at `scale`: from the floor of its
// top-left to the ceiling of its bottom-right.
[[nodiscard]] SceneRect device_cover(double x, double y, double width, double height, double scale);
} // namespace games
