TARGET = soccer
OBJS = main.o render.o
CFLAGS = -O2 -G0 -Wall -std=gnu99
LIBS = -lpspgum -lpspgu -lpspaudio -lpspctrl -lm
BUILD_PRX = 1
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Ari Soccer

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
