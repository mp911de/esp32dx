import statistics
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "native")]
import target
from browser import Page

LATE_MS = 125
EARLY_MS = 45
PAIR_MS = 240
SECONDS = 60
CHANGES = 100
RECORDER = """
window.pictures = []; window.clicks = []; window.dropouts = 0; window.clock = [];
let shade = null, level = null, end = null, context = null;
const draw = CanvasRenderingContext2D.prototype.drawImage;
CanvasRenderingContext2D.prototype.drawImage = function (...values) {
  draw.apply(this, values);
  const light = this.getImageData(this.canvas.width / 2, this.canvas.height / 2, 1, 1).data[0] > 128;
  if (shade !== null && light !== shade) {
    requestAnimationFrame(() => requestAnimationFrame((shown) => pictures.push(shown)));
  }
  shade = light;
};
const start = AudioBufferSourceNode.prototype.start;
AudioBufferSourceNode.prototype.start = function (when) {
  context = this.context;
  const samples = this.buffer.getChannelData(0);
  samples.forEach((sample, index) => {
    if (level !== null && sample !== level) {
      clicks.push(when + index / this.buffer.sampleRate);
    }
    level = sample;
  });
  window.dropouts += end !== null && Math.abs(when - end) > 1e-4;
  end = when + this.buffer.duration;
  start.call(this, when);
  this.disconnect();
};
setInterval(() => {
  const heard = context?.getOutputTimestamp();
  if (heard?.contextTime > 0) {
    clock.push(heard.performanceTime - heard.contextTime * 1000);
  }
}, 100);
"""


def record(build, folder, device):
    with target.guest(device, build, build / "sync-signal.img", folder) as (base, _):
        page = Page("about:blank", 1280, 800)
        try:
            page.call("Page.addScriptToEvaluateOnNewDocument", source=RECORDER)
            page.call("Page.navigate", url=base)
            page.step("--wait", "#wifi-banner:not([hidden])")
            page.step("--pause", "600")
            page.step("--click", "#sound")
            page.step("--wait", '#sound[aria-pressed="true"]')
            page.until("clicks.length > 2 && pictures.length > 2", "The page never showed and played the signal")
            page.evaluate("pictures.length = clicks.length = window.dropouts = 0")
            time.sleep(SECONDS)
            return [page.evaluate(name) for name in ("pictures", "clicks", "clock", "dropouts")]
        finally:
            page.close()


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit("Usage: sync-check.py BUILD_DIRECTORY FOLDER [HOST[:PORT]]")
    pictures, clicks, clock, dropouts = record(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(),
                                              sys.argv[3] if len(sys.argv) == 4 else None)
    zero = statistics.median(clock)
    heard = [click * 1000 + zero for click in clicks]
    nearest = [min((picture - at for picture in pictures), key=abs, default=PAIR_MS) for at in heard]
    offsets = [offset for offset in nearest if abs(offset) < PAIR_MS]
    if len(offsets) < CHANGES or len(heard) - len(offsets) > 1:
        sys.exit(f"FAIL sync: {len(heard)} clicks and {len(pictures)} picture changes give {len(offsets)} pairs, "
                 f"expected at least {CHANGES} and no click without its picture")
    late, early = -min(offsets), max(offsets)
    print(f"{len(offsets)} changes, sound {-statistics.median(offsets):.0f} ms after the picture, "
          f"at most {late:.0f} ms late and {max(early, 0):.0f} ms early, {dropouts} dropouts")
    if late > LATE_MS or early > EARLY_MS or dropouts:
        sys.exit(f"FAIL sync: sound may be {LATE_MS} ms late, {EARLY_MS} ms early and has no dropouts")
    print("ok   picture and sound of the Remote desktop stay together")
    return 0


if __name__ == "__main__":
    sys.exit(main())
