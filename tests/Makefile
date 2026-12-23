# make: `play`, the whole game on a PC (needs g++ and zlib). make CHECK=1: `play-check`, with the sanitizers.
O := build/$(if $(CHECK),check,plain)
T := $(if $(CHECK),play-check,play)
,:= ,
FLAGS := -std=c++20 -g -w -fno-strict-aliasing -fwrapv -no-pie -fno-pie -I../src -Ifake $(if $(CHECK),-O1 -fsanitize=undefined$(,)address,-O2)
# (video memory's addresses, 0x04000000 and up, have to stay free: softge.cpp stands for them)
LINK := -no-pie -Wl,-Ttext-segment=0x08800000 $(if $(CHECK),-fsanitize=undefined$(,)address,)
SRC := $(shell find ../src -name '*.cpp' ! -path '*/psp/*')
OBJ := $(patsubst ../src/%.cpp,$O/%.o,$(SRC)) $O/softge.o $O/play.o
$T: $(OBJ)
	g++ $(LINK) -o $@ $(OBJ) -lz
$O/%.o: ../src/%.cpp
	@mkdir -p $(dir $@)
	g++ $(FLAGS) -MMD -c $< -o $@
$O/%.o: %.cpp
	@mkdir -p $(dir $@)
	g++ $(FLAGS) -MMD -c $< -o $@
clean:
	rm -rf build play play-check
-include $(shell find build -name '*.d' 2>/dev/null)
