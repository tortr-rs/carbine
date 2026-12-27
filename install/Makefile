PROG=	carbine-install
SRCS=	main.c engine.c rules.c
LDADD=	../out/bar/netrun.o ../out/bar/wpa.o
.include "../kit/kit.mk"

${O}/test: test.c rules.c rules.h
	${CC} ${CFLAGS} -o ${.TARGET} test.c rules.c ${PLL}
test: all ${O}/test
	${O}/test
	sh ./test.sh
.PHONY: test
