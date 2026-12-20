# Paint By Relaxation

This is a C++17 implementation of Aaron Hertzmann's *Paint By Relaxation* (CGI 2001) and the longer NYU technical report TR2000-801 (May 2000). It builds a painting as an ordered set of editable, constant-color cubic B-spline strokes. You can optimize once and render the same strokes with different brush finishes.

The library and command-line program use only the C++17 standard library. The optional Python extension uses pybind11. Its runtime accepts Python buffers, including NumPy arrays, without requiring NumPy, Pillow, or OpenCV.

## Install the Python extension

Use Python 3.9 or newer with its development headers and a C++17 compiler. From the extracted project directory, run

```sh
python -m pip install .
python tests/test_python.py
```

Pip installs setuptools and pybind11 in an isolated build environment. When building offline with both already installed, add `--no-build-isolation`. CMake is optional for Python.

```python
import paint_by_relaxation as pbr

image = pbr.read_ppm("input.ppm")
pbr.paint(image).save("painting.ppm")
```

A complete example with a second textured render is available via

```sh
python examples/paint.py input.ppm painting.ppm --texture bristles.ppm
```

## Version 1.1 · smoother strokes

The default renderer now uses a 4 × 4 sample grid. The search refines points to half pixels, prevents immediate reversals and applies a modest bending penalty. These are extensions to the paper. The two built-in presets use the brush sizes and style weights tuned for the 469 × 467 photograph in the report. `Settings.one_layer()` produces broad strokes and `Settings.two_layer()` preserves more detail.

```python
import paint_by_relaxation as pbr

source = pbr.read_ppm("input.ppm")
cfg = pbr.Settings.two_layer()
cfg.subpixel_levels = 1
cfg.prevent_reversals = True
cfg.weights.curvature = 8.0
painter = pbr.Painter(source, cfg)
painter.run()
painter.render().save("painting.ppm")  # 4 x 4
painter.render(pbr.RenderOptions(supersample=8)).save("fine.ppm")
```

| Control | Default | Effect |
| --- | --- | --- |
| `RenderOptions.supersample` | 4 | Samples per axis. Choose 1, 2, 4 or 8 for 1, 4, 16 or 64 samples per pixel. |
| `Settings.subpixel_levels` | 1 | Automatic refinement after pixel-scale search. 0 disables refinement, 1 uses half pixels, 2 reaches quarter pixels and 3 reaches eighth pixels. |
| `Settings.prevent_reversals` | True | Rejects zero-length steps and turns greater than 90° in automatically optimized control polygons. |
| `Weights.curvature` | 8 | Penalizes large changes in direction and step length. Zero disables this term independently of the reversal guard. |

Use `window=3` for faster iteration, especially on larger images. Use `window=5` for a wider search. Set `window=1` to hold positions fixed during each local search, including the subpixel stages. Automatic stroke length changes are still possible. Scale the placement radii and radius limits with the image size.

### What changes during optimization

The original pairwise recurrence can revisit the same location repeatedly. A minimum point count alone cannot control stroke length. With the guard or bending enabled, the dynamic program keeps the last **two** control points of each partial solution. It uses the dot product of successive steps to test a turn and adds `curvature × ‖next − 2 × current + previous‖²` per interior point. This is a discrete bending energy on the control polygon. The exact acceptance test includes the same term. A backward pass estimates a lower bound on continuation cost, and a feasible path bounds the best score from above. The search discards only states that cannot beat that bound.

Each fractional refinement searches 3 × 3 windows with half the preceding step size. The disc cost at each fractional location is measured against the source pixel centers. Explicitly inserted strokes preserve the coordinates you specify, including deliberate folds. If no automatic path satisfies the length and turn constraints, the proposal is rejected or an existing stroke can be deleted if that lowers the energy. Very small images may need a lower `min_points`.

### What changes during rendering

The optimizer, coverage count and `pick` still use pixel centers. `painter.render(pbr.RenderOptions(supersample=1))` shows the precise opaque image used for energy accounting. The higher-quality renderer runs after optimization. It evaluates each sample against the same flattened spline, composites strokes in order at that sample, then averages the colors. A stroke that overlaps itself contributes once per sample. Textures, opacity and custom backgrounds work at every setting. A 64 × 64 output tile bounds the extra sample buffer. Increasing the number of samples changes rendering time and edge appearance without changing the optimized strokes or reported energy. A finite coverage penalty can leave some canvas visible, including narrow gaps between strokes.

### Reproducing the previous release

```python
import paint_by_relaxation as pbr

cfg = pbr.Settings.two_layer()  # or pbr.Settings() for the three-layer default
cfg.subpixel_levels = 0
cfg.prevent_reversals = False
cfg.weights.curvature = 0
legacy = pbr.paint(pbr.read_ppm("input.ppm"), cfg,
                   options=pbr.RenderOptions(supersample=1))
```

The C++ type `pbr::Point` is now `std::array<double, 2>`. Integer literal pairs still work. Convert integer variables to `double` in brace initialization. Recompile C++ clients against the new header. In Python, `stroke.points` returns floating-point coordinate pairs. The pixel indexing and picking APIs still use integer indices.

### In-memory images

Pass any `uint8` RGB buffer of shape `(height, width, 3)`. Strides may be negative. The module copies inputs, so later changes to the source array do not alter an active painting. `paint` and `render` return an owning `Image`. Use `memoryview(image)` for a writable view or `image.tobytes()` for packed RGB bytes. An application with an existing NumPy installation can use

```python
import numpy as np
import paint_by_relaxation as pbr

rgb = np.zeros((72, 96, 3), dtype=np.uint8)
rgb[:, :48] = (200, 85, 40)
rgb[:, 48:] = (18, 90, 130)
settings = pbr.Settings(radii=[6, 3], passes=1, seed=7)
painting = np.asarray(pbr.paint(rgb, settings))  # zero-copy output view
```

Without NumPy, use `pbr.Image.from_bytes(width, height, rgb_bytes)`, `pbr.Image.from_buffer(buffer)` or `pbr.Image(width, height, (r,g,b))`. Convert grayscale, RGBA and BGR input to RGB before calling. The built-in file reader accepts P3/P6 PPM up to 16 bits per channel and scales to 8-bit RGB. The writer emits 8-bit P6. Other image codecs can remain in the calling application.

### Inspect, edit and rerender

```python
import paint_by_relaxation as pbr

source = pbr.read_ppm("input.ppm")
settings = pbr.Settings(weights=pbr.Weights(stroke=270, edge_boost=1.5))
p = pbr.Painter(source, settings)
initial = p.energy().total
p.run()
print(initial, p.energy().total, len(p.ids()), p.stats().accepted)

p.render().save("flat.ppm")
finish = pbr.RenderOptions(bristles=0.16, relief=0.28)
p.render(finish).save("textured.ppm")

# Pin a hand-placed mark. Coordinates are (x, y) from the upper left.
sid = p.insert(pbr.Stroke([(0, 0), (p.width // 2, p.height // 2)], 2, (25, 80, 95)),
               locked=True)
assert p.pick(0, 0) == sid
p.reactivate_all()
p.render().save("edited.ppm")
```

`ids()` returns stable, increasing creation-order IDs. `stroke(id)` returns a copy. `pick(x,y)` returns the uppermost ID or zero for bare canvas. `insert` and `erase` apply explicit edits regardless of energy. `set_locked(id, True)` excludes a stroke from automatic changes. A later stroke can cover a locked stroke. `suggest(stroke)` and `add_stroke(x,y,radius)` return zero when rejected. `reactivate(id)` can move or delete that stroke.

Use `set_weights`, `set_weight_map` or `set_canvas` to change the objective and continue with `run()` or the individual passes. Settings are copied at construction. Assign a full list when changing `settings.radii`. Pixel weights can be a flat row-major sequence, nested rows, or an H × W buffer of native float32, float64 or uint8 values. Values act as direct multipliers. For example, increase detail in the right half of a painting with

```python
p.set_weight_map([[3.0 if x >= p.width // 2 else 1.0 for x in range(p.width)]
                  for y in range(p.height)])
p.run()
p.set_weight_map()  # restore automatic Sobel weighting
```

The standalone `paint` and `estimate_flow` calls release the Python GIL during computation. Stateful `Painter` methods run under the GIL. Use separate painters for independent jobs.

### Sequences

```sh
python examples/video.py output_frames/ frame_000.ppm frame_001.ppm frame_002.ppm
```

The example estimates forward motion from each source frame to the next, calls `p.advance(next_frame, flow)`, then `p.run(video=True)`. A supplied H × W × 2 field contains `(dx,dy)` in pixels at the previous frame's locations. The bundled `estimate_flow` returns a float32 buffer. It uses a Gaussian pyramid and regularized iterative Lucas–Kanade updates. The field is sampled bilinearly at each control point, including locked ones. Coordinates remain fractional unless `subpixel_levels=0`. Positions are clipped to the image. When the reversal guard is active, a motion update that folds a previously valid stroke is reduced until the path is valid, or skipped for that stroke. The explicit weight map stays in canvas coordinates. Use `--no-flow` or omit `flow` to reuse positions unchanged. Frames must have equal dimensions. Start a new painter at a scene cut. The project processes decoded frames and leaves video codecs to the caller.

## Build the C++ library and CLI

With CMake 3.18 or newer, the default build needs no Python installation.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
./build/relax input.ppm output.ppm --preset two --supersample 8
./build/relax input.ppm quick.ppm --preset two --window 3 --passes 1
./build/relax input.ppm legacy.ppm --preset two --legacy
```

Multi-configuration generators may place the executable in `build/Release`. Use `--preset one` or `--preset two` for the built-in styles. Omit the preset for the three-layer defaults. The CLI also accepts `--subpixel-levels 0..3`, `--curvature 8`, `--allow-reversals`, `--radii 8,4,2`, `--min-radius 1`, `--max-radius 16`, `--seed 1` and `--texture`. The equivalent Python example is `python examples/painting_presets.py input.ppm output.ppm --preset two --supersample 8`.

To build the extension and run both test suites with CMake, install pybind11 into the active Python environment and configure with `-DPBR_BUILD_PYTHON=ON`. If needed, also pass `-DPython_EXECUTABLE=/path/to/python`. The module is built in the build directory. Pip is the simplest way to install it.

To compile the CLI directly with GCC or Clang from a POSIX shell, run

```sh
c++ -O3 -std=c++17 -Iinclude src/*.cpp -o relax
```

To embed the library, link the CMake target `pbr::paint_by_relaxation` after adding the project with `add_subdirectory`. The public header is `include/paint_by_relaxation/paint.hpp`. For an application with in-memory input, fill `pbr::Image` via `image(x,y)` or `image.data()`. Each pixel is an `std::array<std::uint8_t,3>`.

```cpp
#include <paint_by_relaxation/paint.hpp>
#include <iostream>

int main() {
    auto cfg = pbr::Settings::two_layer();
    pbr::Painter p(pbr::read_ppm("input.ppm"), cfg);
    p.run();
    pbr::write_ppm(p.render(), "painting.ppm");
    std::cout << p.ids().size() << " strokes, energy " << p.energy().total() << '\n';
}
```

The side-by-side comparison example can be compiled on Linux or macOS after the CMake build.

```sh
c++ -std=c++17 -Iinclude examples/compare.cpp build/libpaint_by_relaxation.a -o compare
./compare input.ppm comparison.ppm
```

## Algorithm and tuning

The optimization objective combines the four terms in section 2 with the membrane term from section 8.1 and the optional bending extension discussed in section 8.1.1. All colors use the 0–255 RGB scale. Each field of `Energy` already includes its weight.

| Energy field | Measurement | Default weight |
| --- | --- | ---: |
| `appearance` | Sum of pixelwise Euclidean RGB distances, multiplied by the local weight | 1 |
| `area` | Sum of covered pixel counts per stroke, including hidden paint | 4 |
| `stroke` | Number of strokes | 180 |
| `coverage` | Number of pixels with no stroke | 80 |
| `membrane` | Sum of squared deviations of adjacent control-point distances from their stroke radius | 320 |
| `curvature` | Sum of squared second differences along each control polygon | 8 |

Increasing `stroke` discourages small marks. Increasing `area` discourages overpainting. Increasing `coverage` penalizes gaps even if the background already matches the source. The default local multiplier is 2 where the unnormalized luminance Sobel magnitude exceeds 120 and 1 elsewhere. Set `edge_boost=0` for a uniform multiplier. A supplied map replaces this multiplier and is still scaled by `appearance`.

1. **Seed and schedule** (sections 4.1–4.2). Sort radii from large to small. For each size perform two passes of reactivation, jittered placement, enlargement or shrinkage, and visible-source recoloring. Resize operations change radius one pixel at a time. Existing strokes of every size participate. Video mode uses one pass and omits resizing and recoloring.
2. **Search** (technical report section 8.1.1). Evaluate the stroke against the painting with that stroke virtually removed. A lazy pixel cache accounts for later occluders and uncovered canvas. Sum pixel changes over discs at control points. The surrogate uses radius times control-polygon length for area, plus the exact count, spacing and bending terms. Dynamic programming searches all allowed prefix lengths and locations within the windows. Append one extrapolated point before each search to allow growth. Continue while the score improves and lies below `threshold`.
3. **Acceptance** (sections 3 and 8). Rasterize the candidate spline once. Compare its full discrete cost with the original and deletion in the same layer. Accept only a strict improvement. Fully hidden strokes with a positive cost can be discarded immediately. Ordered per-pixel fragment lists expose earlier paint on deletion. Exact energy here means the energy of the rasterized image. The search is heuristic and cannot guarantee a global optimum.
4. **Rendering** (section 5 and appendix A). Repeated endpoints make uniform cubic B-splines interpolate both ends. Adaptive subdivision flattens spans to 0.1 pixel tolerance. Sweeping a radius-sized disc along the flattened path implements the model in A.1 with round caps. Self-overlap contributes once per pixel. The single-sample renderer caches longitudinal and transverse coordinates and tangent directions for opacity, soft edges, bristle noise and height-field lighting. Optional appearance effects do not enter relaxation.

| Setting | Default | Meaning |
| --- | --- | --- |
| `radii`, `passes` | `[8,4,2]`, 2 | Placement radii in pixels and iterations per layer |
| `min_radius`, `max_radius` | 1, 16 | Allowed radius range, including explicit strokes |
| `min_points`, `max_points` | 1, 12 | Allowed control polygon lengths, one point gives a dab |
| `window` | 5 | Odd side length. Worst-case work grows with its sixth power for turn-aware search and its fourth power for pairwise search |
| `max_iterations`, `threshold` | 32, 0 | Search cap and early-stop threshold H |
| `grid_step` | 1.5 | Jittered placement cell width in radii |
| `canvas`, `seed` | white, 1 | Initial canvas RGB and random seed |

The papers specify the usual pass count, window and H, but leave several choices open. The remaining defaults are implementation choices. Seed strokes follow tangents to luminance contours smoothed with a Gaussian of sigma half the radius. In flat areas the initial direction is seeded randomly. The renderer uses the swept-disc model in place of the optional triangle-strip acceleration. Texture noise and optical-flow parameters are implementation choices. Results can vary with the compiler and standard library's shuffle and sampling implementations.

This is a single-process library with editing APIs and a CLI. The original graphical interface, networked suggestion server and speculative annealing methods are outside its scope. Large images use substantial memory for per-pixel caches and overlapping fragments. Start with a small image and a release build.

## Verification

The C++ suite checks both DP recurrences and backtracking against exhaustive enumeration, sample coverage at the boundaries of tiles with overlapping translucent strokes, fractional refinement and flow, reversal constraints, disc sums against brute-force placement, resize behavior in both directions, exact energy reconstruction, layer order, visible-pixel recoloring, frame warping, known translation, input validation and PPM round trips. Python tests cover buffer ownership, independent calls, editing, video, error handling, and strided arrays when NumPy is available.

The release comparison uses the source photograph from Figure 5(a) of the supplied technical report. On GCC 14.2 with seed 1, the two-layer preset changed from 1,182 strokes in version 1.0 to 1,013 in version 1.1. The number of strokes with a consecutive A–B–A visit went from 773 to zero. The archive does not redistribute the input PDFs or require their images to run the tests.
