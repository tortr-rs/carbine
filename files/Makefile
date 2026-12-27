PROG=	carbine-files
SRCS=	main.c win.c job.c ops.c open.c panel.c thumb.c desktop.c
LDADD=	-lpthread
.include "../kit/kit.mk"

${O}/test: test.c ops.c ops.h ${K}/libkit.a
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} test.c ops.c ${LIBS}
test: ${O}/test
	${O}/test ${O}
.PHONY: test
