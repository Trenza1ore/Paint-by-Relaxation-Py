#pragma once
#include "paint_by_relaxation/paint.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace pbr::detail {

struct Vec {
    double x = 0, y = 0;
    Vec operator+(Vec v) const { return {x + v.x, y + v.y}; }
    Vec operator-(Vec v) const { return {x - v.x, y - v.y}; }
    Vec operator*(double s) const { return {x * s, y * s}; }
    double dot(Vec v) const { return x * v.x + y * v.y; }
    double norm2() const { return dot(*this); }
    double norm() const { return std::sqrt(norm2()); }
};

inline Vec vec(Point p) {
    return {p[0], p[1]};
}
inline double square(double v) {
    return v * v;
}
inline double distance(Color c, Color d) {
    return std::sqrt(square(c[0] - d[0]) + square(c[1] - d[1]) + square(c[2] - d[2]));
}
inline double luma(Color c) {
    return .299 * c[0] + .587 * c[1] + .114 * c[2];
}
inline std::uint8_t channel(double c) {
    return static_cast<std::uint8_t>(std::clamp(c + .5, 0., 255.));
}

// A hit caches the texture coordinates for post-processing as well as coverage.
// (tx,ty) is the local tangent. The perpendicular gives the transverse derivative.
struct Hit {
    int pixel;
    float s, t, distance2, tx, ty;
};

struct Record {
    Stroke stroke;
    std::vector<Hit> hits;
    bool locked;
};
using Records = std::map<StrokeId, Record>;

std::vector<Vec> spline(const Stroke& stroke);

class Rasterizer {
  public:
    Rasterizer(int width, int height) : w(width), h(height), slots(w * h, -1) {}
    std::vector<Hit> operator()(const Stroke& stroke);
    // Scan one tile of an ordered sample grid. All distances are in source pixels.
    void scan(const std::vector<Vec>& path, double radius, int ox, int oy, int samples,
              std::vector<Hit>& hits);

  private:
    int w, h;
    std::vector<int> slots;
};

Image composite(const Image& canvas, const Records& layers, const RenderOptions& options);
std::vector<Vec> gradients(const Image& image, double sigma = 0);
double spacing(const Stroke& stroke);
double bending(const Stroke& stroke);
bool forward_path(const std::vector<Point>& points);

} // namespace pbr::detail
