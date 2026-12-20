#include "paint_by_relaxation/paint.hpp"

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <cstring>
#include <limits>
#include <utility>

namespace py = pybind11;
using namespace pybind11::literals;
using namespace pbr;

namespace {

int dimension(py::ssize_t n) {
    if (n <= 0 || n > std::numeric_limits<int>::max()) throw py::value_error("invalid image dimension");
    return int(n);
}

// Copy inputs before any GIL release. Respect arbitrary byte strides,
// including transposed, sliced, padded and negative-stride arrays.
Image read_image(const py::buffer& buffer) {
    auto b = buffer.request();
    if (b.ndim != 3 || b.shape[2] != 3 || b.itemsize != 1 || b.format != "B")
        throw py::value_error("expected an H x W x 3 uint8 RGB buffer");
    Image out(dimension(b.shape[1]), dimension(b.shape[0]));
    auto data = static_cast<const std::uint8_t*>(b.ptr);
    for (int y = 0; y < out.height(); ++y) {
        auto row = data + y * b.strides[0];
        auto dest = out.data() + y * out.width();
        if (b.strides[1] == 3 && b.strides[2] == 1)
            std::memcpy(dest, row, 3 * std::size_t(out.width()));
        else
            for (int x = 0; x < out.width(); ++x)
                for (int c = 0; c < 3; ++c) dest[x][c] = row[x * b.strides[1] + c * b.strides[2]];
    }
    return out;
}

template <class T> T load(const char* p) {
    T value;
    std::memcpy(&value, p, sizeof(T)); // a view need not be aligned
    return value;
}

double scalar(const py::buffer_info& b, const char* p) {
    if (b.format == "d" && b.itemsize == 8) return load<double>(p);
    if (b.format == "f" && b.itemsize == 4) return load<float>(p);
    if (b.format == "B" && b.itemsize == 1) return load<std::uint8_t>(p);
    throw py::value_error("expected native float32, float64 or uint8 values");
}

std::vector<double> read_map(const py::object& obj, int w, int h) {
    if (obj.is_none()) return {};
    if (!py::isinstance<py::buffer>(obj)) {
        auto seq = obj.cast<py::sequence>();
        if (seq.size() && py::isinstance<py::sequence>(seq[0])) {
            if (seq.size() != std::size_t(h)) throw py::value_error("weight map height mismatch");
            std::vector<double> result;
            for (auto item : seq) {
                auto row = item.cast<std::vector<double>>();
                if (row.size() != std::size_t(w)) throw py::value_error("weight map width mismatch");
                result.insert(result.end(), row.begin(), row.end());
            }
            return result;
        }
        return seq.cast<std::vector<double>>();
    }
    auto b = obj.cast<py::buffer>().request();
    if (b.ndim != 2 || b.shape[0] != h || b.shape[1] != w)
        throw py::value_error("weight_map must be H x W");
    std::vector<double> result(w * h);
    auto data = static_cast<const char*>(b.ptr);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            result[y * w + x] = scalar(b, data + y * b.strides[0] + x * b.strides[1]);
    return result;
}

struct FlowField {
    int w, h;
    Flow values;
};
static_assert(sizeof(Flow::value_type) == 2 * sizeof(float), "flow must be packed");

Flow read_flow(const py::object& obj, int w, int h) {
    if (obj.is_none()) return {};
    if (!py::isinstance<py::buffer>(obj)) return obj.cast<Flow>();
    auto b = obj.cast<py::buffer>().request();
    if (b.ndim != 3 || b.shape[0] != h || b.shape[1] != w || b.shape[2] != 2)
        throw py::value_error("flow must be H x W x 2");
    Flow result(w * h);
    auto data = static_cast<const char*>(b.ptr);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto p = data + y * b.strides[0] + x * b.strides[1];
            result[y * w + x] = {float(scalar(b, p)), float(scalar(b, p + b.strides[2]))};
        }
    return result;
}

void bind_images(py::module_& m) {
    py::class_<Image>(m, "Image", py::buffer_protocol())
        .def(py::init<int, int, Color>(), "width"_a, "height"_a, "fill"_a = Color{})
        .def_static("from_buffer", &read_image, "image"_a)
        .def_static(
            "from_bytes",
            [](int w, int h, const py::bytes& data) {
                Image image(w, h);
                if (py::len(data) != image.size() * 3) throw py::value_error("RGB byte count mismatch");
                std::memcpy(image.data(), PyBytes_AS_STRING(data.ptr()), image.size() * 3);
                return image;
            },
            "width"_a, "height"_a, "data"_a)
        .def_property_readonly("width", &Image::width)
        .def_property_readonly("height", &Image::height)
        .def_property_readonly("shape",
                               [](const Image& i) { return py::make_tuple(i.height(), i.width(), 3); })
        .def("tobytes",
             [](const Image& i) {
                 return py::bytes(reinterpret_cast<const char*>(i.data()), i.size() * 3);
             })
        .def("save", &write_ppm, "path"_a)
        .def_buffer([](Image& i) {
            return py::buffer_info(i.data(), 1, "B", 3, {i.height(), i.width(), 3},
                                   {3 * i.width(), 3, 1});
        });
    py::class_<FlowField>(m, "FlowField", py::buffer_protocol())
        .def_property_readonly("shape", [](const FlowField& d) { return py::make_tuple(d.h, d.w, 2); })
        .def_buffer([](FlowField& d) {
            return py::buffer_info(d.values.data(), sizeof(float), "f", 3, {d.h, d.w, 2},
                                   {8 * d.w, 8, 4});
        });
    m.def("read_ppm", &read_ppm, "path"_a);
    m.def(
        "write_ppm",
        [](const py::buffer& b, const std::string& path) { write_ppm(read_image(b), path); }, "image"_a,
        "path"_a);
    m.def(
        "estimate_flow",
        [](const py::buffer& prev, const py::buffer& next) {
            auto a = read_image(prev), b = read_image(next);
            py::gil_scoped_release release;
            return FlowField{a.width(), a.height(), estimate_flow(a, b)};
        },
        "previous"_a, "next"_a, "Estimate a dense forward displacement field (dx, dy).");
}

void bind_options(py::module_& m) {
    const Weights w;
    py::class_<Weights>(m, "Weights")
        .def(py::init<double, double, double, double, double, double, double, double>(),
             "appearance"_a = w.appearance, "area"_a = w.area, "stroke"_a = w.stroke,
             "coverage"_a = w.coverage, "membrane"_a = w.membrane, "edge_boost"_a = w.edge_boost,
             "edge_threshold"_a = w.edge_threshold, "curvature"_a = w.curvature)
        .def_readwrite("appearance", &Weights::appearance)
        .def_readwrite("area", &Weights::area)
        .def_readwrite("stroke", &Weights::stroke)
        .def_readwrite("coverage", &Weights::coverage)
        .def_readwrite("membrane", &Weights::membrane)
        .def_readwrite("curvature", &Weights::curvature)
        .def_readwrite("edge_boost", &Weights::edge_boost)
        .def_readwrite("edge_threshold", &Weights::edge_threshold);
    const Settings s;
    py::class_<Settings>(m, "Settings")
        .def(py::init<std::vector<int>, int, int, int, int, int, int, int, double, double,
                      std::uint32_t, Color, Weights, int, bool>(),
             "radii"_a = s.radii, "passes"_a = s.passes, "min_radius"_a = s.min_radius,
             "max_radius"_a = s.max_radius, "min_points"_a = s.min_points,
             "max_points"_a = s.max_points, "window"_a = s.window,
             "max_iterations"_a = s.max_iterations, "threshold"_a = s.threshold,
             "grid_step"_a = s.grid_step, "seed"_a = s.seed, "canvas"_a = s.canvas,
             "weights"_a = s.weights, "subpixel_levels"_a = s.subpixel_levels,
             "prevent_reversals"_a = s.prevent_reversals)
        .def_static("one_layer", &Settings::one_layer, "Broad strokes inspired by Fig. 6(a).")
        .def_static("two_layer", &Settings::two_layer, "Two brush sizes inspired by Fig. 6(b).")
        .def_readwrite("subpixel_levels", &Settings::subpixel_levels)
        .def_readwrite("prevent_reversals", &Settings::prevent_reversals)
        .def_readwrite("radii", &Settings::radii)
        .def_readwrite("passes", &Settings::passes)
        .def_readwrite("min_radius", &Settings::min_radius)
        .def_readwrite("max_radius", &Settings::max_radius)
        .def_readwrite("min_points", &Settings::min_points)
        .def_readwrite("max_points", &Settings::max_points)
        .def_readwrite("window", &Settings::window)
        .def_readwrite("max_iterations", &Settings::max_iterations)
        .def_readwrite("threshold", &Settings::threshold)
        .def_readwrite("grid_step", &Settings::grid_step)
        .def_readwrite("seed", &Settings::seed)
        .def_readwrite("canvas", &Settings::canvas)
        .def_readwrite("weights", &Settings::weights);
    const RenderOptions r;
    py::class_<RenderOptions>(m, "RenderOptions")
        .def(py::init<double, double, double, double, double, double, bool, std::uint32_t, int>(),
             "opacity"_a = r.opacity, "softness"_a = r.softness, "bristles"_a = r.bristles,
             "relief"_a = r.relief, "color_jitter"_a = r.color_jitter,
             "intensity_jitter"_a = r.intensity_jitter, "pseudocolor"_a = r.pseudocolor,
             "seed"_a = r.seed, "supersample"_a = r.supersample)
        .def_readwrite("supersample", &RenderOptions::supersample)
        .def_readwrite("opacity", &RenderOptions::opacity)
        .def_readwrite("softness", &RenderOptions::softness)
        .def_readwrite("bristles", &RenderOptions::bristles)
        .def_readwrite("relief", &RenderOptions::relief)
        .def_readwrite("color_jitter", &RenderOptions::color_jitter)
        .def_readwrite("intensity_jitter", &RenderOptions::intensity_jitter)
        .def_readwrite("pseudocolor", &RenderOptions::pseudocolor)
        .def_readwrite("seed", &RenderOptions::seed);
    py::class_<Stroke>(m, "Stroke")
        .def(py::init<std::vector<Point>, int, Color>(), "points"_a, "radius"_a, "color"_a)
        .def_readwrite("points", &Stroke::points)
        .def_readwrite("radius", &Stroke::radius)
        .def_readwrite("color", &Stroke::color);
    py::class_<Energy>(m, "Energy")
        .def_readonly("appearance", &Energy::appearance)
        .def_readonly("area", &Energy::area)
        .def_readonly("stroke", &Energy::stroke)
        .def_readonly("coverage", &Energy::coverage)
        .def_readonly("membrane", &Energy::membrane)
        .def_readonly("curvature", &Energy::curvature)
        .def_property_readonly("total", &Energy::total);
    py::class_<Stats>(m, "Stats")
        .def_readonly("proposals", &Stats::proposals)
        .def_readonly("added", &Stats::added)
        .def_readonly("modified", &Stats::modified)
        .def_readonly("deleted", &Stats::deleted)
        .def_property_readonly("accepted", &Stats::accepted);
}

} // namespace

PYBIND11_MODULE(paint_by_relaxation, m) {
    m.doc() = "Paint By Relaxation: RGB images, ordered brush strokes and energy minimization.";
    m.attr("__version__") = "1.1.0";
    bind_images(m);
    bind_options(m);

    py::class_<Painter>(m, "Painter")
        .def(py::init([](const py::buffer& source, Settings settings, const py::object& weights) {
                 auto image = read_image(source);
                 auto map = read_map(weights, image.width(), image.height());
                 py::gil_scoped_release release;
                 return Painter(std::move(image), std::move(settings), std::move(map));
             }),
             "source"_a, "settings"_a = Settings{}, "weight_map"_a = py::none())
        .def_property_readonly("width", &Painter::width)
        .def_property_readonly("height", &Painter::height)
        .def("run", &Painter::run, "video"_a = false, "Continue relaxing this painting.")
        .def("place_layer", &Painter::place_layer, "radius"_a)
        .def("reactivate_all", &Painter::reactivate_all)
        .def("resize_all", &Painter::resize_all)
        .def("recolor_all", &Painter::recolor_all)
        .def("add_stroke", &Painter::add_stroke, "x"_a, "y"_a, "radius"_a)
        .def("suggest", &Painter::suggest, "stroke"_a)
        .def("reactivate", &Painter::reactivate, "id"_a)
        .def("insert", &Painter::insert, "stroke"_a, "locked"_a = false)
        .def("erase", &Painter::erase, "id"_a)
        .def("set_locked", &Painter::set_locked, "id"_a, "value"_a)
        .def("locked", &Painter::locked, "id"_a)
        .def("pick", &Painter::pick, "x"_a, "y"_a)
        .def("ids", &Painter::ids)
        .def("stroke", &Painter::stroke, "id"_a)
        .def("set_weights", &Painter::set_weights, "weights"_a)
        .def(
            "set_weight_map",
            [](Painter& p, const py::object& weights) {
                p.set_weight_map(read_map(weights, p.width(), p.height()));
            },
            "weight_map"_a = py::none())
        .def(
            "set_canvas", [](Painter& p, const py::buffer& b) { p.set_canvas(read_image(b)); },
            "canvas"_a)
        .def("appearance_weights", &Painter::appearance_weights)
        .def(
            "advance",
            [](Painter& p, const py::buffer& b, const py::object& field) {
                p.advance(read_image(b), read_flow(field, p.width(), p.height()));
            },
            "next"_a, "flow"_a = py::none())
        .def("render", &Painter::render, "options"_a = RenderOptions{})
        .def("energy", &Painter::energy)
        .def("stats", &Painter::stats);

    m.def(
        "paint",
        [](const py::buffer& b, Settings settings, const py::object& weights, RenderOptions options) {
            Image source = read_image(b);
            auto map = read_map(weights, source.width(), source.height());
            py::gil_scoped_release release;
            return paint(std::move(source), settings, std::move(map), options);
        },
        "source"_a, "settings"_a = Settings{}, "weight_map"_a = py::none(),
        "options"_a = RenderOptions{}, "Paint an H x W x 3 uint8 RGB buffer. Returns an owning Image.");
}
