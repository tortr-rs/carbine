# the store's name is here and nowhere else
NAME=	Magazine
PROG=	magazine
SRCS=	main.c repo.c job.c ../dock/desktop.c
CFLAGS=	-O2 -g -DNAME='"${NAME}"'
.include "../kit/kit.mk"

all: ${O}/magazine.desktop
${O}/magazine.desktop: magazine.desktop.in Makefile
	sed 's/@NAME@/${NAME}/' magazine.desktop.in >${.TARGET}

${O}/test: test.c repo.c repo.h
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} test.c repo.c
test: all ${O}/test
	${O}/test picks
	sh test.sh ${O:H}
.PHONY: test
