import array
import statistics
import subprocess
import sys

LATE_MS = 125
EARLY_MS = 45
PAIR_MS = 240
CHANGES = 20
RATE = 48000
WIDTH, HEIGHT = 16, 9
QUIET_MS = 100


def ffmpeg(*arguments):
    return subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", *arguments], check=True, capture_output=True).stdout


def frame_times(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "frame=best_effort_timestamp_time",
                          "-of", "csv=p=0", path], check=True, capture_output=True, text=True).stdout
    return [float(line.strip(",")) * 1000 for line in out.split()]


def pictures(path):
    times = frame_times(path)
    data = ffmpeg("-i", path, "-map", "0:v:0", "-fps_mode", "passthrough", "-vf", f"scale={WIDTH}:{HEIGHT}:flags=area,format=gray",
                  "-f", "rawvideo", "-")
    size = WIDTH * HEIGHT
    frames = [data[at:at + size] for at in range(0, len(data) - size + 1, size)]
    spread = [max(values) - min(values) for values in zip(*frames)]
    panel = [cell for cell, value in enumerate(spread) if value > max(spread) / 2]
    light = [statistics.fmean(frame[cell] for cell in panel) for frame in frames]
    middle = (min(light) + max(light)) / 2
    changes = []
    for index in range(1, min(len(light), len(times))):
        if (light[index] > middle) != (light[index - 1] > middle):
            changes.append(times[index])
    return changes


def clicks(path):
    start = float(subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=start_time", "-of",
                                  "csv=p=0", path], check=True, capture_output=True, text=True).stdout.split()[0].strip(",")) * 1000
    sound = array.array("h", ffmpeg("-i", path, "-map", "0:a:0", "-ac", "1", "-ar", str(RATE), "-af", "highpass=f=1000", "-f", "s16le", "-"))
    step = RATE // 1000
    peaks = [max(map(abs, sound[at:at + step])) for at in range(0, len(sound) - step, step)]
    limit = max(statistics.median(peaks) * 6, sorted(peaks)[-max(1, len(peaks) // 500)] / 3)
    found = []
    for at, peak in enumerate(peaks):
        if peak > limit and (not found or at - found[-1] > QUIET_MS):
            found.append(at)
    return [start + at for at in found]


def main():
    if len(sys.argv) != 2:
        sys.exit("Usage: camera-check.py VIDEO\nFilm the panel while sync-signal.img runs, with the line-out on a loudspeaker beside the camera.")
    seen, heard = pictures(sys.argv[1]), clicks(sys.argv[1])
    offsets = []
    for at in heard:
        nearest = min((picture - at for picture in seen), key=abs, default=PAIR_MS)
        if abs(nearest) < PAIR_MS:
            offsets.append(nearest)
    if len(offsets) < CHANGES or len(offsets) < 0.9 * len(seen):
        sys.exit(f"FAIL camera: {len(seen)} picture changes and {len(heard)} clicks give {len(offsets)} pairs, "
                 f"expected at least {CHANGES} and a click for nine of ten changes")
    late, early = max(0, -min(offsets)), max(0, max(offsets))
    print(f"{len(offsets)} changes, sound {-statistics.median(offsets):.0f} ms after the picture, "
          f"at most {late:.0f} ms late and {early:.0f} ms early")
    if late > LATE_MS or early > EARLY_MS:
        sys.exit(f"FAIL camera: sound may be {LATE_MS} ms late and {EARLY_MS} ms early")
    print("ok   picture on the panel and sound from the line-out stay together")
    return 0


if __name__ == "__main__":
    sys.exit(main())
