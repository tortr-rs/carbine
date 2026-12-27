#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# demo in the compositor's memory backend, with bar and dock; compares what demo says
o=$(cd "$(dirname "$0")/../out" && pwd)
d=$(mktemp -d /tmp/kit.XXXXXX) || exit 1
unset DISPLAY WAYLAND_DISPLAY
export HOME=$d XDG_RUNTIME_DIR=$d CARBINE_DATA=$(cd "$(dirname "$0")" && pwd)/share SWC_HEADLESS=1280x800
cd $d
$o/carbine sh -c "sleep 1; exec $o/kit/demo" >log 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null; rm -rf $d' EXIT
sleep 4
while read -r w l; do
	sleep $w
	echo "$l" | nc -NU $d/swc-test | grep -v '^ok'
done <<E
0 move 300 143
0 button click
0.1 button click
0.3 key tap Return
0.3 key tap x
0.1 key tap Return
0.3 move 300 107
0 button click
0.3 key down Super_L
0 key tap k
0 key up Super_L
0.6 key tap Escape
0.3 move 20 12
0 button click
0.4 move 60 147
0 button click
0.8 key tap Return
E
sleep 1.5
grep -E "^(open|rename|sort|answer|bar:)" log >said; cat >want <<E
open Item 1
rename Item 1: x
sort 0
answer 1
bar: would restart
E
cmp -s said want || { diff want said; exit 1; }
echo "kit, bar: ok"
