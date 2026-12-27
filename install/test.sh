#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# test.sh : the installer's window with stand-ins for the engine and for wifictl, in the compositor's memory
here=$(cd "$(dirname "$0")" && pwd) out=$(cd "$(dirname "$0")/../out" && pwd)
d=$(mktemp -d /tmp/install.XXXXXX) || exit 1
unset DISPLAY WAYLAND_DISPLAY SWC_SOCKET
export HOME=$d XDG_RUNTIME_DIR=$d SWC_HEADLESS=1024x768 CARBINE_DATA=$here/../kit/share STAND=$d CARBINE_INSTALLER=$here/stand-in
export CARBINE_INSTALL_LOG=$d/log CARBINE_NETSTATUS=$d/status CARBINE_WIFICTL=$d/wifictl LANG=C.UTF-8
bad=0 pid=
trap 'kill $pid 2>/dev/null; wait $pid 2>/dev/null; pkill -g $$ -f "$d" 2>/dev/null; rm -rf $d' EXIT
cat >$d/wifictl <<'FAKE'
#!/bin/sh
if [ "$1" = scan ]; then cat "$STAND/scan"; exit; fi
printf '%s\n' "$#" "$1" "$2" >"$STAND/asked"; cat >"$STAND/secret"
if [ "$(cat "$STAND/secret")" = 'right one' ]; then
	printf 'wlan0 wifi joined %s\n' "$2" >"$STAND/status"; printf 'online\twlan0\tx\n' >"$STAND/network"
else printf 'wlan0 wifi refused %s\n' "$2" >"$STAND/status"; fi
FAKE
chmod +x $d/wifictl

say() { for l; do echo "$l" | nc -NU $d/swc-test >/dev/null; sleep .03; done; }
tap() { for k; do say "key tap $k"; done; }
ok() { if eval "$2"; then echo "ok	$1"; else echo "NOT	$1"; grep '^install:' $d/err | tail -5; bad=1; fi; }
# until the window has said this, since the last time; 15 s at most
saw() {
	i=0
	until tail -n +$((seen + 1)) $d/err | grep -q "^install: $1"; do
		i=$((i + 1)); [ $i -gt 150 ] && return 1; sleep .1
	done
	seen=$(grep -n "^install: $1" $d/err | awk -F: -v s=$seen '$1 > s { print $1; exit }')
	sleep .65
}
page() { saw "page $1"; }
begin() {	# HOW DISKS NETWORK
	[ "$pid" ] && { kill $pid 2>/dev/null; wait $pid 2>/dev/null; }
	rm -f $d/answers $d/ran $d/restarted $d/stopped $d/log $d/asked $d/carbine-install.run $d/swc-test $d/status
	echo $1 >$d/how; printf "$2" >$d/disks; printf "$3" >$d/network; seen=0
	"$out/carbine" -i 2>$d/err & pid=$!
	saw disks; sleep .7
}
you() { tap a d a Return s e s Return s e s Return; sleep .2; tap space; sleep .5; tap p a r i s; sleep .2; tap Return; saw 'zone Europe/Paris'; sleep .4; }
hello() { begin "$@"; tap Return; page 2; }
erase() { tap Tab space; }
upto_ready() { tap Return; page 3; you; tap Return; page 4; tap Return; page 5; }
installer() { ps -ax -o pid= -o ppid= -o comm= | awk -v p=$pid '$2 == p && $3 == "carbine-install" { print $1 }'; }

one='ada0\t500107862016\tSamsung SSD 860\tWindows\n' on='online\tem0\t\n'

hello fine "$one" "$on"
ok 'online, the internet is skipped' '! grep -q "page 1" $d/err'
ok 'Windows is called by its name' 'grep -q "disk Windows is on" $d/err'
tap Return Return Return Return; page 3
ok 'Return pressed over and over goes one page on' '! grep -q "page [4-9]" $d/err'
you; tap Return; page 4; tap Return; page 5
ok 'the button names the disk' 'grep -q "button Erase Samsung SSD 860 and Install" $d/err'
tap Return Return; sleep .8
ok 'Return does not erase' '! grep -q "page 6" $d/err && [ ! -e $d/answers ]'
erase; page 6
ok 'the password is in no argument' '! ps -ax -o args= | grep -q "[p]assword=ses\|[ ]ses$"'
ok 'it is installed' 'page 7'
printf '%s\n' keyboard=us disk=ada0 fs=ufs zone=Europe/Paris name=ada user=ada password=ses host=chamesle desktop=full . >$d/want
ok 'the answers' 'cmp $d/want $d/answers'
ok 'and nowhere else' '! grep -q ses $d/err $d/log $d/carbine-install.run && [ -z "$(grep -rl password=ses $d | grep -v "answers$\|want$")" ]'
tap Return; sleep 1
ok 'Restart' '[ "$(cat $d/restarted)" = yes ]'

evil='$(touch '$d'/pwned)";'"'"'`id`\\n\377\376'
hello fine "ada0\t500107862016\t$evil$(printf '%0300d' 7)\tempty\nnda0\t256060514304\tB\t\n" "$on"
tap Return; sleep .8
ok 'of two disks none is chosen' '! grep -q "install: disk [EW]\|page 3" $d/err'
tap Down; upto_ready
ok 'a hostile name of a disk is only a name' 'grep -q "button Erase \$(touch" $d/err && [ ! -e $d/pwned ]'
ok 'and is cut' '[ $(grep "button Erase" $d/err | wc -c) -lt 100 ]'

begin fine "$one" 'offline\n'; tap Return; page 1; tap Return; sleep .8
ok 'offline it does not go on by itself' '! grep -q "page 2" $d/err'
tap Tab space; page 2; upto_ready; erase
ok 'without internet, no desktop' 'page 7 && grep -q "^desktop=none$" $d/answers'

ssid="-x\$(id)\"' "; hex=$(printf '%s\377' "$ssid" | od -An -v -tx1 | tr -d ' \n')
printf -- "-40 wpa2 - $hex\n-50 open - 410a42\n" >$d/scan
begin fine "$one" 'offline\n'; echo 'wlan0 wifi looking' >$d/status
tap Return; page 1; sleep .7; tap Down Return w r o n g space o n e Return
ok 'a wrong Wi-Fi password is told' 'saw "net .*did not take"'
tap r i g h t space o n e Return
ok 'the right one joins' 'saw "net This computer is online"'
printf '2\njoin\n%s\377\n' "$ssid" >$d/want
ok 'the name of the network arrives byte for byte' 'cmp $d/want $d/asked && [ "$(cat $d/secret)" = "right one" ]'

hello fine '' "$on"; tap Return; sleep .8
ok 'no disk: it stays there' '! grep -q "page 3" $d/err'
printf "$one" >$d/disks; tap Tab Tab space; tap space
ok 'and finds one that is put in' 'saw "disks 1"'

hello fine "$one" "$on"; tap Return; page 3
tap r o o t; ok 'a user name of the system' 'saw "wrong 1 The system uses"'
tap Return Return a Return b; ok 'two passwords' 'saw "wrong 3 The two"'

hello early "$one" "$on"; upto_ready; erase
ok 'an error before anything is erased' 'page 8 && ! grep -q "event erasing" $d/err'
echo fine >$d/how; tap Return; page 2; tap Return; page 3; tap s e s; tap Return s e s Return; page 4; tap Return; page 5; erase
ok 'trying again asks for the password again, and works' 'page 7 && grep -q "^password=ses$" $d/answers'

for how in late dies; do
	hello $how "$one" "$on"; upto_ready; erase
	ok "an error after erasing: $how" 'page 8 && grep -q "event erasing" $d/err'
done
hello mute "$one" "$on"; upto_ready; erase
ok 'the engine dies without a word' page\ 8
hello warn "$one" "$on"; upto_ready; erase
ok 'done, with something left to do' 'saw "event warn The desktop" && page 7'

printf 'wifi\tWi-Fi firmware\tWi-Fi will not work without it; a cable does.\tp\ngpu\tIntel graphics firmware\tThe screen works without it; 3D and video may not.\tq\nbluetooth\tBluetooth firmware\tBluetooth will not work without it.\tr\ncpu\tIntel’s corrections for the processor\tWithout them it keeps those in the computer’s own firmware.\ts\n' >$d/closed
begin fine "$one" "$on"; tap Return
ok 'closed software has a page of its own' page\ 9
tap Return; page 2; upto_ready; erase
ok 'not ticked, it is neither used nor installed' 'page 7 && ! grep -q "^closed" $d/answers && [ ! -e $d/used ]'
begin fine "$one" 'offline\n'; tap Return; page 9; tap space; [ -z "$SHOT" ] || say "shot $SHOT"; tap Return
ok 'ticked, the Wi-Fi firmware is used at once, before the internet is asked for' 'saw "closed wifi" && page 1 && saw "closed Wi-Fi firmware in use: 1" && [ "$(cat $d/used)" = wifi ]'
printf 'online\twlan0\tx\n' >$d/network; saw 'net This computer is online'; tap Return; page 2; upto_ready; erase
ok 'and goes on the disk, alone' 'page 7 && grep -q "^closed=wifi$" $d/answers'
rm -f $d/closed $d/used

hello wait "$one" "$on"; upto_ready; erase; page 6; sleep .5
say 'move 137 129' 'button click'; saw 'asks to leave'
tap Escape; sleep .5; ok 'Escape stays' '[ ! -e $d/stopped ]'
say 'move 137 129' 'button click'; saw 'asks to leave'
tap Tab Tab Tab space			# Restart, Text Installer, Console
wait $pid; r=$?; pid=
ok 'Cancel ends the engine, then us, with the way to go on' '[ $r = 11 ] && [ -e $d/stopped ]'

STAND_SLOW=10; export STAND_SLOW
hello fine "$one" "$on"; upto_ready; erase; saw 'event erasing'
say 'move 137 129' 'button click'
ok 'after erasing there is no leaving' 'saw "says Chamesle is being installed" && kill -0 $(cat $d/ran)'
old=$(installer); kill -9 $old; seen=$(wc -l <$d/err)
ok 'a window that dies comes back to the same run' 'page 6 && [ "$(installer)" != $old ] && kill -0 $(cat $d/ran)'
ok 'and sees it end' 'page 7'

# the stick has no drivers of Mesa's
for gpu in 0 1; do
	kill $pid; wait $pid 2>/dev/null; rm -f $d/carbine-install.run $d/swc-test; seen=0
	SWC_GPU=$gpu __EGL_VENDOR_LIBRARY_DIRS=/nonexistent LIBGL_DRIVERS_PATH=/nonexistent GBM_BACKENDS_PATH=/nonexistent \
	    "$out/carbine" -i 2>$d/err & pid=$!
	ok "without a driver for the card, SWC_GPU=$gpu" 'saw disks && tap Return && page 2'
done

CARBINE_INSTALLER=/nonexistent; seen=0
kill $pid; wait $pid 2>/dev/null; rm -f $d/carbine-install.run
"$out/carbine" -i 2>$d/err & pid=$!
ok 'no engine is told' 'saw broken'
exit $bad
