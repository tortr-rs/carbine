#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# crystal.sh DIR : Crystal Remix in DIR also knows the desktop's programs that it has no name for
cd "$1" || exit
while read -r name is; do
	for f in */apps/$is.png; do
		[ -e "$f" ] || { echo "crystal.sh: no $is" >&2; exit 1; }
		ln -sf "$is.png" "${f%/*}/$name.png"
	done
done <<X
org.xfce.mousepad accessories-text-editor
org.xfce.ristretto gwenview
galculator accessories-calculator
claws-mail internet-mail
org.xfce.orage office-calendar
org.xfce.taskmanager utilities-system-monitor
foot utilities-terminal
X
