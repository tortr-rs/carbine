PROG=	barrel
SRCS=	barrel.c view.c box.c proc.c st.c
LDADD=	-lutil
.include "../kit/kit.mk"

APPS=	${DESTDIR}${PREFIX}/share/applications
install: desktop
desktop: .PHONY
	mkdir -p ${APPS}
	install -m 644 org.chamesle.barrel.desktop ${APPS}/
