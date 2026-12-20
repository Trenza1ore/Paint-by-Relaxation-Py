#include "paint_by_relaxation/paint.hpp"

#include <exception>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {
int integer(const std::string& value) {
    std::size_t end;
    int n = std::stoi(value, &end);
    if (end != value.size()) throw std::invalid_argument("invalid number " + value);
    return n;
}

void usage() {
    std::cerr << "Usage: relax INPUT.ppm OUTPUT.ppm [--preset one|two] [--radii 8,4,2] [--passes 2] "
                 "[--seed 1] [--window 5] [--min-radius 1] [--max-radius 16] [--texture] "
                 "[--supersample 1|2|4|8] [--subpixel-levels 0..3] [--allow-reversals] "
                 "[--curvature 8] [--legacy]\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--help") {
        usage();
        return 0;
    }
    if (argc < 3) {
        usage();
        return 2;
    }
    try {
        pbr::Settings settings;
        pbr::RenderOptions options;
        // Resolve the preset first so explicit flags override it in either order.
        for (int i = 3; i < argc; ++i) {
            if (std::string(argv[i]) != "--preset") continue;
            if (++i == argc) throw std::invalid_argument("missing preset");
            std::string preset = argv[i];
            if (preset == "one")
                settings = pbr::Settings::one_layer();
            else if (preset == "two")
                settings = pbr::Settings::two_layer();
            else
                throw std::invalid_argument("expected --preset one or two");
        }
        for (int i = 3; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--preset") {
                ++i;
                continue;
            }
            if (arg == "--allow-reversals") {
                settings.prevent_reversals = false;
                continue;
            }
            if (arg == "--legacy") {
                settings.subpixel_levels = 0;
                settings.prevent_reversals = false;
                settings.weights.curvature = 0;
                options.supersample = 1;
                continue;
            }
            if (arg == "--texture") {
                options.bristles = .16;
                options.relief = .28;
                continue;
            }
            if (++i == argc) throw std::invalid_argument("missing value for " + arg);
            if (arg == "--radii") {
                settings.radii.clear();
                std::istringstream list(argv[i]);
                for (std::string radius; std::getline(list, radius, ',');)
                    settings.radii.push_back(integer(radius));
            } else if (arg == "--passes")
                settings.passes = integer(argv[i]);
            else if (arg == "--supersample")
                options.supersample = integer(argv[i]);
            else if (arg == "--subpixel-levels")
                settings.subpixel_levels = integer(argv[i]);
            else if (arg == "--curvature") {
                std::string value = argv[i];
                std::size_t end;
                settings.weights.curvature = std::stod(value, &end);
                if (end != value.size()) throw std::invalid_argument("invalid curvature weight");
            } else if (arg == "--min-radius")
                settings.min_radius = integer(argv[i]);
            else if (arg == "--max-radius")
                settings.max_radius = integer(argv[i]);
            else if (arg == "--window")
                settings.window = integer(argv[i]);
            else if (arg == "--seed")
                settings.seed = static_cast<std::uint32_t>(integer(argv[i]));
            else
                throw std::invalid_argument("unknown option " + arg);
        }
        pbr::Painter painter(pbr::read_ppm(argv[1]), settings);
        auto before = painter.energy().total();
        painter.run();
        pbr::write_ppm(painter.render(options), argv[2]);
        auto stats = painter.stats();
        std::cout << "Energy " << before << " -> " << painter.energy().total() << ", "
                  << painter.ids().size() << " strokes, " << stats.accepted() << "/" << stats.proposals
                  << " proposals accepted\n";
    } catch (const std::exception& e) {
        std::cerr << "relax: " << e.what() << '\n';
        return 1;
    }
}
