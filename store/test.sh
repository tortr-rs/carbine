#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# The store on the memory screen with a stand-in mag and doas.  sh test.sh ../out [directory for pictures]
cd "$(dirname "$0")/.."
O=$(cd store && cd ${1:-../out} && pwd)
export STAND=$(mktemp -d /tmp/store.XXXXXX) || exit
pics=${2:-$STAND}
trap 'rm -rf $STAND' EXIT
printf 'mpv 0.41\nlibfoo 1\n' >$STAND/list
mkdir -p $STAND/var/lib/mag/mpv
: >$STAND/var/lib/mag/mpv/explicit
export CARBINE_MAG=$PWD/store/stand-mag CARBINE_DOAS=$PWD/store/stand-doas MAG_ROOT=$STAND

run() {
	SIZE=1280x800 LOG=$STAND/head.log sh $HOME/obj-noel/de/anim/pic/head "$O/carbine $O/store/magazine"
}
# featured: install Firefox, open search, install what fails
run <<END || exit
wait 3
shot $pics/store-featured.png
click 898 162
wait 1
shot $pics/store-installing.png
wait 3
shot $pics/store-installed.png
click 800 80
wait 1
type broken
wait 1
shot $pics/store-search.png
click 898 122
wait 4
shot $pics/store-failed.png
key Return
END
grep -qx 'doas -n .*/stand-mag -y install firefox' $STAND/log &&
grep -qx 'doas -n .*/stand-mag -y install broken' $STAND/log || { echo 'store: install was not asked right'; cat $STAND/log; exit 1; }
: >$STAND/log
# Open runs what the package's .desktop file says
mkdir -p $STAND/share/applications
printf '[Desktop Entry]\nName=mpv\nExec=touch %s/opened\n' $STAND >$STAND/share/applications/mpv.desktop
# remove mpv: something needs it.  Remove firefox.  Installed and Updates.
run <<END || exit
wait 3
click 805 303
wait 2
click 892 303
wait 1
shot $pics/store-needed.png
key Return
wait 1
click 892 162
wait 1
shot $pics/store-ask.png
key Escape
wait 1
click 100 155
wait 2
shot $pics/store-page-installed.png
click 100 175
wait 2
shot $pics/store-page-updates.png
END
[ -e $STAND/opened ] || { echo 'store: Open ran nothing'; cat $STAND/log; exit 1; }
grep -q ' remove ' $STAND/log && { echo 'store: removed without a yes'; cat $STAND/log; exit 1; }
: >$STAND/askpass; : >$STAND/log
export CARBINE_TERMINAL=$PWD/store/stand-terminal
run <<END || exit
wait 3
click 898 251
wait 3
shot $pics/store-askpass.png
END
grep -q 'terminal .*doas .*/stand-mag -y install vlc' $STAND/log || { echo 'store: no terminal for the password'; cat $STAND/log; exit 1; }
echo 'store: ui ok'
