#include "geometry.hpp"

namespace pbr::detail {
namespace {

double distance2(Vec a, Vec b, Vec point) {
    const Vec d = b - a;
    const double t = d.norm2() == 0 ? 0 : std::clamp((point - a).dot(d) / d.norm2(), 0., 1.);
    return (point - (a + d * t)).norm2();
}

// Flatten a Bezier span with de Casteljau subdivision. Limit segment length too,
// so a thin diagonal stroke does not scan its entire bounding rectangle.
void flatten(std::vector<Vec>& path, Vec a, Vec b, Vec c, Vec d, double max_len2) {
    constexpr double tolerance2 = .1 * .1;
    if ((d - a).norm2() <= max_len2 && distance2(a, d, b) <= tolerance2 &&
        distance2(a, d, c) <= tolerance2) {
        if ((d - path.back()).norm2() > 1e-16) path.push_back(d);
        return;
    }
    Vec ab = (a + b) * .5, bc = (b + c) * .5, cd = (c + d) * .5;
    Vec abc = (ab + bc) * .5, bcd = (bc + cd) * .5, mid = (abc + bcd) * .5;
    flatten(path, a, ab, abc, mid, max_len2);
    flatten(path, mid, bcd, cd, d, max_len2);
}

} // namespace

std::vector<Vec> spline(const Stroke& stroke) {
    const int n = static_cast<int>(stroke.points.size());
    // Padding with repeated endpoints makes the uniform cubic B-spline
    // interpolate both ends. Convert each span to cubic Bezier form.
    auto p = [&](int i) { return vec(stroke.points[std::clamp(i, 0, n - 1)]); };
    std::vector<Vec> path{p(0)};
    const double max_len2 = square(std::max(4., 2. * stroke.radius));
    for (int i = -1; i < n && n > 1; ++i) {
        Vec a = p(i - 1), b = p(i), c = p(i + 1), d = p(i + 2);
        flatten(path, (a + b * 4 + c) * (1. / 6), (b * 2 + c) * (1. / 3), (b + c * 2) * (1. / 3),
                (b + c * 4 + d) * (1. / 6), max_len2);
    }
    if (path.size() == 1) path.push_back(path.front()); // single disc
    return path;
}

std::vector<Hit> Rasterizer::operator()(const Stroke& stroke) {
    std::vector<Hit> out;
    scan(spline(stroke), stroke.radius, 0, 0, 1, out);
    return out;
}

void Rasterizer::scan(const std::vector<Vec>& path, double r, int ox, int oy, int samples,
                      std::vector<Hit>& out) {
    out.clear();
    const double step = 1.0 / samples;
    const double left = ox + .5 * (step - 1), top = oy + .5 * (step - 1);
    double length = 0;
    // Appendix A.1: sweep a disc. Using a union of capsules also handles
    // self-intersections, sharp turns, and caps without double counting.
    for (std::size_t i = 1; i < path.size(); ++i) {
        Vec a = path[i - 1], b = path[i];
        double len = (b - a).norm();
        Vec tangent = len > 0 ? (b - a) * (1 / len) : Vec{1, 0};
        int x0 = std::max(0, int(std::floor((std::min(a.x, b.x) - r - left) * samples)));
        int x1 = std::min(w - 1, int(std::ceil((std::max(a.x, b.x) + r - left) * samples)));
        int y0 = std::max(0, int(std::floor((std::min(a.y, b.y) - r - top) * samples)));
        int y1 = std::min(h - 1, int(std::ceil((std::max(a.y, b.y) + r - top) * samples)));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                Vec v{left + x * step - a.x, top + y * step - a.y};
                double u = std::clamp(v.dot(tangent), 0., len);
                double d2 = (v - tangent * u).norm2();
                if (d2 > r * r + 1e-9) continue;
                int at = y * w + x;
                int& slot = slots[at];
                if (slot >= 0 && out[slot].distance2 <= d2) continue;
                if (slot < 0) {
                    slot = static_cast<int>(out.size());
                    out.emplace_back();
                }
                out[slot] = {
                    at,        float(length + u), float((v.y * tangent.x - v.x * tangent.y) / r),
                    float(d2), float(tangent.x),  float(tangent.y)};
            }
        }
        length += len;
    }
    for (const auto& hit : out) slots[hit.pixel] = -1;
}

double spacing(const Stroke& stroke) {
    double sum = 0;
    for (std::size_t i = 1; i < stroke.points.size(); ++i)
        sum += square((vec(stroke.points[i]) - vec(stroke.points[i - 1])).norm() - stroke.radius);
    return sum;
}

double bending(const Stroke& stroke) {
    const auto& p = stroke.points;
    double total = 0;
    for (std::size_t i = 2; i < p.size(); ++i) {
        Vec u = vec(p[i - 1]) - vec(p[i - 2]), v = vec(p[i]) - vec(p[i - 1]);
        total += (v - u).norm2();
    }
    return total;
}

bool forward_path(const std::vector<Point>& points) {
    Vec previous{};
    for (std::size_t i = 1; i < points.size(); ++i) {
        Vec direction = vec(points[i]) - vec(points[i - 1]);
        if (direction.norm2() == 0 || direction.dot(previous) < 0) return false;
        previous = direction;
    }
    return true;
}

std::vector<Vec> gradients(const Image& image, double sigma) {
    const int w = image.width(), h = image.height();
    std::vector<double> gray(image.size());
    std::transform(image.data(), image.data() + image.size(), gray.begin(), luma);
    auto sample = [&](int x, int y) {
        return gray[std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)];
    };
    if (sigma > 0) {
        int r = int(std::ceil(2.5 * sigma));
        std::vector<double> kernel(2 * r + 1);
        double sum = 0;
        for (int k = -r; k <= r; ++k) sum += kernel[k + r] = std::exp(-.5 * square(k / sigma));
        for (auto& v : kernel) v /= sum;
        std::vector<double> tmp(image.size());
        for (int axis = 0; axis < 2; ++axis) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    double v = 0;
                    for (int k = -r; k <= r; ++k)
                        v += kernel[k + r] * (axis ? sample(x, y + k) : sample(x + k, y));
                    tmp[y * w + x] = v;
                }
            gray.swap(tmp);
        }
    }
    std::vector<Vec> result(image.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Vec g{};
            for (int i = -1; i <= 1; ++i) {
                int weight = i == 0 ? 2 : 1;
                g.x += weight * (sample(x + 1, y + i) - sample(x - 1, y + i));
                g.y += weight * (sample(x + i, y + 1) - sample(x + i, y - 1));
            }
            result[y * w + x] = g;
        }
    return result;
}

} // namespace pbr::detail
