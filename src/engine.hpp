#pragma once
#include "search.hpp"

#include <random>

namespace pbr {

struct Painter::Impl {
    using Record = detail::Record;
    struct Fragment {
        StrokeId id;
        Color color;
    };
    struct Cache {
        std::uint32_t pixel_stamp = 0, disc_stamp = 0;
        double pixel = 0, disc = 0;
    };
    enum class Change { rejected, modified, deleted };

    Image source, canvas;
    int w, h;
    Settings cfg;
    std::vector<double> user_map, weights, errors;
    detail::Records layers;
    std::vector<std::vector<Fragment>> fragments;
    StrokeId next_id = 1;
    Stats counters;
    long double appearance = 0, membrane = 0, curvature = 0;
    std::int64_t area = 0, empty = 0;
    std::mt19937 random;
    detail::Rasterizer rasterize;
    detail::PathSearch search;
    std::vector<Cache> cache;
    std::uint32_t stamp = 0;
    std::vector<detail::Vec> gradient;
    int gradient_radius = 0;

    Impl(Image input, Settings settings, std::vector<double> map);
    void refresh();
    void validate_radius(int r) const;
    void validate(const Stroke& stroke) const;
    void check_image(const Image& image) const;
    void update_error(int pixel);
    void attach(StrokeId id, const Record& record);
    void detach(StrokeId id, const Record& record);
    Color visible(int p) const {
        const auto& f = fragments[p];
        return f.empty() ? canvas.data()[p] : f.back().color;
    }
    // Ip relative to P-S. Virtually omit S without touching the current painting.
    double pixel_delta(int p, StrokeId id, Color color) const {
        const auto& f = fragments[p];
        if (!f.empty() && f.back().id > id) return 0;
        double base = errors[p];
        bool bare = f.empty();
        if (!bare && f.back().id == id) {
            bare = f.size() == 1;
            Color under = bare ? canvas.data()[p] : f[f.size() - 2].color;
            base = weights[p] * detail::distance(under, source.data()[p]);
        }
        return weights[p] * detail::distance(color, source.data()[p]) - base -
               (bare ? cfg.weights.coverage : 0.);
    }

    Stroke contour(double x, double y, int radius);
    bool relax(StrokeId id, Stroke& stroke);
    long double exact_delta(StrokeId id, const Record& record) const;
    Change propose(StrokeId id, Stroke stroke);
};

} // namespace pbr
