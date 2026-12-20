// Render the source and its opaque painting side by side.
#include "paint_by_relaxation/paint.hpp"

#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: compare INPUT.ppm COMPARISON.ppm\n";
        return 2;
    }
    try {
        const auto input = pbr::read_ppm(argv[1]);
        pbr::Painter painter(input);
        const double before = painter.energy().total();
        painter.run();
        const auto painted = painter.render();

        constexpr int gap = 8;
        pbr::Image result(2 * input.width() + gap, input.height(), {255, 255, 255});
        for (int y = 0; y < input.height(); ++y) {
            for (int x = 0; x < input.width(); ++x) {
                result(x, y) = input(x, y);
                result(x + input.width() + gap, y) = painted(x, y);
            }
        }
        pbr::write_ppm(result, argv[2]);
        std::cout << painter.ids().size() << " strokes. Energy " << before << " -> "
                  << painter.energy().total() << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
