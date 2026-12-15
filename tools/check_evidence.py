"""Check rendered evidence in place. Never edits or writes images. Requires Pillow."""
import argparse
import csv
import json
from pathlib import Path
from PIL import Image, ImageChops, ImageStat


def read_fields(directory):
    with (directory / "field.csv").open(encoding="utf-8-sig", newline="") as stream:
        return {row.pop("name"): {k: float(v) for k, v in row.items() if k != "name"}
                for row in csv.DictReader(stream)}


def verify(folder):
    samples = read_fields(folder / "final")
    samples.update(read_fields(folder / "holdout"))

    def pair(label):
        return tuple(samples[label][key] for key in ("mean_short_side", "center_short_side"))

    for name in ("refraction-off", "offcenter-off", "index-one"):
        if pair(name) != (0, 0):
            raise ValueError(f"Nonzero displacement in control {name}")
    for name in ("clear", "grid", "landscape", "night", "day", "night-40deg",
                 "bloom-light", "bloom-dark", "bloom-rough", "unseen"):
        if pair(name) != pair("rest"):
            raise ValueError(f"Unexpected path change under fixed geometry: {name}")
    if not (0 < pair("rest")[1] < min(pair("center-press")[1], pair("offcenter")[1])):
        raise ValueError("Expected visible central response to pressure")

    result = {}
    for a, b in [("rest", "refraction-off"), ("offcenter", "offcenter-off"),
                 ("landscape", "landscape-off"), ("grid", "grid-off"),
                 ("rest", "clear"), ("rest", "dense"), ("offcenter", "dispersion"),
                 ("night", "night-40deg"), ("bloom-dark", "bloom-rough")]:
        with Image.open(folder / "final" / (a + ".png")) as left, \
             Image.open(folder / "final" / (b + ".png")) as right:
            if left.size != (1200, 660) or left.size != right.size:
                raise ValueError("Mismatched capture dimensions")
            diff = ImageChops.difference(left.convert("RGB"), right.convert("RGB"))
            box = diff.getbbox()
            # Direction, sag and background adaptation can also alter the shadow.
            pad = 42 if b in ("clear", "dense", "night-40deg") else 0
            if not box or box[0] < 240-pad or box[1] < 272-pad or box[2] > 960+pad or box[3] > 388+pad:
                raise ValueError(f"Non-local or empty difference between {a} and {b}: {box}")
            # Fixed central region, also inside the slightly expanded compressed shape.
            central = ImageStat.Stat(diff.crop((484, 313, 716, 347)))
            result[a + " vs " + b] = {
                "changed_bounds": box,
                "central_mean_abs_channel_delta_8bit": round(sum(central.mean) / 3, 6),
            }
    return {"paths": "controls, pressure and fixed geometry passed", "images": result}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", default=Path("qa"))
    print(json.dumps(verify(parser.parse_args().directory), indent=2))
