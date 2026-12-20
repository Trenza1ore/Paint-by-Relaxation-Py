#include "paint_by_relaxation/paint.hpp"
#include "search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
using namespace pbr;
constexpr Color black{}, white{255, 255, 255}, red{255, 0, 0}, blue{0, 0, 255};

void check(bool ok, const char* expression, int line) {
    if (!ok) throw std::runtime_error("line " + std::to_string(line) + " failed: " + expression);
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

void close(double a, double b) {
    if (std::abs(a - b) > 1e-8 * (1 + std::abs(b)))
        throw std::runtime_error(std::to_string(a) + " differs from " + std::to_string(b));
}
template <class F> void throws(F f) {
    try {
        f();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("expected exception");
}
bool same(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() &&
           std::equal(a.data(), a.data() + a.size(), b.data());
}

void dp_against_enumeration() {
    detail::PathSearch solver;
    // Try every allowable prefix with clipped windows at image boundaries.
    for (int bias = -12; bias <= 12; ++bias)
        for (int minimum : {1, 2, 3}) {
            std::vector<Point> centers{{0, 0}, {2, 1}, {3, 1}, {5, 2}};
            auto unary = [bias](Point p) { return double(int(13 * p[0] + 7 * p[1]) % 11 + bias); };
            auto pair = [](Point a, Point b) {
                return 2. * std::abs((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) - 2);
            };
            double expected = std::numeric_limits<double>::infinity();
            auto visit = [&](auto&& self, int k, Point prev, double cost) -> void {
                if (k >= minimum) expected = std::min(expected, cost);
                if (k == int(centers.size())) return;
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 5; ++x) {
                        Point v{double(x), double(y)};
                        if (std::abs(x - centers[k][0]) <= 1 && std::abs(y - centers[k][1]) <= 1)
                            self(self, k + 1, v, cost + unary(v) + (k ? pair(prev, v) : 0.));
                    }
            };
            visit(visit, 0, {}, 0.);
            auto path = centers;
            close(solver.solve(path, 5, 3, 3, minimum, unary, pair), expected);
            CHECK(int(path.size()) >= minimum && path.size() <= centers.size());
            double actual = 0;
            for (unsigned i = 0; i < path.size(); ++i) {
                for (int k = 0; k < 2; ++k) CHECK(std::abs(path[i][k] - centers[i][k]) <= 1);
                actual += unary(path[i]) + (i ? pair(path[i - 1], path[i]) : 0.);
            }
            close(actual, expected);
        }
}

// Compare the two-edge recurrence against every feasible control polygon,
// including clipped and fractional windows with several prefix lengths.
void second_order_dp() {
    detail::PathSearch search;
    for (bool guard : {false, true})
        for (double weight : {0., .75, 5.})
            for (int minimum : {1, 3, 4})
                for (int bias : {-20, -4, 3})
                    for (double step : {.5, 1.}) {
                        std::vector<Point> centers{{0, 0}, {1, 1}, {0, 0}, {2, 1}};
                        auto unary = [bias](Point p) {
                            return double(int(26 * p[0] + 14 * p[1]) % 11 + bias);
                        };
                        auto pair = [](Point a, Point b) {
                            return std::abs(std::hypot(b[0] - a[0], b[1] - a[1]) - 1.);
                        };
                        auto add = [&](int k, Point a, Point b, Point c) {
                            if (!k) return unary(c);
                            double x = b[0] - a[0], y = b[1] - a[1], u = c[0] - b[0], v = c[1] - b[1];
                            if (guard && (b == c || (k > 1 && x * u + y * v < 0)))
                                return std::numeric_limits<double>::infinity();
                            return unary(c) + pair(b, c) +
                                   (k > 1 ? weight * ((u - x) * (u - x) + (v - y) * (v - y)) : 0.);
                        };
                        double expected = std::numeric_limits<double>::infinity();
                        auto enumerate = [&](auto&& self, int k, Point a, Point b,
                                             double cost) -> void {
                            if (k >= minimum) expected = std::min(cost, expected);
                            if (k == int(centers.size())) return;
                            for (int y = -1; y <= 1; ++y)
                                for (int x = -1; x <= 1; ++x) {
                                    Point c{centers[k][0] + step * x, centers[k][1] + step * y};
                                    if (c[0] < 0 || c[1] < 0 || c[0] > 2 || c[1] > 2) continue;
                                    double next = cost + add(k, a, b, c);
                                    if (std::isfinite(next)) self(self, k + 1, b, c, next);
                                }
                        };
                        enumerate(enumerate, 0, {}, {}, 0.);
                        auto path = centers;
                        double score =
                            search.solve(path, 3, 3, 3, minimum, unary, pair, step, guard, weight);
                        if (!std::isfinite(expected)) {
                            CHECK(std::isinf(score) && path == centers);
                            continue;
                        }
                        CHECK(std::isfinite(score) && int(path.size()) >= minimum);
                        close(score, expected);
                        double actual = 0;
                        for (int k = 0; k < int(path.size()); ++k)
                            actual += add(k, k > 1 ? path[k - 2] : Point{}, k ? path[k - 1] : Point{},
                                          path[k]);
                        CHECK(std::isfinite(actual));
                        close(actual, expected);
                    }
}

void supersampling() {
    // Two overlapping dabs on both sides of the 64-pixel tile boundary.
    // Compare each output pixel with an independent point-in-circle test.
    Image canvas(69, 68, {50, 80, 42});
    canvas(65, 63) = {200, 180, 80};
    Painter p(canvas);
    p.set_canvas(canvas);
    p.insert({{{62.5, 63.25}, {62.5, 63.25}, {62.5, 63.25}}, 4, red});
    p.insert({{{65.25, 64.75}}, 3, blue});
    double energy = p.energy().total();
    CHECK(same(p.render(), p.render(RenderOptions{})));
    for (int n : {1, 2, 4, 8})
        for (double opacity : {1., .5}) {
            RenderOptions o;
            o.supersample = n;
            o.opacity = opacity;
            Image rendered = p.render(o);
            for (int y = 0; y < canvas.height(); ++y)
                for (int x = 0; x < canvas.width(); ++x) {
                    int sums[3] = {};
                    for (int j = 0; j < n; ++j)
                        for (int i = 0; i < n; ++i) {
                            double px = x + (i + .5) / n - .5, py = y + (j + .5) / n - .5;
                            Color color = canvas(x, y);
                            auto blend = [&](Color c) {
                                for (int k = 0; k < 3; ++k)
                                    color[k] = std::uint8_t(
                                        std::round(color[k] * (1 - opacity) + c[k] * opacity));
                            };
                            if (std::hypot(px - 62.5, py - 63.25) <= 4) blend(red);
                            if (std::hypot(px - 65.25, py - 64.75) <= 3) blend(blue);
                            for (int k = 0; k < 3; ++k) sums[k] += color[k];
                        }
                    for (int k = 0; k < 3; ++k)
                        CHECK(rendered(x, y)[k] == (sums[k] + n * n / 2) / (n * n));
                }
            close(p.energy().total(), energy);
        }
    RenderOptions bad;
    bad.supersample = 3;
    throws([&] { p.render(bad); });
}

void refinement_and_constraints() {
    Settings s;
    s.min_points = s.max_points = 3;
    s.window = 1;
    s.weights.curvature = 0;
    Stroke bounce{{{2, 2}, {3, 2}, {2, 2}}, 1, black};
    Painter guarded(Image(6, 6), s);
    CHECK(guarded.suggest(bounce) == 0);
    s.prevent_reversals = false;
    Painter unguarded(Image(6, 6), s);
    CHECK(unguarded.suggest(bounce) != 0);

    Painter manual(Image(6, 6));
    auto id = manual.insert({{{1.25, 1}, {2.25, 1}, {2.25, 2}}, 1, red});
    close(manual.energy().curvature, 2 * Weights{}.curvature);
    Weights other;
    other.curvature = 0;
    manual.set_weights(other);
    close(manual.energy().curvature, 0);
    other.curvature = 37;
    manual.set_weights(other);
    close(manual.energy().curvature, 74);
    manual.erase(id);
    close(manual.energy().curvature, 0);

    // A disc centered between columns matches the target exactly.
    s = Settings{};
    s.max_points = 1;
    s.weights.area = s.weights.coverage = 0;
    Image target(12, 12, white);
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 12; ++x)
            if (std::hypot(x - 5.5, y - 5.) <= 2) target(x, y) = black;
    Painter fine(target, s);
    auto dab = fine.suggest({{{5, 5}}, 2, black});
    CHECK(dab && fine.stroke(dab).points.front() == Point{5.5, 5});
    close(fine.energy().appearance, 0);
    s.subpixel_levels = 0;
    Painter coarse(target, s);
    CHECK(coarse.suggest({{{5, 5}}, 2, black}) && coarse.energy().appearance > 0);
    CHECK(coarse.energy().total() > fine.energy().total());

    // Bilinear flow interpolation preserves a fractional control point.
    Flow flow(target.size());
    flow[5 * 12 + 6] = {.5f, .25f};
    fine.advance(target, flow);
    CHECK(fine.stroke(dab).points.front() == Point{5.75, 5.125});
    Painter video(target);
    auto line = video.insert({{{2, 2}, {3, 2}, {4, 2}}, 1, black});
    Flow folding(target.size());
    folding[2 * 12 + 4] = {-2, 0};
    video.advance(target, folding);
    CHECK(detail::forward_path(video.stroke(line).points));

    throws([&] { manual.insert({{{std::numeric_limits<double>::quiet_NaN(), 1}}, 1, red}); });
    throws([&] {
        other.curvature = -1;
        manual.set_weights(other);
    });
    throws([&] {
        s.subpixel_levels = 4;
        Painter bad(target, s);
    });
}

void geometry_and_energy() {
    Settings cfg;
    cfg.canvas = black;
    cfg.weights = {2, 3, 5, 7, 11, 0, 0};
    Painter p(Image(9, 7, red), cfg);
    close(p.energy().appearance, 63 * 2 * 255);
    auto bottom = p.insert({{{2, 3}, {6, 3}}, 1, red});
    // 5 columns of 3 pixels, plus two round cap pixels.
    auto e = p.energy();
    close(e.appearance, 46 * 2 * 255);
    close(e.area, 17 * 3);
    close(e.coverage, 46 * 7);
    close(e.stroke, 5);
    close(e.membrane, 11 * 9);
    auto top = p.insert({{{4, 3}}, 1, blue});
    CHECK(p.pick(4, 3) == top && p.pick(2, 3) == bottom && p.pick(0, 0) == 0);
    e = p.energy();
    close(e.appearance, 46 * 2 * 255 + 5 * 2 * 255 * std::sqrt(2.));
    close(e.area, 22 * 3);
    close(e.coverage, 46 * 7);
    p.erase(top);
    CHECK(p.render()(4, 3) == red && p.pick(4, 3) == bottom);
    p.erase(bottom);
    auto loop = p.insert({{{3, 3}, {3, 3}, {3, 3}, {3, 3}}, 2, white});
    close(p.energy().area, 13 * 3);
    RenderOptions options;
    options.opacity = .5;
    CHECK(p.render(options)(3, 3) == Color{128, 128, 128});
    p.erase(loop);
    auto curve = p.insert({{{1, 5}, {1, 0}, {7, 0}, {7, 5}}, 1, red});
    CHECK(p.pick(1, 5) == curve && p.pick(7, 5) == curve && p.pick(4, 0) == curve);
    CHECK(p.pick(4, 5) == 0);
}

void edits_and_recolor() {
    Settings s;
    s.window = 1;
    s.max_points = 1;
    s.weights.edge_boost = 0;
    Image target(7, 7, red);
    target(3, 3) = blue;
    Painter p(target, s);
    auto hidden = p.insert({{{3, 3}}, 1, white});
    auto cover = p.insert({{{3, 3}}, 1, black}, true);
    CHECK(p.reactivate(hidden) && p.ids() == std::vector<StrokeId>{cover});
    CHECK(!p.reactivate(cover));
    CHECK(p.stats().deleted == 1);
    p.set_locked(cover, false);
    p.recolor_all();
    CHECK(p.stroke(cover).color == Color{204, 0, 51});
    p.erase(cover);
    auto front = p.insert({{{3, 3}}, 2, black});
    auto mask = p.insert({{{3, 3}}, 1, blue}, true);
    p.recolor_all();
    CHECK(p.stroke(front).color == red); // center blue pixel is occluded
    CHECK(p.pick(3, 3) == mask);
    p.erase(mask);
    CHECK(p.pick(3, 3) == front && p.render()(3, 3) == red);
    p.set_canvas(Image(7, 7, blue));
    CHECK(p.render()(0, 0) == blue);
    p.set_weight_map(std::vector<double>(49, 0));
    close(p.energy().appearance, 0);
    p.set_weight_map();
    CHECK(p.energy().appearance > 0);
    Painter q(Image(7, 7, black), s);
    CHECK(q.suggest({{{3, 3}}, 1, black}) != 0);
    auto initial = q.energy().total();
    CHECK(!q.suggest({{{3, 3}}, 1, white}));
    close(initial, q.energy().total());
    CHECK(q.stats().proposals == 2 && q.stats().added == 1);
}

// Reconstruct every term from the public painting, independently of the
// cached fragment counts, weighted pixel errors and DP approximations.
void verify(const Painter& p, const Image& target, const Settings& cfg) {
    RenderOptions center;
    center.supersample = 1;
    auto image = p.render(center);
    auto weights = p.appearance_weights();
    double appearance = 0, area = 0, empty = 0, membrane = 0, bend = 0;
    auto ids = p.ids();
    Image rebuilt(target.width(), target.height(), cfg.canvas);
    for (auto id : ids) {
        Stroke s = p.stroke(id);
        Painter single(target, cfg);
        single.insert(s);
        for (int y = 0; y < target.height(); ++y)
            for (int x = 0; x < target.width(); ++x)
                if (single.pick(x, y)) {
                    ++area;
                    rebuilt(x, y) = s.color;
                }
        for (std::size_t i = 1; i < s.points.size(); ++i) {
            auto a = s.points[i - 1], b = s.points[i];
            double d = std::hypot(a[0] - b[0], a[1] - b[1]) - s.radius;
            membrane += d * d;
            if (i >= 2)
                for (int k = 0; k < 2; ++k) {
                    double delta = b[k] - 2 * a[k] + s.points[i - 2][k];
                    bend += delta * delta;
                }
        }
    }
    CHECK(same(rebuilt, image));
    for (int y = 0; y < target.height(); ++y)
        for (int x = 0; x < target.width(); ++x) {
            if (p.pick(x, y) == 0) ++empty;
            auto a = target(x, y), b = image(x, y);
            appearance +=
                weights[y * target.width() + x] * std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
        }
    auto e = p.energy();
    close(e.appearance, appearance);
    close(e.area, cfg.weights.area * area);
    close(e.coverage, cfg.weights.coverage * empty);
    close(e.membrane, cfg.weights.membrane * membrane);
    close(e.curvature, cfg.weights.curvature * bend);
    close(e.stroke, cfg.weights.stroke * ids.size());
}

void scripts() {
    Settings cfg;
    cfg.radii = {2, 4};
    cfg.max_radius = 5;
    cfg.max_points = 6;
    cfg.passes = 1;
    Image source(27, 19);
    for (int y = 0; y < 19; ++y)
        for (int x = 0; x < 27; ++x) source(x, y) = (x - y > 5) ? blue : (x < 7 ? red : black);
    Painter p(source, cfg);
    auto weights = p.appearance_weights();
    CHECK(weights[0] == 1 && *std::max_element(weights.begin(), weights.end()) == 2);
    const double initial = p.energy().total();
    double previous = initial;
    auto monitor = [&] {
        CHECK(p.energy().total() <= previous + 1e-7);
        previous = p.energy().total();
        verify(p, source, cfg);
        for (auto id : p.ids()) CHECK(detail::forward_path(p.stroke(id).points));
    };
    for (int r : {4, 2}) {
        p.reactivate_all();
        monitor();
        p.place_layer(r);
        monitor();
        p.resize_all();
        monitor();
        p.recolor_all();
        monitor();
    }
    CHECK(previous < .5 * initial && p.stats().accepted() > 0);
    auto flat = p.render();
    CHECK(same(flat, paint(source, cfg)));
    RenderOptions opts;
    opts.bristles = .5;
    opts.softness = .2;
    opts.relief = .5;
    CHECK(!same(flat, p.render(opts)));
    CHECK(same(p.render(opts), p.render(opts)));
    close(p.energy().total(), previous);
    auto before = p.stats().proposals;
    p.advance(source);
    p.run(true);
    CHECK(p.stats().proposals > before && p.energy().total() <= previous);
    verify(p, source, cfg);
    CHECK(paint(Image(1, 1, black))(0, 0) == black);
    CHECK(paint(Image(7, 1, blue)).height() == 1);
}

void disc_search_and_resize() {
    // With one control point and zero area cost, I(T) is the true delta.
    // Compare every possible center to the lazy sliding-disc implementation.
    Settings cfg;
    cfg.max_points = 1;
    cfg.max_iterations = 1;
    cfg.subpixel_levels = 0;
    cfg.weights.area = 0;
    cfg.weights.stroke = 0;
    Image source(9, 8);
    std::vector<double> map;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 9; ++x) {
            source(x, y) = (x + 3 * y) % 5 ? black : red;
            map.push_back(1 + (x * 29 + y * 13) % 17);
        }
    for (auto seed : {Point{0, 0}, Point{4, 3}, Point{8, 7}})
        for (int r : {1, 2, 4}) {
            Painter p(source, cfg, map);
            p.insert({{{3, 4}}, 2, blue});
            double best = p.energy().total();
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 9; ++x) {
                    if (std::abs(x - seed[0]) > 2 || std::abs(y - seed[1]) > 2) continue;
                    auto id = p.insert({{{double(x), double(y)}}, r, black});
                    best = std::min(best, p.energy().total());
                    p.erase(id);
                }
            p.suggest({{seed}, r, black});
            close(p.energy().total(), best);
        }

    cfg.window = 1;
    cfg.max_radius = 4;
    cfg.radii = {1};
    cfg.weights.coverage = 0;
    cfg.weights.area = 1;
    Image disc(11, 11, white);
    for (int y = 0; y < 11; ++y)
        for (int x = 0; x < 11; ++x)
            if ((x - 5) * (x - 5) + (y - 5) * (y - 5) <= 9) disc(x, y) = black;
    for (int r : {1, 4}) {
        Painter p(disc, cfg);
        auto id = p.insert({{{5, 5}}, r, black});
        p.resize_all();
        CHECK(p.stroke(id).radius == 3);
        close(p.energy().appearance, 0);
    }
}

void video() {
    Image a(48, 36), b(48, 36);
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            auto v = std::uint8_t(120 + 50 * std::sin(.45 * x) + 45 * std::cos(.61 * y) +
                                  20 * std::sin(.4 * (x + y)));
            a(x, y) = {v, v, v};
            if (x + 2 < a.width() && y + 1 < a.height()) b(x + 2, y + 1) = a(x, y);
        }
    auto d = estimate_flow(a, b);
    double error = 0;
    for (int y = 8; y < 28; ++y)
        for (int x = 8; x < 40; ++x) {
            auto v = d[y * 48 + x];
            error += std::hypot(v[0] - 2, v[1] - 1);
        }
    CHECK(error / (20 * 32) < .35);
    Painter p(a);
    auto id = p.insert({{{8, 7}, {10, 8}, {11, 11}}, 2, red}, true);
    p.advance(b, Flow(a.size(), {2.f, 1.f}));
    CHECK(p.stroke(id).points[0] == Point{10, 8} && p.locked(id));
    verify(p, b, Settings{});
    throws([&] { p.advance(a, Flow(1)); });
}

void validation_and_io() {
    throws([] { Image bad(0, 5); });
    throws([] {
        Settings s;
        s.window = 2;
        Painter p(Image(1, 1), s);
    });
    throws([] {
        Settings s;
        s.radii = {0};
        Painter p(Image(1, 1), s);
    });
    Painter p(Image(4, 4));
    throws([&] { p.insert({{}, 1, red}); });
    throws([&] { p.suggest({{{4, 0}}, 1, red}); });
    throws([&] { p.set_weight_map(std::vector<double>(16, -1)); });
    throws([&] { p.erase(42); });
    throws([&] { p.set_canvas(Image(1, 1)); });
    throws([&] {
        RenderOptions opts;
        opts.opacity = 1.2;
        p.render(opts);
    });
    const char* name = "pbr_test_roundtrip.ppm";
    Image input(2, 3, {10, 32, 35});
    write_ppm(input, name);
    CHECK(same(input, read_ppm(name)));
    {
        std::ofstream out(name);
        out << "P3\n# sample\n1 1\n31\n31 0 16";
    }
    CHECK(read_ppm(name)(0, 0) == Color{255, 0, 132});
    {
        std::ofstream out(name);
        out << "P6\n2 1\n255\nhi";
    }
    throws([&] { read_ppm(name); });
    std::remove(name);
}
} // namespace

int main() {
    try {
        dp_against_enumeration();
        second_order_dp();
        supersampling();
        refinement_and_constraints();
        geometry_and_energy();
        edits_and_recolor();
        scripts();
        disc_search_and_resize();
        video();
        validation_and_io();
        std::cout << "Core checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
