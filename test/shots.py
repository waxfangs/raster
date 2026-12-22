#!/usr/bin/env python3
"""The screenshot test: runs the real Raster with no screen, presses the buttons listed in
shots.txt, and saves what the Brick Pro's screen would show.

    make shots                 (or: python3 test/shots.py --out shots)

In the output folder: one PNG per step, contact-sheet.png (all of them, small),
boxes.png (the row of boxes, full size, once per box), report.txt, raster-log.txt."""
import argparse, glob, os, re, shutil, subprocess, sys, tempfile
from PIL import Image, ImageDraw, ImageFont, ImageStat

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
FPS = 30
BUTTONS = "up down left right a b x y l1 r1 l2 r2 start select menu".split()   # same order as main.c
CODES = re.findall(r'^    \{ "([A-Z]{3})", "', open(os.path.join(ROOT, "engine.c")).read(), re.M)
TEAL, AMBER = (63, 216, 200), (255, 176, 46)


def read_script(path):
    """shots.txt -> what the app's own test mode reads ("frame action number name"), and the shots"""
    out, shots, frame, lights = [], [], 10, None

    def button(b):
        return BUTTONS.index(b.lower())

    def tap(b, frames=2):
        nonlocal frame
        out.append((frame, "p", button(b), "-"))
        frame += frames
        out.append((frame, "r", button(b), "-"))
        frame += 2

    for n, line in enumerate(open(path), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        w = line.split()
        try:
            if w[0] == "press":
                for _ in range(int(w[2]) if len(w) > 2 else 1):
                    tap(w[1])
            elif w[0] == "hold":
                tap(w[1], round(float(w[2]) * FPS))
            elif w[0] in ("down", "up"):
                out.append((frame, "p" if w[0] == "down" else "r", button(w[1]), "-"))
                frame += 2
            elif w[0] == "all-boxes":
                for _ in CODES:
                    tap(w[1])
                    tap("right")
            elif w[0] == "wait":
                frame += round(float(w[1]) * FPS)
            elif w[0] == "lights":
                lights = None if w[1:] == ["?"] else set(w[1:])
                if lights and lights - set(CODES):
                    raise ValueError("no such box")
            elif w[0] in ("shot", "shot-nostrip"):
                what = line.split("|", 1)[1].strip()
                name = "%02d-%s" % (len(shots) + 1, w[1])
                out.append((frame, "s", 0, name))
                shots.append(dict(name=name, what=what, strip=w[0] == "shot", lights=lights))
                frame += 1
            elif w[0] == "quit":
                out.append((frame, "q", 0, "-"))
            else:
                raise ValueError("unknown word")
        except (IndexError, ValueError) as e:
            sys.exit("%s, line %d: %s (%s)" % (path, n, line, e))
    if len(out) > 500:
        sys.exit("too many button presses (%d): the app's test mode takes 500" % len(out))
    return out, shots


def near(p, c, d=40):
    return all(abs(a - b) <= d for a, b in zip(p, c))


def box_x(i):
    w = (1024 - 32 - 5 * (len(CODES) - 1)) / len(CODES)
    return 16 + i * (w + 5), w


def check_strip(im, want):
    """is every box there, does its name fit, and is its light right?"""
    bad, lit = [], set()
    for i, code in enumerate(CODES):
        x, w = box_x(i)
        mid = im.getpixel((round(x + w / 2), 634))
        if near(mid, TEAL):
            lit.add(code)
        ink = [px for px in range(round(x) + 3, round(x + w) - 3)
               if any(max(im.getpixel((px, py))) > 115 for py in range(606, 628))]
        if len(ink) < 15:
            bad.append("%s: its name can't be read" % code)
        elif ink[0] < x + 5 or ink[-1] > x + w - 5:
            bad.append("%s: its name touches the edge of its box" % code)
        if any(max(im.getpixel((px, py))) > 115 for px in range(round(x) + 3, round(x + w) - 3) for py in (628, 629)):
            bad.append("%s: its name runs into its light" % code)
    if want is not None and lit != want:
        bad.append("lights on: %s, should be: %s" % (" ".join(c for c in CODES if c in lit) or "none",
                                                      " ".join(c for c in CODES if c in want) or "none"))
    return bad


def font(size):
    return ImageFont.load_default(size)


def contact_sheet(shots, out, cols=4, tw=480):
    th, cap, gap = tw * 3 // 4, 46, 14
    rows = (len(shots) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (tw + gap) + gap, rows * (th + cap + gap) + gap), (24, 24, 28))
    d = ImageDraw.Draw(sheet)
    for i, s in enumerate(shots):
        x, y = gap + i % cols * (tw + gap), gap + i // cols * (th + cap + gap)
        sheet.paste(s["im"].resize((tw, th), Image.LANCZOS), (x, y))
        d.rectangle((x - 1, y - 1, x + tw, y + th), outline=(255, 90, 78) if s["bad"] else (70, 70, 76))
        d.text((x, y + th + 5), s["name"], font=font(17), fill=AMBER)
        d.text((x, y + th + 25), s["what"], font=font(15), fill=(214, 212, 204))
    sheet.save(os.path.join(out, "contact-sheet.png"))


def boxes_sheet(shots, out):
    rows = [s for s in shots if re.search(r"-(box-\d+-[a-z]+(-on)?|all-lights)$", s["name"])]
    if not rows:
        return
    sheet = Image.new("RGB", (1024, len(rows) * 126), (24, 24, 28))
    for i, s in enumerate(rows):
        sheet.paste(s["im"].crop((0, 592, 1024, 716)), (0, i * 126))
    sheet.save(os.path.join(out, "boxes.png"))


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--app", default=os.path.join(ROOT, "shottest"))
    a.add_argument("--clips", default=os.path.join(ROOT, "shotclips"))
    a.add_argument("--script", default=os.path.join(HERE, "shots.txt"))
    a.add_argument("--out", default="shots")
    o = a.parse_args()
    app, clips, out = (os.path.abspath(p) for p in (o.app, o.clips, o.out))
    presses, shots = read_script(o.script)
    problems = []
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)

    with tempfile.TemporaryDirectory() as card:        # a pretend SD card folder
        for f in ("clips", "recordings", "snapshots"):
            os.mkdir(os.path.join(card, f))
        shutil.copy(os.path.join(ROOT, "trimui", "controls.cfg"), card)
        subprocess.run([clips, "make", os.path.join(card, "clips")], check=True, stderr=subprocess.DEVNULL)
        with open(os.path.join(card, "presses.txt"), "w") as f:
            f.writelines("%d %s %d %s\n" % p for p in presses)
        env = dict(os.environ, RASTER_SCRIPT="presses.txt", LIBGL_ALWAYS_SOFTWARE="1")
        env.setdefault("SDL_VIDEODRIVER", "offscreen")
        try:
            code = subprocess.run([app], cwd=card, env=env, stdout=subprocess.DEVNULL, timeout=1200).returncode
            if code:
                problems.append("Raster stopped with error %d" % code)
        except subprocess.TimeoutExpired:
            problems.append("Raster got stuck and had to be stopped")
        log = os.path.join(card, "raster-log.txt")
        if os.path.exists(log):
            shutil.copy(log, out)

        recs = sorted(glob.glob(os.path.join(card, "recordings", "rs_*.mp4")))
        done = []
        for s in shots:
            ppm = os.path.join(card, "shot_%s.ppm" % s["name"])
            if not os.path.exists(ppm):
                problems.append("%s: no picture was saved" % s["name"])
                continue
            im = s["im"] = Image.open(ppm).convert("RGB")
            s["bad"] = check_strip(im, s["lights"]) if s["strip"] else []
            if im.size != (1024, 768):
                s["bad"].append("the screen is %dx%d, not 1024x768" % im.size)
            if max(ImageStat.Stat(im.crop((0, 60, 540, 580))).stddev) < 3:
                s["bad"].append("the picture is blank")
            im.save(os.path.join(out, s["name"] + ".png"))
            done.append(s)

        note = "recording: none was made"
        if len(recs) == 1:
            still = os.path.join(card, "still.ppm")
            r = subprocess.run([clips, "check", recs[0], still], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            note = r.stdout.strip()
            if r.returncode:
                problems.append("the recording doesn't play properly")
            if os.path.exists(still):
                name = "%02d-inside-the-recording" % (len(shots) + 1)
                im = Image.open(still).convert("RGB")
                im.save(os.path.join(out, name + ".png"))
                done.append(dict(name=name, what="A picture from the saved recording itself", im=im, bad=[]))
        else:
            problems.append("there should be 1 recording, found %d" % len(recs))

    if done:
        contact_sheet(done, out)
        boxes_sheet(done, out)
    problems += ["%s: %s" % (s["name"], b) for s in done for b in s["bad"]]
    report = ["Raster screenshot test: %d pictures" % len(done), note, ""]
    report += ["PROBLEMS:"] + ["  " + p for p in problems] if problems else ["No problems found by the automatic checks."]
    report += [""] + ["%-28s %s" % (s["name"], s["what"]) for s in done]
    open(os.path.join(out, "report.txt"), "w").write("\n".join(report) + "\n")
    print("\n".join(report))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
