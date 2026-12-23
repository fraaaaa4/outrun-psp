# OutRun for the PSP (the engine: Cannonball). Needs pspdev (psp-g++).
TARGET  = outrun
SRC    := $(shell find src -name '*.cpp')
OBJS   := $(patsubst src/%.cpp,build/%.o,$(SRC))
CXX     = psp-g++
PSPSDK  = $(shell psp-config --pspsdk-path)
FLAGS   = -O2 -G0 -std=c++20 -fno-exceptions -fno-rtti -fno-math-errno -fsingle-precision-constant -fno-strict-aliasing -fwrapv \
          -Wall -Wno-psabi -Wno-unused-variable -Wno-unused-but-set-variable -Isrc -I$(PSPSDK)/include -D__PSP__ $(EXTRA)
LIBS    = -L$(PSPSDK)/lib -lpspgu -lpspge -lpspdisplay -lpspctrl -lpspdebug -lpspaudio -lpsppower -lm

EBOOT.PBP: build/$(TARGET).elf build/PARAM.SFO $(wildcard pbp/*.PNG)
	psp-strip -o build/stripped.elf build/$(TARGET).elf
	pack-pbp $@ build/PARAM.SFO $(or $(wildcard pbp/ICON0.PNG),NULL) NULL NULL $(or $(wildcard pbp/PIC1.PNG),NULL) NULL build/stripped.elf NULL
build/PARAM.SFO: Makefile
	@mkdir -p build
	mksfoex -d MEMSIZE=1 'OutRun' $@
build/$(TARGET).elf: $(OBJS)
	$(CXX) -o $@ $(OBJS) -Wl,-zmax-page-size=128 $(LIBS)
	psp-fixup-imports $@
# (the music chip's tables are made with doubles, once)
build/hwaudio/%.o: FLAGS += -fno-single-precision-constant
build/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(FLAGS) -MMD -c $< -o $@
clean:
	rm -rf build EBOOT.PBP
-include $(OBJS:.o=.d)
.DELETE_ON_ERROR:
