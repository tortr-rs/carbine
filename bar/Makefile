PROG=	carbine-bar
SRCS=	bar.c status.c about.c wifi.c wpa.c
LDADD=	-lmixer -lutil
.include "../kit/kit.mk"

${O}/test: test.c wpa.c wpa.h
	${CC} ${CFLAGS} -o ${.TARGET} test.c wpa.c
test: ${O}/test
	${O}/test
.PHONY: test
