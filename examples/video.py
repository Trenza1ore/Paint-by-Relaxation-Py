"""Warm-start a sequence of same-size PPM frames, in command-line order."""
import argparse
from pathlib import Path

import paint_by_relaxation as pbr


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output_dir", type=Path)
    parser.add_argument("frames", nargs="+")
    parser.add_argument("--no-flow", action="store_true", help="reuse stroke locations without warping")
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    previous = None
    for index, name in enumerate(args.frames):
        current = pbr.read_ppm(name)
        if previous is None:
            painter = pbr.Painter(current)
        else:
            flow = None if args.no_flow else pbr.estimate_flow(previous, current)
            painter.advance(current, flow)
        painter.run(video=True)
        output = args.output_dir / f"frame_{index:05d}.ppm"
        painter.render().save(str(output))
        previous = current


if __name__ == "__main__":
    main()
