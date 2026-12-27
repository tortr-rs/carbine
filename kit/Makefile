.include "kit.mk"

SRCS=	wl.c draw.c look.c widget.c field.c list.c menu.c sheet.c clip.c app.c shell.c trash.c conf.c level.c
WP=	${PREFIX}/share/wayland-protocols
XML=	../proto/desk.xml:desk \
	wlr-layer-shell-unstable-v1.xml:wlr-layer-shell \
	${WP}/stable/xdg-shell/xdg-shell.xml:xdg-shell \
	${WP}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml:xdg-decoration \
	${WP}/unstable/primary-selection/primary-selection-unstable-v1.xml:primary-selection \
	${WP}/staging/cursor-shape/cursor-shape-v1.xml:cursor-shape \
	${WP}/stable/tablet/tablet-v2.xml:tablet

all: ${O}/libkit.a ${O}/hello ${O}/demo
.MAIN: all

.for x in ${XML}
${O}/${x:C/.*://}-client.h: ${x:C/:.*//}
	wayland-scanner client-header ${x:C/:.*//} ${.TARGET}
${O}/${x:C/.*://}-proto.o: ${x:C/:.*//}
	wayland-scanner private-code ${x:C/:.*//} ${.TARGET:.o=.c}
	${CC} ${CFLAGS} -c -o ${.TARGET} ${.TARGET:.o=.c}
HDRS+=	${O}/${x:C/.*://}-client.h
OBJS+=	${O}/${x:C/.*://}-proto.o
.endfor

.for s in ${SRCS}
${O}/${s:R}.o: ${s} ${HDRS}
	${CC} ${CFLAGS} -c -o ${.TARGET} ${s}
OBJS+=	${O}/${s:R}.o
.endfor

${O}/libkit.a: ${OBJS}
	rm -f ${.TARGET}; ar rcs ${.TARGET} ${OBJS}
.for p in hello demo
${O}/$p: $p.c ${O}/libkit.a
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} $p.c ${LIBS}
.endfor

${O}/test: test.c ${O}/libkit.a
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} test.c ${LIBS}
${O}/conftest: conftest.c conf.c kit.h
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} conftest.c conf.c ${PLL}
test: all ${O}/test ${O}/conftest
	${O}/conftest
	${O}/test
	sh test.sh
install:
	mkdir -p ${DESTDIR}${DATADIR}
	cp -R share/icons share/symbols ${DESTDIR}${DATADIR}/

clean:
	rm -rf ${O}
.PHONY: all clean install test
.for s in ${SRCS}
.dinclude "${O}/${s:R}.d"
.endfor
