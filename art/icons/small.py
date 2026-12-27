# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# the same things on the 16 px grid, and the few that need fewer parts at 32
import math
from pen import *

MARKS = {
	'user-home': 'M8 5L11.5 8.5H10.5V11.5H9V9.5H7V11.5H5.5V8.5H4.5Z',
	'user-desktop': 'M4 6H12V10.5H4ZM5 7V9.5H11V7ZM6 11H10V12H6Z',
	'folder-documents': 'M5 5H11V12H5ZM6 6V7H10V6ZM6 8V9H10V8ZM6 10V11H9V10Z',
	'folder-download': 'M7 5H9V8H11.5L8 11.5L4.5 8H7Z',
	'folder-pictures': 'M4 6H12V12H4ZM5 7V10L7 8L9 10L10 9L11 10V7Z',
	'folder-music': 'M6 5.5L11 4.5V10A1.7 1.4 0 1 1 10 9V6.5L7 7V11A1.7 1.4 0 1 1 6 10Z',
	'folder-videos': 'M4 6H12V12H4ZM7 7V11L10 9Z',
	'folder-applications': 'M5 5H7.5V7.5H5ZM8.5 5H11V7.5H8.5ZM5 8.5H7.5V11H5ZM8.5 8.5H11V11H8.5Z',
}


def px(p, x, y, w=1, h=1, c='#000', a=1):
	p.rect(x, y, w, h, 0, c, more='' if a == 1 else 'opacity="%g"' % a)


def folder(name, mark=None):
	p = Pen(16)
	p.path('M1.5 6V3.5Q1.5 2.5 2.5 2.5H5.5L7 4.5H13.5Q14.5 4.5 14.5 5.5V6Z', p.lin('b3c7f3:0 7d9de2:1'), '#4a66b0')
	p.rect(.5, 5.5, 15, 8, 1, p.lin('d3e1fd:0 a5bff3:.4 6e94e2:1'), '#45629f')
	px(p, 1.5, 6, 13, 1, '#fff', .6)
	px(p, 1, 14, 14, 1, '#000', .25)
	if mark:
		p.path(mark, '#fff', more='opacity=".5" fill-rule="evenodd" transform="translate(0 1.5)"')
		p.path(mark, '#28438f', more='opacity=".85" fill-rule="evenodd" transform="translate(0 1)"')
	p.save('places/' + name)


def sheet(name, draw):
	p = Pen(16)
	px(p, 2, 15, 12, 1, '#000', .22)
	p.path('M2.5 .5H10L13.5 4V14.5H2.5Z', p.lin('ffffff:0 e9ebef:1'), '#7f8691')
	draw(p)
	p.path('M9.5 .5V4.5H13.5Z', p.lin('ffffff:0 c9ced6:1'), '#7f8691')
	p.save('mimetypes/' + name)


def text(p):
	for y, w in ((3, 5), (6, 8), (8, 8), (10, 8), (12, 5)):
		px(p, 4, y, w, 1, '#7d8aa3')


def image(p):
	px(p, 4, 6, 8, 7, '#4d5564')
	px(p, 5, 7, 6, 5, p.lin('5a78e0:0 ffc08a:1'))
	p.path('M5 12V10.5L7 8.5L9 10.5L10 9.5L11 10.5V12Z', '#1f6e49')


def sound(p):
	p.path('M6 6L11 5V11A1.8 1.5 0 1 1 10 9.8V7L7 7.6V12.2A1.8 1.5 0 1 1 6 11Z', p.lin('6f88ff:0 2440cc:1'))


def film(p):
	px(p, 4, 6, 8, 7, '#23262b')
	for x in (4.5, 7.5, 10.5):
		px(p, x, 6.5, 1, 1, '#fff'); px(p, x, 11.5, 1, 1, '#fff')
	p.path('M6.5 7.8V11.2L10 9.5Z', '#fff')


def parcel(p):
	p.path('M8 5.5L12 7.5V11.5L8 13.5L4 11.5V7.5Z', p.lin('e9c48f:0 a3702f:1'), '#6b451a')
	p.path('M4 7.5L8 9.5L12 7.5M8 9.5V13', stroke='#6b451a', w=.8)
	p.path('M6 6.5L10 8.5V11', stroke='#fff3d8', w=1)


def code(p):
	p.path('M6.5 5.5Q5.5 5.5 5.5 6.5V8L4.5 9L5.5 10V11.5Q5.5 12.5 6.5 12.5M9.5 5.5Q10.5 5.5 10.5 6.5V8L11.5 9L10.5 10V11.5Q10.5 12.5 9.5 12.5', stroke=BLUE, w=1.2)
	px(p, 4, 2, 4, 1, GREEN)
	px(p, 7.5, 7, 1, 1, RED); px(p, 7.5, 10, 1, 1.5, RED)


def trash(full):
	p = Pen(16)
	px(p, 4, 15, 8, 1, '#000', .3)
	if full:
		p.path('M3 4L4 1.5L6 2L7.5 .5L10 1L11.5 2L12.5 2.5L13 4V6H3Z', p.lin('ffffff:0 c3c9d3:1'), '#7d8591', .8)
		p.path('M6 2L7 4M10 1L9 3.5', stroke='#9aa1ad', w=.8)
	else:
		p.oval(8, 3, 5.5, 1.5, p.lin('17191c:0 5d646f:1'))
	p.path('M2.5 3.5L4 14Q8 15.5 12 14L13.5 3.5Q8 6 2.5 3.5Z', p.across('6b717c:0 f6f8fa:.25 a9b0bb:.6 5d646f:1'), '#3f454e')
	for x, y in ((5.5, 1), (8, 1.3), (10.5, 1)):
		p.path('M%g 6.5L%g 13' % (x, 8 + (x - 8) * .75), stroke='#3a3f47', w=1, more='opacity=".7"')
	if not full:
		p.oval(8, 3, 5.6, 1.7, 'none', '#4b515b')
		p.path('M3 3.5Q8 5.5 13 3.5', stroke='#fff', w=.8)
	p.save('places/user-trash' + ('-full' if full else ''))


def apps():
	p = Pen(16)	# files: the drawer, with who lives in it
	p.path('M4.5 9V4.5Q4.5 .5 8 .5T11.5 4.5V9Z', p.lin('8b6d61:0 4a3731:1'), '#1d1412')
	px(p, 6, 3, 1.5, 1.5, '#fff'); px(p, 9, 3, 1.5, 1.5, '#fff'); px(p, 6.5, 3.5, 1, 1); px(p, 9.5, 3.5, 1, 1)
	p.oval(11.3, 5, 1.6, 1.2, '#ff9db4', '#1d1412', .5)
	p.rect(2.5, 6.5, 11, 3, .5, '#5f7fe0', '#2f4aa6')
	p.rect(1.5, 8.5, 13, 6, 1, p.lin('f3f5f8:0 9aa2ae:1'), '#4d545f')
	px(p, 5, 11, 6, 2, '#3f454e'); px(p, 5, 11, 6, 1, '#fff')
	p.save('apps/system-file-manager')

	p = Pen(16)
	p.rect(1.5, 1.5, 11, 13, .5, p.lin('ffffff:0 e6e8ec:1'), '#7f8691')
	px(p, 1, 1, 12, 3, BLUE)
	for x in (3, 5, 7, 9, 11):
		px(p, x, 0, 1, 2, '#59606b')
	for y, w in ((6, 7), (8, 6), (10, 4)):
		px(p, 3, y, w, 1, '#7d8aa3')
	p.path('M6 13L7 10.5L13 4.5L15 6.5L9 12.5Z', p.lin('ff6b62:0 c41a1a:1', 0, 0, 1, 1), '#7c0a0c', .8)
	p.path('M6 13L7 10.5L8.7 12Z', '#e9b877', '#5e3b14', .6)
	p.save('apps/accessories-text-editor')

	p = Pen(16)
	p.rect(.5, 1.5, 15, 11, 1.5, p.lin('fbf7e9:0 b5ab92:1'), '#756d58')
	p.rect(2, 3, 12, 8, 1, '#0a2b1e')
	p.path('M4 5L6 7L4 9', stroke='#5dffab', w=1.2)
	px(p, 7, 8.5, 4, 1.2, '#5dffab')
	p.path('M5 13H11L12.5 15H3.5Z', '#a89e86', '#756d58', .6)
	p.save('apps/utilities-terminal')

	p = Pen(16)
	p.oval(7.5, 7.5, 7, 7, p.rad('7fc4ff:0 3b6bff:.5 1c319f:1', .4, .35, .7), '#14217e')
	p.path('M6 2L9.5 1.5L11 3.5L9 5L10 7L8 11L6.5 9L6 6.5L4 6L4.5 3.5ZM12 5L14 6.5L13.5 9L12 8ZM1.5 6L3 8L3.5 11L2 9.5Z', '#6cc95f')
	p.oval(6.5, 4, 4.5, 2.5, p.lin('fff/.7:0 fff/.05:1'))
	p.path('M8.5 7.5V14.5L10.3 13L11.5 15.5L13 14.8L11.9 12.5H14Z', '#15171a', '#fff', .9)
	p.save('apps/web-browser')

	p = Pen(16)
	p.rect(.5, 3.5, 15, 10, 1, p.lin('ffffff:0 dedace:1'), '#7f7b6e')
	for i in range(4):
		px(p, 2 + i * 4, 12, 2, 1, RED if i % 2 else BLUE)
	p.path('M1 4L8 9.5L15 4', stroke='#8d897c', w=1)
	p.oval(8, 9, 2.2, 2.2, p.rad('ff7a70:0 c41a1a:1'), '#7c0a0c', .6)
	px(p, 1, 14, 14, 1, '#000', .25)
	p.save('apps/internet-mail')

	p = Pen(16)
	p.rect(.5, 2.5, 15, 11, 1, p.lin('e0a566:0 a05f28:1'), '#4d2810')
	px(p, 1, 12, 14, 1.5, '#6b3a16')
	p.oval(6.7, 7.3, 5.2, 4.3, '#15161a')
	p.oval(6.7, 7.3, 3.5, 2.8, 'none', '#6d717b', .5)
	p.oval(6.7, 7.3, 1.8, 1.5, RED)
	p.path('M13.5 4V9L10.5 10.5', stroke='#f4f6f8', w=1.2)
	p.save('apps/multimedia-audio-player')

	p = Pen(16)
	p.rect(1.5, 6.5, 13, 8, .5, p.lin('4a4d55:0 141518:1'), '#000')
	p.path('M1.5 4.5L13.5 .8L14.2 3.3L2.2 6.8Z', '#1d1f23', '#000', .8)
	p.path('M4 3.9L5.8 5.6M7.5 2.8L9.3 4.5M11 1.8L12.8 3.5', stroke='#fff', w=1.5)
	for x in (3, 7, 11):
		p.path('M%g 9L%g 7H%gL%g 9Z' % (x, x + 1, x + 3, x + 2), '#fff')
	px(p, 3, 11, 5, 1, '#ff7a70'); px(p, 9, 11, 4, 1, '#b9bfc9')
	p.save('apps/multimedia-video-player')

	p = Pen(16)
	p.rect(.5, 1.5, 15, 13, .5, p.lin('ffe08a:0 a8701c:1'), '#5a360a')
	p.rect(2.5, 3.5, 11, 9, 0, p.lin('4a66d8:0 9a8fe6:.4 ffb98f:.8'), '#5a360a')
	p.path('M3 10L6 6L8 8.5L10 7L13 10V12H3Z', '#4a5096')
	px(p, 3, 10, 10, 2, '#1f6e49')
	px(p, 9.5, 5, 2, 2, '#fff3b0')
	p.save('apps/image-viewer')

	p = Pen(16)
	p.rect(2.5, .5, 11, 15, 1, p.lin('6b717c:0 24272c:1'), '#111215')
	px(p, 4, 2, 8, 3, '#cfdfc3'); px(p, 9, 3, 2, 1, '#1f2a1c')
	for r in range(4):
		for c in range(3):
			px(p, 4 + c * 3, 6 + r * 2.2, 2, 1.5, (BLUE if r < 3 else RED) if c == 2 else '#e6e9ee')
	p.save('apps/accessories-calculator')

	p = Pen(16)
	p.rect(1.5, 2.5, 13, 12, .5, p.lin('ffffff:0 e6e8ec:1'), '#6b717c')
	px(p, 1, 2, 14, 4, p.lin('2fd587:0 008a48:1'))
	px(p, 4, 0, 1, 4, '#4a505a'); px(p, 11, 0, 1, 4, '#4a505a')
	for r in range(3):
		for c in range(5):
			px(p, 3 + c * 2 + .5, 7.5 + r * 2.2, 1.2, 1.2, RED if (r, c) == (1, 2) else '#8b94a5')
	p.save('apps/office-calendar')

	p = Pen(16)
	p.rect(.5, .5, 15, 15, 1.5, p.lin('fbfcfd:0 b0b6c0:1'), '#4d545f')
	for i, (c, y) in enumerate(((RED, 4), (GREEN, 9), (BLUE, 3))):
		px(p, 3 + i * 4, 2, 2, 12, '#3a3f47')
		p.rect(2 + i * 4 + .5, y + .5, 3, 3, .5, c, '#23262b')
		px(p, 3 + i * 4, y + 1, 2, 1, '#fff', .7)
	p.save('apps/preferences-system')

	p = Pen(16)
	for x, y, c, e in ((5.5, .5, '#19cc78', '#00713b'), (2.5, 3.5, '#ff4a40', '#9c1212'), (8.5, 3.5, '#5a76ff', '#1c319f')):
		p.rect(x, y, 5, 5, .5, c, e)
		px(p, x + 1, y + 1, 3, 1, '#fff', .7)
	p.rect(.5, 7.5, 15, 7, .5, p.lin('eec68c:0 b07c3e:1'), '#54300f')
	px(p, 1, 9.5, 14, 1, '#7a4c1e'); px(p, 1, 12, 14, 1, '#7a4c1e')
	p.rect(1.5, 7.5, 2, 7, 0, '#d9a463', '#54300f', .7); p.rect(12.5, 7.5, 2, 7, 0, '#c08846', '#54300f', .7)
	p.save('apps/system-software-install')

	p = Pen(16)
	p.path('M1.5 7.5L8 6L14.5 7.5V13L8 15.5L1.5 13Z', p.lin('e6c28e:0 a3702f:1'), '#6b451a')
	p.path('M1.5 7.5L8 10L14.5 7.5L8 6Z', '#5e3f1c', '#6b451a', .7)
	p.path('M8 10V15.5', stroke='#6b451a', w=.8)
	p.path('M6.5 .5H9.5V4.5H12L8 9L4 4.5H6.5Z', p.lin('6df0b0:0 009a50:1'), '#00512b')
	p.save('apps/system-installer')

	p = Pen(16)
	p.path('M3 9.5H13L15.5 12.5V15H.5V12.5Z', p.lin('6b717c:0 17181b:.6'), '#0a0b0c')
	px(p, 6.5, 5, 2, 6, '#c9ced6')
	p.oval(7.5, 3.8, 3.3, 3.3, p.rad('ffa8a0:0 f23030:.5 9c0d10:1', .4, .3, .75), '#7c0508')
	px(p, 11, 11, 2, 1, '#2fe08a')
	p.save('apps/applications-games')

	p = Pen(16)
	p.rect(.5, 1.5, 15, 10, 1, p.lin('ffffff:0 b0b6c0:1'), '#4d545f')
	px(p, 2, 3, 12, 7, p.lin('1b2380:0 b06fe0:1'))
	p.arches(5.6, 3.6, 5.4)
	px(p, 6, 12, 4, 2, '#8d95a1')
	p.rect(3.5, 13.5, 9, 1.5, .5, '#e6e9ee', '#59606b')
	p.save('devices/computer')

	p = Pen(16)
	p.path(cog(), p.lin('ffffff:0 8d95a1:1'), '#3f454e')
	p.oval(8, 8, 2.7, 2.7, p.rad('8ea2ff:0 3b5bff:.6 1c319f:1', .4, .3, .8), '#14227a')
	p.save('mimetypes/application-x-executable')


def cog():
	d = ''
	for i in range(8):
		for r, o in ((5.2, -.27), (7.4, -.19), (7.4, .19), (5.2, .27)):
			a = (i + o) / 8 * math.tau
			d += '%s%.2f %.2f' % ('L' if d else 'M', 8 + r * math.cos(a), 8 + r * math.sin(a))
	return d + 'Z'


def rest():
	p = Pen(16)
	p.path('M3 2.5H13L15.5 10.5H.5Z', p.lin('ffffff:0 b9bfc9:1'), '#59606b')
	p.rect(.5, 10.5, 15, 4, .5, p.lin('6b717c:0 24272c:1'), '#1b1d21')
	px(p, 2, 12, 6, 1, '#111215'); px(p, 12, 12, 2, 1, '#2fe08a')
	p.save('devices/drive-harddisk')

	p = Pen(16)
	p.group('transform="rotate(-45 8 8)"')
	p.rect(11, 5.5, 5, 5, .3, p.lin('ffffff:0 9aa1ad:1'), '#4b515b')
	p.rect(-1, 4, 12, 8, 2, p.lin('8ea2ff:0 3b5bff:.5 1f37b8:1'), '#14227a')
	p.rect(2, 6.5, 5, 3, .5, '#fff')
	p.oval(9, 8, .9, .9, '#5dffa5')
	p.end()
	p.save('devices/drive-removable-media-usb')

	p = Pen(16)
	p.oval(8, 8, 7.5, 7.5, p.lin('ffffff:0 c3c9d1:1', 0, 0, 1, 1), '#6b717c', .9)
	for a, c in ((-110, 'ff8f8f'), (-85, 'ffe08a'), (-60, '8fd8ff'), (70, 'b9a0ff'), (95, '8fe8b0'), (120, 'ffb08f')):
		p.path('M8 8L%.1f %.1fA7 7 0 0 1 %.1f %.1fZ' % ring(8, 8, 7, a - 13, a + 13), '#' + c, more='opacity=".65"')
	p.oval(8, 8, 2.5, 2.5, '#f4f6f8', '#8a919d', .8)
	p.oval(8, 8, 1, 1, '#7d8591')
	p.save('devices/media-optical')

	p = Pen(16)
	p.oval(8, 8, 7.5, 7.5, p.rad('ffffff:0 9db9ec:.5 3f5fae:1', .4, .3, .8), '#1c2f6b')
	p.path('M1 6H15M1.5 11H14.5M8 .5Q3 8 8 15.5M8 .5Q13 8 8 15.5', stroke='#fff', w=.7, more='opacity=".8"')
	p.path('M4.5 5L11.5 6.5L7.5 12Z', stroke='#1c2f6b', w=1.2)
	for x, y, c in ((4.5, 5, RED), (11.5, 6.5, GREEN), (7.5, 12, BLUE)):
		p.oval(x, y, 1.8, 1.8, c, '#fff', .8)
	p.save('places/network-workgroup')

	p = Pen(16)
	p.path('M8 1.5L15 14.5H1Z', p.lin('ffe566:0 f5ad00:1'), '#8a5a00', 1.2)
	px(p, 7, 5, 2, 5, '#1b1d21'); px(p, 7, 11, 2, 2, '#1b1d21')
	p.save('status/dialog-warning')

	p = Pen(16)
	p.path('M5 .5H11L15.5 5V11L11 15.5H5L.5 11V5Z', p.lin('ff7268:0 e02424:.5 a80c10:1'), '#7c0508')
	p.path('M5.5 5.5L10.5 10.5M10.5 5.5L5.5 10.5', stroke='#fff', w=2)
	p.save('status/dialog-error')

	p = Pen(16)
	p.oval(8, 8, 7.5, 7.5, p.lin('8fb0ff:0 3b5bff:.5 2440cc:1'), '#14227a')
	p.path('M7 3H9V5H7ZM6 6.5H9V11H10V12.5H6V11H7V8H6Z', '#fff')
	p.save('status/dialog-information')


def mid():
	p = Pen(32)	# files
	p.ground(16, 29.5, 15, 2)
	p.path('M8 18V9Q8 1 16 1T24 9V18Z', p.rad('a07f73:0 6d544b:.5 4a3731:1', .4, .25, .8), '#1d1412', 1.3)
	p.path('M20.5 8.5Q24 6.5 26 8.5T23.5 12Q20 12.5 20.5 8.5Z', p.lin('ffc9d6:0 f07f9c:1'), '#1d1412', 1)
	p.path('M12 12Q16 15.5 21 13', stroke='#1d1412', w=1.2)
	for x, y in ((13, 8), (18.5, 7)):
		p.oval(x, y, 2.4, 2.4, '#e8eeff', '#120c0b', 1.1)
		p.oval(x + .3, y + .3, 1, 1, '#120c0b')
	p.path('M5.5 20V14.5H12L13 13H18L19 14.5H26.5V20Z', p.lin('b9cdff:0 4a6bd4:1'), '#2f4aa6')
	p.rect(2.5, 17.5, 27, 12, 1.5, p.lin('f3f5f8:0 b3bac5:.5 7c8490:1'), '#4d545f')
	px(p, 4, 18, 24, 1, '#fff')
	for x in (6, 21):
		p.rect(x + .5, 15.5, 4, 5, 1.5, '#6d544b', '#1d1412', .9)
		p.path('M%g 19.5V22M%g 19.5V22.5M%g 19.5V22' % (x + 1.3, x + 2.5, x + 3.7), stroke='#ffb3c5', w=1)
	px(p, 12, 20, 8, 3, '#fffdf2')
	p.rect(10.5, 24.5, 11, 2, .5, p.lin('ffffff:0 9aa2ae:1'), '#4d545f')
	p.save('apps/system-file-manager')

	p = Pen(32)	# calculator
	p.ground(16, 30, 13, 1.8)
	p.rect(4.5, 1.5, 23, 28, 2.5, p.lin('8b929e:0 3b4049:.5 24272c:1'), '#111215')
	p.rect(7, 4, 18, 6, 1, p.lin('b5c8ac:0 dcebd0:1'))
	for x in (17, 20, 23):
		px(p, x - 1, 5.5, 2, 3, '#1f2a1c')
	for r in range(4):
		for c in range(4):
			a, b = ('ffffff', 'b0b6c0') if c < 3 else ('8ea2ff', '2c48dc') if r < 3 else ('ff8f86', 'd41c1c')
			p.rect(7 + c * 4.7, 12 + r * 4.2, 3.9, 3, .6, p.lin('%s:0 %s:1' % (a, b)))
	p.save('apps/accessories-calculator')


def all():
	folder('folder')
	for n, m in MARKS.items():
		folder(n, m)
	for n, f in (('unknown', lambda p: None), ('text-x-generic', text), ('image-x-generic', image), ('audio-x-generic', sound), ('video-x-generic', film), ('package-x-generic', parcel), ('text-x-script', code)):
		sheet(n, f)
	for f in (lambda: trash(0), lambda: trash(1), apps, rest, mid):
		f()
