#ifndef CJK_FONT_14X14_H
#define CJK_FONT_14X14_H

#include <Arduino.h>

constexpr uint8_t  CJK_W     = 14;
constexpr uint8_t  CJK_H     = 14;
constexpr uint16_t CJK_COUNT = 6869;

// Binary-search lookup in PROGMEM (returns pointer to 14 uint16_t rows, or nullptr)
const uint16_t* cjkFindGlyph(uint16_t cp);

#endif // CJK_FONT_14X14_H
