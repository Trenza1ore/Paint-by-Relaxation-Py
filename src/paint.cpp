#include "engine.hpp"

#include <functional>
#include <stdexcept>
#include <utility>

namespace pbr {
namespace {

void validate_weights(const Weights& v) {
    for (double a : {v.appearance, v.area, v.stroke, v.coverage, v.membrane, v.edge_boost,
                     v.edge_threshold, v.curvature})
        if (!std::isfinite(a) || a < 0 || a > 1e30)
            throw std::invalid_argument("weights must be finite and in [0, 1e30]");
}

void validate_map(const std::vector<double>& map, std::size_t size) {
    if (!map.empty() && map.size() != size)
        throw std::invalid_argument("weight map must match the image");
    for (double a : map)
        if (!std::isfinite(a) || a < 0 || a > 1e30)
            throw std::invalid_argument("weight map values must be finite and in [0, 1e30]");
}

template <class List> auto position(List& list, StrokeId id) {
    return std::lower_bound(list.begin(), list.end(), id,
                            [](const auto& f, StrokeId key) { return f.id < key; });
}

} // namespace

Settings Settings::two_layer() {
    Settings s;
    s.radii = {8, 4};
    s.min_radius = 4;
    s.max_radius = 8;
    s.min_points = 5;
    s.weights.area = 1;
    s.weights.stroke = 500;
    s.weights.coverage = 800;
    return s;
}

Settings Settings::one_layer() {
    auto s = two_layer();
    s.radii = {8};
    s.min_radius = 7;
    s.max_radius = 9;
    return s;
}

Painter::Impl::Impl(Image input, Settings settings, std::vector<double> map)
    : source(std::move(input)), canvas(source.width(), source.height(), settings.canvas),
      w(source.width()), h(source.height()), cfg(std::move(settings)), user_map(std::move(map)),
      weights(source.size()), errors(source.size()), fragments(source.size()), empty(w * h),
      random(cfg.seed), rasterize(w, h), cache(source.size()) {
    validate_weights(cfg.weights);
    validate_map(user_map, source.size());
    if (cfg.min_radius < 1 || cfg.max_radius > 4096 || cfg.min_radius > cfg.max_radius)
        throw std::invalid_argument("require 1 <= min_radius <= max_radius <= 4096");
    if (cfg.min_points < 1 || cfg.max_points > 1024 || cfg.min_points > cfg.max_points)
        throw std::invalid_argument("require 1 <= min_points <= max_points <= 1024");
    if (cfg.window < 1 || cfg.window > 31 || cfg.window % 2 == 0)
        throw std::invalid_argument("window must be odd and in [1, 31]");
    if (cfg.subpixel_levels < 0 || cfg.subpixel_levels > 3)
        throw std::invalid_argument("subpixel_levels must be in [0,3]");
    if (cfg.radii.empty() || cfg.passes < 1 || cfg.max_iterations < 1 ||
        !std::isfinite(cfg.threshold) || !(cfg.grid_step > 0 && cfg.grid_step <= 4096))
        throw std::invalid_argument("invalid relaxation schedule");
    for (int r : cfg.radii) validate_radius(r);
    std::sort(cfg.radii.begin(), cfg.radii.end(), std::greater<int>());
    refresh();
}

void Painter::Impl::validate_radius(int r) const {
    if (r < cfg.min_radius || r > cfg.max_radius)
        throw std::invalid_argument("radius outside configured bounds");
}

void Painter::Impl::validate(const Stroke& stroke) const {
    validate_radius(stroke.radius);
    if (stroke.points.size() < std::size_t(cfg.min_points) ||
        stroke.points.size() > std::size_t(cfg.max_points))
        throw std::invalid_argument("stroke length outside configured bounds");
    for (auto p : stroke.points)
        if (!(p[0] >= 0 && p[0] <= w - 1 && p[1] >= 0 && p[1] <= h - 1))
            throw std::invalid_argument("control point outside image");
}

void Painter::Impl::check_image(const Image& image) const {
    if (image.width() != w || image.height() != h)
        throw std::invalid_argument("image dimensions must match the source");
}

void Painter::Impl::refresh() {
    const auto& v = cfg.weights;
    if (!user_map.empty()) {
        for (int i = 0; i < w * h; ++i) weights[i] = v.appearance * user_map[i];
    } else if (v.edge_boost > 0) {
        auto grad = detail::gradients(source);
        for (int i = 0; i < w * h; ++i)
            weights[i] = v.appearance * (grad[i].norm() > v.edge_threshold ? 1 + v.edge_boost : 1);
    } else {
        std::fill(weights.begin(), weights.end(), v.appearance);
    }
    appearance = 0;
    for (int i = 0; i < w * h; ++i) {
        errors[i] = weights[i] * detail::distance(visible(i), source.data()[i]);
        appearance += errors[i];
    }
}

void Painter::Impl::update_error(int p) {
    appearance -= errors[p];
    errors[p] = weights[p] * detail::distance(visible(p), source.data()[p]);
    appearance += errors[p];
}

// Fragment lists are sorted from back to front. Edits keep the original ID.
void Painter::Impl::attach(StrokeId id, const Record& record) {
    for (const auto& hit : record.hits) {
        auto& list = fragments[hit.pixel];
        if (list.empty()) --empty;
        list.insert(position(list, id), {id, record.stroke.color});
        if (list.back().id == id) update_error(hit.pixel);
    }
    area += static_cast<std::int64_t>(record.hits.size());
    membrane += detail::spacing(record.stroke);
    curvature += detail::bending(record.stroke);
}

void Painter::Impl::detach(StrokeId id, const Record& record) {
    for (const auto& hit : record.hits) {
        auto& list = fragments[hit.pixel];
        const bool was_visible = list.back().id == id;
        list.erase(position(list, id));
        if (list.empty()) ++empty;
        if (was_visible) update_error(hit.pixel);
    }
    area -= static_cast<std::int64_t>(record.hits.size());
    membrane -= detail::spacing(record.stroke);
    curvature -= detail::bending(record.stroke);
}

long double Painter::Impl::exact_delta(StrokeId id, const Record& record) const {
    const auto& v = cfg.weights;
    long double change = v.stroke + v.area * record.hits.size() +
                         v.membrane * detail::spacing(record.stroke) +
                         v.curvature * detail::bending(record.stroke);
    for (const auto& hit : record.hits) change += pixel_delta(hit.pixel, id, record.stroke.color);
    return change;
}

Painter::Impl::Change Painter::Impl::propose(StrokeId id, Stroke stroke) {
    auto it = layers.find(id);
    bool exists = it != layers.end();
    if (exists && it->second.locked) return Change::rejected;
    if (id == 0) throw std::overflow_error("stroke ID exhausted");
    ++counters.proposals;
    // Compare all alternatives relative to the same P-S. Deletion costs zero.
    // Only an accepted edit mutates the fragment buffer or cached energy.
    long double old = exists ? exact_delta(id, it->second) : 0;
    auto remove = [&] {
        detach(id, it->second);
        layers.erase(it);
        ++counters.deleted;
        return Change::deleted;
    };
    // Section 4.1 discards a fully obscured stroke when it costs paint.
    // It has no visible support from which to refine its placement.
    if (exists && old > 0 &&
        std::none_of(it->second.hits.begin(), it->second.hits.end(),
                     [&](const auto& hit) { return fragments[hit.pixel].back().id == id; })) {
        return remove();
    }
    if (!relax(id, stroke)) return exists && old > 0 ? remove() : Change::rejected;
    Record candidate{std::move(stroke), {}, false};
    candidate.hits = rasterize(candidate.stroke);
    long double trial = exact_delta(id, candidate);
    if (trial < std::min(old, 0.L)) {
        if (exists) {
            detach(id, it->second);
            it->second = std::move(candidate);
            ++counters.modified;
        } else {
            it = layers.emplace(id, std::move(candidate)).first;
            ++next_id;
            ++counters.added;
        }
        attach(id, it->second);
        return Change::modified;
    }
    if (exists && old > 0) return remove();
    return Change::rejected;
}

Painter::Painter(Image image, Settings cfg, std::vector<double> map)
    : impl_(std::make_unique<Impl>(std::move(image), std::move(cfg), std::move(map))) {}
Painter::~Painter() = default;
Painter::Painter(Painter&&) noexcept = default;
Painter& Painter::operator=(Painter&&) noexcept = default;

int Painter::width() const {
    return impl_->w;
}
int Painter::height() const {
    return impl_->h;
}

StrokeId Painter::insert(Stroke stroke, bool locked) {
    auto& p = *impl_;
    p.validate(stroke);
    if (p.next_id == 0) throw std::overflow_error("stroke ID exhausted");
    auto hits = p.rasterize(stroke);
    StrokeId id = p.next_id++;
    auto it = p.layers.emplace(id, detail::Record{std::move(stroke), std::move(hits), locked}).first;
    p.attach(id, it->second);
    return id;
}

void Painter::erase(StrokeId id) {
    impl_->detach(id, impl_->layers.at(id));
    impl_->layers.erase(id);
}

void Painter::set_locked(StrokeId id, bool value) {
    impl_->layers.at(id).locked = value;
}
bool Painter::locked(StrokeId id) const {
    return impl_->layers.at(id).locked;
}
Stroke Painter::stroke(StrokeId id) const {
    return impl_->layers.at(id).stroke;
}

StrokeId Painter::pick(int x, int y) const {
    auto& p = *impl_;
    if (x < 0 || y < 0 || x >= p.w || y >= p.h) throw std::out_of_range("pixel outside image");
    const auto& f = p.fragments[y * p.w + x];
    return f.empty() ? 0 : f.back().id;
}

std::vector<StrokeId> Painter::ids() const {
    std::vector<StrokeId> result;
    result.reserve(impl_->layers.size());
    for (auto& item : impl_->layers) result.push_back(item.first);
    return result;
}

void Painter::set_weights(Weights weights) {
    validate_weights(weights);
    impl_->cfg.weights = weights;
    impl_->refresh();
}

void Painter::set_weight_map(std::vector<double> map) {
    validate_map(map, impl_->source.size());
    impl_->user_map = std::move(map);
    impl_->refresh();
}

std::vector<double> Painter::appearance_weights() const {
    return impl_->weights;
}

void Painter::set_canvas(Image canvas) {
    impl_->check_image(canvas);
    impl_->canvas = std::move(canvas);
    impl_->refresh();
}

StrokeId Painter::suggest(Stroke stroke) {
    auto& p = *impl_;
    p.validate(stroke);
    StrokeId id = p.next_id;
    return p.propose(id, std::move(stroke)) == Impl::Change::modified ? id : 0;
}

StrokeId Painter::add_stroke(double x, double y, int radius) {
    impl_->validate_radius(radius);
    return suggest(impl_->contour(x, y, radius));
}

bool Painter::reactivate(StrokeId id) {
    return impl_->propose(id, stroke(id)) != Impl::Change::rejected;
}

void Painter::place_layer(int r) {
    auto& p = *impl_;
    p.validate_radius(r);
    int step = std::max(1, int(std::round(p.cfg.grid_step * r)));
    std::vector<std::array<int, 2>> seeds;
    for (int y = 0; y < p.h; y += step)
        for (int x = 0; x < p.w; x += step) {
            int dx = std::uniform_int_distribution<int>(0, std::min(step, p.w - x) - 1)(p.random);
            int dy = std::uniform_int_distribution<int>(0, std::min(step, p.h - y) - 1)(p.random);
            seeds.push_back({x + dx, y + dy});
        }
    std::shuffle(seeds.begin(), seeds.end(), p.random);
    for (auto seed : seeds) add_stroke(seed[0], seed[1], r);
}

void Painter::reactivate_all() {
    for (auto id : ids()) reactivate(id);
}

void Painter::resize_all() {
    auto& p = *impl_;
    for (auto id : ids()) {
        if (locked(id)) continue;
        auto resize = [&](int direction) {
            bool changed = false;
            while (true) {
                auto s = stroke(id);
                s.radius += direction;
                if (s.radius < p.cfg.min_radius || s.radius > p.cfg.max_radius) break;
                auto change = p.propose(id, std::move(s));
                if (change == Impl::Change::rejected) break;
                changed = true;
                if (change == Impl::Change::deleted) break;
            }
            return changed;
        };
        if (!resize(1)) resize(-1);
    }
}

void Painter::recolor_all() {
    auto& p = *impl_;
    for (auto id : ids()) {
        const auto& rec = p.layers.at(id);
        if (rec.locked) continue;
        std::array<double, 3> sum{};
        int n = 0;
        for (const auto& hit : rec.hits) {
            if (p.fragments[hit.pixel].back().id != id) continue;
            const Color c = p.source.data()[hit.pixel];
            for (int k = 0; k < 3; ++k) sum[k] += c[k];
            ++n;
        }
        Stroke s = rec.stroke;
        if (n)
            for (int k = 0; k < 3; ++k) s.color[k] = detail::channel(sum[k] / n);
        p.propose(id, std::move(s));
    }
}

void Painter::run(bool video) {
    for (int r : impl_->cfg.radii) {
        for (int i = 0; i < (video ? 1 : impl_->cfg.passes); ++i) {
            reactivate_all();
            place_layer(r);
            if (!video) {
                resize_all();
                recolor_all();
            }
        }
    }
}

void Painter::advance(Image next, const Flow& flow) {
    auto& p = *impl_;
    p.check_image(next);
    if (!flow.empty()) {
        if (flow.size() != p.source.size()) throw std::invalid_argument("flow size mismatch");
        for (auto d : flow)
            if (!std::isfinite(d[0]) || !std::isfinite(d[1]))
                throw std::invalid_argument("flow must be finite");
        auto sample = [&](Point point) {
            int x = int(point[0]), y = int(point[1]);
            int x1 = std::min(x + 1, p.w - 1), y1 = std::min(y + 1, p.h - 1);
            double dx = point[0] - x, dy = point[1] - y;
            Point displacement{};
            for (int k = 0; k < 2; ++k) {
                displacement[k] =
                    (1 - dy) * ((1 - dx) * flow[y * p.w + x][k] + dx * flow[y * p.w + x1][k]) +
                    dy * ((1 - dx) * flow[y1 * p.w + x][k] + dx * flow[y1 * p.w + x1][k]);
            }
            return displacement;
        };
        for (auto& [id, rec] : p.layers) {
            const auto& original = rec.stroke.points;
            bool guard = p.cfg.prevent_reversals && detail::forward_path(original);
            std::vector<Point> shifted = original;
            // Back off a motion update that folds a valid stroke at a boundary.
            for (double scale = 1; scale >= 1. / 32; scale *= .5) {
                for (std::size_t i = 0; i < original.size(); ++i) {
                    auto d = sample(original[i]);
                    for (int k = 0; k < 2; ++k) {
                        double value = original[i][k] + scale * d[k];
                        if (p.cfg.subpixel_levels == 0) value = std::round(value);
                        shifted[i][k] = std::clamp(value, 0., double((k ? p.h : p.w) - 1));
                    }
                }
                if (!guard || detail::forward_path(shifted)) break;
                shifted = original;
            }
            if (shifted == original) continue;
            p.detach(id, rec);
            rec.stroke.points = std::move(shifted);
            rec.hits = p.rasterize(rec.stroke);
            p.attach(id, rec);
        }
    }
    p.source = std::move(next);
    p.gradient_radius = 0;
    p.refresh();
}

Image Painter::render(const RenderOptions& options) const {
    return detail::composite(impl_->canvas, impl_->layers, options);
}

Stats Painter::stats() const {
    return impl_->counters;
}

Energy Painter::energy() const {
    const auto& p = *impl_;
    const auto& v = p.cfg.weights;
    return {double(std::max(0.L, p.appearance)),
            v.area * p.area,
            v.stroke * p.layers.size(),
            v.coverage * p.empty,
            v.membrane * double(std::max(0.L, p.membrane)),
            v.curvature * double(std::max(0.L, p.curvature))};
}

Image paint(Image source, const Settings& settings, std::vector<double> map,
            const RenderOptions& options) {
    Painter painter(std::move(source), settings, std::move(map));
    painter.run();
    return painter.render(options);
}

} // namespace pbr
