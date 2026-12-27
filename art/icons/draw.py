# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# python3 draw.py: writes the theme, Carbine/, from the drawings here
import os, shutil
import apps, things, small
from pen import OUT

ALSO = {	# other names programs ask for
	'apps/system-file-manager': 'apps/file-manager',
	'apps/accessories-text-editor': 'apps/text-editor',
	'apps/utilities-terminal': 'apps/terminal apps/xterm apps/foot',
	'apps/web-browser': 'apps/internet-web-browser',
	'apps/internet-mail': 'apps/mail-client',
	'apps/multimedia-audio-player': 'apps/audio-player',
	'apps/multimedia-video-player': 'apps/video-player',
	'apps/accessories-calculator': 'apps/calculator',
	'apps/office-calendar': 'apps/x-office-calendar',
	'apps/preferences-system': 'apps/preferences-desktop',
	'apps/system-installer': 'apps/system-os-installer',
	'devices/computer': 'apps/help-about',
	'places/folder': 'places/inode-directory',
	'places/folder-videos': 'places/folder-video',
	'places/folder-download': 'places/folder-downloads',
	'places/network-workgroup': 'places/folder-remote places/network-server devices/network-wired',
	'mimetypes/unknown': 'mimetypes/application-x-generic mimetypes/application-octet-stream',
	'mimetypes/text-x-generic': 'mimetypes/text-plain mimetypes/x-office-document',
	'mimetypes/package-x-generic': 'mimetypes/application-x-archive',
	'mimetypes/text-x-script': 'mimetypes/text-x-source mimetypes/text-x-csrc mimetypes/text-html',
	'devices/drive-harddisk': 'devices/drive',
	'devices/drive-removable-media-usb': 'devices/drive-removable-media devices/media-flash',
	'devices/media-optical': 'devices/media-optical-cd devices/drive-optical',
	'status/dialog-error': 'status/process-stop',
}
KINDS = ('apps', 'Applications'), ('devices', 'Devices'), ('mimetypes', 'MimeTypes'), ('places', 'Places'), ('status', 'Status')
SIZES = ('16x16', 'Size=16\nType=Fixed'), ('32x32', 'Size=32\nType=Fixed'), ('scalable', 'Size=128\nMinSize=24\nMaxSize=512\nType=Scalable')

shutil.rmtree(OUT, ignore_errors=True)
for f in apps.ALL:
	f()
things.all()
small.all()
dirs = []
for size, spec in SIZES:
	for a, names in ALSO.items():
		for b in names.split():
			if os.path.exists('%s/%s/%s.svg' % (OUT, size, a)):
				os.symlink(os.path.relpath(a, os.path.dirname(b)) + '.svg', '%s/%s/%s.svg' % (OUT, size, b))
	dirs += [('%s/%s' % (size, k), c, spec) for k, c in KINDS if os.path.isdir('%s/%s/%s' % (OUT, size, k))]
with open(OUT + '/index.theme', 'w') as f:
	f.write('[Icon Theme]\nName=Carbine\nComment=Icons of Chamesle\nInherits=hicolor\nExample=folder\nDirectories=%s\n' % ','.join(d for d, c, s in dirs))
	for d, c, s in dirs:
		f.write('\n[%s]\nContext=%s\n%s\n' % (d, c, s))
big, little = ({os.path.relpath(os.path.join(r, x), OUT + '/' + s) for r, _, n in os.walk(OUT + '/' + s) for x in n} for s in ('scalable', '16x16'))
assert big == little, big ^ little
