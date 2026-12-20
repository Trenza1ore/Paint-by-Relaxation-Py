#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pbr {

using Color = std::array<std::uint8_t, 3>;
using Point = std::array<double, 2>;            // x, y at pixel centers
using StrokeId = std::uint32_t;                 // 0 denotes bare canvas
using Flow = std::vector<std::array<float, 2>>; // forward dx, dy in pixels, row-major

class Image {
  public:
    Image(int width, int height, Color fill = {});
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    std::size_t size() const noexcept { return pixels_.size(); }
    Color* data() noexcept { return pixels_.data(); }
    const Color* data() const noexcept { return pixels_.data(); }
    Color& operator()(int x, int y);
    const Color& operator()(int x, int y) const;

  private:
    int width_, height_;
    std::vector<Color> pixels_;
};

Image read_ppm(const std::string& file);
void write_ppm(const Image& image, const std::string& file);

struct Stroke {
    std::vector<Point> points;
    int radius = 1;
    Color color{};
};

struct Weights {
    double appearance = 1.0;
    double area = 4.0;
    double stroke = 180.0;
    double coverage = 80.0;
    double membrane = 320.0;
    double edge_boost = 1.0;       // Sobel edge multiplier is 1 + edge_boost
    double edge_threshold = 120.0; // unnormalized 3x3 Sobel magnitude
    double curvature = 8.0;        // squared second differences of control points
};

struct Settings {
    std::vector<int> radii{8, 4, 2}; // sorted coarse to fine by the painter
    int passes = 2;
    int min_radius = 1;
    int max_radius = 16;
    int min_points = 1;
    int max_points = 12;
    int window = 5;          // odd side length of a DP neighborhood
    int max_iterations = 32; // safety cap per suggestion
    double threshold = 0.0;  // H in the report, section 8.1
    double grid_step = 1.5;  // placement cell width in radii
    std::uint32_t seed = 1;
    Color canvas{255, 255, 255};
    Weights weights{};
    int subpixel_levels = 1;       // 0, 1, 2, 3 for pixel, half, quarter, eighth
    bool prevent_reversals = true; // disallow zero links and backward turns during search

    // Presets for the 469 x 467 photograph from the technical report.
    static Settings one_layer();
    static Settings two_layer();
};

// These options affect only the final compositing pass.
struct RenderOptions {
    double opacity = 1.0;
    double softness = 0.0; // fraction of radius used for edge falloff
    double bristles = 0.0; // noise modulation of opacity
    double relief = 0.0;   // bristle height-field lighting
    double color_jitter = 0.0;
    double intensity_jitter = 0.0;
    bool pseudocolor = false;
    std::uint32_t seed = 1;
    int supersample = 4; // samples per axis, one of 1, 2, 4, 8
};

struct Energy {
    double appearance, area, stroke, coverage, membrane, curvature = 0;
    double total() const { return appearance + area + stroke + coverage + membrane + curvature; }
};

struct Stats {
    std::uint64_t proposals = 0, added = 0, modified = 0, deleted = 0;
    std::uint64_t accepted() const { return added + modified + deleted; }
};

// A supplied H x W weight map replaces the Sobel multiplier.
// Editing operations use persistent creation-order IDs, never vector offsets.
class Painter {
  public:
    explicit Painter(Image source, Settings settings = {}, std::vector<double> weight_map = {});
    ~Painter();
    Painter(Painter&&) noexcept;
    Painter& operator=(Painter&&) noexcept;
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    int width() const;
    int height() const;
    void run(bool video = false);
    void place_layer(int radius);
    void reactivate_all();
    void resize_all();
    void recolor_all();

    // Suggestions are accepted only if the exact energy decreases.
    StrokeId add_stroke(double x, double y, int radius);
    StrokeId suggest(Stroke stroke); // 0 on rejection
    bool reactivate(StrokeId id);    // true on replacement or deletion

    // Explicit edits bypass energy acceptance. Later strokes can cover locked ones.
    StrokeId insert(Stroke stroke, bool locked = false);
    void erase(StrokeId id);
    void set_locked(StrokeId id, bool value);
    bool locked(StrokeId id) const;
    StrokeId pick(int x, int y) const;
    std::vector<StrokeId> ids() const;
    Stroke stroke(StrokeId id) const;

    void set_weights(Weights weights);
    void set_weight_map(std::vector<double> map = {}); // empty restores Sobel
    void set_canvas(Image canvas);
    std::vector<double> appearance_weights() const;
    // Warm start for the next same-size source. Empty flow keeps positions.
    void advance(Image next, const Flow& flow = {});
    Image render(const RenderOptions& options = {}) const;
    Energy energy() const;
    Stats stats() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

Flow estimate_flow(const Image& previous, const Image& next);
Image paint(Image source, const Settings& settings = {}, std::vector<double> weight_map = {},
            const RenderOptions& options = {});

} // namespace pbr
