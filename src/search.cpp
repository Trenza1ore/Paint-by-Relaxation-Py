#include "engine.hpp"

#include <stdexcept>

namespace pbr {
using detail::square;
using detail::Vec;
using detail::vec;

Stroke Painter::Impl::contour(double x, double y, int radius) {
    if (!(x >= 0 && x <= w - 1 && y >= 0 && y <= h - 1))
        throw std::out_of_range("stroke seed outside image");
    if (gradient_radius != radius) {
        gradient = detail::gradients(source, .5 * radius);
        gradient_radius = radius;
    }
    Stroke stroke{{{x, y}}, radius, source(int(std::round(x)), int(std::round(y)))};
    Vec previous{};
    const double angle = std::generate_canonical<double, 32>(random) * 6.283185307179586;
    const Vec fallback{std::cos(angle), std::sin(angle)};
    // Follow isophotes. Flip the tangent to avoid reversals, and stop when
    // the existing painting is a better match than the seed color.
    while (int(stroke.points.size()) < cfg.max_points) {
        const int p = int(std::round(y)) * w + int(std::round(x));
        bool required = int(stroke.points.size()) < cfg.min_points;
        if (!required && stroke.points.size() > 1 &&
            detail::distance(visible(p), source.data()[p]) <
                detail::distance(stroke.color, source.data()[p]))
            break;
        Vec g = gradient[p];
        Vec direction = previous;
        if (g.norm2() > 1e-10) {
            Vec tangent = Vec{-g.y, g.x} * (1 / g.norm());
            if (tangent.dot(previous) < 0) tangent = tangent * -1;
            direction = tangent * .75 + previous * .25;
            direction = direction * (1 / direction.norm());
        } else if (previous.norm2() == 0) {
            direction = fallback;
        }
        int dx = int(std::round(radius * direction.x)), dy = int(std::round(radius * direction.y));
        auto outside = [&](double u, double v) { return u < 0 || v < 0 || u > w - 1 || v > h - 1; };
        if (stroke.points.size() == 1 && outside(x + dx, y + dy)) {
            direction = direction * -1;
            dx = -dx;
            dy = -dy;
        }
        if (!required && outside(x + dx, y + dy)) break;
        x = std::clamp(x + dx, 0., double(w - 1));
        y = std::clamp(y + dy, 0., double(h - 1));
        stroke.points.push_back({x, y});
        previous = direction;
    }
    return stroke;
}

bool Painter::Impl::relax(StrokeId id, Stroke& stroke) {
    // One generation of both lazy images per proposal. Geometry can change
    // throughout this loop, while color, depth, radius and P-S stay fixed.
    if (++stamp == 0) {
        std::fill(cache.begin(), cache.end(), Cache{});
        ++stamp;
    }
    int r = stroke.radius;
    std::vector<int> half_width(r + 1);
    for (int i = 0; i <= r; ++i) half_width[i] = int(std::sqrt(r * r - i * i));
    auto ip = [&](int index) {
        Cache& cell = cache[index];
        if (cell.pixel_stamp != stamp) {
            cell.pixel = pixel_delta(index, id, stroke.color);
            cell.pixel_stamp = stamp;
        }
        return cell.pixel;
    };
    auto disc = [&](Point v) {
        int x = int(v[0]), y = int(v[1]);
        if (x != v[0] || y != v[1]) {
            // Sum the true disc at the fractional center. Rounding the center
            // or merely interpolating a cached integer disc biases the search.
            double sum = 0;
            int first = std::max(0, int(std::ceil(v[1] - r)));
            int last = std::min(h - 1, int(std::floor(v[1] + r)));
            for (int j = first; j <= last; ++j) {
                double dx = std::sqrt(std::max(0., square(r) - square(j - v[1])));
                int lo = std::max(0, int(std::ceil(v[0] - dx)));
                int hi = std::min(w - 1, int(std::floor(v[0] + dx)));
                for (int i = lo; i <= hi; ++i) sum += ip(j * w + i);
            }
            return sum;
        }
        int i = y * w + x;
        Cache& cell = cache[i];
        if (cell.disc_stamp == stamp) return cell.disc;
        // Slide a previously evaluated disc one column when possible.
        bool slide = x > 0 && cache[i - 1].disc_stamp == stamp;
        double sum = slide ? cache[i - 1].disc : 0;
        for (int j = std::max(0, y - r); j <= std::min(h - 1, y + r); ++j) {
            int dx = half_width[std::abs(j - y)];
            if (slide) {
                if (x - dx > 0) sum -= ip(j * w + x - dx - 1);
                if (x + dx < w) sum += ip(j * w + x + dx);
            } else {
                for (int k = std::max(0, x - dx); k <= std::min(w - 1, x + dx); ++k)
                    sum += ip(j * w + k);
            }
        }
        cell.disc_stamp = stamp;
        cell.disc = sum;
        return sum;
    };

    // R times polygon length approximates area. The spacing, bending
    // and count penalties are identical to the final objective.
    const auto& weights = cfg.weights;
    auto link = [&](Point a, Point b) {
        double d = (vec(a) - vec(b)).norm();
        return weights.area * r * d + weights.membrane * square(d - r);
    };
    auto& points = stroke.points;
    auto optimize = [&](int side, double step) {
        return weights.stroke + search.solve(points, w, h, side, cfg.min_points, disc, link, step,
                                             cfg.prevent_reversals, weights.curvature);
    };
    double previous = disc(points.front());
    for (std::size_t i = 1; i < points.size(); ++i) {
        previous += link(points[i - 1], points[i]);
        previous += disc(points[i]);
    }
    previous += weights.stroke + weights.curvature * detail::bending(stroke);
    for (int iter = 0; iter < cfg.max_iterations; ++iter) {
        if (int(points.size()) < cfg.max_points) {
            Point a = points.back(), b = points.size() > 1 ? points[points.size() - 2] : a;
            points.push_back({2 * a[0] - b[0], 2 * a[1] - b[1]});
        }
        double best = optimize(cfg.window, 1);
        if (!std::isfinite(best)) return false;
        if (!(best < previous && best < cfg.threshold)) break;
        previous = best;
    }
    // Each finer 3x3 window includes the preceding solution. Retain
    // fractional coordinates through exact rasterization and later passes.
    if (cfg.window > 1) {
        double step = .5;
        for (int level = 0; level < cfg.subpixel_levels; ++level, step *= .5)
            if (!std::isfinite(optimize(3, step))) return false;
    }
    return true;
}

} // namespace pbr
