// The shelf's scene (src/shelf_scene.hpp): laying layers into a frame, source over in
// premultiplied BGRA, each row's visible extent, and the buffers' ages.
#include "shelf_scene.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>
using namespace games;

static void require(bool condition, const char* what) {
    if (condition)
        return;
    std::cerr << "shelf_scene_tests: " << what << '\n';
    std::exit(1);
}

static std::uint32_t pixel(unsigned blue, unsigned green, unsigned red, unsigned alpha) {
    return blue | (green << 8U) | (red << 16U) | (alpha << 24U);
}

// Source over by the book: each destination byte times (255 - alpha) / 255, rounded to
// the nearest, added to the source.
static void test_over_pixel() {
    require(over_pixel(pixel(1, 2, 3, 255), pixel(9, 8, 7, 255)) == pixel(9, 8, 7, 255), "opaque replaces");
    require(over_pixel(pixel(1, 2, 3, 255), 0U) == pixel(1, 2, 3, 255), "transparent keeps");
    require(over_pixel(pixel(0, 0, 0, 255), pixel(128, 128, 128, 128)) == pixel(128, 128, 128, 255), "half white on black");
    for (unsigned alpha = 1; alpha < 255; ++alpha)
        for (unsigned value = 0; value < 256; ++value) {
            const unsigned kept = (value * (255U - alpha) * 2U + 255U) / 510U;
            const std::uint32_t source = pixel(0, alpha / 2U, alpha, alpha);
            const std::uint32_t out = over_pixel(pixel(value, value, value, value), source);
            require((out & 0xFFU) == kept, "blue rounds to the nearest");
            require(((out >> 8U) & 0xFFU) == kept + alpha / 2U, "green rounds to the nearest");
            require(((out >> 16U) & 0xFFU) == kept + alpha, "red rounds to the nearest");
            require((out >> 24U) == kept + alpha, "alpha rounds to the nearest");
        }
}

static SceneLayer layer_of(const std::vector<std::uint32_t>& pixels, int width, int height) {
    SceneLayer layer;
    std::vector<std::byte> bytes(pixels.size() * 4U);
    std::memcpy(bytes.data(), pixels.data(), bytes.size());
    take_layer(layer, bytes, static_cast<std::size_t>(width) * 4U, width, height);
    return layer;
}

static void test_take_layer() {
    const std::uint32_t r = pixel(0, 0, 255, 255);
    const std::uint32_t h = pixel(0, 0, 64, 64);
    // Row 0 shows columns 1 and 2, row 1 nothing, row 2 only column 3.
    const SceneLayer layer = layer_of({0, r, h, 0, 0, 0, 0, 0, 0, 0, 0, r}, 4, 3);
    require(layer.drawn && layer.width == 4 && layer.height == 3, "a layer takes the picture");
    require(layer.extents[0] == 1 && layer.extents[1] == 3, "row 0's extent");
    require(layer.extents[2] >= layer.extents[3], "an empty row has no extent");
    require(layer.extents[4] == 3 && layer.extents[5] == 4, "row 2's extent");
    SceneLayer short_rows;
    const std::vector<std::byte> bytes(8);
    take_layer(short_rows, bytes, 8, 4, 1);
    require(!short_rows.drawn, "rows shorter than the width are refused");
}

static void test_lay_over() {
    const std::uint32_t black = pixel(0, 0, 0, 255);
    const std::uint32_t red = pixel(0, 0, 255, 255);
    std::vector<std::uint32_t> frame(6U * 4U, black);
    const SceneTarget target{frame.data(), 6, 6, 4};
    SceneLayer layer = layer_of({red, red, red, red, 0, red}, 3, 2);
    layer.x = 40;
    layer.y = 70; // its own space does not move it: the caller places it
    // Placed at (2, 1), clipped short of column 4.
    lay_over(target, layer, 2, 1, SceneRect{0, 0, 4, 4});
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 6; ++x) {
            const bool in_layer = x >= 2 && x < 5 && y >= 1 && y < 3;
            const bool hole = x == 3 && y == 2;
            const bool clipped = x >= 4;
            const std::uint32_t want = in_layer && !hole && !clipped ? red : black;
            require(frame[static_cast<std::size_t>(y * 6 + x)] == want, "laid inside the clip, transparent kept");
        }
    // Hanging over the frame's edge, nothing is written outside it.
    std::vector<std::uint32_t> guarded(6U * 5U, black);
    const SceneTarget inner{guarded.data(), 6, 6, 4};
    lay_over(inner, layer, 4, 3, SceneRect{-10, -10, 20, 20});
    for (int x = 0; x < 6; ++x)
        require(guarded[static_cast<std::size_t>(24 + x)] == black, "the row past the frame is untouched");
    require(guarded[static_cast<std::size_t>(3 * 6 + 4)] == red && guarded[static_cast<std::size_t>(3 * 6 + 5)] == red,
            "the part inside the frame is laid");
    SceneLayer blank;
    lay_over(target, blank, 0, 0, target.bounds());
}

static void test_copy_area() {
    std::vector<std::uint32_t> source(8U * 3U);
    for (std::size_t i = 0; i < source.size(); ++i)
        source[i] = static_cast<std::uint32_t>(i + 1U);
    std::vector<std::uint32_t> frame(5U * 3U, 0U);
    const SceneTarget target{frame.data(), 5, 5, 3};
    copy_area(target, source.data(), 8, SceneRect{1, 1, 9, 3});
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 5; ++x) {
            const std::uint32_t want = x >= 1 && y >= 1 ? source[static_cast<std::size_t>(y * 8 + x)] : 0U;
            require(frame[static_cast<std::size_t>(y * 5 + x)] == want, "copies the area inside the frame");
        }
}

static void test_frames() {
    SceneFrames frames;
    frames.reset(100, 50);
    const SceneRect whole{0, 0, 100, 50};
    int a = 0, b = 0, c = 0;
    require(frames.repair(&a, SceneRect{1, 1, 2, 2}).same(whole), "a buffer never drawn is drawn whole");
    frames.published(&a, whole);
    require(frames.repair(&b, SceneRect{1, 1, 2, 2}).same(whole), "another new buffer is drawn whole");
    frames.published(&b, SceneRect{10, 10, 20, 20});
    // a missed b's frame; b missed nothing.
    require(frames.repair(&a, SceneRect{30, 30, 40, 40}).same(SceneRect{10, 10, 40, 40}), "a repairs what it missed");
    require(frames.repair(&b, SceneRect{30, 30, 40, 40}).same(SceneRect{30, 30, 40, 40}), "b repairs this frame only");
    frames.published(&a, SceneRect{30, 30, 40, 40});
    for (std::size_t n = 0; n < SceneFrames::history; ++n)
        frames.published(&c, SceneRect{0, 0, 1, 1});
    require(frames.repair(&b, SceneRect{}).same(whole), "a buffer behind the history is drawn whole");
    require(frames.repair(&c, SceneRect{}).empty(), "the newest buffer with nothing new repairs nothing");
    frames.reset(100, 50);
    require(frames.repair(&c, SceneRect{}).same(whole), "a new size makes every buffer stale");
    frames.published(&c, whole);
    require(frames.repair(&c, SceneRect{90, 40, 200, 200}).same(SceneRect{90, 40, 100, 50}),
            "damage past the frame is cut to it");
}

static void test_device_cover() {
    require(device_cover(1.25, 2.5, 3, 1, 2).same(SceneRect{2, 5, 9, 7}), "floor of the start, ceiling of the end");
    require(device_cover(-1.5, 0, 1, 1, 1).same(SceneRect{-2, 0, 0, 1}), "negative starts floor down");
    require(SceneRect{0, 0, 2, 2}.intersected(SceneRect{2, 0, 4, 2}).empty(), "touching rectangles do not meet");
    require(SceneRect{}.united(SceneRect{1, 1, 2, 2}).same(SceneRect{1, 1, 2, 2}), "an empty rectangle adds nothing");
}

int main() {
    test_over_pixel();
    test_take_layer();
    test_lay_over();
    test_copy_area();
    test_frames();
    test_device_cover();
    std::cout << "shelf_scene_tests passed\n";
    return 0;
}
