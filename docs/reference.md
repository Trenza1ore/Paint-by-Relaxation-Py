# Renderer reference

[Back to the photo walkthrough](../README.md) · [C++ declarations](../include/paint_by_relaxation/paint.hpp) · [Python bindings](../python/bindings.cpp)

Use `pbr.paint(source, settings)` for a single image. Use `pbr.Painter(source, settings)` when you want to inspect individual strokes, render multiple finishes or continue painting. The painter copies the source and settings when you construct it. Calling `run()` again continues from the current strokes.

## Image formats

The built-in reader accepts P3 and P6 PPM files with up to 16 bits per channel. It scales them to 8-bit RGB. `Image.save()` writes binary P6 PPM regardless of the filename extension. Use [Pillow for PNG or JPEG](../README.md#paint-a-photo-in-python).

```python
import paint_by_relaxation as pbr

source = pbr.read_ppm("input.ppm")
pbr.paint(source, pbr.Settings(window=3, passes=1)).save("output.ppm")
```

- **NumPy** — Pass a `uint8` RGB array of shape `(height, width, 3)` directly. Convert BGR, grayscale or RGBA data to RGB first. Strided inputs are supported. Use `np.asarray(result)` for a writable view of the output.
- **Packed bytes** — Use `pbr.Image.from_bytes(width, height, data)` with three bytes per pixel in RGB order. Use `result.tobytes()` for a copy or `memoryview(result)` for a writable view.
- **C++** — Construct `pbr::Image(width, height)`. Access a pixel with `image(x, y)` or the contiguous array of RGB triples with `image.data()`.

## Stroke shape

Every stroke follows a cubic B-spline. The renderer sweeps a circular brush along that path, giving both ends a round cap. A pointed mark can still appear where strokes overlap or where the path turns sharply.

| What you see | What to try |
| --- | --- |
| Strokes fold back on themselves | Keep `settings.prevent_reversals = True`. It blocks zero-length steps and turns over 90° during automatic placement. |
| Strokes bend too sharply | Raise `settings.weights.curvature` from 8 to 16. This also discourages uneven spacing between control points. |
| Edges look jagged | Render again with `pbr.RenderOptions(supersample=8)`. Available values are 1, 2, 4 and 8 samples per axis. The default is 4. |
| Specks of bare canvas show through | Raise `settings.weights.coverage` before painting. The optimizer measures coverage at pixel centers, so very narrow gaps can remain visible after smoothing. |
| The preview takes too long | Reduce the image size first. Try `window=3`, `passes=1` and `subpixel_levels=0` for a faster search. |

### Placement settings

These are the defaults for `pbr.Settings()`. The [preset definitions](../src/paint.cpp) also change the radius limits, minimum point count and weights.

| Setting | Default | What it controls |
| --- | --- | --- |
| `radii` | `[8, 4, 2]` | Starting brush sizes in pixels, processed largest first. Assign the entire list in Python. |
| `min_radius`, `max_radius` | 1, 16 | Bounds on every radius, including manually inserted strokes. |
| `min_points`, `max_points` | 1, 12 | Number of control points per stroke. A single point makes a dab. |
| `passes` | 2 | Times to revisit the painting at each size. |
| `grid_step` | 1.5 | Spacing of candidate locations in brush radii. Smaller values try more locations. |
| `window` | 5 | Odd side length of the search region around each point. Larger windows can be much slower. |
| `subpixel_levels` | 1 | Refinement to whole (0), half (1), quarter (2) or eighth (3) pixels. |
| `max_iterations`, `threshold` | 32, 0 | Iteration limit and stopping threshold for a single proposal. |
| `seed`, `canvas` | 1, white | Random seed and background RGB color. |

## How the optimizer chooses strokes

At each brush size the painter revisits existing strokes, suggests new ones along image contours, tries different widths and updates colors from visible pixels. It uses dynamic programming to search nearby paths. It then draws each candidate and compares the cost of keeping, replacing or removing the stroke. Automatic edits must lower the total cost.

Use `painter.energy().total` to track progress with the same settings. Each field below already includes its weight. Changing the weights changes the scale of the score.

| Weight | Default | Increasing it discourages |
| --- | ---: | --- |
| `appearance` | 1 | RGB differences from the source |
| `area` | 4 | Extra paint, including paint hidden behind later strokes |
| `stroke` | 180 | Large numbers of individual marks |
| `coverage` | 80 | Unpainted pixels |
| `membrane` | 320 | Spacing between adjacent points that differs from the brush radius |
| `curvature` | 8 | Changes in direction and step length |

The optimizer uses opaque strokes sampled at pixel centers. To see that image, use `painter.render(pbr.RenderOptions(supersample=1))`. Texture, relief, opacity and edge smoothing affect the final render only.

## Give one region more detail

By default, strong edges receive twice the usual weight. A custom map replaces that weighting. To preserve the edge emphasis while giving the center more attention, start from the current map. This example continues from `source` in the PPM example above.

```python
painter = pbr.Painter(source, pbr.Settings.two_layer())
w, h = painter.width, painter.height
weights = painter.appearance_weights()
for y in range(h // 3, 2 * h // 3):
    for x in range(w // 3, 2 * w // 3):
        weights[y * w + x] *= 3
painter.set_weight_map(weights)
painter.run()
painter.render().save("center.ppm")
```

Call `painter.set_weight_map()` to restore automatic edge weighting. Use `painter.set_canvas(image)` to supply a background of the same size.

## Inspect and edit strokes

Coordinates start at the upper left. `pick(x, y)` returns the topmost stroke ID or zero for bare canvas. `ids()` lists IDs in drawing order. `stroke(id)` returns a copy.

```python
sid = painter.pick(w // 2, h // 2)
if sid:
    stroke = painter.stroke(sid)
    print(stroke.radius, stroke.color, stroke.points)
    painter.set_locked(sid, True)
```

Locking keeps the optimizer from changing a stroke. Later strokes can still cover it. Use `insert(stroke)` and `erase(id)` for direct edits. Use `suggest(stroke)` or `add_stroke(x, y, radius)` to let the optimizer decide. Both return zero if rejected. `reactivate(id)` can move or delete the selected stroke.

## Frame sequences

Run the [sequence example](../examples/video.py) on equal-sized PPM frames in playback order.

```sh
python examples/video.py output_frames/ frame_000.ppm frame_001.ppm frame_002.ppm
```

The example estimates motion between frames, moves the previous strokes with `advance()` and runs one pass per radius with `run(video=True)`. Video mode skips resizing and recoloring. Use `--no-flow` to keep the starting positions unchanged. Start a new painter at a scene cut.

For external motion data, pass an array of shape `(height, width, 2)` with forward `(dx, dy)` displacements in pixels at the previous frame's coordinates. Motion also moves locked strokes. A custom weight map stays fixed on the canvas.

## Build and test

After installing the Python extension from the repository root, run `python tests/test_python.py`. To build the C++ targets and test the Python module together, use the same Python environment for pybind11 and CMake.

```sh
python -m pip install pybind11
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPBR_BUILD_PYTHON=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

With CMake 3.18 or 3.19, run `ctest -C Release --output-on-failure` inside the build directory. To select a specific Python interpreter, add `-DPython_EXECUTABLE=/path/to/python` to the configure command.

For a standalone CLI with GCC or Clang on a POSIX shell, run the following from the repository root.

```sh
c++ -O3 -std=c++17 -Iinclude src/*.cpp -o relax
./relax --help
```
