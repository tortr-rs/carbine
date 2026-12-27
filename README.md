Carbine
=======

The desktop of [Chamesle GNU/Noel](https://chamesle.org): the future we were promised.

![Carbine with Firefox, Files and Barrel](art/shots/desktop.png)

A menu bar, a dock, windows that float, and programs made for each other. All of it is C, on Wayland, with one small
toolkit of its own. It runs on Noel, Chamesle's kernel.

    wm/ swc/ wld/   carbine, the compositor, on neuswc and neuwld: windows, shortcuts, screens, screenshots, X programs too
    bar/ dock/      the menu bar, with the menus of the program in front, and the dock
    find/           the launcher, Cmd+space: programs, files and sums
    files/          Files: icons or a list, search, the trash, sticks, and space to look into a file
    term/           Barrel, the terminal: st's engine, with tabs
    settings/       Settings: screens, sound, Wi-Fi, Bluetooth, printers, keyboard, wallpaper and the rest
    store/          Magazine: more programs, by mag
    lock/           the lock and login screen
    install/        the window of Chamesle's installer
    kit/            the toolkit: windows, menus, buttons, lists, text, drawn with cairo and pango
    art/            wallpapers, icons, and the look for GTK, Firefox and mpv

Getting it
----------

Chamesle's installer brings it. On a Chamesle with only the console:

    doas chamesle-desktop full       with everyday programs
    doas chamesle-desktop carbine    without

It is never in the way: a Chamesle without it takes any other desktop or window manager.

Building
--------

    bmake
    doas bmake install

With clang, on Chamesle. It wants the development files of wayland, wayland-protocols, xkbcommon, pixman, libdrm, mesa, libinput,
cairo, pango, librsvg and libjpeg. carbine-check, the one program that is setuid root, reads the password for the lock and
does nothing else.

    out/locktest/carbine             the tests run the compositor in memory, so they need no screen:
    sh wm/test                       windows, shortcuts, screens
    sh install/test.sh               the installer's window against a made-up machine; each part has its own

[wm/README](wm/README) has the shortcuts and the settings, [SPEC.md](SPEC.md) how the parts talk to each other, and
[LOOK.md](LOOK.md) every measure of the look.

![The installer, asking what you want on the computer](art/shots/installer.png)

Licence
-------

GPL 3 or later, in [LICENSE](LICENSE), Copyright (c) 2026 The Chamesle Project. Barrel's engine is st and the compositor's libraries are
neuswc and neuwld, all MIT, with their own notices in term/, swc/ and wld/; the icons are Crystal
Remix, LGPL. The wallpapers are public domain or CC0, [with their photographers](art/wallpaper/CREDITS.md).

Name and logo
-------------

The code is free to use, change and share under its licence. The Chamesle name, the layered C logo and Taupi
stand for the Chamesle Project: please give your own version its own name and logo.
