# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# python3 arches.py outdir: the wallpaper, three arches of light in deep space
import sys
import numpy as np
from PIL import Image

W, H = 2560, 1600
rng = np.random.default_rng(3)
y, x = np.mgrid[0:H, 0:W].astype(np.float32)
u, v = (x - W * .60) / H, (y - H * 1.02) / H	# the middle of the arches, just under the picture


def smooth(cells, seed):
	'''soft noise, 0..1'''
	n = np.random.default_rng(seed).random((cells[1], cells[0])).astype(np.float32)
	return np.asarray(Image.fromarray(n).resize((W, H), Image.BICUBIC)).clip(0, 1)


def glow(cx, cy, r, k=2):
	return np.exp(-(((x / W - cx) / r) ** k + ((y / H - cy) / (r * 1.3)) ** k))


cloud = smooth((5, 3), 1) * .6 + smooth((11, 7), 2) * .3 + smooth((23, 15), 5) * .1
pic = np.zeros((H, W, 3), np.float32) + np.array([.012, .014, .045], np.float32)
for cx, cy, r, c, a in ((.62, .95, .42, (.36, .10, .62), 1), (.22, .55, .36, (.05, .13, .48), 1), (.92, .35, .30, (.30, .05, .30), .8), (.55, .30, .45, (.10, .10, .42), .7)):
	pic += (glow(cx, cy, r) * a * (.45 + cloud * .9))[..., None] * np.array(c, np.float32)

turn = np.arctan2(u, -v)	# 0 straight up
far = np.hypot(u * .93, v)
warp = (smooth((5, 4), 8) - .5) * .045 + (smooth((3, 2), 9) - .5) * .12
far = far + warp
ray = np.random.default_rng(12)
for r0, w, c, a, lean in ((.84, .060, (1, .17, .30), .85, -.30), (.62, .052, (.02, .95, .50), .62, .15), (.42, .055, (.22, .40, 1), .95, .45)):
	fine = np.interp(turn, np.linspace(-3.2, 3.2, 240), np.convolve(ray.random(240), np.ones(5) / 5, 'same'))
	broad = np.interp(turn, np.linspace(-3.2, 3.2, 40), np.convolve(ray.random(40), np.ones(3) / 3, 'same'))
	d = (far - r0) / w
	# sharp inside, trailing off outwards like a curtain
	curtain = np.where(d < 0, np.exp(-(d * 1.5) ** 2), np.exp(-d / (1.4 + 3.2 * fine * broad)))
	curtain = curtain * (.30 + 1.0 * broad) * (.72 + .5 * fine) * np.exp(-((turn - lean) / 1.05) ** 2)
	pic += (curtain * a)[..., None] * np.array(c, np.float32)
	pic += (np.exp(-(d / 4.5) ** 2) * a * .20 * np.exp(-((turn - lean) / 1.2) ** 2))[..., None] * np.array(c, np.float32)
	core = np.exp(-(d * 2.6) ** 2) * np.exp(-((turn - lean) / .55) ** 2) * (.2 + broad) * a * .55
	pic += core[..., None]

# stars, thicker along a band; most are dust
stars = np.zeros((H, W), np.float32)
n = 5200
sx, sy = rng.random(n) * W, rng.random(n) * H
keep = rng.random(n) < .25 + .75 * np.exp(-((sy / H - .15 - .5 * sx / W) / .22) ** 2)
sx, sy = sx[keep].astype(int), sy[keep].astype(int)
stars[sy, sx] = .10 + .55 * rng.random(len(sx)) ** 4
near = np.zeros_like(stars)
for i in range(150):
	near[rng.integers(4, H - 4), rng.integers(4, W - 4)] = .5 + rng.random()


def soft(a, r):
	k = np.exp(-(np.arange(-4, 5) / r) ** 2 / 2)
	for ax in 0, 1:
		a = sum(np.roll(a, i, ax) * q for i, q in zip(range(-4, 5), k / k.sum()))
	return a.astype(np.float32)


light = stars * .8 + soft(stars, 1) * 2 + soft(near, 1.3) * 7
for i in range(16):
	cx, cy, s = rng.integers(60, W - 60), rng.integers(60, int(H * .85)), 5 + 6 * rng.random()
	q = slice(cy - 60, cy + 60), slice(cx - 60, cx + 60)
	r = np.hypot(x[q] - cx, y[q] - cy)
	light[q] += np.exp(-(r / (s * .33)) ** 2) * 1.2 + np.exp(-r / s) * .30 * np.exp(-(r / 40) ** 2)
pic += light[..., None] * np.array([.93, .95, 1], np.float32)

pic = (1 - np.exp(-pic * 1.3)) ** 1.3	# roll off softly instead of clipping, and keep the dark dark
im = Image.fromarray((pic * 255 + .5).clip(0, 255).astype(np.uint8))
out = sys.argv[1]
im.save(out + '/arches-2560x1600.png', optimize=True)
cut = im.crop(((W - H * 4 // 3) * 6 // 10, 0, (W - H * 4 // 3) * 6 // 10 + H * 4 // 3, H)).resize((1024, 768), Image.LANCZOS)
cut.save(out + '/arches-1024x768.png', optimize=True)
