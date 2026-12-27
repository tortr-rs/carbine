# bmake; everything lands in out/
CC=	clang
O=	out
PREFIX?=	/usr/local
# our own swc and wld come before installed ones on the include path
CFLAGS=	-O2 -g
CFLAGS+=	-std=gnu2x -MD -MP -fvisibility=hidden -Wall -Wno-missing-braces -I${O}/proto
P=	pkgconf
WP=	${PREFIX}/share/wayland-protocols

.MAIN: all

# on kit, each with a Makefile of its own
.for d in kit bar dock find lock term settings files store edit
.if exists(${d}/Makefile)
PARTS+=	${d}
.endif
.endfor
all: ${PARTS} .WAIT ${O}/swc-launch ${O}/carbine

kit: .PHONY
	cd kit && ${MAKE}
${O}/kit/libkit.a:
	cd kit && ${MAKE}
.for d in ${PARTS:Nkit}
${d}: .PHONY kit
	cd ${.TARGET} && ${MAKE}
.endfor

find store: dock	# have its desktop.o

# not "install", which is the target below
installer: .PHONY kit bar	# has its netrun.o and wpa.o
	cd install && ${MAKE}
all: installer

# protocols: X-protocol.c, X-client-protocol.h, X-server-protocol.h
XML=	proto/desk.xml \
	swc/protocol/server-decoration.xml \
	swc/protocol/wlr-layer-shell-unstable-v1.xml \
	${WP}/stable/xdg-shell/xdg-shell.xml \
	${WP}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml \
	${WP}/unstable/xdg-output/xdg-output-unstable-v1.xml \
	${WP}/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml \
	${WP}/unstable/primary-selection/primary-selection-unstable-v1.xml \
	${WP}/staging/cursor-shape/cursor-shape-v1.xml \
	${WP}/stable/viewporter/viewporter.xml \
	${WP}/stable/tablet/tablet-v2.xml \
	${WP}/stable/linux-dmabuf/linux-dmabuf-v1.xml
WCFLAGS!=	${P} --cflags wayland-server
HDRS=
POBJ=
DIRS=	proto wld swc wm
.for d in ${DIRS}
_!=	mkdir -p ${O}/${d}
.endfor
.for x in ${XML}
${O}/proto/${x:T:R}-protocol.c: ${x}
	wayland-scanner private-code ${x} ${.TARGET}
${O}/proto/${x:T:R}-client-protocol.h: ${x}
	wayland-scanner client-header ${x} ${.TARGET}
${O}/proto/${x:T:R}-server-protocol.h: ${x}
	wayland-scanner server-header ${x} ${.TARGET}
${O}/proto/${x:T:R}.o: ${O}/proto/${x:T:R}-protocol.c
	${CC} ${CFLAGS} ${WCFLAGS} -c -o ${.TARGET} ${O}/proto/${.TARGET:T:R}-protocol.c
HDRS:=	${HDRS} ${O}/proto/${x:T:R}-client-protocol.h ${O}/proto/${x:T:R}-server-protocol.h
POBJ:=	${POBJ} ${O}/proto/${x:T:R}.o
.endfor

# wld and swc
FONT!=	${P} --cflags fontconfig freetype2 pixman-1 libdrm
WLD=	buffer buffered_surface color context font renderer surface pixman drm dumb
.for s in ${WLD}
${O}/wld/${s}.o: wld/${s}.c
	${CC} ${CFLAGS} ${FONT} -Wno-everything -iquote wld -c -o ${.TARGET} wld/${.TARGET:T:R}.c
WOBJ+=	${O}/wld/${s}.o
.endfor

${O}/libwld.a: ${WOBJ}
	rm -f ${.TARGET}; ar rcs ${.TARGET} ${.ALLSRC}

${O}/include/wld: 
	mkdir -p ${O}/include && ln -sfn ../../wld ${.TARGET}
${O}/convert_font: swc/cursor/convert_font.c
	${CC} -O -w -o ${.TARGET} swc/cursor/convert_font.c
${O}/cursor/cursor_data.h: ${O}/convert_font swc/cursor/cursor.pcf
	mkdir -p ${O}/cursor && ${O}/convert_font swc/cursor/cursor.pcf ${.TARGET}

SPKG=	wayland-server cairo libinput libudev xkbcommon pixman-1 libdrm gbm egl glesv2 xcb xcb-composite xcb-xfixes xcb-ewmh xcb-icccm
SCF!=	${P} --cflags ${SPKG}
SSRC!=	echo swc/libswc/*.c
.for s in ${SSRC}
${O}/swc/${s:T:R}.o: ${s} ${HDRS} ${O}/include/wld ${O}/cursor/cursor_data.h
	${CC} ${CFLAGS} -Iswc -Iswc/libswc -I${O}/include -I${O} ${SCF} -c -o ${.TARGET} swc/libswc/${.TARGET:T:R}.c
SOBJ+=	${O}/swc/${s:T:R}.o
.endfor
${O}/swc/protocol.o: swc/launch/protocol.c
	${CC} ${CFLAGS} -Iswc -c -o ${.TARGET} swc/launch/protocol.c

${O}/libswc.a: ${SOBJ} ${O}/swc/protocol.o ${POBJ}
	rm -f ${.TARGET}; ar rcs ${.TARGET} ${.ALLSRC}

LSRC=	swc/launch/launch.c swc/launch/protocol.c swc/launch/devmajor-freebsd.c
${O}/swc-launch: ${LSRC}
	${CC} ${CFLAGS} `${P} --cflags --libs libdrm` -Iswc -o ${.TARGET} ${LSRC}

# the window manager
WPKG=	${SPKG} fontconfig freetype2 cairo pangocairo librsvg-2.0 libjpeg xcursor
WCF!=	${P} --cflags ${WPKG}
WLIB!=	${P} --libs ${WPKG}
WSRC!=	echo wm/*.c
.for s in ${WSRC}
${O}/wm/${s:T:R}.o: ${s} ${HDRS}
	${CC} ${CFLAGS} -Iswc/libswc -Ikit ${WCF} -c -o ${.TARGET} wm/${.TARGET:T:R}.c
WMOBJ+=	${O}/wm/${s:T:R}.o
.endfor
${O}/carbine: ${WMOBJ} ${O}/libswc.a ${O}/libwld.a ${O}/kit/libkit.a
	${CC} -o ${.TARGET} ${WMOBJ} ${O}/libswc.a ${O}/libwld.a \
	    ${O}/kit/libkit.a ${WLIB} -lwayland-client -lwayland-cursor -lm

# for wm/test only: locks with a checker that is not setuid
${O}/locktest/carbine: ${O}/carbine wm/main.c
	mkdir -p ${O}/locktest
	${CC} ${CFLAGS} -DLOCK_TEST -Iswc/libswc -Ikit ${WCF} -c -o ${O}/locktest/main.o wm/main.c
	${CC} -o ${.TARGET} ${O}/locktest/main.o ${WMOBJ:N*/main.o} ${O}/libswc.a \
	    ${O}/libwld.a ${O}/kit/libkit.a ${WLIB} -lwayland-client -lwayland-cursor -lm

# for wm/test: a program that copies and pastes, badly if it must
${O}/clip: wm/aid/clip.c ${HDRS} ${POBJ}
	${CC} ${CFLAGS} ${WCF} -o ${.TARGET} wm/aid/clip.c ${O}/proto/xdg-shell.o \
	    ${O}/proto/xdg-decoration-unstable-v1.o ${O}/proto/idle-inhibit-unstable-v1.o \
	    ${O}/proto/primary-selection-unstable-v1.o ${WLIB} -lwayland-client

${O}/planetest: swc/planetest.c ${O}/libswc.a ${O}/libwld.a
	${CC} ${CFLAGS} -Iswc/libswc -I${O}/include ${WCF} -o ${.TARGET} swc/planetest.c \
	    ${O}/libswc.a ${O}/libwld.a ${WLIB} -lm

GPUTEST = linux-dmabuf-v1 viewporter xdg-shell
${O}/gputest: swc/gputest.c ${HDRS} ${GPUTEST:S,^,${O}/proto/,:S,$,.o,}
	${CC} ${CFLAGS} `${P} --cflags wayland-client libdrm gbm cairo` -o ${.TARGET} swc/gputest.c \
	    ${GPUTEST:S,^,${O}/proto/,:S,$,.o,} `${P} --libs wayland-client libdrm gbm cairo`

# in memory, with a few windows of kit's demo
test: all ${O}/locktest/carbine ${O}/planetest ${O}/gputest ${O}/clip
	${O}/planetest
	sh swc/test ${O}
	cd kit && ${MAKE} ../${O}/kit/conftest && ../${O}/kit/conftest
	sh wm/test ${O}
	sh wm/test-session
	cd bar && ${MAKE} test
	cd settings && ${MAKE} test
	cd term && ${MAKE} test
	cd files && ${MAKE} test
	cd store && ${MAKE} test
	cd install && ${MAKE} test

BIN=	${DESTDIR}${PREFIX}/bin
LIBEXEC=	${DESTDIR}${PREFIX}/libexec
DATA=	${DESTDIR}${PREFIX}/share/carbine
ICONS=	${DESTDIR}${PREFIX}/share/icons
APPS=	${DESTDIR}${PREFIX}/share/applications
install: all
	mkdir -p ${BIN} ${LIBEXEC} ${DATA}
	install -s ${O}/carbine ${O}/swc-launch ${BIN}
	install wm/carbine-session ${BIN}
	install -s ${O}/bar/carbine-bar ${O}/dock/carbine-dock ${O}/find/carbine-find ${LIBEXEC}
	install -s ${O}/lock/carbine-lock ${LIBEXEC}
	install -s -m 4555 ${O}/lock/carbine-check ${LIBEXEC}	# root's, or no locking
	install -s ${O}/install/carbine-install ${LIBEXEC}
	install -m 644 install/breeze.svg ${DATA}
	install -s ${O}/term/barrel ${O}/files/carbine-files ${O}/settings/carbine-settings ${BIN}
	install -s ${O}/store/magazine ${BIN}
	mkdir -p ${APPS}
	install -m 644 ${O}/store/magazine.desktop ${APPS}
	install -m 644 store/picks ${DATA}/store-picks
	install -m 644 term/org.chamesle.barrel.desktop files/carbine-files.desktop \
	    settings/carbine-settings.desktop ${APPS}
	cp -R kit/share/. ${DATA}
	cp art/mako/config ${DATA}/mako
	mkdir -p ${DATA}/wallpapers
	cp art/wallpaper/arches-2560x1600.png art/wallpaper/*.jpg art/wallpaper/CREDITS.md ${DATA}/wallpapers/
	mkdir -p ${DESTDIR}${PREFIX}/share/themes ${DESTDIR}${PREFIX}/etc/gtk-3.0
	cp -R art/gtk/Carbine ${DESTDIR}${PREFIX}/share/themes/
	cp art/gtk/settings.ini ${DESTDIR}${PREFIX}/etc/gtk-3.0/
	mkdir -p ${DESTDIR}${PREFIX}/etc/mpv
	cp art/mpv/mpv.conf ${DESTDIR}${PREFIX}/etc/mpv/
	mkdir -p ${DESTDIR}${PREFIX}/share/pixmaps
	install -m 644 art/icecat.png ${DESTDIR}${PREFIX}/share/pixmaps
	install -m 644 art/carbine-mimeapps.list ${APPS}
	mkdir -p ${DESTDIR}${PREFIX}/lib/firefox/defaults/pref	# it only acts in Carbine
	cp art/firefox/carbine.cfg art/firefox/carbine.css ${DESTDIR}${PREFIX}/lib/firefox/
	cp art/firefox/carbine-autoconfig.js ${DESTDIR}${PREFIX}/lib/firefox/defaults/pref/
	mkdir -p ${ICONS}
	cp -R art/icons/Carbine art/icons/Taupi ${ICONS}	# the others are the packages crystal-remix and oxygen-icons

clean:
	rm -rf ${O}

.for d in ${SOBJ} ${WMOBJ} ${WOBJ}
.sinclude "${d:R}.d"
.endfor
.PHONY: all test install clean
