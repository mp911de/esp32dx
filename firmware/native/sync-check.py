import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "native")]
import target
from browser import Page

RECORDER = """
window.pictures = 0; window.clicks = 0; window.dropouts = 0;
let level = null, end = null;
const draw = CanvasRenderingContext2D.prototype.drawImage;
CanvasRenderingContext2D.prototype.drawImage = function (...values) {
  draw.apply(this, values);
  if (this.canvas.id === "screen") window.pictures++;
};
const start = AudioBufferSourceNode.prototype.start;
AudioBufferSourceNode.prototype.start = function (when) {
  for (const sample of this.buffer.getChannelData(0)) {
    if (level !== null && sample !== level) window.clicks++;
    level = sample;
  }
  window.dropouts += end !== null && Math.abs(when - end) > 1e-4;
  end = when + this.buffer.duration;
  start.call(this, when);
  this.disconnect();
};
"""


def record(build, folder, device):
    with target.guest(device, build, build / "sync-signal.img", folder) as (base, _):
        page = Page("about:blank", 1280, 800)
        try:
            page.call("Page.addScriptToEvaluateOnNewDocument", source=RECORDER)
            page.call("Page.navigate", url=base)
            page.step("--wait", "#wifi-banner:not([hidden])")
            page.step("--click", "#sound")
            page.step("--wait", '#sound[aria-pressed="true"]')
            page.until("clicks > 2", "The page never played the signal")
            page.evaluate("window.dropouts = 0")
            for count in range(3):
                if page.evaluate("pictures") != count:
                    sys.exit(f"FAIL expected {count} snapshots after {count} requests")
                page.step("--click", "#refresh-picture")
                page.until(f"pictures === {count + 1}", "The refresh did not draw one picture")
                clicks = page.evaluate("clicks")
                page.until(f"clicks > {clicks + 2}", "The Guest sound stopped after refresh")
            requests = page.evaluate('__trail.filter(([, event, url]) => event === "fetch" && url === "/api/v1/screen.jpg").length')
            if requests != 3 or page.evaluate("pictures") != 3 or page.evaluate("dropouts"):
                sys.exit("FAIL expected three JPEG requests, three pictures and continuous sound")
        finally:
            page.close()


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        sys.exit("Usage: sync-check.py BUILD_DIRECTORY FOLDER [HOST[:PORT]]")
    record(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3] if len(sys.argv) == 4 else None)
    print("ok   one picture per request while Guest sound continues")
