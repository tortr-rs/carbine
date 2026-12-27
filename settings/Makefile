PROG=	carbine-settings
SRCS=	main.c panes.c displays.c printers.c cups.c bluetooth.c bt.c
LDADD=	-lmixer
.include "../kit/kit.mk"

${O}/test: test.c cups.c cups.h bt.c bt.h
	${CC} ${CFLAGS} -o ${.TARGET} test.c cups.c bt.c
test: ${O}/test
	${O}/test
.PHONY: test
