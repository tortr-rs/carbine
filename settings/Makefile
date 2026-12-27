PROG=	carbine-settings
SRCS=	main.c panes.c printers.c cups.c
.include "../kit/kit.mk"

${O}/test: test.c cups.c cups.h
	${CC} ${CFLAGS} -o ${.TARGET} test.c cups.c
test: ${O}/test
	${O}/test
.PHONY: test
