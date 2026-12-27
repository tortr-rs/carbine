# for programs on kit: set PROG and SRCS, include this
CC=	clang
PREFIX?=	/usr/local
DATADIR?=	${PREFIX}/share/carbine
O=	../out/${.CURDIR:T}
K=	../out/kit
CFLAGS?=	-O2 -g
CFLAGS+=	-std=gnu2x -MD -Wall -Wno-missing-braces -I../kit -I${K} -DDATADIR='"${DATADIR}"'
PKGS=	pangocairo librsvg-2.0 libjpeg xkbcommon wayland-client wayland-cursor ${PKGX}
PCF!=	mkdir -p ${O}; pkgconf --cflags ${PKGS}
PLL!=	pkgconf --libs ${PKGS}
CFLAGS+=	${PCF}
LIBS=	${K}/libkit.a ${PLL} -lm

.if defined(PROG)
all: ${O}/${PROG}
.MAIN: all

.for s in ${SRCS}
${O}/${s:R}.o: ${s}
	${CC} ${CFLAGS} -c -o ${.TARGET} ${s}
.endfor
${O}/${PROG}: ${SRCS:C/^/${O}\//:.c=.o} ${K}/libkit.a
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} ${SRCS:C/^/${O}\//:.c=.o} ${LIBS} ${LDADD}
install: all
	mkdir -p ${DESTDIR}${PREFIX}/bin
	install -m 755 ${O}/${PROG} ${DESTDIR}${PREFIX}/bin/
clean:
	rm -rf ${O}
.PHONY: all clean install
.for s in ${SRCS}
.dinclude "${O}/${s:R}.d"
.endfor
.endif
