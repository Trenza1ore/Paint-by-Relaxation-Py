"""Make flat and textured images from the same set of optimized strokes."""
import argparse
from pathlib import Path

import paint_by_relaxation as pbr


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--texture", type=Path, help="optional second output PPM")
    args = parser.parse_args()

    source = pbr.read_ppm(str(args.source))
    painter = pbr.Painter(source, pbr.Settings(seed=args.seed))
    before = painter.energy().total
    painter.run()
    painter.render().save(str(args.output))
    if args.texture:
        style = pbr.RenderOptions(bristles=0.16, relief=0.28)
        painter.render(style).save(str(args.texture))

    print(f"{len(painter.ids())} strokes. Energy {before:.2f} -> {painter.energy().total:.2f}")


if __name__ == "__main__":
    main()
