"""Reference implementation of motion-vector blending for explosion flipbooks.

This is the prototype that docs/explosion_flow_blending_plan.md is based on.
It reads the explosion atlases of an imported mod, computes the optical flow
between each frame and the next with OpenCV's DIS, shrinks the vectors that
the flow back from the next frame doesn't confirm, stores it the way the game
will (one map per frame, a quarter of the frame size, 8 bits per channel),
and blends frames with it.

Commands:

  video <mod> <out.mp4> <atlas> [<atlas> ...] [--slow] [--order a,b,c]
      Plays each atlas at the game's rate (one frame every 64 ms) at 60 fps
      in three panels: "current" holds each frame, as the game draws now,
      "crossfade" blends frame N into N+1, and "motion vectors" moves
      both along the flow before blending. --slow adds a 0.25x pass.

  quality <mod> <atlas> [<atlas> ...]
      Prints how well frame N moved by the stored flow predicts frame N+1
      (PSNR), for a few DIS settings. The C version in the importer, before its
      consistency check, should be within 0.5 dB of "MEDIUM@256". The
      consistency check shrinks unreliable vectors, so it lowers this number
      a little while it removes visible artifacts.

<mod> is an imported mod folder, such as
~/Library/Application Support/TotallyOpen/OpenXWA/mods/<name>. <atlas> is an
atlas name in its resdata/atlas folder, such as group_2000_alt1.

Needs Python 3 with numpy and opencv-python, the `ktx` tool (KTX-Software),
ImageMagick 7 (`magick`, to decode BC7) and ffmpeg with libx264. Set FFMPEG
to pick an ffmpeg binary.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile

import cv2
import numpy as np

FFMPEG = os.environ.get("FFMPEG", "ffmpeg")
FRAME_SECONDS = 0.064  # timer [2]: reloaded to 15 ticks, fires every 16 ticks of 4 ms
OUT_FPS = 60
PANEL = 512
LABEL_H = 44
FLOW_DIVISOR = 4  # the flow map is a quarter of the frame size
FLOW_RANGE = 0.25  # the largest stored displacement, as a share of the frame
WORK_SIZE = 256  # the flow is computed on frames scaled to this size


# ---- reading atlases --------------------------------------------------------

def _ktx_value(info, key):
	m = re.search(rf"{key}: (\d+)", info)
	return int(m.group(1))


def decode_ktx2(path, tmp):
	"""Level 0 of a BC7 KTX2 file as BGRA8 (premultiplied, as baked)."""
	info = subprocess.run(["ktx", "info", path], capture_output=True, text=True, check=True).stdout
	w, h = _ktx_value(info, "pixelWidth"), _ktx_value(info, "pixelHeight")
	raw = os.path.join(tmp, "level0.raw")
	subprocess.run(["ktx", "extract", "--level", "0", "--raw", path, raw], check=True)
	data = open(raw, "rb").read()
	# A DDS header with a DX10 extension: BC7_UNORM_SRGB (99), 2D.
	header = struct.pack("<4s7I44x8I4I4x", b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000, h, w, len(data), 0, 1,
						 32, 0x4, 0x30315844, 0, 0, 0, 0, 0, 0x1000, 0, 0, 0)
	dds = os.path.join(tmp, "level0.dds")
	png = os.path.join(tmp, "level0.png")
	open(dds, "wb").write(header + struct.pack("<5I", 99, 3, 0, 1, 0) + data)
	subprocess.run(["magick", dds, png], check=True)
	return cv2.imread(png, cv2.IMREAD_UNCHANGED)


def load_frames(mod, atlas):
	"""The atlas's frames in order, cropped to the lit area and scaled to PANEL.

	The atlas is premultiplied, so its RGB over black is the image as drawn
	additively. Cropping makes a small blast in a large frame fill the panel.
	"""
	folder = os.path.join(mod, "resdata", "atlas")
	rects = []
	for line in open(os.path.join(folder, atlas + ".yaml")):
		m = re.search(r"\{id: \d+, (?:page: \d+, )?x: (\d+), y: (\d+), w: (\d+), h: (\d+)", line)
		if m:
			if "page:" in line and "page: 0" not in line:
				sys.exit(f"{atlas}: multi-page atlases are not supported by this script")
			rects.append(tuple(int(v) for v in m.groups()))
	with tempfile.TemporaryDirectory() as tmp:
		img = decode_ktx2(os.path.join(folder, atlas + ".ktx2"), tmp)
	frames = [img[y:y + h, x:x + w, :3] for (x, y, w, h) in rects]
	shape = frames[0].shape[:2]
	lit = np.zeros(shape, bool)
	for f in frames[1:]:
		if f.shape[:2] == shape:
			lit |= f.max(axis=2) > 24
	ys, xs = np.nonzero(lit)
	cx, cy = (xs.min() + xs.max()) // 2, (ys.min() + ys.max()) // 2
	half = min(max(xs.max() - xs.min(), ys.max() - ys.min()) // 2 + 16, min(shape) // 2)
	x0 = int(np.clip(cx - half, 0, shape[1] - 2 * half))
	y0 = int(np.clip(cy - half, 0, shape[0] - 2 * half))
	out = []
	for f in frames:
		if f.shape[:2] != shape:
			f = cv2.resize(f, (shape[1], shape[0]), interpolation=cv2.INTER_AREA)
		c = f[y0:y0 + 2 * half, x0:x0 + 2 * half]
		out.append(cv2.resize(c, (PANEL, PANEL),
							  interpolation=cv2.INTER_CUBIC if 2 * half < PANEL else cv2.INTER_AREA))
	return out


# ---- flow -------------------------------------------------------------------

def compute_flow(a, b, dis):
	"""Flow from frame a to frame b at WORK_SIZE, in fractions of the frame."""
	a = cv2.resize(a, (WORK_SIZE, WORK_SIZE), interpolation=cv2.INTER_AREA)
	b = cv2.resize(b, (WORK_SIZE, WORK_SIZE), interpolation=cv2.INTER_AREA)
	ga = cv2.cvtColor(a, cv2.COLOR_BGR2GRAY).astype(np.float32)
	gb = cv2.cvtColor(b, cv2.COLOR_BGR2GRAY).astype(np.float32)
	# Fading frames get dark. Stretch both by the same scale so the smoke
	# still has texture to follow.
	scale = 255.0 / max(1.0, ga.max(), gb.max())
	a8 = np.clip(ga * scale, 0, 255).astype(np.uint8)
	b8 = np.clip(gb * scale, 0, 255).astype(np.uint8)
	return dis.calc(a8, b8, None) / WORK_SIZE


def check_consistency(forward, backward):
	"""Shrinks the forward vectors that the backward flow doesn't bring back.

	Following the forward flow from a texel, then the backward flow from where
	it lands, should come back near the start. Where it doesn't, the vector is
	unreliable, for example just outside the fireball's edge where fast sparks
	pull the flow outward. Shrinking it toward zero makes that spot crossfade
	instead of pushing the fireball past its next edge. Both flows are in
	fractions of the frame, at WORK_SIZE."""
	n = WORK_SIZE
	gx, gy = np.meshgrid(np.arange(n, dtype=np.float32), np.arange(n, dtype=np.float32))
	f = forward * n
	back = cv2.remap(backward * n, gx + f[..., 0], gy + f[..., 1], cv2.INTER_LINEAR)
	error = np.linalg.norm(f + back, axis=2)
	length = np.linalg.norm(f, axis=2) + np.linalg.norm(back, axis=2)
	# Trusted (1) up to 0.5 texel plus 5% of the motion, then down to 0 over 2 texels.
	weight = np.clip(1.0 - (error - 0.5 - 0.05 * length) / 2.0, 0.0, 1.0)
	weight = cv2.GaussianBlur(weight, (0, 0), 2)
	return forward * weight[..., None]


def store_flow(flow):
	"""Stores a flow map as the game will, and returns it as the shader reads it,
	in pixels of a PANEL frame."""
	size = PANEL // FLOW_DIVISOR
	small = cv2.resize(flow, (size, size), interpolation=cv2.INTER_AREA)
	q = np.round((np.clip(small / FLOW_RANGE, -1, 1) * 0.5 + 0.5) * 255)
	small = (q.astype(np.float32) / 255 * 2 - 1) * FLOW_RANGE
	return cv2.resize(small, (PANEL, PANEL), interpolation=cv2.INTER_LINEAR) * PANEL


def flow_maps(frames, preset=cv2.DISOPTICAL_FLOW_PRESET_MEDIUM, varref=None, consistency=True):
	"""One stored flow map per frame: the motion from frame i to i + 1."""
	dis = cv2.DISOpticalFlow_create(preset)
	if varref is not None:
		dis.setVariationalRefinementIterations(varref)
	maps = []
	for i in range(len(frames)):
		if i + 1 >= len(frames):
			maps.append(np.zeros((PANEL, PANEL, 2), np.float32))
			continue
		flow = compute_flow(frames[i], frames[i + 1], dis)
		if consistency:
			flow = check_consistency(flow, compute_flow(frames[i + 1], frames[i], dis))
		maps.append(store_flow(flow))
	return maps


GRID_X, GRID_Y = np.meshgrid(np.arange(PANEL, dtype=np.float32), np.arange(PANEL, dtype=np.float32))


def warp(img, flow, s):
	return cv2.remap(img, GRID_X + s * flow[..., 0], GRID_Y + s * flow[..., 1], cv2.INTER_LINEAR,
					 borderMode=cv2.BORDER_CONSTANT, borderValue=0)


# ---- video ------------------------------------------------------------------

def srgb_to_linear(c):
	return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(c):
	c = np.clip(c, 0.0, 1.0)
	return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(c, 1.0 / 2.4) - 0.055)


def render(lin, flows, t):
	"""The three panels at explosion time t (seconds), in linear light."""
	pos = t / FRAME_SECONDS
	i = int(pos)
	frac = pos - i
	n = len(lin)
	if i >= n:
		black = np.zeros_like(lin[0])
		return {"current": black, "crossfade": black, "motion vectors": black}
	a = lin[i]
	if i + 1 >= n:  # the last frame holds, then the object is removed
		return {"current": a, "crossfade": a, "motion vectors": a}
	b = lin[i + 1]
	f = flows[i]
	return {
		"current": a,
		"crossfade": a * (1 - frac) + b * frac,
		"motion vectors": warp(a, f, -frac) * (1 - frac) + warp(b, f, 1 - frac) * frac,
	}


def label(panel, text, sub):
	bar = np.zeros((LABEL_H, PANEL, 3), np.uint8)
	cv2.putText(bar, text, (12, 28), cv2.FONT_HERSHEY_SIMPLEX, 0.8, (255, 255, 255), 2, cv2.LINE_AA)
	cv2.putText(bar, sub, (PANEL - 12 - 9 * len(sub), 28), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (170, 170, 170), 1,
				cv2.LINE_AA)
	return np.vstack([bar, panel])


def cmd_video(args):
	slow = "--slow" in args
	args = [a for a in args if a != "--slow"]
	order = ("current", "motion vectors", "crossfade")
	if "--order" in args:
		k = args.index("--order")
		order = tuple(args[k + 1].split(","))
		del args[k:k + 2]
	mod, out_path, atlases = args[0], args[1], args[2:]
	speeds = ((1.0, "real time"), (0.25, "0.25x speed")) if slow else ((1.0, "real time"),)
	w, h = PANEL * len(order), PANEL + LABEL_H
	ff = subprocess.Popen([FFMPEG, "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "bgr24", "-s",
						   f"{w}x{h}", "-r", str(OUT_FPS), "-i", "-", "-c:v", "libx264", "-preset", "slow",
						   "-crf", "16", "-pix_fmt", "yuv420p", "-movflags", "+faststart", out_path],
						  stdin=subprocess.PIPE)
	for atlas in atlases:
		frames = load_frames(mod, atlas)
		lin = [srgb_to_linear(f.astype(np.float32) / 255) for f in frames]
		flows = flow_maps(frames)
		length = len(frames) * FRAME_SECONDS
		print(f"{atlas}: {len(frames)} frames, {length:.2f} s", file=sys.stderr)
		for speed, speed_name in speeds:
			for k in range(int(length / speed * OUT_FPS) + OUT_FPS // 2):
				panels = render(lin, flows, k / OUT_FPS * speed)
				row = [label((linear_to_srgb(panels[name]) * 255 + 0.5).astype(np.uint8), name,
							 f"{atlas}  {speed_name}") for name in order]
				ff.stdin.write(np.hstack(row).tobytes())
	ff.stdin.close()
	ff.wait()


# ---- quality ----------------------------------------------------------------

def warp_psnr(frames, flows):
	"""PSNR of frame i moved by its stored flow against frame i + 1, and of
	frame i unmoved. Skips the first frame, which is a flash."""
	moved, still = [], []
	for i in range(1, len(frames) - 1):
		a = frames[i].astype(np.float32)
		b = frames[i + 1].astype(np.float32)
		moved.append(np.mean((warp(a, flows[i], -1.0) - b) ** 2))
		still.append(np.mean((a - b) ** 2))
	psnr = lambda errors: 10 * np.log10(255 ** 2 / max(float(np.mean(errors)), 1e-6))
	return psnr(moved), psnr(still)


def cmd_quality(args):
	global WORK_SIZE
	mod, atlases = args[0], args[1:]
	settings = (("ULTRAFAST@256", cv2.DISOPTICAL_FLOW_PRESET_ULTRAFAST, None, 256, False),
				("ULTRAFAST+varref5@256", cv2.DISOPTICAL_FLOW_PRESET_ULTRAFAST, 5, 256, False),
				("MEDIUM@256", cv2.DISOPTICAL_FLOW_PRESET_MEDIUM, None, 256, False),
				("MEDIUM@512", cv2.DISOPTICAL_FLOW_PRESET_MEDIUM, None, 512, False),
				("MEDIUM@256+consistency", cv2.DISOPTICAL_FLOW_PRESET_MEDIUM, None, 256, True))
	for atlas in atlases:
		frames = load_frames(mod, atlas)
		for name, preset, varref, work, consistency in settings:
			WORK_SIZE = work
			moved, still = warp_psnr(frames, flow_maps(frames, preset, varref, consistency))
			print(f"{atlas:18s} {name:24s} {moved:5.2f} dB  (no flow: {still:5.2f} dB)")


def main():
	if len(sys.argv) < 4 or sys.argv[1] not in ("video", "quality"):
		sys.exit(__doc__)
	(cmd_video if sys.argv[1] == "video" else cmd_quality)(sys.argv[2:])


if __name__ == "__main__":
	main()
