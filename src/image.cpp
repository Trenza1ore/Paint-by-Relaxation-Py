#include "paint_by_relaxation/paint.hpp"

#include <cctype>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace pbr {
namespace {

std::size_t checked_size(int w, int h) {
    // Pixel and control point indices use signed int throughout the engine.
    if (w <= 0 || h <= 0 || w > std::numeric_limits<int>::max() / h || w > (1 << 26) || h > (1 << 26))
        throw std::invalid_argument("invalid image dimensions");
    return static_cast<std::size_t>(w) * h;
}

std::string token(std::istream& in) {
    std::string s;
    in >> std::ws;
    while (in.peek() == '#') {
        in.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        in >> std::ws;
    }
    while (in.peek() != EOF && in.peek() != '#' &&
           !std::isspace(static_cast<unsigned char>(in.peek()))) {
        if (s.size() == 32) throw std::runtime_error("oversized PPM token");
        s.push_back(static_cast<char>(in.get()));
    }
    if (s.empty()) throw std::runtime_error("truncated PPM");
    return s;
}

int number(std::istream& in) {
    const auto s = token(in);
    int n = 0;
    auto r = std::from_chars(s.data(), s.data() + s.size(), n);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || n < 0)
        throw std::runtime_error("invalid PPM integer");
    return n;
}

} // namespace

Image::Image(int w, int h, Color fill) : width_(w), height_(h), pixels_(checked_size(w, h), fill) {}

const Color& Image::operator()(int x, int y) const {
    if (x < 0 || x >= width_ || y < 0 || y >= height_) throw std::out_of_range("pixel outside image");
    return pixels_[static_cast<std::size_t>(y) * width_ + x];
}

Color& Image::operator()(int x, int y) {
    return const_cast<Color&>(static_cast<const Image&>(*this)(x, y));
}

static_assert(sizeof(Color) == 3, "RGB storage must be packed");

Image read_ppm(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + file);
    const auto magic = token(in);
    if (magic != "P3" && magic != "P6") throw std::runtime_error("expected P3 or P6 PPM");
    const int w = number(in), h = number(in), maxval = number(in);
    if (maxval < 1 || maxval > 65535) throw std::runtime_error("invalid PPM maxval");
    if (magic == "P6") {
        int delimiter = in.get();
        if (delimiter == EOF || !std::isspace(static_cast<unsigned char>(delimiter)))
            throw std::runtime_error("missing P6 separator");
        if (delimiter == '\r' && in.peek() == '\n') in.get();
        const auto start = in.tellg();
        in.seekg(0, std::ios::end);
        auto bytes = static_cast<std::streamoff>(checked_size(w, h)) * (maxval > 255 ? 6 : 3);
        if (in.tellg() - start < bytes) throw std::runtime_error("truncated P6");
        in.seekg(start);
    }
    Image image(w, h);
    if (magic == "P6" && maxval == 255) {
        if (!in.read(reinterpret_cast<char*>(image.data()),
                     static_cast<std::streamsize>(image.size()) * 3))
            throw std::runtime_error("truncated P6");
    } else {
        for (std::size_t i = 0; i < image.size(); ++i) {
            for (auto& c : image.data()[i]) {
                int v = magic == "P3" ? number(in) : in.get();
                if (magic == "P6" && maxval > 255) v = v * 256 + in.get();
                if (v < 0 || v > maxval) throw std::runtime_error("invalid PPM sample");
                c = static_cast<std::uint8_t>((v * 255 + maxval / 2) / maxval);
            }
        }
    }
    return image;
}

void write_ppm(const Image& image, const std::string& file) {
    std::ofstream out(file, std::ios::binary);
    out << "P6\n" << image.width() << ' ' << image.height() << "\n255\n";
    out.write(reinterpret_cast<const char*>(image.data()),
              static_cast<std::streamsize>(image.size()) * 3);
    out.close();
    if (!out) throw std::runtime_error("cannot write " + file);
}

} // namespace pbr
