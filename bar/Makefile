PROG=	carbine-bar
PKGX=	dbus-1
SRCS=	media.c bar.c status.c about.c wifi.c wpa.c netrun.c
LDADD=	-lmixer -lutil
.include "../kit/kit.mk"

${O}/test: test.c wpa.c wpa.h netrun.c netrun.h media.c media.h ${K}/libkit.a
	${CC} ${CFLAGS} -o ${.TARGET} test.c wpa.c netrun.c media.c ${LIBS}
test: ${O}/test
	${O}/test
.PHONY: test
