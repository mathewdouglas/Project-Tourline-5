"""Locate abrupt brightness changes in a 720p High Speed Ring TrackList dump.

Keep the selection still while the two photos move. Run on a directory of
consecutive CELLMARK_DUMP frames. Inspect flagged pairs visually because a
selection change or a transition can also cause a large difference.
"""
import argparse
import re
from pathlib import Path

from PIL import Image, ImageChops, ImageStat


REGIONS = {
    "left": (45, 176, 467, 422),
    "right": (800, 50, 1220, 399),
    "centre": (500, 186, 740, 359),
}


def inspect(folder):
    frames = sorted((int(m[1]), path) for path in folder.glob("frame_*.bmp")
                    if (m := re.fullmatch(r"frame_(\d+)\.bmp", path.name)))
    if len(frames) < 2:
        raise ValueError(f"{folder} needs at least two frame_NNN.bmp files")
    previous = None
    peaks = []
    for number, path in frames:
        with Image.open(path) as image:
            if image.size != (1280, 720):
                raise ValueError(f"Expected 1280x720 in {path}, got {image.size}")
            current = {key: image.crop(box).convert("L") for key, box in REGIONS.items()}
        if previous is not None:
            if number != last + 1:
                raise ValueError(f"Nonconsecutive frames {last} and {number} in {folder}")
            delta, region = max(
                (ImageStat.Stat(ImageChops.difference(previous[key], crop)).mean[0], key)
                for key, crop in current.items()
            )
            peaks.append((delta, region, last, number))
        previous, last = current, number
    print(f"{folder}  {len(frames)} frames, {sum(d > 5 for d, *_ in peaks)}/{len(peaks)} "
          "pairs above 5 mean absolute luma levels")
    for delta, region, a, b in sorted(peaks, reverse=True)[:5]:
        print(f"  {a} -> {b}  {region}  {delta:.2f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    for directory in parser.parse_args().folders:
        inspect(directory)
