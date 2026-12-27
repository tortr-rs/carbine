# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# folders, documents, disks and signs, 128 px
import math
from pen import *
from apps import globe, scene

# pressed into the folder's front, drawn round 0,0 about 44 wide
MARKS = {
	'user-home': 'M0 -20L23 1H16V19H5V6H-5V19H-16V1H-23ZM11 -17H17V-7L11 -12.5Z',
	'user-desktop': 'M-23 -17H23V13H-23ZM-19 -13V5H19V-13ZM-8 13H8L10 19H-10Z',
	'folder-documents': 'M-16 -20H16V20H-16ZM-10 -13V-9.5H10V-13ZM-10 -5V-1.5H10V-5ZM-10 3V6.5H10V3ZM-10 11V14.5H3V11Z',
	'folder-download': 'M-6 -20H6V-3H17L0 12L-17 -3H-6ZM-20 14H20V20H-20Z',
	'folder-pictures': 'M-23 -17H23V17H-23ZM-19 -13V11L-8 -2L0 6L7 0L19 11V-13ZM9 -10A4 4 0 1 1 8.99 -10Z',
	'folder-music': 'M-10 -16L16 -21V11A7 5.5 0 1 1 11.5 6V-10L-5.5 -6.5V15A7 5.5 0 1 1 -10 10Z',
	'folder-videos': 'M-23 -17H23V17H-23ZM-8 -10V10L11 0ZM-20 -14V-9H-15V-14ZM-20 -2.5V2.5H-15V-2.5ZM-20 9V14H-15V9ZM15 -14V-9H20V-14ZM15 -2.5V2.5H20V-2.5ZM15 9V14H20V9Z',
	'folder-applications': 'M-19 -19H-3V-3H-19ZM3 -19H19V-3H3ZM-19 3H-3V19H-19ZM11 2L20 11L11 20L2 11Z',
}


def folder(name, mark=None):
	p = Pen()
	p.ground(64, 113, 62, 7, .5)
	p.path('M13 104V25Q13 21 17 21H45Q48 21 49.5 24L52 29H111Q115 29 115 33V104Z', p.lin('9db8ee:0 6c8fdc:.3 4a6cc0:1'), '#35529c', 1)
	p.path('M14.2 34V25.5Q14.2 22.2 17.5 22.2H44.5Q47.5 22.2 48.8 25L51.3 30.2H110.5Q113.8 30.2 113.8 33.5', stroke='#fff', w=1.1, more='opacity=".65"')
	p.path('M18 36H110V60H18Z', p.lin('ffffff:0 dfe5f2:1'), '#8fa0c4', .7)
	p.path('M20 39H108V60H20Z', p.lin('ffffff:0 e6ebf5:1'), '#a5b3d0', .7)
	d = 'M10 45H118Q122 45 121.7 49L117.5 107Q117.2 111 113 111H15Q10.8 111 10.5 107L6.3 49Q6 45 10 45Z'
	p.path(d, '#0c1c4c', more='opacity=".35" filter="%s" transform="translate(0 -1.5)"' % p.blur(1.5))
	p.path(d, p.lin('c3d6fb:0 a3bff4:.35 7ea1e8:.75 638ad9:1'), '#3a589f', 1)
	p.path('M8.5 47.3Q9 46.3 10.5 46.3H117.5Q119 46.3 119.5 47.3', stroke='#fff', w=1.4)
	p.path('M10 46H118Q121 46 120.7 49L119.5 66Q64 78 8.5 66L7.3 49Q7 46 10 46Z', p.lin('fff/.42:0 fff/.08:1'))
	if mark:
		for dy, c, a in ((1.5, '#fff', .6), (0, p.lin('2f4d9a:0 4469bd:1'), .8)):
			p.path(mark, c, more='fill-rule="evenodd" opacity="%g" transform="translate(64 %g)"' % (a, 78 + dy))
		p.path(mark, stroke='#1d3372', w=.9, more='opacity=".55" transform="translate(64 78)"')
	p.save('places/' + name)


def trash(full):
	p = Pen()
	p.ground(64, 114, 46, 9, .6)
	p.oval(64, 24, 45, 13, p.lin('16181c:0 4b515b:.6 7b838f:1'), '#3a3f47', 1)
	if full:
		p.path('M18 24A46 13.5 0 0 1 110 24', stroke='#e2e5e9', w=3)
		for x, y, r, k in ((64, 14, 13, 2), (40, 17, 15, 1), (88, 17, 15, 5), (64, 21, 17, 3), (47, 29, 12, 8), (82, 29, 12, 11)):
			q = [(x + r * (1 + .1 * math.sin(i * 2.3 + k)) * math.cos(i / 13 * math.tau), y + .85 * r * (1 + .1 * math.cos(i * 1.7 + k)) * math.sin(i / 13 * math.tau)) for i in range(13)]
			p.path(poly(*q), p.lin('ffffff:0 eef0f3:.5 aab1bc:1', .3, 0, .7, 1), '#8a919d', .7)
			for i in range(0, 13):	# facets, lit from the top left
				m, a, b = (x + r * .2 * math.sin(k + i // 3), y + r * .2 * math.cos(k * 2 + i // 3)), q[i], q[(i + 2) % 13]
				p.path(poly(m, a, b), ('#fff', '#8d95a3', '#fff', '#c3c9d3')[(i * 7 + k) % 4], more='opacity=".32"')
	d = 'M19 24C21 60 26 92 30 108C31 116 97 116 98 108C102 92 107 60 109 24A45 13 0 0 1 19 24Z'
	steel = '5d646f:0 dfe3e8:.14 ffffff:.24 b3bac4:.42 8d95a1:.6 c9ced6:.8 7d8591:.92 4b515b:1'
	p.path(d, p.across(steel), '#3f454e', 1)
	p.group('clip-path="%s"' % p.clip(d))
	for i in range(13):	# ribs, closer together towards the sides
		a = math.radians(-78 + i * 13)
		x, y = math.sin(a), math.cos(a)
		t = 'M%.1f %.1fL%.1f %.1f' % (64 + 45 * x, 27 + 13 * y, 64 + 35 * x, 99 + 9 * y)
		p.path(t, stroke='#2c3036', w=2.6 * y + .5, more='opacity=".5"')
		p.path(t, stroke='#fff', w=1.3 * y + .2, more='opacity=".75" transform="translate(%.1f 0)"' % (2.2 * y))
	p.path('M20 34A44 13 0 0 0 108 34L107 44A43 13 0 0 1 21 44Z', p.across(steel), '#4b515b', .8)
	p.path('M20.5 36A44 13 0 0 0 107.5 36', stroke='#fff', w=1.2, more='opacity=".7"')
	p.path('M28 96A36 10 0 0 0 100 96L98 112H30Z', p.across(steel), '#4b515b', .8)
	p.path('M28.5 98A36 10 0 0 0 99.5 98', stroke='#fff', w=1.2, more='opacity=".7"')
	p.end()
	p.path('M16 24A48 14.5 0 0 0 112 24L111 29A47 14.5 0 0 1 17 29Z', p.across(steel), '#3f454e', .9)
	rim = 'M16 24A48 14.5 0 0 1 112 24A48 14.5 0 0 1 16 24ZM20 24A44 12 0 0 0 108 24A44 12 0 0 0 20 24Z'
	if full:	# the back of the rim is under the paper
		rim = 'M16 24A48 14.5 0 0 0 112 24H108A44 12 0 0 1 20 24Z'
	p.path(rim, p.across('9aa1ad:0 ffffff:.25 cfd4db:.5 ffffff:.75 8a919d:1'), '#4b515b', .8, 'fill-rule="evenodd"')
	p.save('places/user-trash' + ('-full' if full else ''))


def sheet(p):
	p.ground(64, 120, 50, 6, .5)
	d = 'M22 6H80L106 32V117Q106 120 103 120H25Q22 120 22 117V9Q22 6 25 6Z'
	p.shade(d, 1.5, 1.5, .35)
	p.path(d, p.lin('ffffff:0 fbfbfc:.5 e4e6ea:1'), '#8f959f', .9)


def curl(p):
	p.path('M80 6L106 32L98 40Q84 38 80 30Z', '#000', more='opacity=".22" filter="%s"' % p.blur(2))
	p.path('M80 6Q83 24 79 32Q92 28 106 32Z', p.lin('b9bec7:0 ffffff:.45 e8eaee:.6 c3c8d0:1', .9, .1, .2, 1), '#8f959f', .9)


def lines(p, y0, y1, step=7, c='#a9b2c2', last=60):
	p.path(''.join('M33 %gH%g' % (y, 95 if y + step < y1 else last) for y in range(y0, y1, step)), stroke=c, w=2.2)


def docs():
	p = Pen(); sheet(p); curl(p); p.save('mimetypes/unknown')
	p = Pen(); sheet(p)
	p.path('M33 20H66M33 28H60', stroke='#5b6577', w=3)
	lines(p, 44, 112); curl(p); p.save('mimetypes/text-x-generic')

	p = Pen(); sheet(p)
	p.rect(30, 42, 68, 54, 1, '#fff', '#8f959f', .8)
	scene(p, 33, 45, 62, 48); curl(p); p.save('mimetypes/image-x-generic')

	p = Pen(); sheet(p)
	n = 'M50 48L88 40V86A11 8.5 0 1 1 81 78.5V55L57 60V95A11 8.5 0 1 1 50 87.5Z'
	p.shade(n, 2, 1.5, .4)
	p.path(n, p.lin('a9b8ff:0 3b5bff:.45 1c319f:1'), '#15257c', 1)
	p.path('M51.5 49.3L86.5 42V52L51.5 59.5Z', p.lin('fff/.75:0 fff/.15:1'))
	p.oval(43, 92, 4.5, 2.5, '#fff', more='opacity=".55"')
	p.oval(74, 83, 4.5, 2.5, '#fff', more='opacity=".55"')
	curl(p); p.save('mimetypes/audio-x-generic')

	p = Pen(); sheet(p)
	d = box(30, 44, 68, 54, 3)
	p.shade(d, 2, 1.5, .4)
	p.path(d, p.lin('4a4d55:0 17181b:1'), '#000', .9)
	for i in range(8):
		for y in (47, 90.5):
			p.rect(32.5 + i * 8.1, y, 5, 4.5, 1, '#f4f5f7')
	scene(p, 32, 54, 64, 34)
	b = 'M56 61L75 71L56 81Z'
	p.shade(b, 1, 1.5, .6)
	p.path(b, p.lin('fff:0 dfe3ea:1'), '#3a3f47', .7)
	p.path('M30 47Q30 44 33 44H95Q98 44 98 47V56Q60 58 30 74Z', p.lin('fff/.45:0 fff/.04:1'))
	curl(p); p.save('mimetypes/video-x-generic')

	p = Pen(); sheet(p)	# a parcel on the sheet
	p.path(poly((64, 42), (97, 54), (64, 67), (31, 54)), p.lin('fbe6c2:0 d9ae72:1'), '#7a5222', .9)
	p.path(poly((31, 54), (64, 67), (64, 104), (33, 90)), p.lin('e3bd86:0 b98645:1'), '#7a5222', .9)
	p.path(poly((97, 54), (64, 67), (64, 104), (95, 90)), p.lin('c48f4f:0 8f5f27:1'), '#7a5222', .9)
	string = 'M47.5 48L80.5 60.5V97M80.5 48L47.5 60.5V97M32 71L64 84.5L96 71'
	p.path(string, stroke='#5e3b14', w=3.2)
	p.path(string, stroke='#f7ead0', w=1.8)
	knot = 'M64 54C56 44 44 45 47 50S58 56 64 54C72 44 84 45 81 50S70 56 64 54L56 63M64 54L73 64'
	p.path(knot, stroke='#5e3b14', w=3)
	p.path(knot, stroke='#fffaf0', w=1.6)
	p.path(poly((70, 78), (91, 69.5), (91, 82), (70, 91)), p.lin('ffffff:0 e6e3d8:1'), '#6b4a20', .7)
	p.path('M73 81.5L87 75.7M73 85.5L83 81.4', stroke='#ff3333', w=1.4)
	curl(p); p.save('mimetypes/package-x-generic')

	p = Pen(); sheet(p)
	for y, x, w, c in ((20, 33, 14, RED), (20, 51, 18, '#5b6577'), (29, 33, 34, GREEN), (92, 33, 24, BLUE), (92, 61, 30, '#8b94a5'), (101, 41, 40, GREEN), (110, 33, 16, RED), (110, 53, 22, '#8b94a5')):
		p.path('M%g %gh%g' % (x, y, w), stroke=c, w=2.6)
	b = 'M53 43Q44 43 44 50V56Q44 62 38 62Q44 62 44 68V74Q44 81 53 81M75 43Q84 43 84 50V56Q84 62 90 62Q84 62 84 68V74Q84 81 75 81'
	p.path(b, stroke='#1c319f', w=7.5)
	p.path(b, stroke='#4a68ff', w=5)
	p.path(b, stroke='#c3ceff', w=1.5, more='transform="translate(-.8 -.8)" opacity=".8"')
	p.oval(64, 54, 4, 4, p.rad('ff9a90:0 ff3333:.6 b01010:1', .4, .3, .7), '#8c0d0d', .7)
	p.path('M60.5 69Q61 65.5 64.5 65.5Q68.5 66 68 70Q67 75 61.5 77.5Q65 74 64.5 72.5Q61 72.5 60.5 69Z', p.rad('ff9a90:0 ff3333:.6 b01010:1', .4, .3, .7), '#8c0d0d', .7)
	curl(p); p.save('mimetypes/text-x-script')


def cog(cx, cy, n, r0, r1):
	d = ''
	for i in range(n):
		for r, o in ((r0, -.3), (r1, -.19), (r1, .19), (r0, .3)):
			a = (i + o) / n * math.tau
			d += '%s%.2f %.2f' % ('L' if d else 'M', cx + r * math.cos(a), cy + r * math.sin(a))
	return d + 'Z'


def program():
	p = Pen()
	p.ground(64, 114, 56, 9)
	hole = 'M64 47A17 17 0 1 0 64.01 47Z'
	back, front = cog(64, 68, 12, 43, 54), cog(64, 62, 12, 43, 54)
	p.path(back, p.lin('5d646f:0 23262b:1'), '#17191d', 1.2)
	p.path(front + hole, p.lin('ffffff:0 d5dae1:.3 a3aab6:.6 dfe3e8:1', 0, 0, 1, 1), '#4b515b', 1.2, 'fill-rule="evenodd"')
	p.oval(64, 62, 38, 38, p.lin('8d95a1:0 f4f6f8:1', 0, 0, 1, 1), '#767e8a', .8)
	p.oval(64, 62, 35.5, 35.5, p.lin('fbfcfd:0 b9c0ca:.45 8b939f:.7 cfd4db:1', 0, 0, 1, 1), '#8a919d', .6)
	for a in (-60, 120):
		q = [(64 + 35 * math.cos(math.radians(t)), 62 + 35 * math.sin(math.radians(t))) for t in range(a - 22, a + 23, 4)]
		p.path(poly((64, 62), *q), '#fff', more='opacity=".45"')
	p.oval(64, 62, 21, 21, p.lin('ffffff:0 7d8591:1'), '#4b515b', 1)
	p.oval(64, 62, 17.5, 17.5, p.rad('7f98ff:0 3b5bff:.45 14227a:1', .45, .7, .8), '#101a5c', 1)
	p.oval(64, 54, 12.5, 7.5, p.lin('fff/.9:0 fff/.1:1'))
	p.save('mimetypes/application-x-executable')


def disk():
	p = Pen()
	p.ground(64, 113, 64, 9)
	p.path(poly((22, 22), (106, 22), (121, 86), (7, 86)), p.lin('eef0f3:0 c3c9d1:.5 a9b0bb:1'), '#5d646f', 1)
	p.path('M23 23.5H105', stroke='#fff', w=1.5)
	p.path(poly((30, 29), (98, 29), (108, 78), (20, 78)), p.lin('9fa7b3:0 d9dde3:1'), '#7d8591', .8)
	p.path(poly((31.5, 30.5), (96.5, 30.5), (106, 76.5), (22, 76.5)), p.lin('ffffff:0 dfe3e8:1'))
	p.path('M36 38H92M34.5 45H70M33 52H64', stroke='#9aa1ad', w=2)
	p.arches(78, 44, 25)
	for x, y in ((26.5, 26), (101.5, 26), (13.5, 82), (114.5, 82)):
		p.oval(x, y, 2.3, 1.7, p.lin('5d646f:0 e8ebef:1'), '#4b515b', .6)
	d = 'M7 86H121V104Q121 110 115 110H13Q7 110 7 104Z'
	p.path(d, p.lin('8b929e:0 646b77:.15 3b4049:.6 24272c:1'), '#1b1d21', 1)
	p.path('M8 87.3H120', stroke='#fff', w=1.3, more='opacity=".75"')
	p.path(''.join('M%g 94V103' % x for x in range(18, 72, 4)), stroke='#111215', w=1.9)
	p.path(''.join('M%g 94V103' % (x + 1.3) for x in range(18, 72, 4)), stroke='#8b929e', w=.6)
	p.oval(106, 98.5, 7, 5, p.rad('7fffb8/.7:0 7fffb8/0:1'))
	p.oval(106, 98.5, 3, 2.7, p.rad('fff:0 5dffa5:.4 0a8a48:1'), '#0a0b0c', .7)
	p.save('devices/drive-harddisk')


def stick():
	p = Pen()
	p.ground(64, 110, 54, 9, .5)
	p.group('transform="translate(64 61) rotate(-32)"')
	p.path(box(24, -13, 32, 30, 2), '#3f454e')
	p.path(box(24, -16, 32, 30, 2), p.lin('ffffff:0 c3c9d1:.35 8b929e:.7 dfe3e8:1'), '#4b515b', 1)
	p.path('M25 -14.5H55', stroke='#fff', w=1.2)
	for y in (-9.5, 2):
		p.rect(39, y, 8, 6, .8, p.lin('0d0e10:0 3f454e:1'), '#5d646f', .6)
	p.path(box(-58, -17, 84, 42, 11), '#14227a')
	d = box(-58, -22, 84, 42, 11)
	p.path(d, p.lin('b7c4ff:0 5b77ff:.25 3b5bff:.5 2038bd:.95 3450dc:1'), '#14227a', 1.2)
	p.path('M-49 -20.5H16', stroke='#fff', w=1.4, more='opacity=".8"')
	p.path('M-56 -10Q-56 -20 -47 -20H15Q24 -20 24 -11V-6Q-16 -5 -56 3Z', p.lin('fff/.55:0 fff/.1:1'))
	p.rect(-39, -11, 42, 20, 3, p.lin('e6e9ee:0 ffffff:.3'), '#14227a', .8)
	p.path('M-33 -5H-14M-33 0H-20M-33 5H-16', stroke='#9aa1ad', w=1.6)
	p.arches(-13, -7, 13)
	p.oval(13, -1, 4, 4, p.rad('fff:0 5dffa5:.4 0a8a48:1'), '#14227a', .9)
	p.oval(-50, -1, 3.3, 5, '#0c1650', '#8ea2ff', .9)
	p.end()
	p.save('devices/drive-removable-media-usb')


def disc():
	p = Pen()
	p.ground(64, 116, 50, 7, .5)
	p.oval(64, 62, 55, 55, p.lin('ffffff:0 c9ced6:.5 eceef1:1', 0, 0, 1, 1), '#7d8591', 1)
	p.group('clip-path="%s"' % p.clip('M10.5 62A53.5 53.5 0 1 0 117.5 62A53.5 53.5 0 1 0 10.5 62Z'))
	for a, hue in ((-100, ('ff6f6f', 'ffd86f', '7fe89a', '6fc8ff', 'a98bff')), (80, ('a98bff', '6fc8ff', '7fe89a', 'ffd86f', 'ff6f6f'))):
		for i, c in enumerate(hue):	# overlapping, so that the colours run into each other
			for w, o in ((20, .12), (14, .16), (8, .18)):
				m = a + i * 15
				p.path('M64 62L%.1f %.1fL%.1f %.1fZ' % ring(64, 62, 80, m - w, m + w), '#' + c, more='opacity="%g"' % o)
	for a in (-35, 145):
		for w in (24, 15, 7):
			p.path('M64 62L%.1f %.1fL%.1f %.1fZ' % ring(64, 62, 80, a - w, a + w), '#fff', more='opacity=".35"')
		p.path('M64 62L%.1f %.1fL%.1f %.1fZ' % ring(64, 62, 80, a - 62, a - 38), '#59606b', more='opacity=".16"')
	p.end()
	p.oval(64, 62, 52.5, 52.5, 'none', '#fff', 1, 'opacity=".7"')
	p.oval(64, 62, 21, 21, p.lin('dfe3e8:0 ffffff:1'), '#a3aab5', .9)
	p.oval(64, 62, 17, 17, p.lin('fff/.9:0 c9d4e4:1'), '#b9bfc9', .8)
	p.path('M64 53.5A8.5 8.5 0 1 0 64.01 53.5Z', p.lin('8b929e:0 dfe3e8:1'), '#7d8591', .9)
	p.save('devices/media-optical')


def network():
	p = Pen()
	p.ground(64, 117, 50, 8)
	put = globe(p, 64, 60, 53, p.rad('f4f9ff:0 a9c4f0:.4 5577c0:.8 2c4690:1', .42, .36, .68), None, 'rgba(255,255,255,.75)', '#1c2f6b', 10, 24)
	at = [put(*q)[:2] for q in ((-38, 48), (52, 34), (8, -14), (4, 38))]
	for a, b in ((0, 3), (1, 3), (2, 3), (0, 2), (1, 2)):
		for c, w in (('#1c2f6b', 4.5), ('#ffffff', 2.3)):
			(x, y), (u, v) = at[a], at[b]
			m, n = (x + u) / 2, (y + v) / 2
			p.path('M%.1f %.1fQ%.1f %.1f %.1f %.1f' % (x, y, m + (m - 64) * .28, n + (n - 60) * .28, u, v), stroke=c, w=w)
	for (x, y), c, r in zip(at, ('ff3333', '00bf63', '3b5bff', 'f0b400'), (8, 8, 8, 9.5)):
		p.oval(x, y + 1.5, r + .5, r + .5, '#0c1650', more='opacity=".45"')
		p.oval(x, y, r, r, p.rad('fff:0 %s:.5 %s:1' % (c, c)), '#fff', 2)
		p.oval(x, y - r * .4, r * .6, r * .35, '#fff', more='opacity=".7"')
	p.save('places/network-workgroup')


def signs():
	p = Pen()
	p.ground(64, 114, 62, 8)
	t = 'M55 13Q64 1 73 13L121 97Q127 112 111 112H17Q1 112 7 97Z'
	p.path(t, p.lin('fff3b0:0 ffd21f:.4 f2a900:1'), '#8a5a00', 1.6)
	p.path('M57.5 15Q64 6 70.5 15L118 98Q122.5 109 111 109.3H17Q5.5 109 10 98Z', stroke='#fff', w=1.8, more='opacity=".75"')
	p.path('M55 13Q64 1 73 13L97 55Q62 66 24 67Z', p.lin('fff/.8:0 fff/.08:1'))
	b = 'M56 40Q56 34 64 34T72 40L69 77Q68.5 81 64 81T59 77ZM64 86A7 7 0 1 1 63.99 86Z'
	p.path(b, '#fff', more='opacity=".6" transform="translate(0 1.5)"')
	p.path(b, p.lin('4b4f57:0 0d0e10:1'))
	p.save('status/dialog-warning')

	p = Pen()
	p.ground(64, 117, 50, 7)
	o = lambda r: poly(*[(64 + r * math.cos(math.radians(22.5 + 45 * i)), 60 + r * math.sin(math.radians(22.5 + 45 * i))) for i in range(8)])
	p.path(o(59), p.lin('ffffff:0 c3c9d1:1'), '#59606b', 1.3)
	p.path(o(53), p.lin('ff8077:0 f02a2a:.45 a80c10:1'), '#7c0508', 1.2)
	x = 'M44 40L84 80M84 40L44 80'
	p.path(x, stroke='#5e0508', w=14.5, more='opacity=".55" transform="translate(0 2)"')
	p.path(x, stroke=p.lin('ffffff:0 dfe3e8:1', 0, 32, 0, 88, True), w=13)
	p.path(poly((43.7, 11), (84.3, 11), (112.5, 39.5), (112.5, 52), (15.5, 62), (15.5, 39.5)), p.lin('fff/.6:0 fff/.06:1'))
	p.save('status/dialog-error')

	p = Pen()
	p.ground(64, 117, 50, 7)
	p.oval(64, 60, 56, 56, p.lin('ffffff:0 c3c9d1:1'), '#59606b', 1.3)
	p.oval(64, 60, 50.5, 50.5, p.rad('7fc4ff:0 4a78ff:.45 2440cc:.8 162a90:1', .5, .75, .8), '#101f70', 1.2)
	i = 'M64 24A8 8 0 1 1 63.99 24ZM51 46H71V83H78V91H50V83H57V54H51Z'
	p.path(i, '#0c1650', more='opacity=".6" transform="translate(0 2)"')
	p.path(i, p.lin('ffffff:0 dfe6f5:1'))
	p.oval(64, 35, 41, 24, p.lin('fff/.7:0 fff/.05:1'))
	p.save('status/dialog-information')


def all():
	folder('folder')
	for n, m in MARKS.items():
		folder(n, m)
	for f in (lambda: trash(0), lambda: trash(1), docs, program, disk, stick, disc, network, signs):
		f()
