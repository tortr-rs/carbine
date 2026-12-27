PROG=	carbine-lock
SRCS=	lock.c
.include "../kit/kit.mk"

# setuid root: nothing but the C library
all: ${O}/carbine-check
${O}/carbine-check: check.c
	${CC} -O2 -Wall -o ${.TARGET} check.c -lcrypt
