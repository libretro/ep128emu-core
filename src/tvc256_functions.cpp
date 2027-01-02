// Derived from Sandor Vass TVC256++ firmware (MIT, LICENSE.tvc256),
// adapted by Zoltan Balogh, standalone f01a4c9a, then bounded for this emulator.
#include "tvc256_functions.hpp"
#include "tvc256_registers.hpp"
#include "tvcmem.hpp"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <type_traits>
#include <vector>
#define FASTRAMBASE (0xE8u<<14)
#define SLOWRAMBASE (0x68u<<14)
#define MAX(x,y) ((x)>(y)?(x):(y))
#define MIN(x,y) ((x)<(y)?(x):(y))
#ifdef __unused
#undef __unused
#endif
#define __unused
namespace TVC64 { namespace {
static thread_local Memory* mem=nullptr;
static thread_local bool fault=false;
static thread_local uint64_t budget=0;
static thread_local uint8_t registerScreenBaseAddr,registerBitmapBaseAddr,registerScreenColorBaseAddr,registerFunctionBitmapBase,screenTextPosX,screenTextPosY,screenTextColor,penColor,psram2,psram3;
static thread_local uint16_t screenMaxY;
static thread_local uint32_t functionBitmapBaseAddr;
static thread_local uint8_t bitmap_byte_masks[256];
bool valid(uint32_t a,size_t n){return a>=SLOWRAMBASE && a<= (0xF8u<<14) && n<=size_t((0xF8u<<14)-a);}
void charge(size_t n){if(n>budget){fault=true;throw Ep128Emu::Exception("TVC256 function operation budget exceeded");}budget-=n;}
uint8_t rd(uint32_t a){charge(1);if(!valid(a,1)){fault=true;return 0xff;}return mem->readRaw(a);}
void wr(uint32_t a,uint8_t v){charge(1);if(!valid(a,1)){fault=true;return;}mem->writeRaw(a,v);}
void fillBytes(uint32_t a,size_t n,uint8_t v){if(!valid(a,n)){fault=true;return;}charge(n);for(size_t i=0;i<n;i++)mem->writeRaw(a+uint32_t(i),v);}
void moveBytes(uint32_t dst,uint32_t src,size_t n){if(!valid(dst,n)||!valid(src,n)){fault=true;return;}charge(n);if(dst>src&&dst<src+n){for(size_t i=n;i>0;i--)mem->writeRaw(dst+uint32_t(i-1),mem->readRaw(src+uint32_t(i-1)));}else for(size_t i=0;i<n;i++)mem->writeRaw(dst+uint32_t(i),mem->readRaw(src+uint32_t(i)));}
template<class T>T loadLE(const uint8_t*p){typename std::make_unsigned<T>::type v=0;for(size_t i=0;i<sizeof(T);i++)v|=typename std::make_unsigned<T>::type(p[i])<<(8*i);return T(v);}
uint8_t clear_text_screen(__unused uint8_t* bufferStart) {
    (void) bufferStart;
/*    memset(&TVC_RAM[registerScreenBaseAddr * 0x0400], 0x20, 32*screenMaxY/8);
    memset(&TVC_RAM[registerScreenColorBaseAddr * 0x0400], screenTextColor, 32*screenMaxY/8);*/
    fillBytes(FASTRAMBASE + registerScreenBaseAddr      * 0x0400, 32*screenMaxY/8, 0x20);
    fillBytes(FASTRAMBASE + registerScreenColorBaseAddr * 0x0400, 32*screenMaxY/8, screenTextColor);
    screenTextPosX = 0;
    screenTextPosY = 0;
    return 0;
}




void setFunctionBitmapBaseAddr() {
    functionBitmapBaseAddr = (registerFunctionBitmapBase == 0xff) ?
            (registerBitmapBaseAddr & 0x03) * 0x8000 :
            (registerFunctionBitmapBase & 0x03) * 0x8000;
}

// Fills the bitmap screen area with the transparent pattern
uint8_t clear_bitmap_screen(__unused uint8_t* bufferStart) {
    setFunctionBitmapBaseAddr();
    //memset(&TVC_RAM[functionBitmapBaseAddr], 0x88, 128 * screenMaxY);
    fillBytes(FASTRAMBASE + functionBitmapBaseAddr, 128*screenMaxY, 0x88);
    return 0;
}

// Scrolls the text screen up by one line
uint8_t scrollScreenUp() {
    uint32_t screenBaseAddr = (registerScreenBaseAddr & 0x3F) * 0x0400;
    uint32_t sColorBaseAddr = (registerScreenColorBaseAddr & 0x3F) * 0x0400;
/*    memmove(&TVC_RAM[screenBaseAddr], &TVC_RAM[screenBaseAddr + 32], 32*(screenMaxY/8 - 1));
    memset(&TVC_RAM[screenBaseAddr + 32*(screenMaxY/8 - 1)], 0x20, 32);*/
    moveBytes(FASTRAMBASE + screenBaseAddr, FASTRAMBASE+screenBaseAddr+32, 32*(screenMaxY/8 - 1));
    fillBytes(FASTRAMBASE + screenBaseAddr + 32*(screenMaxY/8 - 1), 32, 0x20);
/*    memmove(&TVC_RAM[sColorBaseAddr], &TVC_RAM[sColorBaseAddr + 32], 32*(screenMaxY/8 - 1));
    memset(&TVC_RAM[sColorBaseAddr + 32*(screenMaxY/8 - 1)], screenTextColor, 32);*/
    moveBytes(FASTRAMBASE + sColorBaseAddr, FASTRAMBASE+sColorBaseAddr+32, 32*(screenMaxY/8 - 1));
    fillBytes(FASTRAMBASE + sColorBaseAddr + 32*(screenMaxY/8 - 1), 32, screenTextColor);

    return 0;
}

void print_char_scr_code(uint8_t ch) {
    uint32_t screenBaseAddr = (registerScreenBaseAddr & 0x3F) * 0x0400;
    uint32_t sColorBaseAddr = (registerScreenColorBaseAddr & 0x3F) * 0x0400;
    uint16_t pos = screenBaseAddr + screenTextPosY*32 + screenTextPosX;
    //TVC_RAM[pos] = ch;
    fillBytes(FASTRAMBASE + pos, 1, ch);
    //TVC_RAM[sColorBaseAddr + screenTextPosY*32 + screenTextPosX] = screenTextColor;
    fillBytes(FASTRAMBASE + sColorBaseAddr + screenTextPosY*32 + screenTextPosX, 1, screenTextColor);
    screenTextPosX++;
    if(screenTextPosX >= 32) {
        screenTextPosX = 0;
        screenTextPosY++;
        if(screenTextPosY >= (screenMaxY / 8)) {
            scrollScreenUp();
            screenTextPosY--;
        }
    }
}

// Prints a character as a screen code at the current text position and advances the cursor
uint8_t print_character_screen_code(uint8_t* bufferStart) {
    print_char_scr_code(*bufferStart);
    return 0;
};

void print_hex_digit(uint8_t digit) {
    uint8_t d;
    if(digit < 10) {
        d = (uint8_t)'0' + digit;
    } else {
        d = 1 + (digit - 10); // screen code for 'A' is 1
    }
    print_character_screen_code(&d);
}

uint8_t print_hex_byte(uint8_t* bufferStart) {
    uint8_t byte = *bufferStart;
    print_hex_digit((byte >> 4) & 0x0f);
    print_hex_digit(byte & 0x0f);
    return 0;
}

uint8_t print_hex_word(uint8_t* bufferStart) {
    uint16_t word = loadLE<uint16_t>(bufferStart);
    print_hex_digit((word >> 12) & 0x0f);
    print_hex_digit((word >> 8) & 0x0f);
    print_hex_digit((word >> 4) & 0x0f);
    print_hex_digit(word & 0x0f);
    return 0;
}

uint8_t print_string_screen_code(uint8_t* bufferStart) {
    // TODO: obey maxBufLen
    while(*bufferStart) {
        print_character_screen_code((uint8_t *)(bufferStart));
        bufferStart++;
    }
    return 0;
}

uint8_t accents[] =
        {0xf0, 0xfc, 0xe1, 0xf6, 0xf4, 0xe5, 0xf5, 0xee, 0xfb,  // small
         0xeb, 0xf1, 0xe2, 0xf9, 0xf7, 0xe3, 0xf8, 0xf3, 0xf2}; // capital
        // á,    é,    í,    ó,    ö,    ő,    ú,    ü,    ű
uint8_t print_string_ascii(uint8_t* bufferStart) {
    // TODO: obey maxBufLen
    uint8_t *str = bufferStart;
    while(*str) {
        if((*str >= 'A') && (*str <= (']') ) ) {
            print_char_scr_code(*str - 'A' + 1);
        } else if((*str >= 'a') && (*str <= 'z')) {
            print_char_scr_code(*str - 'a' + 0x81);
        } else if((*str >= 32) && (*str <= 64)) {
            print_char_scr_code(*str);
        } else if(*str == '_') {
            print_char_scr_code(0x52);
        } else if(*str == '^') {
            print_char_scr_code(0x1E);
        } else if(*str == '~') {
            print_char_scr_code(0x1F);
        } else if(*str == 0x0a) { // LF
            screenTextPosY++;
            if(screenTextPosY >= (screenMaxY/8)) {
                scrollScreenUp();
                screenTextPosY--;
            }
        } else if(*str == 0x0d) { // CR
            screenTextPosX = 0;
        } else if(*str == 0x04) {   // cursor right
            screenTextPosX++;
            if(screenTextPosX > 31) {
                screenTextPosX = 0;
                screenTextPosY++;
                if(screenTextPosY >= (screenMaxY / 8)) {
                    screenTextPosY--;
                    screenTextPosX = 31;
                }
            }
        } else if(*str == 0x13) {   // cursor left
            screenTextPosX--;
            if(screenTextPosX == 255) { // Assuming 255 is the maximum value for screenTextPosX
                screenTextPosX = 31;
                screenTextPosY--;
                if(screenTextPosY == 255) {
                    screenTextPosY=0;
                    screenTextPosX=0;
                }
            }
        } else if(*str == 0x05) {   // cursor up
            screenTextPosY--;
            if(screenTextPosY == 255) {
                screenTextPosY = 0;
            }
        } else if(*str == 0x18) {   // cursor down
            screenTextPosY++;
            if(screenTextPosY >= (screenMaxY/8)) {
                screenTextPosY--;
            }
        // } else if(*str == 0x0c) {   // clear screen
        //     clear_text_screen(NULL);
        } else if( ( (*str) >=0x90) && ( (*str) <= 0x98) ) {
            print_char_scr_code(accents[*str - 0x90]);
        } else if( ( (*str) >=0x80) && ( (*str) <= 0x88) ) {
            print_char_scr_code(accents[*str - 0x80 + 9] );
        } else if( ((*str) >= 0xa0 ) && (*str < 0xe0)) {
            print_char_scr_code(*str - 0xa0 + 0x40);
        } else if ( *str >= 0xf0 ) {
            screenTextColor = *str - 0xf0;
        } else {
            print_char_scr_code('?');
        }
        str++;
    }
    return 0;
}

uint8_t set_xy(uint8_t* bufferStart) {
    uint8_t x = bufferStart[0];
    uint8_t y = bufferStart[1];
    if(x!=255) {
        if(x>31) {
            x=31;
        }
        screenTextPosX = x;
    }
    if(y!=255) {
        if(y>29) {
            y=29;
        }
        screenTextPosY = y;
    }
    return 0;
}

uint8_t get_xy(uint8_t* buf) {
    buf[0] = screenTextPosX;
    buf[1] = screenTextPosY;
    return 0;
}

uint8_t set_text_color(uint8_t *color) {
    screenTextColor = *color & 0x0f;
    return 0;
}

uint8_t get_text_color(uint8_t *buf) {
    *buf = screenTextColor;
    return 0;
}


/**
 * Move <16k memory block within one block, overlapping source and target areas are allowed, routine handles it
 * properly.
 * INPUT:
 *   memory block (1): the 16k memory page within the memory must be moved. Can be a paged in slow ram block
 *   destination (2) : destination position, relative to page start, to where the block must be moved (<16k)
 *   source (2)      : source position, relative to page start, from where the block must be moved (<16k)
 *   length (2)      : lengh of memory area to be moved. source+length and destination+length must be less than 16384
 */
uint8_t memory_move_short(uint8_t *buf) {
    uint8_t memoryBlock = buf[0];
    uint16_t destination = loadLE<uint16_t>(&buf[1]);
    uint16_t source = loadLE<uint16_t>(&buf[3]);
    uint16_t length = loadLE<uint16_t>(&buf[5]);

    if((source==destination) || (length == 0))
        return 0;

    if(memoryBlock>0x11)
        return 1;

    if(((source + length) > 16384) || ((destination + length) > 16384)) {
        return 2;
    }
    if (memoryBlock < 0x10) memoryBlock += TVC256_FASTRAM_START_SEGMENT;
    else if (memoryBlock == 0x10) memoryBlock = TVC256_SLOWRAM_START_SEGMENT + psram2;
    else if (memoryBlock == 0x11) memoryBlock = TVC256_SLOWRAM_START_SEGMENT + psram3;
    //memmove(&TVC_RAM[memoryBlock * 16384 + destination], &TVC_RAM[memoryBlock * 16384 + source], length);
    moveBytes(memoryBlock * 0x4000 + destination, memoryBlock * 0x4000 + source, length);
    return 0;
}

/**
 * Move memory block within the full fast RAM area (256k), overlapping source and target areas are allowed,
 * routine handles it properly.
 * INPUT:
 *   destination (3) : destination position, to where the block must be moved (<256k)
 *   source (3)      : source position, from where the block must be moved (<256k)
 *   length (3)      : lengh of memory area to be moved. source+length and destination+length must be less than 256k
 */
uint8_t memory_move_full(uint8_t *buf) {
    uint32_t destination = loadLE<uint32_t>(&buf[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&buf[3]) & 0x00ffffff;
    uint32_t length = loadLE<uint32_t>(&buf[6]) & 0x00ffffff;
    if(((source + length) > 256*1024) || ((destination + length) > 256*1024)) {
        return 1;
    }
    destination += FASTRAMBASE;
    source      += FASTRAMBASE;
    //memmove(&TVC_RAM[destination], &TVC_RAM[source], length);
    moveBytes(destination, source, length);
    return 0;
}

/**
 * Move memory block within the full fast RAM area (256k), overlapping source and target areas are allowed,
 * routine handles it properly,
 * INPUT:
 *   destination (3) : destination position, to where the block must be moved (<256k)
 *   source (3)      : source position, from where the block must be moved (<256k)
 *   length (3)      : lengh of memory area to be moved. source+length and destination+length must be less than 256k
 */
uint8_t memory_move_chunks_full(uint8_t *buf) {
    uint32_t destination = loadLE<uint32_t>(&buf[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&buf[3]) & 0x00ffffff;
    uint32_t length = loadLE<uint32_t>(&buf[6]) & 0x00ffffff;
    if(((source + length) > 256*1024) || ((destination + length) > 256*1024)) {
        return 1;
    }
    // This function is never used.
    //memmove(&TVC_RAM[destination], &TVC_RAM[source], length);
    return 0;
}

/**
 * Move memory block from the slow (PSRAM, 8MB) area to the fast RAM (256k).
 * INPUT:
 *   destination (3) : destination position to where the block must be moved (<256k)
 *   source (3)      : source position with PSRAM, from where the block must be moved (<8M)
 *   length (3)      : lengh of memory area to be moved. source+length must be less than 8M,
 *                     destination+length must be less than 256k
 */

uint8_t memory_move_from_slow(uint8_t *buf) {
    uint32_t destination = loadLE<uint32_t>(&buf[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&buf[3]) & 0x00ffffff;
    uint32_t length = loadLE<uint32_t>(&buf[6]) & 0x00ffffff;
    if(((source + length) > REG_MEMORY_PSRAM_SIZE_IN_MB_DEFAULT*1024*1024) || ((destination + length) > 256*1024)) {
        return 1;
    }
    destination += FASTRAMBASE;
    source      += SLOWRAMBASE;
    //memcpy(&TVC_RAM[destination], &psram_array[source], length);
    moveBytes(destination, source, length);

    return 0;
}

/**
 * Move memory block to the slow (PSRAM, 8MB) area from the fast RAM (256k).
 * INPUT:
 *   destination (3) : destination position with PSRAM, to where the block must be moved (<8M)
 *   source (3)      : source position from where the block must be moved (<256k)
 *   length (3)      : lengh of memory area to be moved. destination+length must be less than 8M,
 *                     source+length must be less than 256k
 */
uint8_t memory_move_to_slow(uint8_t *buf) {
    uint32_t destination = loadLE<uint32_t>(&buf[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&buf[3]) & 0x00ffffff;
    uint32_t length = loadLE<uint32_t>(&buf[6]) & 0x00ffffff;
    if(((source + length) > 256*1024) || ((destination + length) > REG_MEMORY_PSRAM_SIZE_IN_MB_DEFAULT*1024*1024)) {
        return 1;
    }
    destination += SLOWRAMBASE;
    source      += FASTRAMBASE;
    //memcpy(&TVC_RAM[destination], &psram_array[source], length);
    moveBytes(destination, source, length);
    return 0;
}

uint8_t replace_pixel_color(uint8_t *bufStart) {
    uint32_t start_address = loadLE<uint32_t>(&bufStart[0]) & 0x00ffffff;
    uint32_t length = loadLE<uint32_t>(&bufStart[3]) & 0x00ffffff;
    uint8_t color_from = bufStart[6] & 0x0f;
    uint8_t color_to = bufStart[7] & 0x0f;
    if((start_address + length) > 256*1024) {
        return 1;
    }
    start_address += FASTRAMBASE;
    for(uint32_t i=0; i<length; i++) {
        uint8_t pixel = rd(start_address + i);
        if((pixel & 0x0f) == color_from) {
            pixel = (pixel & 0xf0) | color_to;
            wr(start_address + i, pixel);
        }
        if((pixel >> 4) == color_from) {
            pixel = (pixel & 0x0f) | (color_to << 4);
            wr(start_address + i, pixel);
        }
    }
    return 0;
}

/**
 * - gyakorlatilag minden másoló rutin blokkokat másol
 * - kell fastRam-fastRam és slowRam-fastRam másolás. Az első esetben mozgatás is kell, figyelve az irányra és overlap-ra
 * a) tudni kell folyamatos blokkból, darabokban lerakni
 *    pl#1 240x4 byte hosszúságú tömbből minden sor végére 4 byte -ot odabiggyeszteni, azaz 4byte másol, sourceAddr+=4, destAddr+=128, ismétel 240x
 * b) tudni kell daraboKAT másolni dabarokra
 *    pl#1: 4 byte -ot kimásolni, majd a forráscímet és a célcímet megnövelvel 128 byte -al ismét 4 byte -ot, ezt 240-szer
 *    pl#2: 128byte -ot kimásolni, majd a forrás és célcímet megnövelni 1024 -el ismét 128 byte -ot kimásolni, ezt 8-szor)
 * Ezeket tudni kell fastból és slow-ból
 * c) tudni kell blokkoKAT mozgatni
 *    pl#1: mozgatni 124 byte -ot egy soron belül, ahol a sourceAddr és a destAddr 4 byte-al tér el egymástól, 128-al novelni sAddr és dAddr -okat, ismételni 240x
 *    pl#2: mozgatni 128 byte-ot egy sorral följebb (lejjebb), ahol a sA és a dA 128byte-al tér el egymástól. 128-al növelni (csökkenteni) sA és dA -kat, ismételni 240x

 * Ezeket 5 fgv-nyel le lehet fedni (vagy trükközök egy extra flaggel, hogy hol van a source, ezt még kitalálom).
 */

/**
 * Given a continuous memory block. Move it to the destination in chunks, where the num of chunks and size of chunks
 * are defined in the parameters. After each chunk is moved, the destination address is incremented by the defined increment value.
 * Overlapping source and target areas - in fastRam - are allowed, routine handles it properly.
 * IN:
 *  destination (3) : destination position, to where the block must be moved (<256k)
 *  source (3)      : source position, from where the block must be moved. If bit 23 is set, source is in PSRAM (<8MB), otherwise in fast RAM (<256k)
 *  chunkSize(2)    : size of the chunk to be moved in each step, must be less than 65536
 *  count(2)        : number of chunks to be moved, must be less than 65536
 *  increment(2)    : increment to be added to destination addresses after each chunk is moved.
 * RETURN:
 *  0 if success, otherwise error code
 *  1: if any of the parameters are zero (chunkSize, count, increment must be non-zero)
 *  2: if the destination address with chunkSize and count is outside the limits
 *  3: if the source address with chunkSize and count is outside the limits
 */
uint8_t memory_move_chunks_from_block(uint8_t *bufStart) {
    uint32_t destination = loadLE<uint32_t>(&bufStart[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&bufStart[3]) & 0x00ffffff;
    uint16_t chunkSize = loadLE<uint16_t>(&bufStart[6]);
    uint16_t count = loadLE<uint16_t>(&bufStart[8]);
    uint16_t increment = loadLE<uint16_t>(&bufStart[10]);
    bool sourceInPSRAM = (source & 0x00800000) != 0;
    source &= 0x007fffff;
    if((chunkSize == 0) || (increment == 0) || (count == 0)) {
        return 1;
    }
    if(uint64_t(chunkSize) + uint64_t(increment)*(count-1) + destination > 256*1024) {
        return 2;
    }
    if(sourceInPSRAM) {
        if ((uint64_t(source) + uint64_t(chunkSize) * count) > REG_MEMORY_PSRAM_SIZE_IN_MB_DEFAULT*1024*1024) {
            return 3;
        }
    } else {
        if ( (uint64_t(source) + uint64_t(chunkSize) * count) > 256*1024) {
            return 3;
        }
    }

    destination += FASTRAMBASE;
    if(sourceInPSRAM) {
        // source is in PSRAM
        source += SLOWRAMBASE;

        for(int i=0; i<count; i++) {
            //memcpy(&TVC_RAM[destination], &psram_array[source], chunkSize);
            moveBytes(destination, source, chunkSize);
            destination += increment;
            source += chunkSize;
        }
    } else {
        // source is in fast RAM
        source += FASTRAMBASE;
        for(int i=0; i<count; i++) {
            //memmove(&TVC_RAM[destination], &TVC_RAM[source], chunkSize);
            moveBytes(destination, source, chunkSize);
            destination += increment;
            source += chunkSize;
        }
    }

    return 0;
}

/**
 * Given a number of blocks in source. Move them to the destination in blocks, where the number of blocks, size of blocks
 * are defined in the parameters. After each block is moved, the source and destination address is incremented by the defined
 * increment value.
 * Overlapping source and target areas - in fastRam - are allowed, routine handles it properly.
 * IN:
 *  destination (3) : destination position, to where the block must be moved (<256k)
 *  source (3)      : source position, from where the block must be moved. If bit 23 is set, source is in PSRAM (<8MB), otherwise in fast RAM (<256k)
 *  chunkSize(2)    : size of the chunk to be moved in each step, must be less than 65536
 *  count(2)        : number of chunks to be moved, must be less than 65536
 *  increment(2)    : increment to be added to source and destination addresses after each chunk is moved.
 */
uint8_t memory_move_chunks(uint32_t destination,
                           uint32_t source,
                           uint16_t chunkSize,
                           uint16_t count,
                           uint16_t incrementDestination,
                           uint16_t incrementSource) {
    bool sourceInPSRAM = (source & 0x00800000) != 0;
    source &= 0x007fffff;
    if((chunkSize == 0) || ((incrementSource == 0) && (incrementDestination == 0)) || (count == 0)) {
        return 1;
    }
    if(uint64_t(destination) + chunkSize + uint64_t(count-1)*incrementDestination > 256*1024) {
        return 2;
    }
    if(sourceInPSRAM && ((uint64_t(source) + chunkSize + uint64_t(count-1)*incrementSource) > REG_MEMORY_PSRAM_SIZE_IN_MB_DEFAULT*1024*1024)) {
        return 3;
    }
    if(!sourceInPSRAM && ((uint64_t(source) + chunkSize + uint64_t(count-1)*incrementSource) > 256*1024)) {
        return 3;
    }

    destination += FASTRAMBASE;
    if(sourceInPSRAM) {
        // source is in PSRAM
        source += SLOWRAMBASE;
        for(uint16_t i=0; i<count; i++) {
            //memcpy(&TVC_RAM[destination], &psram_array[source], chunkSize);
            moveBytes(destination, source, chunkSize);
            destination += incrementDestination;
            source += incrementSource;
        }
    } else {
        // source is in fast RAM
        source += FASTRAMBASE;
        if((destination < source + chunkSize + (count - 1) * incrementDestination) && (destination > source)) {
            // destination is within the source blocks, copy backwards to handle overlap
            destination += (count - 1) * incrementDestination;
            source += (count - 1) * incrementSource;
            for(int i=count-1; i>=0; i--) {
                //memmove(&TVC_RAM[destination], &TVC_RAM[source], chunkSize);
                moveBytes(destination, source, chunkSize);
                destination -= incrementDestination;
                source -= incrementSource;
            }
        } else {
            for(uint16_t i=0; i<count; i++) {
                //memmove(&TVC_RAM[destination], &TVC_RAM[source], chunkSize);
                moveBytes(destination, source, chunkSize);
                destination += incrementDestination;
                source += incrementSource;
            }
        }
    }
    return 0;
}

uint8_t memory_move_chunks_1increment(uint8_t *bufStart) {
    uint32_t destination = loadLE<uint32_t>(&bufStart[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&bufStart[3]) & 0x00ffffff;
    uint16_t chunkSize = loadLE<uint16_t>(&bufStart[6]);
    uint16_t count = loadLE<uint16_t>(&bufStart[8]);
    uint16_t increment = loadLE<uint16_t>(&bufStart[10]);
    return memory_move_chunks(destination, source, chunkSize, count, increment, increment);
}

uint8_t memory_move_chunks_2increments(uint8_t *bufStart) {
    uint32_t destination = loadLE<uint32_t>(&bufStart[0]) & 0x00ffffff;
    uint32_t source = loadLE<uint32_t>(&bufStart[3]) & 0x00ffffff;
    uint16_t chunkSize = loadLE<uint16_t>(&bufStart[6]);
    uint16_t count = loadLE<uint16_t>(&bufStart[8]);
    uint16_t incrementDestination = loadLE<uint16_t>(&bufStart[10]);
    uint16_t incrementSource = loadLE<uint16_t>(&bufStart[12]);
    return memory_move_chunks(destination, source, chunkSize, count, incrementDestination, incrementSource);
}

uint8_t reverse8BitOrder(uint8_t b) {
    b = (b & 0xF0) >> 4 | (b & 0x0F) << 4;
    b = (b & 0xCC) >> 2 | (b & 0x33) << 2;
    b = (b & 0xAA) >> 1 | (b & 0x55) << 1;
    return b;
}

uint8_t reverseNibbles(uint8_t b) {
    b = (b & 0xF0) >> 4 | (b & 0x0F) << 4;
    return b;
}

/**
 * Mirrors sprite phases vertically or horizontally
 * INPUT:
 *   phase_address (3): the sprite's phase address in fastRAM
 *   phase_count (1) : how many continous phases to flip
 *   color_mode (1) : the mode of the phase: 0: 2c, non-0: 16c
 *   flip_mode (1) : 0: horizontal, non-0: vertical
 */
uint8_t mirror_sprite_phase(uint8_t *bufStart) {
    uint32_t phase_address = loadLE<uint32_t>(&bufStart[0]) & 0x000fffff;
    uint8_t phase_count = bufStart[3];
    uint8_t color_mode = bufStart[4];
    uint8_t flip_mode = bufStart[5];
    if(phase_count == 0)
        return 0;

    if((phase_address + (uint16_t)phase_count * (color_mode?256:64) - (color_mode?3:0)) > 256*1024) {
        return 1;
    }

    phase_address += FASTRAMBASE;
    if (color_mode == 0) {
        // 2c sprite phase
        if(flip_mode == 0) {
            // horizontal flip
            for(int i=0; i<phase_count; i++) {
                for(int j=0; j<21; j++) {
                    uint32_t baseAddress = phase_address + i*64 + j*3;
                    uint8_t leftByte = reverse8BitOrder(rd(baseAddress + 2));
                    uint8_t rightByte = reverse8BitOrder(rd(baseAddress));
                    wr(baseAddress + 1, reverse8BitOrder(rd(baseAddress + 1)));
                    wr(baseAddress, leftByte);
                    wr(baseAddress+2, rightByte);
                }
            }
        } else {
            // vertical flip
            for(int i=0; i<phase_count; i++) {
                for(int j=0; j<10; j++) {
                    uint32_t topAddress = phase_address + i*64 + j*3;
                    uint32_t bottomAddress = phase_address + i*64 + (20-j)*3;
                    //uint32_t topLine = loadLE<uint32_t>(&TVC_RAM[topAddress]) & 0x00ffffff;
                    //uint32_t bottomLine = loadLE<uint32_t>(&TVC_RAM[bottomAddress]) & 0x00ffffff;
                    //loadLE<uint32_t>(&TVC_RAM[topAddress]) = ((loadLE<uint32_t>(&TVC_RAM[topAddress])) & 0xff000000 ) | bottomLine;
                    //loadLE<uint32_t>(&TVC_RAM[bottomAddress]) = ((loadLE<uint32_t>(&TVC_RAM[bottomAddress])) & 0xff000000 ) | topLine;
                    uint8_t topLine;
                    uint8_t botLine;
                    for (int k=0; k<3; k++) {
                      topLine = rd(topAddress + k);
                      botLine = rd(bottomAddress + k);
                      wr(topAddress + k, botLine);
                      wr(bottomAddress + k, topLine);
                    }
                }
            }
        }
    } else {
        // 16c sprite phase
        if(flip_mode == 0) {
            // horizontal flip
            for(int i=0; i<phase_count; i++) {
                for(int j=0; j<21; j++) {
                    uint32_t baseAddress = phase_address + i*256 + j*12;
                    for(int k = 0; k<6; k++) {
                        uint8_t leftByte = reverseNibbles(rd(baseAddress + (11-k)));
                        uint8_t rightByte = reverseNibbles(rd(baseAddress + k));
                        wr(baseAddress + k, leftByte);
                        wr(baseAddress + (11-k),rightByte);
                    }
                }
            }
        } else {
            // vertical flip
            for(int i=0; i<phase_count; i++) {
                for(int j=0; j<10; j++) {
                    uint32_t topAddress = phase_address + i*256 + j*12;
                    uint32_t bottomAddress = phase_address + i*256 + (20-j)*12;
                    for(int k=0; k<12; k++) {
                        uint8_t temp = rd(topAddress + k);
                        wr(topAddress + k, rd(bottomAddress + k));
                        wr(bottomAddress + k, temp);
                    }
                }
            }
        }
    }
    return 0;
}



uint8_t set_pen_color(uint8_t *color) {
    penColor = *color & 0x0f;
    return 0;
}

uint8_t get_pen_color(uint8_t *color) {
    *color = penColor;
    return 0;
}

void set_dotc_impl(uint8_t x, uint8_t y, uint8_t color) {
    // draw pixel at (x, y) with the given color
    uint32_t offset = functionBitmapBaseAddr + y * 128 + (x >> 1);
    offset += FASTRAMBASE;
    if(x & 1) {
        // odd pixel, color is in lower 4 bits
        //TVC_RAM[offset] = (TVC_RAM[offset] & 0xf0) | color;
        wr(offset, (rd(offset) & 0xf0) | color);
    } else {
        // even pixel, color is in higher 4 bits
        //TVC_RAM[offset] = (TVC_RAM[offset] & 0x0f) | (color << 4);
        wr(offset, (rd(offset) & 0x0f) | (color << 4));
    }
}



uint8_t set_dot_color(uint8_t *bufStart) {
    uint8_t x = bufStart[0];
    uint8_t y = bufStart[1];
    if(y>=screenMaxY) {
        return 1;
    }

    setFunctionBitmapBaseAddr();

    set_dotc_impl(x, y, penColor);
    return 0;
}

uint8_t get_dot_color_impl(uint8_t x, uint8_t y) {
    uint32_t offset = functionBitmapBaseAddr + y * 128 + (x >> 1);
    offset += FASTRAMBASE;
    uint8_t retVal = 0;
    if(x & 1) {
        // odd pixel, color is in lower 4 bits
        retVal = rd(offset) & 0x0f;
    } else {
        // even pixel, color is in higher 4 bits
        retVal = (rd(offset) >> 4) & 0x0f;
    }
    return retVal;
}

uint8_t get_dot_color(uint8_t *bufStart) {
    uint8_t x = bufStart[0];
    uint8_t y = bufStart[1];
    if(y>=screenMaxY) {
        return 1;
    }
    setFunctionBitmapBaseAddr();

    bufStart[0] = get_dot_color_impl(x, y);
    return 0;
}

void draw_line_impl(int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint8_t color) {
    // Bresenham's line algorithm
    int dx = abs(x2 - x1);
    int dy = abs(y2 - y1);
    int sx = (x1 < x2) ? 1 : -1;
    int sy = (y1 < y2) ? 1 : -1;
    int err = dx - dy;

    while (true) {
        // draw pixel at (x1, y1) with the given color
        if((x1>=0) && (x1<256) && (y1>=0) && (y1<screenMaxY)) {
            set_dotc_impl(x1, y1, color);
        }

        if ((x1 == x2) && (y1 == y2))
            break;

        int err2 = err * 2;
        if (err2 > -dy) {
            err -= dy;
            x1 += sx;
        }
        if (err2 < dx) {
            err += dx;
            y1 += sy;
        }
    }
}


void draw_horizontal_line_impl(int16_t x1, int16_t x2, int16_t y, uint8_t color) {
    if(y<0||y>=screenMaxY||x2<0||x1>255)return; x1=MAX(x1,0);x2=MIN(x2,255);if(x1>x2)return;
    if(x1 % 2) {
        set_dotc_impl(x1, y, color);
        x1++;
    }
    if((x2 % 2) == 0) {
        set_dotc_impl(x2, y, color);
        x2--;
    }
    if(x2>x1) {
/*        memset(&TVC_RAM[functionBitmapBaseAddr + y * 128 + (x1 >> 1)], (color<<4) + color, (x2-x1 + 1) >> 1);*/
    fillBytes(FASTRAMBASE + functionBitmapBaseAddr + y * 128 + (x1 >> 1), (x2-x1 + 1) >> 1, (color<<4) + color);
    }
}

uint8_t draw_line(uint8_t *bufStart) {
    int16_t x1 = loadLE<int16_t>(&bufStart[0]);
    int16_t y1 = loadLE<int16_t>(&bufStart[2]);
    int16_t x2 = loadLE<int16_t>(&bufStart[4]);
    int16_t y2 = loadLE<int16_t>(&bufStart[6]);

    setFunctionBitmapBaseAddr();

    draw_line_impl(x1, y1, x2, y2, penColor);

    return 0;
}

uint8_t draw_rectangle(uint8_t *bufStart) {
    int16_t x = loadLE<int16_t>(&bufStart[0]);
    int16_t y = loadLE<int16_t>(&bufStart[2]);
    uint8_t w = bufStart[4];
    uint8_t h = bufStart[5];

    setFunctionBitmapBaseAddr();

    if((y>=0) && (y<screenMaxY)) {
        draw_horizontal_line_impl(MAX(0, x), MIN(x+w, 255), y, penColor);
    }
    draw_line_impl(x+w, y, x+w, y+h, penColor);
    if(((y+h)>=0) && ((y+h)<screenMaxY)) {
        draw_horizontal_line_impl(MAX(0, x), MIN(x+w, 255), y+h, penColor);
    }
    draw_line_impl(x, y+h, x, y, penColor);

    return 0;
}

void fix_rect_params(uint8_t *bufStart, int16_t *x, int16_t *y, uint8_t *w, uint8_t *h) {
    *x = loadLE<int16_t>(&bufStart[0]);
    *y = loadLE<int16_t>(&bufStart[2]);
    *w = bufStart[4];
    *h = bufStart[5];

    if( (*x < -255) || (*y < -255) ||
        (*x > 255)  || (*y > screenMaxY) ||
        (*w == 0) || (*h == 0)) {
            *x = 0;
            *y = 0;
            *w = 0;
            *h = 0;
            return;
    }

    if(*x<0) {
        *w = uint8_t(MAX(0,int(*w)+*x));
        *x = 0;
    }

    if(*x + *w > 255)
        *w = 255 - *x;

    if(*y<0) {
        *h = uint8_t(MAX(0,int(*h)+*y));
        *y = 0;
    }

    if(*y + *h >= screenMaxY)
        *h = uint8_t(MAX(0,int(screenMaxY) - *y - 1));
}

uint8_t fill_rectangle(uint8_t *bufStart) {
    int16_t x, y;
    uint8_t w, h;

    fix_rect_params(bufStart, &x, &y, &w, &h);

    setFunctionBitmapBaseAddr();

    for(uint8_t i=y; i<y+h; i++) {
        draw_horizontal_line_impl(x, x+w, i, penColor);
    }

    return 0;
}

uint8_t draw_multi_line(uint8_t *bufStart) {
    uint8_t pointCount = bufStart[0];
    if(pointCount<2) {
        return 1;
    }

    setFunctionBitmapBaseAddr();

    for(int i=0; i<pointCount-1; i++) {
        int16_t x1 = loadLE<int16_t>(&bufStart[1 + i*4]);
        int16_t y1 = loadLE<int16_t>(&bufStart[3 + i*4]);
        int16_t x2 = loadLE<int16_t>(&bufStart[5 + i*4]);
        int16_t y2 = loadLE<int16_t>(&bufStart[7 + i*4]);
        draw_line_impl(x1, y1, x2, y2, penColor);
    }
    return 0;
}

// A verem (stack) egy elemét leíró struktúra
typedef struct {
    uint8_t x;
    uint8_t y;
} Point;

static thread_local Point stack[1024];

static inline void draw_horizontal_line_2c_impl(int16_t x1, int16_t x2, int16_t y, uint8_t twoColors);

uint8_t scanline_flood_fill_impl(uint8_t startX, uint8_t startY, uint8_t new_color, bool use_2c_mode) {
    // long startTime = time_us_64();

    setFunctionBitmapBaseAddr();

    // Cannot make it fit into memory because obscure compiler optimization issues.
    // void (*selected_draw_line)(int16_t, int16_t, int16_t, uint8_t);
    // if(use_2c_mode) {
    //     selected_draw_line = draw_horizontal_line_2c_impl;
    // } else {
    //     selected_draw_line = draw_horizontal_line_impl;
    // }

    uint8_t color_even = new_color;
    uint8_t color_odd = (new_color << 4) | ((new_color >> 4) & 0x0f);

    uint8_t target_color = get_dot_color_impl(startX, startY);

    // Ha a kitöltendő szín megegyezik az új színnel, nincs dolgunk
    if (target_color == (new_color & 0x0f))
        return 0;

    // Memória-optimalizálás: A verem maximális szükséges mérete ritkán haladja meg a kép magasságát.
    // Biztonsági okokból a magasság négyszeresét foglaljuk le, ami elhanyagolható méret (pár kilobájt).
    int stack_capacity = 1024;

    int stack_pointer = 0;

    // Első pont berakása a verembe
    stack[stack_pointer++] = (Point){startX, startY};

    // Fő ciklus
    unsigned iterations=0;
    while (stack_pointer > 0) {
        if (++iterations > 65536) return 2;
        // Pont kivétele a veremből
        Point p = stack[--stack_pointer];
        int x = p.x;
        int y = p.y;

        // Elindulunk balra, amíg a cél színt találjuk
        int leftX = x;
        while ((leftX >= 0) && (get_dot_color_impl(leftX, y) == target_color)) {
            leftX--;
        }
        leftX++; // Visszalépés az utolsó érvényes pixelre

        // Elindulunk jobbra, amíg a cél színt találjuk
        int rightX = x;
        while ((rightX < 256) && (get_dot_color_impl(rightX, y) == target_color)) {
            rightX++;
        }
        rightX--; // Visszalépés az utolsó érvényes pixelre

        // A megtalált vízszintes vonalszakasz kiszínezése: fill whole span using horizontal line routine
        if (rightX >= leftX) {
            // selected_draw_line((int16_t)leftX, (int16_t)rightX, (int16_t)y, new_color);

            if(use_2c_mode) {
                if(y & 1) {
                    draw_horizontal_line_2c_impl((int16_t)leftX, (int16_t)rightX, (int16_t)y, color_odd);
                } else {
                    draw_horizontal_line_2c_impl((int16_t)leftX, (int16_t)rightX, (int16_t)y, color_even);
                }
            } else {
                draw_horizontal_line_impl((int16_t)leftX, (int16_t)rightX, (int16_t)y, new_color);
            }
        }

        // Felső sor ellenőrzése (y - 1)
        if (y > 0) {
            bool in_segment = false;
            for (int i = leftX; i <= rightX; i++) {
                if (get_dot_color_impl(i, y - 1) == target_color) {
                    if (!in_segment) {
                        // Ha megtelt a verem (extrém eset), menet közben növeljük a méretét
                        if (stack_pointer >= stack_capacity) {
                            return 2;
                        }
                        stack[stack_pointer++] = Point{uint8_t(i),uint8_t(y-1)};
                        in_segment = true;
                    }
                } else {
                    in_segment = false;
                }
            }
        }

        // Alsó sor ellenőrzése (y + 1)
        if (y+1 < screenMaxY) {
            bool in_segment = false;
            for (int i = leftX; i <= rightX; i++) {
                if (get_dot_color_impl(i, y + 1) == target_color) {
                    if (!in_segment) {
                        if (stack_pointer >= stack_capacity) {
                            return 2;
                        }
                        stack[stack_pointer++] = Point{uint8_t(i),uint8_t(y+1)};
                        in_segment = true;
                    }
                } else {
                    in_segment = false;
                }
            }
        }
    }
    // uint64_t endTime = time_us_64();
    // uint32_t elapsedTime = (uint32_t)(endTime - startTime);
    // usb_printf("Flood fill elapsed time: %lu us\n", elapsedTime);
    return 0;
}

uint8_t scanline_flood_fill(uint8_t *bufStart) {
    // long startTime = time_us_64();

    uint8_t startX = bufStart[0];
    uint8_t startY = bufStart[1];
    uint8_t new_color = penColor; // fill with the pen color in both nibbles
    if(startY>=screenMaxY)
        return 1;

    return scanline_flood_fill_impl(startX, startY, new_color, false);
}

uint8_t scanline_flood_fill_2c(uint8_t *bufStart) {
    // long startTime = time_us_64();

    uint8_t startX = bufStart[0];
    uint8_t startY = bufStart[1];
    uint8_t new_color = bufStart[2];
    if(startY>=screenMaxY)
        return 1;

    return scanline_flood_fill_impl(startX, startY, new_color, true);
}

void draw_ellipse_pixels(int16_t xc, int16_t yc, uint8_t x, uint8_t y, uint8_t color) {
    int16_t xx = xc + x;
    int16_t yy = yc + y;
    // if(((xc + x) < 256 ) && ((yc + y) < maxY)) {
    if((xx >= 0) && (xx < 256 ) && (yy>=0) && ((yy) < screenMaxY)) {
        set_dotc_impl(xx, yy, color); // 1. negyed
    }

    xx = xc - x;
    if((xx >= 0) && (xx < 256) && (yy>=0) && ((yy) < screenMaxY)) {
        set_dotc_impl(xx, yy, color); // 1. negyed
    }

    xx = xc + x;
    yy = yc - y;
    if((xx >= 0) && (xx < 256) && (yy>=0) && ((yy) < screenMaxY)) {
        set_dotc_impl(xx, yy, color); // 1. negyed
    }

    xx = xc - x;
    if((xx >= 0) && (xx < 256) && (yy>=0) && ((yy) < screenMaxY)) {
        set_dotc_impl(xx, yy, color); // 1. negyed
    }
}

void fill_ellipse_pixels(int16_t xc, int16_t yc, uint8_t x, uint8_t y, uint8_t color) {
    if((xc - x > 256) || (xc + x < 0) || (yc - y > screenMaxY) || (yc + y < 0) )
        return;
    int16_t leftX = (xc - x) > 0 ? (xc - x) : 0;
    int16_t rightX = (xc + x < 256) ? (xc + x) : 255;
    int16_t topY = (yc >= y) ? (yc - y) : 0;
    int16_t bottomY = (yc + y < screenMaxY) ? (yc + y) : (screenMaxY - 1);
    // draw_line_impl(leftX, topY, rightX, topY, color);
    // draw_line_impl(leftX, bottomY, rightX, bottomY, color);
    draw_horizontal_line_impl(leftX, rightX, topY, color);
    draw_horizontal_line_impl(leftX, rightX, bottomY, color);
}


// Bresenham-féle élsimítás mentes ellipszis rajzoló
uint8_t ellipse(uint8_t *bufStart, bool fill) {
    int16_t xc = loadLE<int16_t>(&bufStart[0]);
    int16_t yc = loadLE<int16_t>(&bufStart[2]);
    uint8_t a = bufStart[4];
    uint8_t b = bufStart[5];

    unsigned x = 0;
    int32_t y = b;
    if (!a || !b) return 1;

    setFunctionBitmapBaseAddr();

    // Előre kiszámolt négyzetek a túlcsordulás megelőzésére (long long)
    uint32_t a2 = (uint32_t)a * a;
    uint32_t b2 = (uint32_t)b * b;
    uint32_t two_a2 = 2 * a2;
    uint32_t two_b2 = 2 * b2;

    int32_t dx = two_b2 * x;
    int32_t dy = two_a2 * y;

    // 1. FÁZIS: Ahol az ív meredeksége < 1 (vízszintesebb szakasz)
    int64_t p = int64_t(b2) - int64_t(a2)*b + a2/4; // Döntési paraméter kezdeti értéke

    while (dx < dy && x<=255) {
        if(fill) {
            fill_ellipse_pixels(xc, yc, x, (uint8_t)y, penColor);
        } else {
            draw_ellipse_pixels(xc, yc, x, y, penColor);
        }

        x++;
        dx += two_b2;

        if (p < 0) {
            p += b2 + dx;
        } else {
            y--;
            dy -= two_a2;
            p += b2 + dx - dy;
        }
    }

    // 2. FÁZIS: Ahol az ív meredeksége >= 1 (függőlegesebb szakasz)
    p = int64_t(b2) * (x * x + x) + b2 / 4 + int64_t(a2) * (y - 1) * (y - 1) - int64_t(a2) * b2;

    while (y >= 0) {
        if(fill) {
            fill_ellipse_pixels(xc, yc, x, (uint8_t)y, penColor);
        } else {
            draw_ellipse_pixels(xc, yc, x, (uint8_t)y, penColor);
        }

        y--;
        dy -= two_a2;

        if (p > 0) {
            p += a2 - dy;
        } else {
            x++;
            dx += two_b2;
            p += a2 - dy + dx;
        }
    }
    return 0;
}

uint8_t draw_ellipse(uint8_t *bufStart) {
    return ellipse(bufStart, false);
}

uint8_t fill_ellipse(uint8_t *bufStart) {
    return ellipse(bufStart, true);
}

/**
 * Copies an image block from slow/fastRAM to the selected bitmap. The image block is defined in
 * slow/fastRAM as a byte block. The size of the block is ((width-1)/2 + 1) * height bytes. The transparent pixels
 * leaves the destination pixel untouched.
 * This is a sub-condition of the  copy_sub_image  function.
 * INPUT:
 *   destX  (2): X coordinate of the destination in the bitmap. Signed integer, only visible part is copied
 *   dextY  (2): Y coordinate of the destination in the bitmap. Signed integer, only visible part is copied
 *   width  (1): width of the image to be copied
 *   height (1): height of the image to be copied
 *   srcAdd (3): source address from slow/fastRam from the image is copied from.  bit 23 is set if the source is in PSRAM, otherwise in fastRAM. The address is 24 bit, so the maximum address is 0x00ffffff
 * RETURN:
 *   0: if the image is copied
 *   1: if width or height is 0
 */
uint8_t copy_image_block(uint8_t *bufStart) {
    int16_t destX = loadLE<int16_t>(&bufStart[0]);
    int16_t destY = loadLE<int16_t>(&bufStart[2]);
    uint8_t width = bufStart[4];
    uint8_t height = bufStart[5];
    uint32_t sourceAddress = loadLE<uint32_t>(&bufStart[6]) & 0x00ffffff;
    if((width==0) || (height == 0))
        return 0;
    if(uint64_t(sourceAddress&0x7fffff)+uint64_t((width+1)/2)*height>((sourceAddress&0x800000)?2097152u:262144u))return 1;

/*    uint8_t *source_array = sourceAddress & 0x00800000 ?
                            psram_array :
                            TVC_RAM;*/

    if (sourceAddress & 0x00800000)
      sourceAddress += SLOWRAMBASE;
    else
      sourceAddress += FASTRAMBASE;

    sourceAddress &= 0x007FFFFF;

    setFunctionBitmapBaseAddr();

    uint8_t wmultiplier = ((width - 1) >> 1) + 1;
    uint8_t color;
    for(int y = MAX(0, -1 * destY); y < height; y++) {

        if((destY + y) >= screenMaxY)
            break;

        uint32_t offset = sourceAddress + y * wmultiplier ;
        for(int x = MAX(0, -1 * destX); x < width; x++) {

            if((destX + x) >= 256)
                break;

            if(x & 1) {
                // odd pixel, color is in lower 4 bits
                color = (rd(offset + (x>>1)) & 0x0f);
            } else {
                // even pixel, color is in higher 4 bits
                color = (rd(offset + (x>>1)) >> 4) & 0x0f;
            }
            if(color == 0x08) {
                continue; // skip transparent color
            }

            set_dotc_impl(destX + x, destY + y, color);
        }
    }
    return 0;
}

uint8_t copy_sub_image(uint8_t *bufStart) {
    int16_t dstX = loadLE<int16_t>(&bufStart[0]);
    int16_t dstY = loadLE<int16_t>(&bufStart[2]);
    uint8_t dWidth = bufStart[4];
    uint8_t dHeight = bufStart[5];
    int16_t srcX = loadLE<int16_t>(&bufStart[6]);
    int16_t srcY = loadLE<int16_t>(&bufStart[8]);
    uint16_t sWidth = loadLE<int16_t>(&bufStart[10]);
    uint16_t sHeight = loadLE<int16_t>(&bufStart[12]);
    uint32_t sourceAddress = loadLE<uint32_t>(&bufStart[14]) & 0x00ffffff;
    uint8_t defColor = bufStart[17] & 0x0f;
    uint8_t transparent = bufStart[17] & 0xf0;
    if((sWidth==0) || (sHeight == 0) || (dWidth == 0) || (dHeight == 0))
        return 0;
    if(uint64_t(sourceAddress&0x7fffff)+uint64_t((sWidth+1u)/2)*sHeight>((sourceAddress&0x800000)?2097152u:262144u))return 1;

    setFunctionBitmapBaseAddr();

/*    uint8_t *source_array = sourceAddress & 0x00800000 ?
                            psram_array :
                            TVC_RAM;*/

    if (sourceAddress & 0x00800000)
      sourceAddress += SLOWRAMBASE;
    else
      sourceAddress += FASTRAMBASE;

    sourceAddress &= 0x007FFFFF;

    uint32_t swMultiplier = ((sWidth - 1) >> 1) + 1;

    uint8_t color;
    int sy = srcY;
    uint32_t offset = 0;
    for(int dy = 0; dy < dHeight; dy++, sy++) {
        if((dstY+dy)<0) {
            continue;
        }
        if((dstY + dy) >= screenMaxY) {
            break;
        }

        int sx = srcX;
        if((sy>=0 ) && (sy<sHeight))
            offset = sourceAddress + sy * swMultiplier ;

        for(int dx = 0; dx < dWidth; dx++, sx++) {
            if((dstX+dx)<0) {
                continue;
            }
            if((dstX + dx) > 255) {
                break;
            }
            if((sy<0) || (sy>=sHeight) || (sx<0) || (sx>=sWidth)) {
                color = defColor;
            } else {
                if(sx & 1) {
                    // odd pixel, color is in lower 4 bits
                    color = (rd(offset + (sx >> 1))) & 0x0f;
                } else {
                    // even pixel, color is in higher 4 bits
                    color = (rd(offset + (sx >> 1)) >> 4) & 0x0f;
                }
            }
            if(!(transparent && (color == 0x08)))
                set_dotc_impl(dstX + dx, dstY + dy, color);
        }
    }
    return 0;
}
static inline void swap_int(int16_t *a, int16_t *b) {
    int16_t temp = *a;
    *a = *b;
    *b = temp;
}

static inline void draw_horizontal_line_2c_impl(int16_t x1, int16_t x2, int16_t y, uint8_t twoColors) {
    if(y<0||y>=screenMaxY)return;
    if(x1 > x2) {
        swap_int(&x1, &x2);
    }

    if(x2<0||x1>255)return;x1=MAX(x1,0);x2=MIN(x2,255);
    if(x1 % 2) {
        set_dotc_impl(x1, y, twoColors & 0x0f);
        x1++;
    }
    if((x2 % 2) == 0) {
        set_dotc_impl(x2, y, twoColors >> 4);
        x2--;
    }
    //memset(&TVC_RAM[functionBitmapBaseAddr + y * 128 + (x1 >> 1)], twoColors, (x2-x1 + 1) >> 1);
    if(x2>=x1)fillBytes(FASTRAMBASE + functionBitmapBaseAddr + y * 128 + (x1 >> 1), (x2-x1 + 1) >> 1, twoColors);
}

int16_t clamp_x(int64_t x) {
    if (x < 0)
        return 0;
    if (x >= 256)
        return 256 - 1;
    return x;
}

uint8_t draw_filled_triangle(uint8_t *bufferStart) {
    int16_t x1 = loadLE<int16_t>(&bufferStart[0]);
    int16_t y1 = loadLE<int16_t>(&bufferStart[2]);
    int16_t x2 = loadLE<int16_t>(&bufferStart[4]);
    int16_t y2 = loadLE<int16_t>(&bufferStart[6]);
    int16_t x3 = loadLE<int16_t>(&bufferStart[8]);
    int16_t y3 = loadLE<int16_t>(&bufferStart[10]);

    if((int64_t(x2-x1) * (y3-y1) - int64_t(y2-y1) * (x3-x1)) > 0)
        return 0;

    uint8_t twoColors = bufferStart[12];

    setFunctionBitmapBaseAddr();

    // 1. Y szerinti rendezés (y1 <= y2 <= y3)
    if (y1 > y2) { swap_int(&y1, &y2); swap_int(&x1, &x2); }
    if (y1 > y3) { swap_int(&y1, &y3); swap_int(&x1, &x3); }
    if (y2 > y3) { swap_int(&y2, &y3); swap_int(&x2, &x3); }

    if ((y3 < 0) || (y1 >= 240) || (y1 == y3))
        return 0;

    int32_t total_height = y3 - y1;

    // Az RP2350 SDIV utasítása ezt 2-12 órajel alatt elvégzi
    int64_t dx_total = (int64_t(x3 - x1)*65536) / total_height;

    // 2. Felső rész (y1 -> y2)
    int32_t segment_height = y2 - y1;
    uint8_t tc_even = twoColors;
    uint8_t tc_odd = (twoColors >> 4) | (twoColors << 4);
    if (segment_height > 0 && y1 < 240 && y2 > 0) {
        int64_t dx_short = (int64_t(x2 - x1)*65536) / segment_height;

        int64_t x_long = (int64_t(x1)*65536);
        int64_t x_short = (int64_t(x1)*65536);

        int start_y = y1;
        int end_y = y2;

        // Pre-stepping a képernyő tetején kilógó részekre
        if (start_y < 0) {
            int skip = -start_y;
            x_long += dx_total * skip;
            x_short += dx_short * skip;
            start_y = 0;
        }
        if (end_y > 240) end_y = 240;

        for (int y = start_y; y < end_y; y++) {
            draw_horizontal_line_2c_impl(clamp_x(x_long >> 16), clamp_x(x_short >> 16), y, (y % 2 == 0) ? tc_even : tc_odd);
            x_long += dx_total;
            x_short += dx_short;
        }
    }

    // 3. Alsó rész (y2 -> y3)
    segment_height = y3 - y2;
    if ((segment_height > 0) && (y2 < 240) && (y3 > 0)) {
        int64_t dx_short = (int64_t(x3 - x2)*65536) / segment_height;

        int64_t x_long = ((int64_t(x1)*65536)) + dx_total * (y2 - y1);
        int64_t x_short = (int64_t(x2)*65536);

        int start_y = y2;
        int end_y = y3;

        if (start_y < 0) {
            int skip = -start_y;
            x_long += dx_total * skip;
            x_short += dx_short * skip;
            start_y = 0;
        }
        if (end_y >= 240)
            end_y = 240 - 1;

        for (int y = start_y; y <= end_y; y++) {
            draw_horizontal_line_2c_impl(clamp_x(x_long >> 16), clamp_x(x_short >> 16), y, (y % 2 == 0) ? tc_even : tc_odd);
            x_long += dx_total;
            x_short += dx_short;
        }
    }
    if(penColor != 8) {
        draw_line_impl(x1, y1, x2, y2, penColor);
        draw_line_impl(x2, y2, x3, y3, penColor);
        draw_line_impl(x3, y3, x1, y1, penColor);
    }

    return 0;
}

uint8_t fill_rectangle_2c(uint8_t *bufStart) {
    int16_t x, y;
    uint8_t w, h;

    fix_rect_params(bufStart, &x, &y, &w, &h);

    uint8_t twoColors = bufStart[6];

    setFunctionBitmapBaseAddr();

    uint8_t tc_even = twoColors;
    uint8_t tc_odd = (twoColors >> 4) | (twoColors << 4);
    for(uint8_t i=y; i<=y+h; i++) {
        if(i % 2 == 0)
            draw_horizontal_line_2c_impl(x, x+w, i, tc_even);
        else
            draw_horizontal_line_2c_impl(x, x+w, i, tc_odd);
    }

    if(penColor != 8) {
        draw_rectangle(bufStart);
    }

    return 0;
}


uint8_t boundedZX7(uint8_t* p){
  uint32_t dst=loadLE<uint32_t>(p)&0xffffff,src=loadLE<uint32_t>(p+3)&0xffffff;
  auto map=[](uint32_t a){return (a&0x800000)?SLOWRAMBASE+(a&0x7fffff):FASTRAMBASE+a;};
  auto limit=[](uint32_t a){return (a&0x800000)?FASTRAMBASE:(0xf8u<<14);};
  uint32_t se=limit(src),de=limit(dst);src=map(src);dst=map(dst);const uint32_t start=dst;
  if(src>=se||dst>=de||!valid(src,1)||!valid(dst,1))return 1;
  int mask=0,bits=0;auto read=[&](){if(src>=se)throw Ep128Emu::Exception("truncated ZX7");return int(rd(src++));};
  auto bit=[&](){mask>>=1;if(!mask){mask=128;bits=read();}return !!(bits&mask);};
  auto out=[&](uint8_t v){if(dst>=de)throw Ep128Emu::Exception("oversized ZX7");wr(dst++,v);};
  out(uint8_t(read()));while(true){if(!bit()){out(uint8_t(read()));continue;}unsigned i=0;while(!bit()){if(++i>16)throw Ep128Emu::Exception("invalid ZX7 gamma");}if(i==16)break;unsigned n=1;while(i--)n=(n<<1)|bit();n++;unsigned off=read();if(off>=128){unsigned hi=0;for(int z=0;z<4;z++)hi=(hi<<1)|bit();off=(off&127)+(hi<<7)+128;}off++;if(off>dst-start)return 1;while(n--)out(rd(dst-off));}
  uint32_t n=dst-start;for(int i=0;i<4;i++)p[6+i]=uint8_t(n>>(8*i));return 0;
}
// Bounded postfix expression parser, firmware type/operator codes preserved.
size_t mathToken(uint8_t t){if(t<=15||(t>=0x80&&t<=0x89))return 1;switch(t){case 0x40:return 2;case 0x41:return 3;case 0x42:case 0x44:return 5;case 0x43:return 7;case 0x45:return 4;default:return 0;}}
struct MathValue {uint8_t type;double v;};
bool mathValue(const uint8_t* p,MathValue& v){uint8_t t=*p;v.type=t;switch(t){case 0x40:v.v=p[1];return true;case 0x41:v.v=loadLE<int16_t>(p+1);return true;case 0x42:v.v=loadLE<int32_t>(p+1);return true;case 0x44:{uint32_t u=loadLE<uint32_t>(p+1);if((u&0x7f800000)==0x7f800000)return false;float f;std::memcpy(&f,&u,4);v.v=f;return true;}case 0x43:{double n=0;for(int i=1;i<=5;i++){if((p[i]&15)>9||(p[i]>>4)>9)return false;n=n/10+(p[i]&15);n=n/10+(p[i]>>4);}v.v=n*std::pow(10.0,int(p[6]&127)-64)*((p[6]&128)?-1:1);v.type=0x44;return true;}default:return false;}}
uint8_t boundedMath(uint8_t* p){
  MathValue st[32];unsigned sp=0;size_t pos=0;const double constants[]={6.283185307179586,3.141592653589793,1.5707963267948966,.001,.01,.1,1,10,100,1000};
  while(p[pos]){uint8_t t=p[pos];size_t n=mathToken(t);if(!n)return 1;
    if(t>=0x40){if(sp>=32)return 2;MathValue v;if(t>=0x80&&t<=0x89){v={0x44,constants[t-0x80]};}else if(t==0x45){uint32_t raw=loadLE<uint32_t>(p+pos+1)&0xffffff;uint32_t a=(raw&0x800000)?SLOWRAMBASE+(raw&0x7fffff):FASTRAMBASE+raw;uint32_t end=(raw&0x800000)?FASTRAMBASE:(0xf8u<<14);if(a>=end||!valid(a,1))return 1;uint8_t vbuf[7]={0};vbuf[0]=rd(a);size_t k=mathToken(vbuf[0]);if(vbuf[0]<0x40||vbuf[0]>0x44||!k||k>end-a)return 1;for(size_t z=1;z<k;z++)vbuf[z]=rd(a+uint32_t(z));if(!mathValue(vbuf,v))return 1;}else if(!mathValue(p+pos,v))return 1;st[sp++]=v;}
    else if(t>=7){if(!sp)return 2;MathValue&v=st[sp-1];switch(t){case 7:v.v=std::fabs(v.v);break;case 8:v.v*=v.v;break;case 9:if(v.v<0)return 1;v.v=std::sqrt(v.v);v.type=0x44;break;case 10:case 11:case 12:if(v.type!=0x44)return 3;v.v=t==10?std::sin(v.v):(t==11?std::cos(v.v):std::tan(v.v));break;case 13:if(v.type!=0x44)return 6;v.v=std::trunc(v.v);v.type=0x42;break;case 14:if(v.type==0x44)return 7;v.type=0x44;break;case 15:if(v.type==0x44){v.v=std::round(v.v);v.type=0x42;}break;default:return 1;}}
    else{if(sp<2)return 9;MathValue y=st[--sp];MathValue&x=st[sp-1];x.type=std::max(x.type,y.type);switch(t){case 1:x.v+=y.v;break;case 2:x.v-=y.v;break;case 3:x.v*=y.v;break;case 4:if(y.v==0)return 10;x.v/=y.v;if(x.type!=0x44)x.v=std::trunc(x.v);break;case 5:x.v=std::max(x.v,y.v);break;case 6:x.v=std::min(x.v,y.v);break;default:return 1;}}
    pos+=n;
  }
  if(sp!=1)return 2;MathValue v=st[0];uint32_t raw=0;size_t len=0;p[0]=v.type;
  if(v.type==0x44){if(v.v>3.402823466e38||v.v< -3.402823466e38)return 1;float f=float(v.v);std::memcpy(&raw,&f,4);len=4;}
  else{if(!(v.v>=-2147483648.0&&v.v<=2147483647.0))return 1;raw=uint32_t(int32_t(v.v));len=v.type==0x40?1:(v.type==0x41?2:4);}
  for(size_t i=0;i<len;i++)p[1+i]=uint8_t(raw>>(8*i));return 0;
}
} // anonymous namespace
static const int sizes[]={0,0,1,1,2,-1,-1,1,1,2,2,7,9,9,9,-3,8,12,12,6,10,1,1,2,2,8,6,6,-2,2,6,6,9,18,-3,-3,-3,-4,13,7,3,14};
bool tvc256FunctionSupported(uint8_t code){
  return code<sizeof(sizes)/sizeof(sizes[0])&&sizes[code]!=-3;
}
size_t tvc256ParameterSize(uint8_t code,const uint8_t* p,size_t avail){
  if(!tvc256FunctionSupported(code))return size_t(-1);int n=sizes[code];
  if(n==-1){const void* q=std::memchr(p,0,avail);return q?size_t(static_cast<const uint8_t*>(q)-p+1):size_t(-1);}
  if(n==-4){size_t pos=0;while(pos<avail){if(!p[pos])return std::max<size_t>(5,pos+1)<=avail?std::max<size_t>(5,pos+1):size_t(-1);size_t k=mathToken(p[pos]);if(!k||k>avail-pos)return size_t(-1);pos+=k;}return size_t(-1);}
  if(n==-2){if(!avail)return size_t(-1);size_t len=1+4u*p[0];return len<=avail?len:size_t(-1);}
  return size_t(n)<=avail?size_t(n):size_t(-1);
}
uint8_t tvc256Function(Memory& m,const uint8_t* r,TVC256FunctionState& state,uint8_t code,uint8_t* p,size_t len){
  using Fn=uint8_t(*)(uint8_t*);static const Fn f[]={clear_text_screen,clear_bitmap_screen,print_character_screen_code,print_hex_byte,print_hex_word,print_string_screen_code,print_string_ascii,get_text_color,set_text_color,get_xy,set_xy,memory_move_short,memory_move_full,memory_move_from_slow,memory_move_to_slow,nullptr,replace_pixel_color,memory_move_chunks_from_block,memory_move_chunks_1increment,mirror_sprite_phase,boundedZX7,get_pen_color,set_pen_color,get_dot_color,set_dot_color,draw_line,draw_rectangle,fill_rectangle,draw_multi_line,scanline_flood_fill,draw_ellipse,fill_ellipse,copy_image_block,copy_sub_image,nullptr,nullptr,nullptr,boundedMath,draw_filled_triangle,fill_rectangle_2c,scanline_flood_fill_2c,memory_move_chunks_2increments};
  if(code>=sizeof(f)/sizeof(f[0])||!f[code]||tvc256ParameterSize(code,p,len)==size_t(-1))return 0x93;
  if(mem)return 0x93;mem=&m;fault=false;budget=16u*1024u*1024u;
  registerScreenBaseAddr=r[REG_SCREEN_SCREEN_BASE_ADDR]&63;registerBitmapBaseAddr=r[REG_SCREEN_BITMAP_BASE_ADDR]&3;registerScreenColorBaseAddr=r[REG_SCREEN_SCREEN_COLOR_BASE_ADDR]&63;registerFunctionBitmapBase=r[REG_FUNCTION_BITMAP_BASE];screenMaxY=std::max<unsigned>(8,std::min<unsigned>(240,r[REG_SCREEN_MAXY]));psram2=r[REG_MEMORY_MAP_8M_P2_LOW]&127;psram3=r[REG_MEMORY_MAP_8M_P3_LOW]&127;
  screenTextPosX=std::min<unsigned>(31,state.textX);screenTextPosY=std::min<unsigned>(screenMaxY/8-1,state.textY);screenTextColor=state.textColor&15;penColor=state.pen&15;
  uint8_t result=0x93;try{result=f[code](p);if(fault)result=0x93;}catch(...){result=0x93;}
  state.textX=screenTextPosX;state.textY=screenTextPosY;state.textColor=screenTextColor;state.pen=penColor;mem=nullptr;return result;
}
}
