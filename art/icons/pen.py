# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# what every drawing shares: gradients, shadows, the arches, writing the file
import math, os

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'Carbine')
RED, GREEN, BLUE = '#ff3333', '#00bf63', '#3b5bff'
ARCHES = ((RED, 'M902 386H1607L1585 494H902A471 471 0 0 0 902 1437H1396L1375 1545H902A579 579 0 0 1 902 386Z'),
	(GREEN, 'M902 556H1545L1523 664H902A301 301 0 0 0 902 1267H1430L1409 1375H902A409.5 409.5 0 0 1 902 556Z'),
	(BLUE, 'M902 726H1538L1517 834H902A131.5 131.5 0 0 0 902 1097H1464L1443 1205H902A239.5 239.5 0 0 1 902 726Z'))


class Pen:
	def __init__(self, size=128):
		self.size, self.defs, self.out, self.memo = size, [], [], {}

	def _def(self, text):
		if text not in self.memo:
			self.memo[text] = 'd%d' % len(self.memo)
			self.defs.append(text.replace('ID', self.memo[text]))
		return 'url(#%s)' % self.memo[text]

	def _stops(self, s):
		r = ''
		for t in s.split():
			c, at = t.split(':')
			c, _, a = c.partition('/')
			r += '<stop offset="%s" stop-color="#%s"%s/>' % (at, c, ' stop-opacity="%s"' % a if a else '')
		return r

	def lin(self, stops, x1=0, y1=0, x2=0, y2=1, user=False):
		return self._def('<linearGradient id="ID" x1="%g" y1="%g" x2="%g" y2="%g"%s>%s</linearGradient>' %
			(x1, y1, x2, y2, ' gradientUnits="userSpaceOnUse"' if user else '', self._stops(stops)))

	def across(self, stops):
		return self.lin(stops, 0, 0, 1, 0)

	def rad(self, stops, cx=.5, cy=.5, r=.5, user=False):
		return self._def('<radialGradient id="ID" cx="%g" cy="%g" r="%g"%s>%s</radialGradient>' %
			(cx, cy, r, ' gradientUnits="userSpaceOnUse"' if user else '', self._stops(stops)))

	def clip(self, d):
		return self._def('<clipPath id="ID"><path d="%s"/></clipPath>' % d)

	def blur(self, s):
		return self._def('<filter id="ID" x="-30%%" y="-30%%" width="160%%" height="160%%"><feGaussianBlur stdDeviation="%g"/></filter>' % s)

	def add(self, s):
		self.out.append(s)

	def path(self, d, fill='none', stroke=None, w=1, more=''):
		s = '' if stroke is None else ' stroke="%s" stroke-width="%g" stroke-linejoin="round" stroke-linecap="round"' % (stroke, w)
		self.add('<path d="%s" fill="%s"%s %s/>' % (d, fill, s, more))

	def rect(self, x, y, w, h, r=0, fill='none', stroke=None, sw=1, more=''):
		s = '' if stroke is None else ' stroke="%s" stroke-width="%g"' % (stroke, sw)
		self.add('<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s"%s %s/>' % (x, y, w, h, r, fill, s, more))

	def oval(self, x, y, rx, ry=None, fill='none', stroke=None, sw=1, more=''):
		s = '' if stroke is None else ' stroke="%s" stroke-width="%g"' % (stroke, sw)
		self.add('<ellipse cx="%g" cy="%g" rx="%g" ry="%g" fill="%s"%s %s/>' % (x, y, rx, ry or rx, fill, s, more))

	def group(self, more=''):
		self.add('<g %s>' % more)

	def end(self):
		self.add('</g>')

	def ground(self, x, y, rx, ry, a=.55):
		self.oval(x, y, rx, ry, self.rad('000/%g:0 000/%g:.55 000/0:1' % (a, a * .6)))

	def shade(self, d, dy=2, s=2, a=.45):
		self.path(d, '#000', more='opacity="%g" filter="%s" transform="translate(0 %g)"' % (a, self.blur(s), dy))

	def arches(self, x, y, h, fill=None, more=''):
		k = h / 1330
		self.group('transform="translate(%g %g) scale(%g) translate(1570 -300) rotate(90)" %s' % (x, y, k, more))
		for c, d in ARCHES:
			self.path(d, fill or c)
		self.end()

	def save(self, name):
		d = {128: 'scalable'}.get(self.size, '%dx%d' % (self.size, self.size))
		p = os.path.join(OUT, d, name + '.svg')
		os.makedirs(os.path.dirname(p), exist_ok=True)
		with open(p, 'w') as f:
			f.write('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">\n<defs>\n%s\n</defs>\n%s\n</svg>\n' %
				((self.size,) * 4 + ('\n'.join(self.defs), '\n'.join(self.out))))


def poly(*p):
	return 'M' + 'L'.join('%.2f %.2f' % q for q in p) + 'Z'


def box(x, y, w, h, r):
	return 'M%g %gh%ga%g %g 0 0 1 %g %gv%ga%g %g 0 0 1 %g %gh%ga%g %g 0 0 1 %g %gv%ga%g %g 0 0 1 %g %gZ' % (
		x + r, y, w - 2 * r, r, r, r, r, h - 2 * r, r, r, -r, r, 2 * r - w, r, r, -r, -r, 2 * r - h, r, r, r, -r)


def ring(x, y, r, a, b):
	p, q = math.radians(a), math.radians(b)
	return x + r * math.cos(p), y + r * math.sin(p), x + r * math.cos(q), y + r * math.sin(q)
