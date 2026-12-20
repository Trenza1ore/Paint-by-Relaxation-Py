# Paint by Relaxation

Turn a photo into a painting made of editable, round brush strokes. The renderer starts with broad strokes, then moves, resizes and recolors them to match the image. You can change the brush texture or smooth the edges without placing the strokes again.

| Original | One layer | Two layers | Three layers (default) |
| --- | --- | --- | --- |
| ![Coffee cup and spoon on a wooden table](docs/coffee.jpg) | ![Broad strokes simplify the cup and saucer](docs/one.png) | ![Smaller strokes define the handle and spoon](docs/two.png) | ![Fine strokes pick out the reflections and wood grain](docs/default.png) |

Look at the spoon. One layer turns it into a few shapes. Two layers bring back the highlights. The third picks up the reflections and more of the wood grain.

[Paint a photo in Python](#paint-a-photo-in-python) · [Choose a style](#choose-a-style) · [Command line and C++](#command-line-and-c) · [Reference](docs/reference.md)

## Paint a photo in Python

You'll need Python 3.9 or newer, Python development headers and a C++17 compiler. Pip builds the extension with pybind11. The example uses Pillow to read JPEGs and write PNGs.

```sh
git clone https://github.com/Trenza1ore/Paint-by-Relaxation-Py.git
cd Paint-by-Relaxation-Py
python -m pip install . Pillow
```

Run this from the repository root. It uses the included photo and saves **painting.png** in the current directory.

```python
from PIL import Image, ImageOps
import paint_by_relaxation as pbr

with Image.open("docs/coffee.jpg") as photo:
    rgb = ImageOps.exif_transpose(photo).convert("RGB")
    rgb.thumbnail((480, 480))

source = pbr.Image.from_bytes(rgb.width, rgb.height, rgb.tobytes())
settings = pbr.Settings.two_layer()
settings.window = 3
settings.passes = 1

painter = pbr.Painter(source, settings)
painter.run()
result = painter.render()
Image.frombytes("RGB", rgb.size, result.tobytes()).save("painting.png")
```

Replace `docs/coffee.jpg` with your photo. The thumbnail step keeps the aspect ratio and limits the long side to 480 pixels for a quick preview. Raise the limit or remove that line for a larger painting. The output has the same dimensions as the image you pass to the renderer.

## Choose a style

Change the `settings` line in the example and run it again. Each layer introduces a new brush radius, measured in pixels.

| Try this for | Python | CLI | Starting radii |
| --- | --- | --- | --- |
| Broad shapes and minimal detail | `pbr.Settings.one_layer()` | `--preset one` | 8 |
| A balance of shape and detail | `pbr.Settings.two_layer()` | `--preset two` | 8, 4 |
| Fine details and small highlights | `pbr.Settings()` | Omit `--preset` | 8, 4, 2 |

All three previews use `window = 3` and `passes = 1`. For a wider search and a second pass at each size, remove both lines to use the defaults of 5 and 2. This takes longer.

- **Too much detail?** Try the one-layer preset or use a smaller input. A brush covers more of a small image.
- **Losing facial features?** Try the three-layer default or increase the input resolution.
- **Doubling the image dimensions?** To keep the same relative brush widths, double the radii and their limits. For the two-layer preset, set `settings.radii = [16, 8]`, `settings.min_radius = 8` and `settings.max_radius = 16` before creating the painter.

### Change the finish without repainting

Continue in the same Python session. The strokes stay in place, so you can compare finishes directly.

```python
finish = pbr.RenderOptions(bristles=0.16, relief=0.28, supersample=8)
textured = painter.render(finish)
Image.frombytes("RGB", rgb.size, textured.tobytes()).save("textured.png")
```

`bristles` adds streaks and `relief` adds shading. For smoother edges alone, use `pbr.RenderOptions(supersample=8)`. Supersampling smooths the outline of each stroke. To change how sharply strokes bend, adjust [the stroke settings](docs/reference.md#stroke-shape) before running the painter.

## Command line and C++

The C++17 library and CLI use only the standard library. From the repository root, build with CMake 3.18 or newer.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
./build/relax input.ppm painting.ppm --preset two --window 3 --passes 1
```

The CLI reads and writes **PPM** images. If you have ImageMagick, run `magick docs/coffee.jpg input.ppm` before the last command and `magick painting.ppm painting.png` afterward. For a textured finish, add `--texture`. Run `./build/relax --help` for all options. On Windows the executable may be in `build/Release/relax.exe`.

To use the library in your own CMake project, add this repository with `add_subdirectory` and link your target to `pbr::paint_by_relaxation`.

```cpp
#include <paint_by_relaxation/paint.hpp>

int main() {
    auto source = pbr::read_ppm("input.ppm");
    auto settings = pbr::Settings::two_layer();
    settings.window = 3;
    settings.passes = 1;
    auto painting = pbr::paint(source, settings);
    pbr::write_ppm(painting, "painting.ppm");
}
```

## Further reading

- [Working with RGB buffers, editing strokes and tuning the optimizer](docs/reference.md)
- [Python examples](examples/) for [presets](examples/painting_presets.py), [texture](examples/paint.py) and [frame sequences](examples/video.py)
- [C++ API](include/paint_by_relaxation/paint.hpp) and [build and test instructions](docs/reference.md#build-and-test)

Based on Aaron Hertzmann's [*Paint By Relaxation* (CGI 2001)](https://mrl.cs.nyu.edu/publications/painterly-relaxation/relax-cgi2001.pdf) and [NYU technical report](https://cs.nyu.edu/media/publications/TR2000-801.pdf).

[MIT license](LICENSE) · [Coffee photo](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.coffee) by Rachel Michetti, courtesy of Pikolo Espresso Bar (CC0).
