#include "geometry.hpp"

#include <stdexcept>

namespace pbr::detail {
namespace {

// Reproducible lattice noise, with analytic first derivatives for Appendix A.3.
double random_value(std::uint32_t seed, int x, int y) {
    std::uint32_t v = seed ^ (std::uint32_t(x) * 0x9e3779b9u) ^ (std::uint32_t(y) * 0x85ebca6bu);
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    v ^= v >> 16;
    return v / 2147483647.5 - 1;
}

struct Noise {
    double value, dx, dy;
};
double smooth(double u) {
    return u * u * (3 - 2 * u);
}

Noise noise(std::uint32_t seed, double x, double y) {
    int i = int(std::floor(x)), j = int(std::floor(y));
    double u = x - i, v = y - j;
    double a = random_value(seed, i, j), b = random_value(seed, i + 1, j);
    double c = random_value(seed, i, j + 1), d = random_value(seed, i + 1, j + 1);
    double lo = a + (b - a) * smooth(u), hi = c + (d - c) * smooth(u);
    return {lo + (hi - lo) * smooth(v),
            6 * u * (1 - u) * ((b - a) * (1 - smooth(v)) + (d - c) * smooth(v)),
            6 * v * (1 - v) * (hi - lo)};
}

void draw(Color* dest, const std::vector<Hit>& hits, StrokeId id, const Stroke& stroke,
          const RenderOptions& opts) {
    const double r = stroke.radius;
    std::uint32_t seed = opts.seed + id * 0x9e3779b9u;
    Color color{};
    double intensity = 1 + opts.intensity_jitter * random_value(seed, 1, 0);
    for (int k = 0; k < 3; ++k) {
        double z = random_value(seed, 2, k);
        color[k] = opts.pseudocolor
                       ? channel(127.5 * (z + 1))
                       : channel(stroke.color[k] * intensity + 255 * opts.color_jitter * z);
    }
    if (opts.opacity == 1 && !opts.softness && !opts.bristles && !opts.relief) {
        for (const auto& hit : hits) dest[hit.pixel] = color;
        return;
    }
    for (const auto& hit : hits) {
        auto& pixel = dest[hit.pixel];
        double alpha = opts.opacity, light = 1.;
        if (opts.softness > 0) {
            double edge = (1 - std::sqrt(hit.distance2) / r) / opts.softness;
            alpha *= smooth(std::clamp(edge, 0., 1.));
        }
        if (opts.bristles > 0 || opts.relief > 0) {
            constexpr double fs = .055, ft = .82;
            auto n = noise(seed, fs * hit.s, ft * r * hit.t);
            alpha *= 1 - opts.bristles * .5 * (1 - n.value);
            // Local Jacobian of (s,t) along the closest spline segment.
            double hx = fs * n.dx * hit.tx - ft * n.dy * hit.ty;
            double hy = fs * n.dx * hit.ty + ft * n.dy * hit.tx;
            light += opts.relief * (std::abs(.6 * hx - .8 * hy) - .2);
        }
        for (int k = 0; k < 3; ++k)
            pixel[k] = channel(pixel[k] * (1 - alpha) + std::min(255., color[k] * light) * alpha);
    }
}

// Each sample has its own ordered paint stack. Resolve only after compositing
// the entire tile so adjacent strokes never blend with hidden paint.
Image supersampled(const Image& canvas, const Records& layers, const RenderOptions& opts) {
    constexpr int tile = 64;
    const int w = canvas.width(), h = canvas.height();
    const int nx = (w + tile - 1) / tile, ny = (h + tile - 1) / tile;
    const int n = opts.supersample, stride = tile * n;
    struct Brush {
        StrokeId id;
        const Stroke& stroke;
        std::vector<Vec> path;
    };
    std::vector<Brush> brushes;
    brushes.reserve(layers.size());
    std::vector<std::vector<std::size_t>> bins(nx * ny);
    for (const auto& [id, rec] : layers) {
        const auto& s = rec.stroke;
        const std::size_t index = brushes.size();
        brushes.push_back({id, s, spline(s)});
        double x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (Vec v : brushes.back().path) {
            x0 = std::min(x0, v.x);
            x1 = std::max(x1, v.x);
            y0 = std::min(y0, v.y);
            y1 = std::max(y1, v.y);
        }
        // A half-pixel halo includes partial coverage at tile boundaries.
        const double margin = s.radius + .5;
        int left = std::max(0, int(x0 - margin) / tile),
            right = std::min(nx - 1, int(x1 + margin) / tile);
        int top = std::max(0, int(y0 - margin) / tile),
            bottom = std::min(ny - 1, int(y1 + margin) / tile);
        for (int y = top; y <= bottom; ++y)
            for (int x = left; x <= right; ++x) bins[y * nx + x].push_back(index);
    }
    Image out = canvas;
    Rasterizer raster(stride, stride);
    std::vector<Color> buffer(stride * stride);
    std::vector<Hit> hits;
    for (int ty = 0; ty < ny; ++ty)
        for (int tx = 0; tx < nx; ++tx) {
            const auto& order = bins[ty * nx + tx];
            if (order.empty()) continue;
            int ox = tx * tile, oy = ty * tile;
            int tw = std::min(w - ox, tile), th = std::min(h - oy, tile);
            for (int y = 0; y < th * n; ++y)
                for (int x = 0; x < tw; ++x)
                    std::fill_n(buffer.data() + y * stride + x * n, n, canvas(ox + x, oy + y / n));
            for (auto i : order) {
                const auto& brush = brushes[i];
                raster.scan(brush.path, brush.stroke.radius, ox, oy, n, hits);
                draw(buffer.data(), hits, brush.id, brush.stroke, opts);
            }
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x) {
                    int sum[3] = {};
                    for (int j = 0; j < n; ++j)
                        for (int i = 0; i < n; ++i) {
                            Color c = buffer[(y * n + j) * stride + x * n + i];
                            for (int k = 0; k < 3; ++k) sum[k] += c[k];
                        }
                    auto& result = out(ox + x, oy + y);
                    for (int k = 0; k < 3; ++k)
                        result[k] = std::uint8_t((sum[k] + n * n / 2) / (n * n));
                }
        }
    return out;
}
} // namespace

Image composite(const Image& canvas, const Records& layers, const RenderOptions& opts) {
    for (double v : {opts.opacity, opts.softness, opts.bristles, opts.relief, opts.color_jitter,
                     opts.intensity_jitter})
        if (!(v >= 0 && v <= 1)) throw std::invalid_argument("render settings must be in [0,1]");
    int n = opts.supersample;
    if (n != 1 && n != 2 && n != 4 && n != 8)
        throw std::invalid_argument("supersample must be 1, 2, 4 or 8 samples per axis");
    if (n > 1) return supersampled(canvas, layers, opts);
    Image out = canvas;
    for (const auto& [id, rec] : layers) draw(out.data(), rec.hits, id, rec.stroke, opts);
    return out;
}

} // namespace pbr::detail
