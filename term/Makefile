PROG=	barrel
SRCS=	barrel.c view.c box.c proc.c st.c
LDADD=	-lutil
.include "../kit/kit.mk"

# the parser, then tabs and windows in the compositor's memory backend
${O}/test: test.c st.c st.h
	${CC} ${CFLAGS} ${LDFLAGS} -o ${.TARGET} test.c st.c ${PLL} ${LDADD}
test: all ${O}/test
	${O}/test 5
	sh test.sh
# 50 MB of noise under the sanitizers
noise:
	${CC} ${CFLAGS} -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined \
	    -o ${O}/noise test.c st.c ${PLL} ${LDADD}
	${O}/noise 50
.PHONY: test noise
