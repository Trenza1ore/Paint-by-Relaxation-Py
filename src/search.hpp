#pragma once
#include "geometry.hpp"
#include <limits>

namespace pbr::detail {

// TR2000-801, section 8.1.1. First-order costs need one state per endpoint.
// A turn constraint or bending term requires the last two positions.
// Only the current and preceding cost rows are needed during the forward pass.
class PathSearch {
    static constexpr double inf = std::numeric_limits<double>::infinity();
    struct Row {
        std::vector<Point> points;
        std::vector<double> unary, suffix;
        std::vector<std::uint16_t> parent; // local indices, window <= 31 x 31
    };
    struct Incoming {
        double cost;
        Vec direction;
        int index;
    };
    std::vector<Row> rows;
    std::vector<double> previous, next;
    std::vector<Incoming> incoming;

    // Relax the turn conditions in a cheap backward pass. suffix[k][b]
    // lower-bounds all valid continuations of a stroke ending at b.
    // A greedy feasible path guided by this bound supplies an upper bound.
    // These bounds prune edges but leave the forward DP exact.
    template <class Pair>
    double bounds(int length, int minimum, Pair pair, bool prevent, double curvature) {
        double magnitude = 1;
        for (int k = length - 1; k >= 0; --k) {
            Row& row = rows[k];
            double maxcost = 0;
            for (int b = 0; b < int(row.points.size()); ++b) {
                maxcost = std::max(maxcost, std::abs(row.unary[b]));
                double value = k + 1 >= minimum ? 0 : inf;
                if (k + 1 < length) {
                    const Row& further = rows[k + 1];
                    for (int c = 0; c < int(further.points.size()); ++c) {
                        double trial = pair(row.points[b], further.points[c]) + further.unary[c] +
                                       further.suffix[c];
                        value = std::min(value, trial);
                    }
                }
                row.suffix[b] = value;
            }
            magnitude += maxcost;
        }
        double prefix = 0, upper = inf;
        Point prev{};
        Vec direction{};
        for (int k = 0; k < length; ++k) {
            const Row& row = rows[k];
            double best = inf, increment = 0;
            int selected = -1;
            for (int c = 0; c < int(row.points.size()); ++c) {
                Point p = row.points[c];
                double link = 0;
                if (k) {
                    Vec out = vec(p) - vec(prev);
                    if (prevent && (out.norm2() == 0 || direction.dot(out) < 0)) continue;
                    link = pair(prev, p);
                    if (k > 1) link += curvature * (out - direction).norm2();
                }
                double step = link + row.unary[c];
                if (step + row.suffix[c] < best) {
                    best = step + row.suffix[c];
                    increment = step;
                    selected = c;
                }
            }
            if (selected < 0) break;
            if (k) direction = vec(row.points[selected]) - vec(prev);
            prev = row.points[selected];
            prefix += increment;
            if (k + 1 >= minimum) upper = std::min(upper, prefix);
        }
        // Keep ties even when sums in the two traversal orders round differently.
        return upper + 1e-10 * (magnitude + std::abs(upper));
    }

  public:
    template <class Unary, class Pair>
    double solve(std::vector<Point>& centers, int width, int height, int window, int min_length,
                 Unary unary, Pair pair, double step = 1, bool prevent_reversals = false,
                 double curvature = 0) {
        if (rows.size() < centers.size()) rows.resize(centers.size());
        const bool second_order = prevent_reversals || curvature > 0;
        const int half = window / 2;
        int length = 0;
        for (int k = 0; k < int(centers.size()); ++k) {
            Row& row = rows[k];
            row.points.clear();
            row.unary.clear();
            for (int dy = -half; dy <= half; ++dy)
                for (int dx = -half; dx <= half; ++dx) {
                    Point p{centers[k][0] + dx * step, centers[k][1] + dy * step};
                    if (p[0] < 0 || p[0] > width - 1 || p[1] < 0 || p[1] > height - 1) continue;
                    row.points.push_back(p);
                    row.unary.push_back(unary(p));
                }
            if (row.points.empty()) break; // extrapolated window is off screen
            row.suffix.resize(row.points.size());
            ++length;
        }
        if (length < min_length) return inf;
        const double limit =
            second_order ? bounds(length, min_length, pair, prevent_reversals, curvature) : inf;
        double best = inf;
        int last = -1, end = -1, prior = -1;
        for (int k = 0; k < length; ++k) {
            Row& row = rows[k];
            const int count = int(row.points.size());
            const int m = k ? int(rows[k - 1].points.size()) : 1;
            auto consider = [&](double value, int c, int b) {
                if (k + 1 >= min_length && value < best) {
                    best = value;
                    last = k;
                    end = c;
                    prior = b;
                }
            };
            if (k == 0) {
                next = row.unary;
                for (int c = 0; c < count; ++c) {
                    if (second_order && next[c] + row.suffix[c] > limit) next[c] = inf;
                    consider(next[c], c, -1);
                }
            } else if (!second_order) {
                // The first-order recurrence also preserves the legacy tie order.
                next.resize(count);
                row.parent.resize(count);
                for (int c = 0; c < count; ++c) {
                    double value = inf;
                    for (int b = 0; b < m; ++b) {
                        double trial = previous[b] + pair(rows[k - 1].points[b], row.points[c]);
                        if (trial < value) {
                            value = trial;
                            row.parent[c] = std::uint16_t(b);
                        }
                    }
                    next[c] = value + row.unary[c];
                    consider(next[c], c, -1);
                }
            } else {
                // F_k(b,c) = e0(c) + e1(b,c) + min_a [F_{k-1}(a,b) + e2(a,b,c)].
                // Group by the last point so incoming states are contiguous.
                next.assign(m * count, inf);
                if (k >= 2) row.parent.resize(m * count);
                for (int b = 0; b < m; ++b) {
                    Point middle = rows[k - 1].points[b];
                    if (k == 1 && previous[b] == inf) continue;
                    if (k >= 2) {
                        incoming.clear();
                        const int n = int(rows[k - 2].points.size());
                        for (int a = 0; a < n; ++a) {
                            double cost = previous[b * n + a];
                            if (cost < inf)
                                incoming.push_back({cost, vec(middle) - vec(rows[k - 2].points[a]), a});
                        }
                        if (incoming.empty()) continue;
                        std::sort(incoming.begin(), incoming.end(),
                                  [](const Incoming& a, const Incoming& b) {
                                      return a.cost != b.cost ? a.cost < b.cost : a.index < b.index;
                                  });
                    }
                    double floor = k == 1 ? previous[b] : incoming.front().cost;
                    for (int c = 0; c < count; ++c) {
                        const Vec out = vec(row.points[c]) - vec(middle);
                        if (prevent_reversals && out.norm2() == 0) continue;
                        double link = pair(middle, row.points[c]);
                        if (floor + link + row.unary[c] + row.suffix[c] > limit) continue;
                        double prefix = k == 1 ? previous[b] : inf;
                        if (k >= 2) {
                            for (const auto& in : incoming) {
                                // Turn penalties are nonnegative.
                                if (in.cost >= prefix) break;
                                if (prevent_reversals && in.direction.dot(out) < 0) continue;
                                double trial = in.cost + curvature * (out - in.direction).norm2();
                                if (trial < prefix) {
                                    prefix = trial;
                                    row.parent[c * m + b] = std::uint16_t(in.index);
                                }
                            }
                        }
                        double score = prefix + link + row.unary[c];
                        if (score + row.suffix[c] > limit) continue;
                        next[c * m + b] = score;
                        consider(score, c, b);
                    }
                }
            }
            previous.swap(next);
        }
        if (last < 0) return inf; // no feasible path, leave centers intact
        centers.resize(last + 1);
        for (int k = last; k >= 0; --k) {
            centers[k] = rows[k].points[end];
            if (k == 0) break;
            if (second_order) {
                int prev = k >= 2 ? rows[k].parent[end * rows[k - 1].points.size() + prior] : -1;
                end = prior;
                prior = prev;
            } else {
                end = rows[k].parent[end];
            }
        }
        return best;
    }
};

} // namespace pbr::detail
