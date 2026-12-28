# Carbine, the Chamesle desktop

It behaves and looks like Mac OS X 10.6, with the Chamesle arches. Wayland, C, GPL-3.0-or-later, on Chamesle GNU/Noel.

## Behaviour
- Windows float. Title bar with three round buttons on the left: close, minimise, zoom.
- An app is not its windows. Closing the last window leaves the app running; Quit ends it.
- One menu bar on top, showing the menus of the app in front. The app's own name is its first menu: About, Hide, Hide others, Quit.
- One dock at the bottom, for apps: kept ones, running ones with a dot, a line, minimised windows, the trash. A program from Applications dragged there stays where it is dropped, the others make room; Keep in Dock in its menu does the same. The dock alone writes ~/.config/carbine/dock: others put +id or -id into dock.ask beside it and send a reload. Icons grow under the pointer and bounce while an app starts. A click brings all of an app's windows forward; an app without windows is asked to open one.
- Cmd (Super) does the shortcuts: C X V A Z S O N W Q H M F, Tab for apps, ` for the windows of an app, Space for the launcher. Other systems' programs get theirs translated: Ctrl for most, Ctrl+Shift in terminals.
- Halves: Ctrl+Cmd+Left and Right give the window in front its half of the screen, Ctrl+Cmd+Up all of it, Ctrl+Cmd+Down the size it had before the first. Also in the Window menu. Dragged to the left or right edge of the screen, it takes that half. Moving or resizing it by hand ends that. One that needs more than a half gets it, on its side.
- Nine desktops: Ctrl+Cmd+1 to 9 goes to one, three fingers left or right to the next or the last, with Shift the window in front is sent there, with its dialogs. What is dragged comes along. Choosing an app or a window goes to where it is; from the dock it comes here. The dock and the bar are the same on all.
- All windows spread out: F3, Ctrl+Up, three fingers up. Click one to choose it.
- Space in the file browser previews a file.

## Parts
| directory | what | runs as |
|---|---|---|
| swc/ wld/ | neuswc and neuwld, MIT, ours to patch | libraries, static |
| wm/ | compositor on neuswc: windows, title bars, focus, shortcuts, spread, Xwayland, the protocol's server | one process, starts the others |
| kit/ | the toolkit: window, menu, button, text field, list, dialog, icons, drawn with cairo and pango on shm | a C library |
| bar/ dock/ | layer-shell clients on kit | a process each |
| files/ | the file browser, on kit | app |
| settings/ | Settings: panes for desktop, dock, displays, input, sound, network, time, users, updates | app |
| install/ | the installer's window; `carbine -i` runs it alone, chamesle-install does the work | from the stick |
| proto/ | desk.xml, the private protocol | |

## Protocol, proto/desk.xml (wm owns the file)
- desk_app_v1, for apps: name the app, give its menus as a tree (title, id, shortcut, enabled, checked, separator), be told an item was chosen, be asked to quit, be asked to reopen with no windows.
- ~/.config/carbine/settings, lines "key value": written by settings, read by wm, bar, dock and lock at start and on desk_shell_v1's reload, which any program may send.
- desk_shell_v1, for bar, dock and lock: apps coming and going, their name, icon name, pid, window count, hidden and in front; minimised windows; the menus of the app in front; requests to activate, hide, quit, choose a menu item, restore a window, spread windows.
- An app that does not speak it is grouped by app_id (X11: class) and gets a plain menu: About, Hide, Quit, and Close, Minimise, Zoom under Window.

## Rules
- C, terse and classic, no narrating comments. One bmake Makefile at the top. clang.
- No GTK, no Qt, no wlroots. neuswc, wayland, xkbcommon, cairo, pango, libinput.
- The look is in LOOK.md: Snow Leopard, almost one to one, drawn by us. None of Apple's files, logos, fonts or names.
- Must run without a graphics card (pixman) as well as with one.

## Next, once kit is finished
- files/: file browser. The text editor is joey, in the terminal: text files open in it (a .desktop file with Terminal=true). No edit/.
- term/: Barrel (working name), a fork of the user's st in ~/src/st-boso: keep st.c, replace x.c by kit. Tabs (Cmd+T, Cmd+1 to 9), windows, menus Shell, Edit, View, Window, scrollback with the blue scroll bar, Cmd+F, text size, a warning before closing a tab where something runs. Until then foot.
