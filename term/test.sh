#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# types into barrel in the compositor's memory backend, and looks at what its shells were told
o=$(cd "$(dirname "$0")/../out" && pwd)
d=$(mktemp -d /tmp/barrel.XXXXXX) || exit 1
unset DISPLAY WAYLAND_DISPLAY SWC_SOCKET ENV
export HOME=$d XDG_RUNTIME_DIR=$d XDG_CONFIG_HOME=$d/config CARBINE_DATA=$o/../kit/share SWC_HEADLESS=1280x800 SHELL=/bin/sh
mkdir $d/sub
cd $d
$o/carbine $o/term/barrel >log 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null; wait $pid 2>/dev/null; rm -rf $d' EXIT
bad=0

say() { echo "$*" | nc -NU $d/swc-test; }
tap() {	# a+b: down in order, up in reverse
	up=
	for k in $(echo $1 | tr + ' '); do say key down $k; up="$k $up"; done
	for k in $up; do say key up $k; done
}
type() {	# words of lower case letters, and names of keys
	for w; do
		case $w in ?) say key tap $w;; [A-Z]*|slash|period|greater|space|minus) case $w in greater) tap Shift_L+period;; *) say key tap $w;; esac;;
		*) for c in $(echo $w | sed 's/./& /g'); do say key tap $c; done;; esac
	done
}
is() {
	sleep .6
	if [ "$2" = "$3" ]; then echo "ok	$1"; else echo "NOT	$1: \"$2\", not \"$3\""; bad=1; fi
}
titles() { say windows | grep -o '"[^"]*"' | tr -d '"' | tr '\n' ' '; }
wait_for() { i=0; while [ ! -s $1 ] && [ $i -lt 30 ]; do sleep .1; i=$((i + 1)); done; cat $1 2>/dev/null; }

sleep 3
{
type cd space sub Return pwd greater a Return
is 'types' "$(wait_for sub/a)" $d/sub
tap Super_L+t; sleep 1
type pwd greater b Return
is 'a new tab begins in the same directory' "$(wait_for sub/b)" $d/sub
type cd space period period Return
tap Super_L+1; sleep .5
type pwd greater c Return
is "Cmd+1 goes to the first" "$(wait_for sub/c)" $d/sub
tap Super_L+Shift_L+bracketright; sleep .5
type pwd greater e Return
is "Cmd+Shift+] goes to the next" "$(wait_for e)" $d
tap Super_L+t; sleep 1
type sleep space 9 9 Return; sleep 1
is "the title has the program" "$(titles)" "sleep — 80×22 "
tap Super_L+w; sleep .5
tap Escape
is "it asks before closing" "$(titles)" "sleep — 80×22 "
tap Super_L+w; sleep .5
tap Return; sleep .5
type pwd greater f Return
is "the tab is closed, the one before it is there" "$(wait_for f)" $d
type exit Return; sleep .5
type pwd greater g Return
is "exit closes a tab" "$(wait_for sub/g)" $d/sub
tap Super_L+n; sleep 1
is "a window" "$(titles | wc -w | tr -d " ")" 6
tap Super_L+Shift_L+w
is "and gone" "$(titles)" "sh — 80×24 "
} >out 2>&1
grep -E '^(ok|NOT)	' out
grep -q '^NOT' out && { cat log; exit 1; }
exit 0
