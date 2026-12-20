EE_BIN = cs_ps2.elf
EE_OBJS = main.o

EE_INCS = -I$(PS2DEV)/gsKit/include -I$(PS2SDK)/ee/include -I$(PS2SDK)/common/include -I.
EE_LDFLAGS = -L$(PS2DEV)/gsKit/lib -L$(PS2SDK)/ee/lib
EE_LIBS = -lgskit -ldmakit -lpad -lkernel -lm -lc
EE_CFLAGS = -O2 -Wall -Wextra -std=c99 -ffast-math -G0

all: $(EE_BIN)

clean:
	rm -f $(EE_BIN) $(EE_OBJS)

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
