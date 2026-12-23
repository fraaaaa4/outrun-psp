// Reads the game's ROM files: from outrun.zip beside the program (or loose in its folder or in roms/), found by what they
// hold (CRC-32) and not by their names. After Cannonball's class of the same name, whose readers the engine uses.
#pragma once

#include <cstddef>

#include "stdint.hpp"

class RomLoader {
public:
    enum { NORMAL = 1, INTERLEAVE2 = 2, INTERLEAVE4 = 4 };

    uint8_t* rom;
    uint32_t length;
    bool loaded;

    RomLoader();
    ~RomLoader();
    void init(uint32_t);
    int load_crc32(const char* name, int offset, int length, uint32_t crc, uint8_t interleave = NORMAL, bool verbose = true);
    void set(const uint8_t* data, uint32_t size);  // a copy of what the program itself holds
    void unload();

    // Used by the translated 68000 code
    inline uint32_t read32(uint32_t* addr) {
        const uint32_t v = read32(*addr);
        *addr += 4;
        return v;
    }
    inline uint16_t read16(uint32_t* addr) {
        const uint16_t v = read16(*addr);
        *addr += 2;
        return v;
    }
    inline uint8_t read8(uint32_t* addr) { return rom[(*addr)++]; }
    inline uint32_t read32(uint32_t a) { return (rom[a] << 24) | (rom[a + 1] << 16) | (rom[a + 2] << 8) | rom[a + 3]; }
    inline uint16_t read16(uint32_t a) { return uint16_t((rom[a] << 8) | rom[a + 1]); }
    inline uint8_t read8(uint32_t a) { return rom[a]; }

    // Used by the translated Z80 code (the other byte order)
    inline uint16_t read16(uint16_t* addr) {
        const uint16_t v = uint16_t((rom[*addr + 1] << 8) | rom[*addr]);
        *addr = uint16_t(*addr + 2);
        return v;
    }
    inline uint8_t read8(uint16_t* addr) { return rom[(*addr)++]; }
    inline uint16_t read16(uint16_t a) { return uint16_t((rom[a + 1] << 8) | rom[a]); }
    inline uint8_t read8(uint16_t a) { return rom[a]; }
};

// The folder to look in, and what was not found (names, one a line), for a message.
void rom_folder(const char* path);
const char* rom_missing();
void rom_done();  // all read: the archive is let go
