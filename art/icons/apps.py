# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# the programs, 128 px
import math
from pen import *


def taupi(p):
	'''the mole of Chamesle, head and shoulders, in the measures of his own picture (572 wide)'''
	body = 'M60 420C70 330 88 270 96 220C108 90 170 8 285 8C360 8 420 50 440 100C450 140 452 190 454 230C462 290 480 330 500 420Z'
	p.path(body, p.rad('9a7c70:0 6d544b:.45 4a3731:1', 230, 90, 330, True), '#1d1412', 17)
	p.path('M130 150C160 60 230 30 300 32C340 34 370 48 390 66C300 50 190 70 130 150Z', p.lin('fff/.42:0 fff/.03:1'))
	p.path('M420 125C450 108 486 118 484 138C480 168 440 180 418 170C402 160 404 136 420 125Z', p.rad('ffe3ea:0 ff9db4:.55 e56f8d:1', .4, .25, .8), '#1d1412', 12)
	p.oval(450, 132, 14, 6, '#fff', more='opacity=".8"')
	p.path('M250 192C262 232 300 246 340 242C390 238 425 215 440 188', stroke='#1d1412', w=13)
	for x, y in ((288, 128), (378, 103)):
		p.oval(x, y, 34, 34, p.lin('fff/.55:0 cfe0ff/.12:1'), '#120c0b', 11)
		p.oval(x, y + 3, 13, 14, '#0b0807')
		p.oval(x - 4, y - 3, 4.5, 4.5, '#fff')
	p.path('M322 121L344 112M254 134L210 146M411 92L438 88', stroke='#120c0b', w=11)


def files():
	p = Pen()
	p.ground(64, 117, 62, 9)
	# the drawer, open, with its folders
	p.path('M20 70L28 44H100L108 70Z', p.lin('2b3038:0 15181d:1'), '#3c434d', 1)
	for x, y, w, tab, a, b, c in ((30, 37, 68, 34, 'ff9a92', 'e03030', 'a81d1d'), (27, 43, 74, 74, '8fe6b6', '10a75c', '0a7340')):
		p.path('M%g 76V%gH%gL%g %gH%gL%g %gH%gV76Z' % (x, y, tab, tab + 2, y - 6, tab + 17, tab + 19, y, x + w), p.lin('%s:0 %s:.5' % (a, b)), '#' + c, 1)
	p.group('transform="translate(15.5 5.5) scale(.172)"')
	taupi(p)
	p.end()
	p.path('M24 76V53H52L54.5 47.5H70L72.5 53H104V76Z', p.lin('b9cdff:0 5f86ee:.6 4a6bd4:1'), '#2f4aa6', 1)
	p.path('M25 54H52.5L55 48.5H69.5L72 54H103', stroke='#fff', w=1, more='opacity=".6"')
	# paws over the edge
	d = box(12, 66, 104, 49, 5)
	p.path(d, p.lin('f3f5f8:0 d5dae1:.1 b3bac5:.5 98a0ad:.52 aab1bd:.9 7c8490:1'), '#4d545f', 1.2)
	p.path('M16 67.7H112', stroke='#fff', w=1.4)
	p.rect(17.5, 72, 93, 37.5, 3, 'none', '#6d7581', 1, 'opacity=".55"')
	p.rect(17.5, 73, 93, 37.5, 3, 'none', '#fff', 1, 'opacity=".45"')
	for x in (24, 86):
		p.path('M%g 74C%g 60 %g 58 %g 63C%g 58 %g 58 %g 63C%g 58 %g 60 %g 74C%g 77 %g 77 %g 74Z' % (x, x, x + 5, x + 6, x + 8, x + 11, x + 13, x + 16, x + 19, x + 18, x + 14, x + 4, x), p.lin('8b6d61:0 543f38:1'), '#1d1412', 1.6)
		for i in range(3):
			q = x + 3.2 + i * 6
			p.path('M%g 72Q%g 82 %g 83Q%g 81 %g 72Z' % (q - 2.2, q - 1.6, q, q + 2.2, q + 2.4), p.lin('ffd3de:0 ff9db4:1'), '#1d1412', 1)
	# label and handle
	p.rect(47, 76, 34, 13, 2, p.lin('8a929e:0 e8ebef:1'), '#59606b', 1)
	p.rect(50, 78.5, 28, 8, .5, '#fffdf2')
	p.path('M53 81H75M53 84H68', stroke='#8b8674', w=1.1)
	p.path('M44 96H84V99Q84 105 78 105H50Q44 105 44 99Z', p.lin('5b626d:0 23272e:1'))
	p.path('M42 95.5Q42 94 44 94H84Q86 94 86 95.5V99Q86 100 85 100H43Q42 100 42 99Z', p.lin('ffffff:0 dfe3e8:.4 9aa2ae:1'), '#555c67', 1)
	p.save('apps/system-file-manager')


def pencil(p):
	'''lies along x, tip at 0, 100 long, 14 thick'''
	p.path('M0 0L17 -7V7Z', p.lin('ffe6bd:0 e9b877:.5 b98243:1'), '#7a4f20', .7)
	p.path('M0 0L5.5 -2.3Q4.8 0 5.5 2.3Z', '#2a2a30')
	p.path('M17 -7Q14.5 -4.7 17 -2.6Q14 0 17 2.6Q14.5 4.7 17 7H78V-7Z', p.lin('ff9a8f:0 ff5a50:.3 f23030:.31 d81f1f:.68 a81313:.69 8c0d0d:1'), '#6b0a0a', .7)
	p.path('M18 -4.9H78', stroke='#fff', w=1.3, more='opacity=".65"')
	p.rect(78, -7.3, 11, 14.6, .8, p.lin('ffffff:0 c9ced6:.3 8a919c:.6 d8dce2:.85 767d88:1'), '#565c66', .7)
	p.path('M81 -7V7M84 -7V7', stroke='#59606b', w=.9, more='opacity=".7"')
	p.path('M89 -6.5H96Q101 -6 101 0Q101 6 96 6.5H89Z', p.lin('ffc9cf:0 f08a98:.5 b8505f:1'), '#8c3a46', .7)


def editor():
	p = Pen()
	p.ground(62, 117, 58, 8, .5)
	p.group('transform="rotate(-5 60 64)"')
	for i, c in ((3, 'c9ccd2'), (1.5, 'e2e4e8')):
		p.rect(18 + i / 2, 14 + i, 82, 100, 3, '#' + c, '#8d929b', .8)
	page = box(18, 13, 82, 100, 3)
	p.path(page, p.lin('ffffff:0 fdfdfb:.6 ecebe6:1'), '#8d929b', .8)
	p.path('M18 27V16Q18 13 21 13H97Q100 13 100 16V27Z', p.lin('7f98ff:0 3b5bff:.5 2b45cf:1'), '#22369f', .8)
	p.path('M19.5 15H98.5', stroke='#fff', w=1.3, more='opacity=".6"')
	p.path(''.join('M24 %gH94' % y for y in range(39, 108, 9)), stroke='#a9c0ee', w=1)
	p.path('M33 27V112', stroke='#ff8d8d', w=1)
	ink = ('M38 36.5q3-5 5 0t5 0 5 0 5-1M64 36.5q2-5 4 0t5 0 4-3 4 3 5 0', 'M38 45.5q2-6 4 0t4 0 5-2 4 2 4 0 6 0M72 45.5q3-5 5 0t6 0', 'M38 54.5q3-5 6 0t5 0M55 54.5q2-6 5 0t5 0 5 0', 'M38 63.5q2-6 5 0t5 0 4 0')
	p.path(''.join(ink), stroke='#27324f', w=1.7)
	for x in range(25, 98, 9):
		p.oval(x, 21, 1.9, 1.9, '#17246e')
		p.path('M%g 21C%g 8 %g 7 %g 9' % (x, x - 3, x + 2, x + 2.5), stroke='#4d535d', w=2.6)
		p.path('M%g 20C%g 9 %g 8 %g 9.5' % (x - .4, x - 2.6, x + 1.6, x + 2), stroke='#f2f4f7', w=1.1)
	p.end()
	p.group('transform="translate(44 101) rotate(-43)"')
	p.path('M4 6L22 12H98V8H20Z', '#000', more='opacity=".38" filter="%s" transform="translate(-4 3)"' % p.blur(2))
	pencil(p)
	p.end()
	p.save('apps/accessories-text-editor')


def terminal():
	p = Pen()
	p.ground(64, 117, 58, 9)
	p.path('M34 104L28 114Q27 118 32 118H96Q101 118 100 114L94 104Z', p.lin('9c927a:0 d8d0ba:.35 a89e86:1'), '#6a624e', 1)
	p.path('M18 20L26 10Q28 8 32 8H96Q100 8 102 10L110 20Z', p.lin('fffdf4:0 e6dfca:1'), '#8b836d', 1)
	d = box(8, 18, 112, 88, 11)
	p.path(d, p.lin('fbf7e9:0 ebe4d0:.3 d3cab2:.8 b5ab92:1'), '#756d58', 1.2)
	p.path('M19 19.7H109', stroke='#fff', w=1.6, more='opacity=".9"')
	p.path(box(16, 25, 96, 68, 9), p.lin('8f866f:0 c9c0a9:.5 fdfaf0:1'))
	s = 'M26 29Q64 25.5 102 29Q108 30 108.5 36Q111 59 108.5 82Q108 88 102 89Q64 92.5 26 89Q20 88 19.5 82Q17 59 19.5 36Q20 30 26 29Z'
	p.path(s, p.rad('0f4a30:0 0a2b1e:.55 04100c:1', .42, .5, .7), '#1c1a14', 1.5)
	p.group('clip-path="%s"' % p.clip(s))
	for w, a, c in ((8, .25, '#27ff8d'), (4.2, 1, '#5dffab')):
		p.path('M31 44L41 51.5L31 59', stroke=c, w=w, more='opacity="%g"' % a)
		p.path('M46 60H60', stroke=c, w=w, more='opacity="%g"' % a)
	p.path('M31 72H47M53 72H79M31 80H66', stroke='#2fbf78', w=2.6, more='opacity=".75"')
	p.path(''.join('M16 %gH112' % y for y in range(27, 92, 3)), stroke='#000', w=.8, more='opacity=".2"')
	p.path('M18 24H112V44Q70 48 18 66Z', p.lin('fff/.5:0 fff/.06:1'))
	p.end()
	p.arches(18, 95.5, 7.5)
	p.oval(105, 99, 2.3, 2.3, p.rad('d6ffe8:0 1fdc7a:.5 0a8a48:1'), '#6a624e', .6)
	p.path('M78 97.5H94M78 100.5H94', stroke='#8b836d', w=1.2)
	p.save('apps/utilities-terminal')


# coasts, longitude and latitude, by hand and coarse
LAND = [
	[(-6, 36), (-10, 31), (-16, 24), (-17, 15), (-13, 9), (-8, 4.5), (4, 6), (9, 4), (9, -2), (13, -9), (12, -17), (15, -27), (18, -34), (27, -34), (33, -26), (35, -20), (40, -15), (39, -6), (43, 0), (51, 11), (43, 12), (37, 20), (33, 29), (31, 31), (20, 31), (11, 34), (10, 37), (0, 36)],
	[(-9, 37), (-9, 43), (-2, 44), (-1, 47), (-4, 48.5), (2, 51), (8, 54), (9, 57), (13, 54), (20, 55), (24, 59), (30, 60), (22, 61), (25, 65), (18, 62), (13, 55.5), (6, 58), (6, 62), (15, 69), (27, 71), (41, 67), (55, 69), (70, 73), (100, 77), (110, 60), (100, 40), (88, 22), (80, 10), (76, 9), (72, 20), (67, 25), (57, 26), (50, 30), (52, 24), (59, 22), (52, 16), (44, 13), (38, 22), (35, 29), (36, 36), (27, 37), (27, 41), (41, 41), (34, 46), (28, 44), (28, 41), (23, 40), (23, 36.5), (19, 41), (13, 45.5), (18, 40), (15, 38), (10, 44), (3, 43), (-1, 37)],
	[(-5, 50), (1, 51), (0, 54), (-3, 58.5), (-6, 57), (-3, 54)], [(-10, 52), (-6, 52), (-6, 55), (-9, 54)],
	[(44, -25), (47, -25), (50, -15), (44, -17)], [(-22, 65), (-15, 66), (-15, 64), (-20, 63)],
	[(-35, -7), (-39, -14), (-48, -26), (-58, -36), (-65, -45), (-72, -45), (-72, -20), (-80, -5), (-76, 8), (-62, 10), (-50, 2)],
	[(-45, 60), (-22, 71), (-20, 80), (-45, 82), (-60, 76), (-53, 66)]]


def globe(p, x, y, r, sea, land, line, edge, lon0=14, lat0=22):
	a0, b0 = math.radians(lon0), math.radians(lat0)

	def put(lo, la):
		a, b = math.radians(lo) - a0, math.radians(la)
		z = math.sin(b0) * math.sin(b) + math.cos(b0) * math.cos(b) * math.cos(a)
		u, v = math.cos(b) * math.sin(a), math.cos(b0) * math.sin(b) - math.sin(b0) * math.cos(b) * math.cos(a)
		if z < 0:	# behind: slide to the rim
			k = math.hypot(u, v) or 1
			u, v = u / k, v / k
		return x + r * u, y - r * v, z
	p.oval(x, y, r, r, sea, edge, 1.4)
	p.group('clip-path="%s"' % p.clip('M%g %ga%g %g 0 1 0 %g 0a%g %g 0 1 0 %g 0Z' % (x - r, y, r, r, 2 * r, r, r, -2 * r)))
	d = ''
	for c in LAND if land else ():
		q = []
		for (a, b), (e, f) in zip(c, c[1:] + c[:1]):
			q += [put(a + (e - a) * i / 4, b + (f - b) * i / 4) for i in range(4)]
		if any(t[2] > 0 for t in q):
			d += poly(*[t[:2] for t in q])
	if d:
		p.path(d, '#0b1a5c', more='opacity=".35" transform="translate(.8 1.4)"')
		p.path(d, land, '#eaffd8', .5)
	g = ''
	for full in [[(lo, la) for la in range(-90, 91, 6)] for lo in range(-180, 180, 30)] + [[(lo, la) for lo in range(-180, 181, 6)] for la in range(-60, 61, 30)]:
		on = False
		for q in full:
			a, b, z = put(*q)
			g += ('%s%.1f %.1f' % ('L' if on else 'M', a, b)) if z > 0 else ''
			on = z > 0
	p.path(g, stroke=line, w=r / 55)
	p.oval(x, y, r, r, p.rad('000/0:0 000/0:.62 001040/.55:1', .45, .4, .62))
	p.oval(x, y - r * .5, r * .78, r * .47, p.lin('fff/.8:0 fff/.06:1'))
	p.oval(x, y + r * .72, r * .6, r * .28, p.rad('a9e6ff/.6:0 a9e6ff/0:1'))
	p.end()
	p.oval(x, y, r - 1.3, r - 1.3, 'none', '#fff', 1, 'opacity=".28"')
	return put


def browser():
	p = Pen()
	p.ground(62, 117, 46, 8)
	globe(p, 62, 62, 54, p.rad('7fc4ff:0 3b7bff:.4 2443d8:.75 14217e:1', .45, .42, .62), p.lin('b6ec86:0 4fb54e:.6 1f8446:1'), 'rgba(255,255,255,.33)', '#101a5c')
	a = 'M78 60L78 108L89.5 98L97 115.5L106 111.5L98.5 94.5H114Z'
	p.shade(a, 3, 2.2, .55)
	p.path(a, p.lin('4b4f57:0 1b1d21:.5 000:1'), '#fff', 4.5)
	p.path(a, p.lin('6b707a:0 26282d:.5 050506:1'))
	p.path('M80 65L80 84Q92 80 102 85Z', p.lin('fff/.55:0 fff/.05:1'))
	p.save('apps/web-browser')


def mail():
	p = Pen()
	p.ground(64, 111, 60, 8)
	p.group('transform="rotate(-7 64 66)"')
	# the letter, looking out
	p.path(box(20, 14, 88, 70, 2), p.lin('ffffff:0 eef0f4:1'), '#a3a8b2', .8)
	p.path('M29 24H70M29 31H92M29 38H84', stroke='#9fb0d8', w=2)
	d = box(7, 34, 114, 74, 4)
	p.path(d, p.lin('ffffff:0 f3f1ea:.6 d9d5c9:1'), '#8d897c', 1)
	p.group('clip-path="%s"' % p.clip(d))
	for i, x in enumerate(range(-6, 140, 9)):
		p.path('M%g 34h6l-5 6h-6ZM%g 102h6l-5 6h-6Z' % (x, x), RED if i % 2 else BLUE, more='opacity=".9"')
	for i, y in enumerate(range(30, 112, 9)):
		p.path('M7 %gv6l5 -5v-6ZM116 %gv6l5 -5v-6Z' % (y + 5, y + 5), BLUE if i % 2 else RED, more='opacity=".9"')
	p.path('M12 102L54 68M116 102L74 68', stroke='#a8a394', w=1.2)
	p.path('M12 103.2L54 69.2M116 103.2L74 69.2', stroke='#fff', w=1)
	p.path('M8 36L58 80Q64 85 70 80L120 36Z', '#000', more='opacity=".32" filter="%s" transform="translate(0 2.5)"' % p.blur(1.8))
	p.end()
	p.path('M9 35.5Q10 34 12 34H116Q118 34 119 35.5L69 78Q64 82 59 78Z', p.lin('ffffff:0 f6f4ee:.6 e2decf:1'), '#99958a', .9)
	p.path('M13 36L60 76.5Q64 79.8 68 76.5L115 36', stroke='#fff', w=1.2)
	# the seal
	w = ''.join('%s%.1f %.1f' % ('L' if i else 'M', 64 + math.cos(i / 40 * math.tau) * (15 + math.sin(i * 1.7) * .9), 76 + math.sin(i / 40 * math.tau) * (14.5 + math.cos(i * 1.1) * .9)) for i in range(40)) + 'Z'
	p.shade(w, 2, 1.5, .5)
	p.path(w, p.rad('ff8a80:0 f23030:.45 a30f12:1', .38, .28, .75), '#7c0a0c', .8)
	p.oval(64, 76, 10.5, 10, p.lin('b81418:0 f04040:1'), '#8c0c10', .7)
	p.arches(58.4, 70, 12.3, '#7c0a0c')
	p.arches(58.4, 70.9, 12.3, '#ff9d96')
	p.path('M53 70Q57 63 66 63.5', stroke='#fff', w=1.8, more='opacity=".75"')
	p.end()
	p.save('apps/internet-mail')


def music():
	p = Pen()
	p.ground(64, 113, 63, 9)
	# plinth: front, then the top seen from above
	p.path('M4 92H124V106Q124 111 119 111H9Q4 111 4 106Z', p.lin('b5713a:0 8a4e22:.4 572c10:1'), '#3d1e0a', 1)
	p.path(''.join('M%g %gq20 -1.5 40 0t40 0' % (x, y) for x, y in ((8, 97), (34, 101), (10, 105), (40, 108))), stroke='#3d1e0a', w=.7, more='opacity=".45"')
	top = 'M19 22H109Q112 22 113 25L124 90Q124.5 94 120 94H8Q3.5 94 4 90L15 25Q16 22 19 22Z'
	p.path(top, p.lin('f0c08a:0 d0884a:.35 a8622c:1'), '#4d2810', 1)
	p.group('clip-path="%s"' % p.clip(top))
	p.path(''.join('M0 %gq32 %g 64 0t64 0' % (y, 3 if y % 4 else -2) for y in range(25, 94, 5)), stroke='#6b3712', w=.8, more='opacity=".35"')
	p.end()
	p.path('M18 23.6H110', stroke='#fff', w=1.3, more='opacity=".7"')
	p.path('M7 92.3H121', stroke='#ffdcae', w=1, more='opacity=".7"')
	cx, cy, k = 55, 58, .74
	p.oval(cx, cy + 3, 45, 45 * k, '#1a0c04', more='opacity=".6"')
	p.oval(cx, cy + 1.8, 43.5, 43.5 * k, p.across('8b9099:0 f4f6f8:.3 7a808a:.6 e2e5e9:.85 6b717b:1'))
	p.oval(cx, cy, 42.5, 42.5 * k, p.rad('3a3c42:0 17181b:.6 08090a:1'), '#000', .8)
	for r in range(18, 42, 3):
		p.oval(cx, cy, r, r * k, 'none', '#6d717b', .5, 'opacity=".5"')
	for a in (-62, 118):	# light caught in the grooves
		q = [(cx + 41.5 * math.cos(math.radians(t)), cy + 41.5 * k * math.sin(math.radians(t))) for t in range(a - 17, a + 18, 5)]
		p.path(poly((cx, cy), *q), p.rad('fff/0:.3 fff/.6:.6 fff/.25:1', cx, cy, 42, True))
	p.oval(cx, cy, 15, 15 * k, p.lin('ff7a70:0 ff3333:.5 c41a1a:1'), '#7c0a0c', .7)
	p.oval(cx, cy, 10, 10 * k, 'none', '#fff', .9, 'opacity=".7"')
	p.oval(cx, cy, 2.2, 1.8, p.lin('fff:0 8a919c:1'), '#444', .5)
	# arm
	p.path('M107 41L103 73L84 79', stroke='#000', w=4.5, more='opacity=".35" transform="translate(-1 4)"')
	p.oval(105, 38, 10.5, 8, p.lin('fdfdfe:0 9aa1ac:.6 5d646f:1'), '#3f454e', .9)
	p.path('M107 36L103.5 70L84 76', stroke='#4a505a', w=4.6)
	p.path('M106.5 36L103 69.5L84 75.5', stroke='#f4f6f8', w=2.2)
	p.path('M87 70.5L78 75.5L81 81L90 78.5Z', p.lin('5a606b:0 15171a:1'), '#000', .7)
	p.oval(105.5, 35.5, 5, 4, p.lin('fff:0 aab1bb:1'), '#5d646f', .8)
	for x, c in ((103, '19a65f'), (112, '3b5bff')):
		p.oval(x, 85, 3, 2.3, p.rad('fff:0 %s:.7' % c), '#3d1e0a', .7)
	p.save('apps/multimedia-audio-player')


def stripes(p, y, h, slant, x0=10, x1=118, n=6):
	w = (x1 - x0) / n
	for i in range(n + 1):
		a = x0 + i * w - slant
		p.path('M%g %gh%gl%g %gh%gZ' % (a, y + h, w / 2, slant, -h, -w / 2), p.lin('ffffff:0 dfe2e7:.5 c4c8cf:1'))


def video():
	p = Pen()
	p.ground(64, 116, 60, 8)
	p.group('transform="rotate(-11 12 42)"')
	d = box(9, 26, 110, 17, 2.5)
	p.shade(d, 3, 2, .4)
	p.path(d, p.lin('4a4d55:0 1d1f23:.5 0a0b0c:1'), '#000', 1)
	p.group('clip-path="%s"' % p.clip(d))
	stripes(p, 26, 17, -10)
	p.path('M9 26H119V33H9Z', p.lin('fff/.45:0 fff/.05:1'))
	p.end()
	p.end()
	p.group('transform="translate(0 4)"')
	d = box(9, 39, 110, 72, 5)
	p.path(d, p.lin('53565f:0 2c2e33:.3 141518:1'), '#000', 1.2)
	p.group('clip-path="%s"' % p.clip(d))
	p.path('M9 39H119V56H9Z', p.lin('26282d:0 101114:1'))
	stripes(p, 39, 17, 10)
	p.path('M9 39H119V46H9Z', p.lin('fff/.5:0 fff/.08:1'))
	p.path('M9 56.7H119', stroke='#000', w=1.5)
	p.path('M9 58H119', stroke='#7a7e88', w=1)
	p.path('M18 73H110M18 90H110M54 73V107M82 73V107', stroke='#d9dce2', w=1.4, more='opacity=".85"')
	for x, y, w, c in ((18, 64, 30, 'ff6b62'), (56, 64, 44, 'e8eaee'), (18, 81, 26, 'e8eaee'), (60, 81, 14, '5fe0a0'), (88, 81, 16, '9fb0ff'), (18, 98, 30, 'e8eaee'), (60, 98, 14, 'e8eaee'), (88, 98, 18, 'e8eaee')):
		p.path('M%g %gq%g -4 %g 0t%g 0 %g -1' % (x, y + 2, w / 6, w / 3, w / 3, w / 3), stroke='#' + c, w=2.2)
	p.path('M9 39H119V60Q70 66 9 96Z', p.lin('fff/.3:0 fff/.03:1'))
	p.end()
	p.oval(15.5, 38.5, 5, 5, p.rad('fff:0 aab1bb:.6 5d646f:1', .35, .3, .8), '#2c3036', .9)
	p.path('M13 38.5H18', stroke='#3f454e', w=1.2)
	p.end()
	p.save('apps/multimedia-video-player')


def scene(p, x, y, w, h):
	'''evening over the mountains, for every picture in the set'''
	d = box(x, y, w, h, 0)
	k, m = w / 80, h / 60
	p.path(d, p.lin('3c55c8:0 8f8fe6:.3 ffb59a:.55 ffe0a0:.68'))
	p.group('clip-path="%s"' % p.clip(d))
	p.group('transform="translate(%g %g) scale(%g %g)"' % (x, y, k, m))
	p.oval(56, 32, 17, 17, p.rad('fffbe0:0 fff0b0/.8:.3 ffd080/0:1'))
	p.oval(56, 32, 5, 5, '#fffdf0')
	p.path('M0 40L12 26L19 32L33 13L45 29L52 24L64 36L72 30L80 36V48H0Z', p.lin('8d8fe0:0 5c62b8:.6 4a5096:1'))
	p.path('M33 13L27 21L31 20L34 24L37 20L41 23Z', '#fff', more='opacity=".9"')
	p.path('M12 26L8.5 30L12 29.5L15 31L16 29.5Z', '#fff', more='opacity=".85"')
	p.path('M0 44Q20 34 44 43T80 41V52H0Z', p.lin('2f8f63:0 135a3e:1'))
	p.path('M0 47H80V60H0Z', p.lin('ffcf9c:0 7f8fe0:.4 2c4096:1'))
	p.path('M50 49H62M47 51.5H65M52 54H61', stroke='#fff6d0', w=1, more='opacity=".85"')
	p.path('M0 49Q14 45 30 52T38 60H0Z', p.lin('1f6e49:0 0c3a27:1'))
	for q, s in ((8, 1), (15, .8), (3, .75)):
		p.path('M%g %gl%g 9h%gl%g 7h%gl%g -7h%gZ' % (q, 34, -3 * s, 1.5 * s, -3 * s, 9 * s, -3 * s, 1.5 * s), '#0b3324')
	p.end()
	p.end()


def pictures():
	p = Pen()
	p.ground(64, 116, 60, 8)
	d = box(5, 16, 118, 98, 3)
	p.path(d, p.lin('ffe9a8:0 d9a441:.25 a8701c:.6 d8a040:.8 7a4b0e:1'), '#5a360a', 1.2)
	for q, f in ((poly((5, 16), (123, 16), (108, 31), (20, 31)), 'fff3c4:0 e6b655:.45 b57c22:.6 f0c566:1'), (poly((5, 114), (123, 114), (108, 99), (20, 99)), '8a5612:0 e0a944:.4 b27a20:.6 6e420b:1')):
		p.path(q, p.lin(f))
	for q, f in ((poly((5, 16), (20, 31), (20, 99), (5, 114)), 'f7d684:0 cf9634:.45 a26a18:.6 e3b04c:1'), (poly((123, 16), (108, 31), (108, 99), (123, 114)), 'c98f2e:0 a06816:.4 e0ab46:.6 80500f:1')):
		p.path(q, p.across(f))
	p.path('M5 16L20 31M123 16L108 31M5 114L20 99M123 114L108 99', stroke='#6b430c', w=.8, more='opacity=".7"')
	p.rect(6.2, 17.2, 115.6, 95.6, 2, 'none', '#fff', 1, 'opacity=".5"')
	p.rect(19, 30, 90, 70, 0, '#4d2f08')
	p.rect(20.5, 31.5, 87, 67, 0, p.lin('d9d5c8:0 ffffff:.2'))
	scene(p, 26, 37, 76, 56)
	p.rect(26, 37, 76, 56, 0, 'none', '#3a3a44', .8, 'opacity=".6"')
	p.path('M20.5 31.5H107.5V46Q60 52 20.5 78Z', p.lin('fff/.5:0 fff/.06:1'))
	p.save('apps/image-viewer')


DIGITS = {'0': 'abcdef', '1': 'bc', '2': 'abged', '3': 'abgcd', '4': 'fgbc', '6': 'afgedc', '8': 'abcdefg', '9': 'abcdfg'}


def seven(p, s, x, y, w, h, t, c):
	at = {'a': (0, 0, 1, 0), 'b': (1, 0, 1, 1), 'c': (1, 1, 1, 2), 'd': (0, 2, 1, 2), 'e': (0, 1, 0, 2), 'f': (0, 0, 0, 1), 'g': (0, 1, 1, 1)}
	d = ''
	for ch in s:
		for q in DIGITS[ch]:
			a, b, e, f = at[q]
			g = .16 * w
			ox, oy = (g, 0) if b == f else (0, g)
			d += 'M%.1f %.1fL%.1f %.1f' % (x + a * w + ox, y + b * h / 2 + oy, x + e * w - ox, y + f * h / 2 - oy)
		x += w * 1.55
	p.path(d, stroke=c, w=t, more='transform="translate(%g 0) skewX(-6)"' % (y * .105))


def calculator():
	p = Pen()
	p.ground(64, 118, 48, 7)
	p.path(box(20, 12, 88, 107, 9), p.lin('30343b:0 0c0d10:1'), '#000', 1)
	d = box(20, 7, 88, 107, 9)
	p.path(d, p.lin('8b929e:0 555b66:.12 3b4049:.6 2a2e35:1'), '#15171b', 1)
	p.path('M29 8.5H99Q106 8.5 106.5 15V104', stroke='#fff', w=1.2, more='opacity=".45"')
	p.rect(27, 14, 74, 26, 4, p.lin('111317:0 6a707b:1'))
	p.rect(29, 16, 70, 22, 2.5, p.lin('a9bda0:0 cfdfc3:.35 dcebd0:1'), '#1b1d21', 1)
	seven(p, '1024', 50, 21, 7.5, 12, 2, '#1f2a1c')
	p.path('M29 18.5Q29 16 31.5 16H96.5Q99 16 99 18.5V24Q60 23 29 30Z', p.lin('fff/.55:0 fff/.1:1'))
	sign = ('M-3 -3L3 3M3 -3L-3 3', 'M-4 0H4', 'M-4 0H4M0 -4V4', 'M-4 -2H4M-4 2H4')
	for r in range(4):
		for c in range(4):
			x, y = 28 + c * 18.7, 45.5 + r * 16.3
			a, b, e, k = ('ffffff', 'dfe3e8', '9ea5b0', '#2c3038') if c < 3 else ('a9b8ff', '3b5bff', '1f37b8', '#fff') if r < 3 else ('ffaaa3', 'ff3333', 'ad1212', '#fff')
			p.rect(x, y + 1.8, 15.6, 12.5, 3, '#0a0b0d')
			p.rect(x, y, 15.6, 12.5, 3, p.lin('%s:0 %s:.4 %s:1' % (a, b, e)), '#17191d', .8)
			p.path('M%g %gh10.5' % (x + 2.6, y + 1.4), stroke='#fff', w=1, more='opacity=".85"')
			if c == 3:
				p.path(sign[r], stroke=k, w=1.9, more='transform="translate(%g %g)"' % (x + 7.8, y + 6.4))
			else:
				q = '789456123'[r * 3 + c] if r < 3 else '0.C'[c]
				p.path({'7': 'M-2.2 -3.5H2.2L-.6 3.5', '5': 'M2 -3.5H-1.8V-.5Q2.4 -1.2 2.2 1.4Q1.8 3.9 -2 3.2', '8': 'M0 -.2A1.8 1.7 0 1 1 .1 -.2A2.2 1.9 0 1 1 0 -.2Z', '9': 'M1.9 -1.5A1.9 2 0 1 1 1.9 -1.7Q2.2 2 -.6 3.5', '6': 'M-1.9 1.5A1.9 2 0 1 1 -1.9 1.7Q-2.2 -2 .6 -3.5', '4': 'M1.2 3.5V-3.5L-2.3 1.4H2.5', '1': 'M-1.4 -2L.4 -3.5V3.5', '2': 'M-2 -2Q-1.5 -3.6 .1 -3.5Q2.2 -3.3 1.9 -1.3Q1.6 0 -2.1 3.4H2.3', '3': 'M-1.9 -2.9Q1.9 -4.7 2 -1.8Q1.9 -.2 -.4 -.2Q2.4 0 2.3 1.7Q1.8 4.5 -2.2 2.9', '0': 'M0 -3.5Q2.2 -3.4 2.2 0T0 3.5T-2.2 0T0 -3.5Z', '.': 'M0 3.1V3.3', 'C': 'M2.3 -2.3Q.8 -3.9 -1 -3.1T-2.3 0T-1 3.1T2.3 2.3'}[q],
					stroke=k, w=1.7, more='transform="translate(%g %g)"' % (x + 7.8, y + 6.2))
	p.save('apps/accessories-calculator')


def calendar():
	p = Pen()
	p.ground(64, 115, 62, 9)
	p.path('M20 24L6 108Q5 113 10 113H118Q123 113 122 108L108 24Z', p.lin('3a3d45:0 1b1d21:1'), '#000', 1)
	p.path('M10 111.5H118', stroke='#7a808b', w=1)
	for i, c in ((4, 'c8ccd3'), (2, 'dfe2e6')):
		p.path('M20 26L12 %gH116L108 26Z' % (100 + i), '#' + c, '#878c96', .7)
	page = 'M20 24L12 100Q64 103 116 100L108 24Z'
	p.path(page, p.lin('ffffff:0 fbfbfa:.7 e6e6e3:1'), '#878c96', .8)
	p.path('M20 24L18 43H110L108 24Z', p.lin('6be3a5:0 13c26b:.4 00a556:.6 008a48:1'), '#00673a', .8)
	p.path('M21 25.5H107', stroke='#fff', w=1.2, more='opacity=".7"')
	p.path('M44 35q3 -6 6 0t6 0 5 0 6 0 5 0 6 0', stroke='#fff', w=2.6)
	n = 0
	for r in range(5):
		y = 51 + r * 10
		half = 44 + r * 1.05
		for c in range(7):
			x = 64 + (c - 3) * half / 3.5
			if (r == 0 and c < 2) or (r == 4 and c > 4):
				continue
			n += 1
			if r == 2 and c == 3:
				p.oval(x, y, 7.5, 6, '#fff', '#ff3333', 2)
			p.rect(x - 3, y - 2.5, 6, 5, .8, '#ff3333' if (r, c) == (2, 3) else '#c0332e' if c == 6 else '#6b7280', more='' if (r, c) == (2, 3) else 'opacity=".8"')
	p.path('M20 24L18.5 38L109.5 38L108 24Z', p.lin('fff/.35:0 fff/.05:1'))
	for x in (36, 64, 92):
		p.oval(x, 29, 3.6, 2.4, '#06311d')
		p.path('M%g 29C%g 14 %g 10 %g 10C%g 10 %g 14 %g 25' % (x, x - 1, x, x + 4, x + 8, x + 8, x + 7), stroke='#4a505a', w=4.4)
		p.path('M%g 28.5C%g 14.5 %g 10.5 %g 10.5C%g 10.5 %g 14 %g 23' % (x - .5, x - 1.2, x, x + 3.5, x + 7, x + 7.5, x + 7), stroke='#f5f7f9', w=1.7)
	p.save('apps/office-calendar')


def settings():
	p = Pen()
	p.ground(64, 117, 62, 8)
	p.path(box(8, 14, 112, 102, 9), p.lin('6b717b:0 3a3e45:1'), '#23262b', 1)
	d = box(8, 9, 112, 102, 9)
	p.path(d, p.lin('fafbfc:0 d3d7dd:.3 b4bac3:.6 c9ced5:1'), '#5a606a', 1)
	p.group('clip-path="%s"' % p.clip(d))
	p.path(''.join('M8 %gH120' % (y + .3) for y in range(11, 111, 2)), stroke='#fff', w=.6, more='opacity=".35"')
	p.path('M8 9H120V34Q60 38 8 60Z', p.lin('fff/.6:0 fff/.05:1'))
	p.end()
	p.rect(9.3, 10.3, 109.4, 99.4, 8, 'none', '#fff', 1.2, 'opacity=".8"')
	for x, y in ((16, 17), (112, 17), (16, 103), (112, 103)):
		p.oval(x, y, 3, 3, p.lin('7d848f:0 f2f4f6:1'), '#5a606a', .7)
		p.path('M%g %gl3 3' % (x - 1.5, y - 1.5), stroke='#3a3f47', w=1)
	for i, (c, l, y) in enumerate((('ff3333', 'ffb0aa', 38), ('00bf63', '9ff0c5', 66), ('3b5bff', 'b3c0ff', 28))):
		x = 27 + i * 18
		p.path(''.join('M%g %gH%g' % (x - 7, 26 + t * 10, x + 7) for t in range(7)), stroke='#626975', w=1.1)
		p.rect(x - 2.5, 21, 5, 74, 2.5, p.lin('0d0e10:0 3b3f46:1'), '#f7f8f9', .8)
		p.rect(x - 1.3, y + 6, 2.6, 87 - y, 1.2, '#' + c)
		q = box(x - 8, y, 16, 13, 3)
		p.shade(q, 2.5, 1.5, .55)
		p.path(q, p.lin('%s:0 %s:.45 %s:.5 %s:1' % (l, c, c, l)), '#23262b', .9)
		p.path('M%g %gh10' % (x - 5, y + 2), stroke='#fff', w=1.2, more='opacity=".8"')
		p.path('M%g %gh12' % (x - 6, y + 6.7), stroke='#fff', w=1.4)
	# the dial
	for a in range(-225, 46, 27):
		c, s = math.cos(math.radians(a)), math.sin(math.radians(a))
		p.path('M%.1f %.1fL%.1f %.1f' % (94 + 19 * c, 44 + 19 * s, 94 + 22 * c, 44 + 22 * s), stroke='#4a505a', w=1.5)
	p.oval(94, 48, 17, 17, '#000', more='opacity=".45" filter="%s"' % p.blur(2))
	p.oval(94, 44, 16, 16, p.lin('6b717c:0 2a2d33:.5 111215:1'), '#0a0b0c', 1)
	p.oval(94, 44, 12, 12, p.lin('24272c:0 787f8b:1'))
	p.oval(94, 43.5, 11, 11, p.lin('8b929e:0 3f444d:.6 2b2f36:1'))
	p.path('M94 43.5L102 35.5', stroke='#fff', w=2.6)
	for i, c in enumerate(('d6ffe8:0 1fdc7a:.5 0a8a48:1', 'ffe0dd:0 ff4a40:.5 a01010:1')):
		q = 87 + i * 14
		p.oval(q, 82, 6, 6, p.lin('5a606a:0 fbfcfd:1'))
		p.oval(q, 82, 4.6, 4.6, p.rad(c, .4, .3, .7), '#23262b', .8)
		p.path('M%g 94h7' % (q - 3.5), stroke='#4a505a', w=2)
	p.save('apps/preferences-system')


def cube(p, x, y, s, a, b, c):
	'''a glass cube: light, body, dark'''
	h = s * .5
	p.path(poly((x, y - s * 1.05), (x + s * .87, y - s * 1.05 + h), (x, y - s * .05), (x - s * .87, y - s * 1.05 + h)), p.lin('fff:0 %s:.8' % a), '#' + c, .8)
	p.path(poly((x - s * .87, y - s * 1.05 + h), (x, y - s * .05), (x, y + s), (x - s * .87, y + h)), p.lin('%s:0 %s:.5' % (a, b)), '#' + c, .8)
	p.path(poly((x + s * .87, y - s * 1.05 + h), (x, y - s * .05), (x, y + s), (x + s * .87, y + h)), p.lin('%s:0 %s:1' % (b, c)), '#' + c, .8)
	p.path('M%.1f %.1fL%.1f %.1fL%.1f %.1f' % (x - s * .8, y - s * .5, x, y - s * .02, x + s * .8, y - s * .5), stroke='#fff', w=1, more='opacity=".8"')


def software():
	p = Pen()
	p.ground(64, 116, 62, 9)
	p.path(poly((12, 58), (28, 40), (100, 40), (116, 58)), p.lin('3a200c:0 5e3716:1'), '#3d1e0a', 1)
	cube(p, 64, 30, 20, 'a6f2cb', '00bf63', '00713b')
	cube(p, 39, 46, 20, 'ffb3ac', 'ff3333', '9c1212')
	cube(p, 89, 46, 20, 'b7c4ff', '3b5bff', '1c319f')
	d = poly((8, 58), (120, 58), (114, 114), (14, 114))
	p.path(d, '#3d1e0a')
	for i in range(3):
		y = 58 + i * 19.2
		a, b = 8 + i * 2, 120 - i * 2
		p.path(poly((a, y), (b, y), (b - 1.8, y + 17), (a + 1.8, y + 17)), p.lin('f2cd96:0 d9a463:.2 c08846:.8 93602a:1'), '#54300f', .9)
		p.path('M%g %gH%g' % (a + 1.5, y + 1.3, b - 1.5), stroke='#fff', w=1.2, more='opacity=".55"')
		p.path('M%g %gq26 -3 50 0t46 -1M%g %gq20 3 44 0t50 1' % (a + 8, y + 7, a + 6, y + 12), stroke='#8a5a26', w=.8, more='opacity=".6"')
	for x, k in ((12, 1), (101, -1)):
		p.path(poly((x, 56), (x + 15, 56), (x + 15 + k * 1, 115), (x + k * 3, 115)), p.across('e8bd82:0 d09a58:.5 a3702f:1'), '#54300f', .9)
		for y in (66, 85, 105):
			p.oval(x + 8 + k * (y - 60) / 40, y, 1.8, 1.8, p.rad('fff:0 7d848f:.6 3a3f47:1'), '#54300f', .4)
	p.arches(57.5, 79, 14, '#5e3716', 'opacity=".9"')
	p.arches(57.5, 79.8, 14, '#ffe0b0', 'opacity=".35"')
	p.save('apps/system-software-install')


def installer():
	p = Pen()
	p.ground(64, 117, 60, 8)
	p.path(poly((14, 56), (64, 44), (114, 56), (64, 72)), p.lin('4a3014:0 7d5526:1'), '#4d3010', .8)
	p.path(poly((14, 56), (64, 44), (52, 30), (4, 42)), p.lin('e9c898:0 c99a5c:1'), '#7a5222', .9)
	p.path(poly((114, 56), (64, 44), (76, 30), (124, 42)), p.lin('dcb67f:0 b88748:1'), '#7a5222', .9)
	a = 'M52 6H76V36H91L64 66L37 36H52Z'
	p.shade(a, 3, 2.5, .5)
	p.path(a, p.lin('a8f5cd:0 1fd07c:.35 00b05a:.6 007a3f:1'), '#00512b', 1.4)
	p.path('M54.5 8H73.5V38.5H85.5L64 62.3', stroke='#fff', w=1.5, more='opacity=".55"')
	p.path('M53.5 7.5H74.5V24Q62 23 53.5 30Z', p.lin('fff/.7:0 fff/.1:1'))
	p.path(poly((14, 56), (64, 72), (64, 118), (16, 101)), p.lin('e6c28e:0 cf9f61:.5 b07f40:1'), '#7a5222', .9)
	p.path(poly((114, 56), (64, 72), (64, 118), (112, 101)), p.lin('c99655:0 ab7736:.5 85571f:1'), '#7a5222', .9)
	p.path(poly((14, 56), (64, 72), (50, 88), (2, 70)), p.lin('fff0d6:0 e8c590:.4 d2a467:1'), '#7a5222', .9)
	p.path(poly((114, 56), (64, 72), (78, 88), (126, 70)), p.lin('f1d3a3:0 d2a263:.5 b98645:1'), '#7a5222', .9)
	p.path('M15 57L64 72.5L113 57', stroke='#fff', w=1, more='opacity=".6"')
	p.group('transform="matrix(1 .34 0 1 24 84)"')
	p.path('M0 0H13V13H0Z', stroke='#6b451a', w=1.3)
	p.path('M4 11V4M9 11V4M2 6L4 3L6 6M7 6L9 3L11 6', stroke='#6b451a', w=1.3)
	p.end()
	p.save('apps/system-installer')


def games():
	p = Pen()
	p.ground(64, 114, 62, 10)
	p.path('M8 82H120V103Q120 111 112 111H16Q8 111 8 103Z', p.lin('4a4e57:0 24272c:.4 0d0e10:1'), '#000', 1)
	p.path('M24 58H104Q109 58 111 62L120 82Q121 86 116 86H12Q7 86 8 82L17 62Q19 58 24 58Z', p.lin('8a919d:0 4d525c:.4 30343b:1'), '#0a0b0c', 1)
	p.path('M23 59.5H105', stroke='#fff', w=1.3, more='opacity=".6"')
	p.path('M12 84.6H116', stroke='#aab0bb', w=1, more='opacity=".7"')
	p.oval(54, 72, 25, 9.5, p.lin('0b0c0e:0 3d424a:1'), '#a4abb6', .9)
	for i in range(4):
		p.oval(54, 71 - i * 3, 19 - i * 3.5, 7 - i * 1.2, p.lin('4b5059:0 17191c:1'), '#000', .7)
	p.path('M49.5 62L50.5 34H57.5L58.5 62Q54 65 49.5 62Z', p.across('59606b:0 f6f8fa:.35 aab1bb:.6 4a505a:1'), '#2c3036', .8)
	p.oval(54, 25, 20, 20, p.rad('ff9a90:0 ff3b36:.35 d01a1a:.7 7c0508:1', .42, .36, .68), '#5e0508', 1)
	p.oval(50, 15, 11.5, 7, p.lin('fff/.95:0 fff/.1:1'))
	p.oval(56, 39, 10, 4, p.rad('ffb0a0/.8:0 ffb0a0/0:1'))
	for x, y, c in ((92, 69, 'c8ffe2:0 1fdc7a:.45 008a48:1'), (100, 78, 'dfe5ff:0 5f7bff:.45 1f37b8:1')):
		p.oval(x, y + 1.5, 8, 5, '#000', more='opacity=".7"')
		p.oval(x, y - .5, 7.3, 4.4, p.rad(c, .45, .25, .75), '#0a0b0c', .8)
		p.oval(x - 1, y - 2.5, 3.5, 1.3, '#fff', more='opacity=".7"')
	p.arches(17, 91, 13)
	p.path('M84 94H111M84 98H111M84 102H111', stroke='#000', w=1.5)
	p.path('M84 95H111M84 99H111M84 103H111', stroke='#6b717c', w=.8)
	p.save('apps/applications-games')


def computer():
	p = Pen()
	p.ground(64, 113, 62, 8)
	p.path('M52 80H76L79 98H49Z', p.lin('7a818c:0 dfe3e8:.6 a9b0ba:1'), '#59606b', .9)
	p.oval(64, 99, 24, 4.5, p.lin('ffffff:0 a3aab5:1'), '#59606b', .9)
	d = box(7, 8, 114, 76, 6)
	p.path(d, p.lin('ffffff:0 dfe2e7:.1 bfc5ce:.9 8f96a2:1'), '#4d545f', 1.1)
	p.path('M13 9.5H115', stroke='#fff', w=1.3)
	s = box(13, 14, 102, 60, 1.5)
	p.path(s, p.lin('0b1040:0 27308f:.5 6a4ad0:.8 c77be0:1'), '#17191d', 1.5)
	p.group('clip-path="%s"' % p.clip(s))
	p.oval(64, 78, 60, 34, p.rad('ffd9ff/.75:0 c58bff/.3:.5 8060ff/0:1'))
	p.arches(45, 23, 42)
	p.path('M13 14H115V32Q64 36 13 56Z', p.lin('fff/.45:0 fff/.05:1'))
	p.end()
	p.oval(64, 79.3, 1.8, 1.8, p.rad('fff:0 7fffb8:.5 13c26b:1'), '#59606b', .5)
	# keyboard
	p.path('M24 103H104L112 115Q113 118 110 118H18Q15 118 16 115Z', p.lin('fdfdfe:0 d5d9df:.7 98a0ab:1'), '#59606b', .9)
	for r in range(3):
		y, w = 105 + r * 3.5, 74 + r * 5.5
		p.path(''.join('M%.1f %.1fh%.1f' % (64 - w / 2 + i * w / 13 + .6, y, w / 13 - 2.3) for i in range(13)), stroke='#59606b', w=1.9) if r < 2 else p.path('M27 112.5h8M41 112.5h46M93 112.5h8', stroke='#59606b', w=1.9)
	p.save('devices/computer')


ALL = files, editor, terminal, browser, mail, music, video, pictures, calculator, calendar, settings, software, installer, games, computer
