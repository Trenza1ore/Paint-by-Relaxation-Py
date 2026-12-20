"""Optional settings for the paint_by_relaxation extension.

These are visual approximations to Figure 6 of the technical report, tuned
on the 469 x 467 source image. The paper does not give the full parameter sets.
Radii are in pixels. Use --legacy to reproduce version 1.0.
"""
import argparse

import paint_by_relaxation as pbr


def two_layer():
    """Retain the jacket contour and simplify small detail, as in Figure 6(b)."""
    return pbr.Settings.two_layer()


def one_layer():
    """Larger, broader strokes inspired by Figure 6(a)."""
    return pbr.Settings.one_layer()


def main():
    presets = {"one": one_layer, "two": two_layer, "default": pbr.Settings}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", help="source PPM")
    parser.add_argument("output", help="destination PPM")
    parser.add_argument("--preset", choices=presets, default="two")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--supersample", type=int, choices=(1, 2, 4, 8), default=4)
    parser.add_argument("--subpixel-levels", type=int, choices=(0, 1, 2, 3), default=1)
    parser.add_argument("--curvature", type=float, default=8.0)
    parser.add_argument("--allow-reversals", action="store_true")
    parser.add_argument("--legacy", action="store_true", help="use the version 1.0 search and renderer")
    parser.add_argument("--window", type=int, default=5)
    args = parser.parse_args()

    settings = presets[args.preset]()
    settings.seed = args.seed
    settings.window = args.window
    settings.subpixel_levels = 0 if args.legacy else args.subpixel_levels
    settings.weights.curvature = 0 if args.legacy else args.curvature
    settings.prevent_reversals = not (args.allow_reversals or args.legacy)
    render = pbr.RenderOptions(supersample=1 if args.legacy else args.supersample)
    painter = pbr.Painter(pbr.read_ppm(args.input), settings)
    painter.run()
    painter.render(render).save(args.output)
    print(f"{args.preset} preset, {len(painter.ids()):,} strokes")


if __name__ == "__main__":
    main()
