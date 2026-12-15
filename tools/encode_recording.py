"""Package LumaLab's BGRA frames as timestamped MP4. Add --slow for a second 0.5x copy."""
import argparse
import csv
import itertools
import math
from pathlib import Path
import statistics
import subprocess
import tempfile

from imageio_ffmpeg import get_ffmpeg_exe


def read_recording(folder):
    with (folder / "interaction.csv").open(encoding="utf-8-sig", newline="") as file:
        rows = list(csv.DictReader(file))
    if not rows:
        raise ValueError("Empty recording")
    sizes = {(int(r["w"]), int(r["h"])) for r in rows}
    if len(sizes) != 1:
        raise ValueError("Frame dimensions changed during recording")
    width, height = sizes.pop()
    if width <= 0 or height <= 0:
        raise ValueError("Invalid frame size")
    raw = folder / "interaction.bgra"
    size = raw.stat().st_size
    if size != len(rows) * width * height * 4:
        raise ValueError(f"CSV and BGRA length disagree ({len(rows)} rows, {size} bytes)")
    stamps = [int(row["ms"]) for row in rows]
    if stamps[0] < 0 or stamps != sorted(stamps):
        raise ValueError("Invalid or decreasing timestamps")
    print(f"{width}x{height}, {len(rows)} BGRA frames, {size} bytes")
    columns = ("changed_rgb",) if "changed_rgb" in rows[0] else ("x", "y", "pressure", "hover", "contactX", "contactY")
    for key in columns:
        values = [float(row[key]) for row in rows]
        if not all(map(math.isfinite, values)):
            raise ValueError(f"Non-finite {key}")
        print(f"{key} {min(values):g}..{max(values):g}", end="  ")
    gaps = [b - a for a, b in zip(stamps, stamps[1:])]
    print(f"\nSpan {sum(gaps)} ms, {gaps.count(0)} repeated ticks, "
          f"{sum(g > 550 for g in gaps)} pauses over 550 ms")
    return raw, width, height, stamps


def timestamps(stamps, scale):
    # GetTickCount64 can give several distinct frames the same timestamp.
    # Keep all in recording order within a typical tick, never across a long pause.
    groups = [(t, len(list(g))) for t, g in itertools.groupby(stamps)]
    gaps = [b[0] - a[0] for a, b in zip(groups, groups[1:])]
    tick = statistics.median([g for g in gaps if g <= 50] or [16])
    start = 0
    result = []
    for (_, count), gap in zip(groups, gaps + [tick]):
        duration = min(scale * gap, 550)
        for j in range(count):
            pos = start + round(j * min(duration, scale * tick) / count)
            if result and pos <= result[-1]:
                raise ValueError("Cannot preserve all frames at millisecond resolution")
            result.append(pos)
        start += duration
    return result


def lookup(pts, lo, hi):
    """Build a balanced FFmpeg frame-index to presentation-time lookup."""
    if hi - lo == 1:
        return str(pts[lo])
    mid = (lo + hi) // 2
    return f"if(lt(N,{mid}),{lookup(pts, lo, mid)},{lookup(pts, mid, hi)})"


def encode(raw, width, height, stamps, scale):
    pts = timestamps(stamps, scale)
    ff = [get_ffmpeg_exe(), "-nostdin", "-v", "error", "-xerror"]
    folder = raw.parent
    suffix = "" if scale == 1 else "-0.5x"
    output = folder.parent / (folder.name + suffix + ".mp4")
    with (folder / "interaction.csv").open(encoding="utf-8-sig") as file:
        title = "LumaTiles wallpaper motion" if "changed_rgb" in file.readline() else "LumaLab interaction"
    title += " (0.5x slow motion)" if scale == 2 else ""
    # Write to a sibling first so a failed export never overwrites a valid video.
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        path = Path(temp) / "video.mp4"
        script = Path(temp) / "timestamps.txt"
        script.write_text(f"settb=1/1000,setpts='{lookup(pts, 0, len(pts))}'", encoding="ascii")
        subprocess.run(ff + [
            "-f", "rawvideo", "-pixel_format", "bgra", "-video_size", f"{width}x{height}",
            "-framerate", "100", "-i", str(raw), "-filter_script:v", str(script),
            "-fps_mode", "passthrough", "-enc_time_base", "1/1000", "-video_track_timescale", "1000",
            "-bsf:v", f"setts=duration='if(eq(N,{len(pts)-1}),{16*scale},DURATION)'",
            "-c:v", "libx264", "-bf", "0", "-crf", "12", "-preset", "medium",
            "-pix_fmt", "yuv420p" if width % 2 == height % 2 == 0 else "yuv444p",
            "-metadata", f"title={title}", "-movflags", "+faststart", str(path)
        ], check=True)
        # Decode every frame. Verify the muxed timestamps as well as dimensions and count.
        report = subprocess.check_output(ff + [
            "-i", str(path), "-fps_mode", "passthrough", "-enc_time_base", "1/1000",
            "-f", "framecrc", "-"
        ], text=True)
        lines = report.splitlines()
        actual = [int(line.split(",")[2]) for line in lines if line and not line.startswith("#")]
        if actual != pts or f"#dimensions 0: {width}x{height}" not in lines or "#tb 0: 1/1000" not in lines:
            raise ValueError("Decoded timestamps, frame count, or dimensions differ from input")
        path.replace(output)
    print(f"{output.name}: verified {len(pts)} frames, last PTS {pts[-1]} ms, {output.stat().st_size} bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[1] / "qa" / "interaction")
    parser.add_argument("--slow", action="store_true", help="also export a 0.5x slow-motion copy")
    args = parser.parse_args()
    data = read_recording(args.folder.resolve())
    encode(*data, 1)
    if args.slow:
        encode(*data, 2)


if __name__ == "__main__":
    main()
