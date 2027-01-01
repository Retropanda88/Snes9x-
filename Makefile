# Snes9x + SDL2 (Android / C4droid)
# Todos los .o y .d quedan dentro de obj/

CXX      ?= g++
TARGET    = snes9x_app
OBJDIR    = obj

DEFINES   = -DHAVE_STDINT_H -DBLARGG_NONPORTABLE -DZLIB \
            -DRIGHTSHIFT_IS_SAR -DCPU_SHUTDOWN -DCORRECT_VRAM_READS -DUSE_VM \
            -DSLOW_ONE_CYCLE=8 -DONE_CYCLE=6 -DTWO_CYCLES=12

INCLUDES  = -I. -Isrc/core -Isrc/port -Isrc/assets

CXXFLAGS  = -std=gnu++11 -O3 -fomit-frame-pointer $(INCLUDES) $(DEFINES) \
            -Wall -Wno-unused-parameter -Wno-sign-compare
LDLIBS    = -lSDL2 -lz -lm

SOURCES   = main.cpp $(wildcard src/port/*.cpp) \
            $(wildcard src/core/*.cpp) $(wildcard src/core/apu/*.cpp)
OBJECTS   = $(SOURCES:%.cpp=$(OBJDIR)/%.o)

all: $(TARGET)

$(TARGET): $(OBJECTS)
	@echo "Enlazando $@..."
	$(CXX) $(OBJECTS) -o $@ $(LDFLAGS) $(LDLIBS)

$(OBJDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

clean:
	rm -rf $(OBJDIR) $(TARGET)

.PHONY: all clean
