#!/usr/bin/env python3
"""Screenshots of patches, rendered by a plugdata Linux release on a virtual X11 display in Docker.

  screenshot.py patch.pd                        crop to the patch contents, writes patch.png
  screenshot.py patch.pd --area 40,60,300,200   crop to x,y,width,height in patch coordinates
  screenshot.py patch.pd --grid                 label the patch coordinates, to pick an --area
  screenshot.py patch.pd --edit                 edit mode (grid dots, coloured iolets) instead of run mode
  screenshot.py patch.pd --window               the whole plugdata window
  screenshot.py --object "knob -size 60"        a single object
  screenshot.py shots.json                      many at once; paths are relative to the json file:
      [{"patch": "osc.pd", "out": "images/osc.png", "area": [40, 60, 300, 200]},
       {"object": "vsl", "out": "images/vsl.png", "theme": "dark"}]
Keys in shots.json have the same names as the options; options on the command line apply to all shots.

Needs Docker. The first run builds the image, which downloads plugdata, and each shot takes about 10 seconds.
Static patches give identical pixels on every run; scopes, meters and running metros don't.
"""
import argparse, hashlib, json, os, platform, re, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

VERSION = "v0.9.4-test2"
RELEASES = "https://github.com/plugdata-team/plugdata/releases/download"
DEFAULTS = {"area": None, "theme": "light", "scale": 2, "margin": 20, "size": None, "edit": False,
            "grid": False, "window": False, "wait": 1.5}

DOCKERFILE = """FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \\
    xvfb xauth xdotool python3-pil xz-utils ca-certificates libasound2t64 libjack-jackd2-0 \\
    libgl1 libglx-mesa0 libgl1-mesa-dri libegl1 libfreetype6 libfontconfig1 libcurl4t64 libxkbcommon0 \\
    libx11-6 libxext6 libxinerama1 libxrandr2 libxcursor1 libxi6 libxcomposite1 libxrender1 && rm -rf /var/lib/apt/lists/*
ADD {source} /opt/plugdata.tar.xz
RUN tar -xf /opt/plugdata.tar.xz -C /opt && rm /opt/plugdata.tar.xz
ENV HOME=/home/shot
RUN mkdir -p $HOME && (timeout 40 xvfb-run -a /opt/plugdata/Standalone/plugdata || true) \\
    && cp $HOME/Documents/plugdata/settings.json /opt/settings.json && chmod -R a+rwX $HOME
"""


def docker_image(plugdata):
    arch = "aarch64" if platform.machine() in ("arm64", "aarch64") else "x64"
    local = Path(plugdata).is_file()
    source = "plugdata.tar.xz" if local else f"{RELEASES}/{plugdata}/plugdata-Ubuntu-24.04-{arch}.tar.xz"
    dockerfile = DOCKERFILE.replace("{source}", source)
    stamp = f"{Path(plugdata).stat().st_mtime_ns}" if local else ""
    tag = "plugdata-screenshot:" + hashlib.sha1((dockerfile + stamp).encode()).hexdigest()[:12]
    if subprocess.run(["docker", "image", "inspect", tag], capture_output=True).returncode:
        with tempfile.TemporaryDirectory() as context:
            Path(context, "Dockerfile").write_text(dockerfile)
            if local:
                shutil.copy(plugdata, Path(context, source))
            subprocess.run(["docker", "build", "-t", tag, context], check=True)
    return tag


def host():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input", nargs="?", help="a .pd patch or a .json list of shots")
    parser.add_argument("-o", "--out")
    parser.add_argument("--object", help="screenshot a single object box with this text")
    parser.add_argument("--area", type=lambda s: [int(v) for v in s.split(",")], help="x,y,width,height")
    parser.add_argument("--theme")
    parser.add_argument("--scale", type=float, help="pixels per patch unit (default 2)")
    parser.add_argument("--margin", type=int, help="space around the contents when there's no --area (default 20)")
    parser.add_argument("--size", help="plugdata window size, default 1200x800, or 1000x660 with --window")
    parser.add_argument("--wait", type=float, help="seconds the patch runs before capturing (default 1.5)")
    for flag in ("edit", "grid", "window"):
        parser.add_argument(f"--{flag}", action="store_true", default=None)
    parser.add_argument("--plugdata", default=VERSION, help=f"release tag or Linux .tar.xz (default {VERSION})")
    args = parser.parse_args()

    options = {k: v for k, v in vars(args).items() if k in DEFAULTS and v is not None}
    if args.input and args.input.endswith(".json"):
        base, shots = Path(args.input).resolve().parent, json.loads(Path(args.input).read_text())
    else:
        if not args.input and not args.object:
            parser.error("give a patch, a shots.json or --object")
        base, shots = Path.cwd(), [{"patch": args.input, "object": args.object, "out": args.out}]

    jobs, mounts = [], {}
    for shot in shots:
        job = {**DEFAULTS, **shot, **options}
        if job["area"] and len(job["area"]) != 4:
            parser.error("--area takes x,y,width,height")
        if job["window"] and (job["area"] or job["grid"]):
            parser.error("--window captures the whole window, so it can't be combined with --area or --grid")
        if job.get("patch"):
            job["patch"] = str(base / job["patch"])
            if not Path(job["patch"]).is_file():
                parser.error(f"no such patch: {job['patch']}")
            mounts.setdefault(str(Path(job["patch"]).parent), "ro")
        name = Path(job["patch"]).stem if job.get("patch") else job["object"].split()[0].split("/")[-1]
        out = (base / (job.get("out") or name + ".png")).resolve()
        out.parent.mkdir(parents=True, exist_ok=True)
        job["out"], mounts[str(out.parent)] = str(out), "rw"
        jobs.append(job)

    command = ["docker", "run", "--rm", "--init", "-v", f"{Path(__file__).resolve()}:/screenshot.py:ro"]
    if hasattr(os, "getuid"):
        command += ["-u", f"{os.getuid()}:{os.getgid()}"]
    for folder, mode in mounts.items():
        command += ["-v", f"{folder}:{folder}:{mode}"]
    command += [docker_image(args.plugdata), "python3", "/screenshot.py", "--in-container", json.dumps(jobs)]
    sys.exit(subprocess.run(command).returncode)


# Everything below runs inside the container

audio_starts = []  # when the current plugdata began playing into the sound card
ELEMENT = re.compile(r"^(#X (?:obj|msg|text|floatatom|symbolatom|listbox|restore)\s+)(-?\d+)(\s+)(-?\d+)")


def top_level(patch):
    """Splits a patch into records, and also returns the indices of those placed on the top-level canvas."""
    records, depth, indices = re.split(r"(?<!\\);\r?\n", patch), 0, []
    for i, record in enumerate(records):
        if record.startswith("#N canvas"):
            depth += 1
            continue
        if record.startswith("#X restore"):
            depth -= 1
        if depth == 1 and ELEMENT.match(record):
            indices.append(i)
    return records, indices


def prepare_patch(job, folder):
    """Writes a copy of the patch, moved so that the wanted part is in view. Returns its path and the offset."""
    if job.get("patch"):
        source = Path(job["patch"])
        for sibling in source.parent.iterdir():  # keeps abstractions and relative files working
            if sibling.name != source.name:
                (folder / sibling.name).symlink_to(sibling)
        name, text = source.name, source.read_text(errors="surrogateescape")
    else:
        box = job["object"].replace("$", "\\$").replace(",", " \\,").replace(";", " \\;")
        name, text = "object.pd", f"#N canvas 0 0 450 300 12;\n#X obj 0 0 {box};\n"

    dx = dy = 0
    if not job["window"]:
        records, indices = top_level(text)
        pad = max(job["margin"], 20)
        if job["area"]:
            x, y = job["area"][:2]
        else:
            positions = [ELEMENT.match(records[i]) for i in indices] or sys.exit(f"{name} is empty")
            x, y = min(int(m[2]) for m in positions), min(int(m[4]) for m in positions)
        dx, dy = pad - x, pad - y
        for i in indices:
            records[i] = ELEMENT.sub(lambda m: f"{m[1]}{int(m[2]) + dx}{m[3]}{int(m[4]) + dy}", records[i])
        text = ";\n".join(records)

    (folder / name).write_text(text, errors="surrogateescape")
    return folder / name, (dx, dy)


def built_in_themes():
    """The default themes, which are a JSON string inside the plugdata binary."""
    binary = Path("/opt/plugdata/Standalone/plugdata").read_bytes()
    start = binary.rfind(b"[", 0, binary.index(b'"name": "max"'))
    themes = json.JSONDecoder().raw_decode(binary[start:start + 100000].decode(errors="ignore"))[0]
    return {theme["name"]: theme for theme in themes}


def write_settings(job, size):
    themes = built_in_themes()
    if job["theme"] not in themes:
        sys.exit(f"unknown theme {job['theme']}, choose from: " + ", ".join(themes))
    background = themes[job["theme"]]["canvas_background"]
    settings = json.loads(Path("/opt/settings.json").read_text())
    settings.update(onboarding_completed=True, autosave_enabled=False, theme=job["theme"], global_scale=job["scale"],
                    active_themes=[job["theme"], "dark" if job["theme"] == "light" else "light"],
                    window_size=size, default_zoom=100.0,
                    audio_setup={"device_type": "ALSA", "audio_output_device_name": "Clock",
                                 "audio_input_device_name": ""})
    if not job["window"]:
        settings.update(show_minimap=0, overlays={"edit": 0, "lock": 256, "run": 0, "alt": 0})
    Path(os.environ["HOME"], "Documents/plugdata/settings.json").write_text(json.dumps(settings))
    return tuple(bytes.fromhex(background[2:]))


def run_plugdata(patch, job, size):
    """Opens the patch in a new plugdata on a new display. Returns screenshots of run mode and of the wanted mode."""
    from PIL import ImageChops, ImageGrab

    screen = f"{round(size[0] * job['scale'])}x{round(size[1] * job['scale'])}x24"
    read, write = os.pipe()
    xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(write), "-screen", "0", screen, "-nolisten", "tcp"],
                            pass_fds=[write], stderr=subprocess.DEVNULL)
    os.close(write)
    app = None
    try:
        with os.fdopen(read) as pipe:
            display = ":" + pipe.readline().strip()
        # softpipe: llvmpipe draws wrong colours in the arm64 (OpenGL ES) build
        env = {**os.environ, "DISPLAY": display, "GALLIUM_DRIVER": "softpipe"}
        audio_starts.clear()
        app = subprocess.Popen(["/opt/plugdata/Standalone/plugdata", str(patch)], env=env,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        def xdotool(*args):
            return subprocess.run(["xdotool", *args], env=env, capture_output=True, text=True).stdout.split()

        def grab(run_time, unlike=None, timeout=60):
            deadline, previous, changed, appeared = time.time() + timeout, None, time.time(), None
            while True:
                time.sleep(0.4)
                if app.poll() is not None:
                    sys.exit(f"plugdata exited with code {app.returncode}")
                image = ImageGrab.grab(xdisplay=display).convert("RGB")
                # Without the toolbar (live CPU meter) and status bar (hover effects)
                bar = round(40 * job["scale"])
                content = image.crop((0, bar, image.width, image.height - bar))
                drawn = content.getcolors(8) is None
                if drawn and unlike:
                    drawn = ImageChops.difference(content, unlike).getbbox() is not None
                if not drawn or previous is None or ImageChops.difference(content, previous).getbbox():
                    changed = time.time()
                previous = content
                if drawn:
                    appeared = appeared or time.time()
                if drawn and audio_starts:  # Pd's clock only runs once audio does
                    # Wait for the screen to settle, but not forever: animated patches never do
                    running, quiet = time.time() - max(appeared, audio_starts[0]), time.time() - changed
                    if running >= run_time and (quiet >= 2 or running >= run_time + 5):
                        return image, content
                if time.time() > deadline:
                    sys.exit("couldn't switch to edit mode" if unlike else "plugdata didn't draw or didn't start audio")

        xdotool("mousemove", "100000", "100000")
        image, content = grab(job["wait"])
        if not job["edit"]:
            return image, image
        # Patches open in run mode. A click on empty canvas gives the window keyboard focus
        xdotool("mousemove", str(round(5 * job["scale"])), str(round((size[1] - 50) * job["scale"])), "click", "1")
        xdotool("mousemove", "100000", "100000")
        xdotool("key", "ctrl+e")
        return image, grab(0, unlike=content)[0]
    finally:
        for process in (app, xvfb):
            if process:
                process.kill()
                process.wait()


def find_canvas(scale, size, tmp):
    """Where the patch canvas is on screen: a huge magenta [cnv] at (1, 1) fills all of it."""
    from PIL import Image, ImageChops

    patch = tmp / "calibrate.pd"
    patch.write_text("#N canvas 0 0 450 300 12;\n"
                     "#X obj 1 1 cnv 15 4000 4000 empty empty empty 20 12 0 14 #ff00ff #404040 0;\n")
    job = {**DEFAULTS, "scale": scale}
    write_settings(job, size)
    image = run_plugdata(patch, job, size)[0]
    difference = ImageChops.difference(image, Image.new("RGB", image.size, (255, 0, 255))).convert("L")
    box = difference.point(lambda p: 255 if p == 0 else 0).getbbox() or sys.exit("couldn't find the patch canvas")
    scrollbar = round(12 * scale)
    return box[0], box[1], box[2] - scrollbar, box[3] - scrollbar


def draw_grid(image, scale, left, top):
    """Lines every 50 patch units, where (left, top) is the patch coordinate of the image's corner."""
    from PIL import ImageDraw, ImageFont

    draw, font, step = ImageDraw.Draw(image, "RGBA"), ImageFont.load_default(10 * scale), 50
    for vertical, start, length in ((True, left, image.width), (False, top, image.height)):
        value = int(start // step + 1) * step
        while (p := (value - start) * scale) < length:
            line = (p, 0, p, image.height) if vertical else (0, p, image.width, p)
            draw.line(line, fill=(255, 0, 128, 110))
            draw.text((p + 2, 2) if vertical else (2, p + 2), str(value), fill=(200, 0, 100, 255), font=font)
            value += step


def capture(job, canvases, tmp):
    from PIL import Image, ImageChops

    scale = job["scale"]
    size = [int(v) for v in (job["size"] or ("1000x660" if job["window"] else "1200x800")).split("x")]
    folder = Path(tempfile.mkdtemp(dir=tmp))
    patch, (dx, dy) = prepare_patch(job, folder)

    if not job["window"] and (scale, tuple(size)) not in canvases:
        canvases[scale, tuple(size)] = find_canvas(scale, size, tmp)

    background = write_settings(job, size)
    plain, image = run_plugdata(patch, job, size)

    if not job["window"]:
        view = canvases[scale, tuple(size)]
        plain, image = plain.crop(view), image.crop(view)
        pixel = lambda x, y: (round((x + dx - 1) * scale), round((y + dy - 1) * scale))
        if job["area"]:
            x, y, w, h = job["area"]
            box = (*pixel(x, y), *pixel(x + w, y + h))
            if box[2] > image.width or box[3] > image.height:
                sys.exit("the area doesn't fit in the window, use a bigger --size")
        else:
            difference = ImageChops.difference(plain, Image.new("RGB", plain.size, background))
            bounds = difference.point(lambda p: 255 if p > 3 else 0).getbbox() or sys.exit("nothing to see in this patch")
            if bounds[2] >= image.width or bounds[3] >= image.height:
                print("warning: the patch is cut off, use a bigger --size", file=sys.stderr)
            m = round(job["margin"] * scale)
            box = (max(bounds[0] - m, 0), max(bounds[1] - m, 0), bounds[2] + m, bounds[3] + m)
        cropped = Image.new("RGB", (box[2] - box[0], box[3] - box[1]), background)  # the margin may reach past the view
        cropped.paste(image, (-box[0], -box[1]))
        image = cropped
        if job["grid"]:
            draw_grid(image, scale, box[0] / scale + 1 - dx, box[1] / scale + 1 - dy)

    image.save(job["out"])
    print(f"{job['out']}  {image.width}x{image.height}")


def audio_clock(tmp):
    """A silent sound card that plays into a pipe, drained in real time, so that DSP, metros and delays run."""
    fifo = tmp / "audio"
    os.mkfifo(fifo)
    Path(os.environ["HOME"], ".asoundrc").write_text(
        f'pcm.clock {{\n type file\n slave.pcm "null"\n file "{fifo}"\n format "raw"\n'
        ' hint {\n show on\n description "Clock"\n }\n}\n')

    def drain():
        due = 0
        while True:
            with open(fifo, "rb", buffering=0) as pipe:
                while data := pipe.read(4096):
                    if not audio_starts:
                        audio_starts.append(time.time())
                    due = max(due, time.time() - 0.1) + len(data) / (44100 * 8)
                    time.sleep(max(0, due - time.time()))

    threading.Thread(target=drain, daemon=True).start()


def container(jobs):
    with tempfile.TemporaryDirectory() as tmp:
        audio_clock(Path(tmp))
        canvases, failed = {}, 0
        for job in jobs:
            try:
                capture(job, canvases, Path(tmp))
            except (Exception, SystemExit) as error:
                print(f"{job['out']}: {error}", file=sys.stderr)
                failed += 1
        sys.exit(1 if failed else 0)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--in-container"]:
        container(json.loads(sys.argv[2]))
    else:
        host()
