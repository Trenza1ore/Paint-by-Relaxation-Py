#include "geometry.hpp"

#include <stdexcept>

namespace pbr {
namespace {

// Section 6 describes a coarse-to-fine differential estimator but does not
// supply its parameters. Use a regularized, iterative Lucas-Kanade variant.
struct Level {
    int w, h;
    std::vector<float> gray;

    explicit Level(const Image& image) : w(image.width()), h(image.height()), gray(w * h) {
        for (int i = 0; i < w * h; ++i) gray[i] = float(detail::luma(image.data()[i]));
    }
    Level(int width, int height) : w(width), h(height), gray(w * h) {}
    int index(int x, int y) const { return std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1); }
    float get(int x, int y) const { return gray[index(x, y)]; }
    double sample(double x, double y) const {
        x = std::clamp(x, 0., double(w - 1));
        y = std::clamp(y, 0., double(h - 1));
        int i = int(x), j = int(y);
        double dx = x - i, dy = y - j;
        return (1 - dy) * ((1 - dx) * get(i, j) + dx * get(i + 1, j)) +
               dy * ((1 - dx) * get(i, j + 1) + dx * get(i + 1, j + 1));
    }
    Level half() const {
        Level result((w + 1) / 2, (h + 1) / 2);
        constexpr int kernel[] = {1, 4, 6, 4, 1};
        for (int y = 0; y < result.h; ++y)
            for (int x = 0; x < result.w; ++x) {
                double sum = 0;
                for (int j = -2; j <= 2; ++j)
                    for (int i = -2; i <= 2; ++i)
                        sum += kernel[i + 2] * kernel[j + 2] * get(2 * x + i, 2 * y + j);
                result.gray[y * result.w + x] = float(sum / 256);
            }
        return result;
    }
};

Flow upsample(const Flow& old, const Level& coarse, const Level& fine) {
    Flow next(fine.w * fine.h);
    for (int y = 0; y < fine.h; ++y)
        for (int x = 0; x < fine.w; ++x) {
            auto& d = next[y * fine.w + x];
            for (int v : {y / 2, (y + 1) / 2})
                for (int u : {x / 2, (x + 1) / 2}) {
                    auto p = old[coarse.index(u, v)];
                    for (int k = 0; k < 2; ++k) d[k] += .5f * p[k]; // average, then scale by two
                }
        }
    return next;
}

void refine(const Level& a, const Level& b, Flow& flow) {
    std::vector<detail::Vec> gradient(a.w * a.h);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
            gradient[y * a.w + x] = {.5 * (a.get(x + 1, y) - a.get(x - 1, y)),
                                     .5 * (a.get(x, y + 1) - a.get(x, y - 1))};
    Flow update(flow.size());
    for (int pass = 0; pass < 5; ++pass) {
        for (int y = 0; y < a.h; ++y)
            for (int x = 0; x < a.w; ++x) {
                int p = y * a.w + x;
                auto [u, v] = flow[p];
                double xx = 25, yy = 25, xy = 0, xt = 0, yt = 0;
                for (int j = std::max(y - 2, 0); j <= std::min(y + 2, a.h - 1); ++j) {
                    for (int i = std::max(x - 2, 0); i <= std::min(x + 2, a.w - 1); ++i) {
                        auto g = gradient[j * a.w + i];
                        double dt = a.get(i, j) - b.sample(double(i) + u, double(j) + v);
                        xx += g.x * g.x;
                        xy += g.x * g.y;
                        yy += g.y * g.y;
                        xt += g.x * dt;
                        yt += g.y * dt;
                    }
                }
                double det = xx * yy - xy * xy;
                double dx = (yy * xt - xy * yt) / det, dy = (xx * yt - xy * xt) / det;
                double scale = 1 / std::max(1., std::sqrt(dx * dx + dy * dy));
                update[p] = {float(u + dx * scale), float(v + dy * scale)};
            }
        // Smooth poorly constrained areas between differential updates.
        for (int y = 0; y < a.h; ++y)
            for (int x = 0; x < a.w; ++x) {
                int p = y * a.w + x;
                for (int c = 0; c < 2; ++c) {
                    flow[p][c] = .5f * update[p][c] +
                                 .125f * (update[a.index(x - 1, y)][c] + update[a.index(x + 1, y)][c] +
                                          update[a.index(x, y - 1)][c] + update[a.index(x, y + 1)][c]);
                }
            }
    }
}

} // namespace

Flow estimate_flow(const Image& previous, const Image& next) {
    if (previous.width() != next.width() || previous.height() != next.height())
        throw std::invalid_argument("flow requires same-size images");
    std::vector<Level> a{Level(previous)}, b{Level(next)};
    while (std::min(a.back().w, a.back().h) >= 24 && a.size() < 7) {
        a.push_back(a.back().half());
        b.push_back(b.back().half());
    }
    Flow flow(a.back().gray.size());
    for (int i = int(a.size()) - 1; i >= 0; --i) {
        if (i + 1 < int(a.size())) flow = upsample(flow, a[i + 1], a[i]);
        refine(a[i], b[i], flow);
    }
    return flow;
}

} // namespace pbr
