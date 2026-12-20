// Round debug screen + touch + BOOT button, running in its own task on core 0.
#pragma once
#include <stdint.h>

void uiInit();
const uint16_t* uiFramebuffer();  // RGB565, LCD_W x LCD_H, or nullptr
int uiPage();

// Target view: the agent pushes a screenshot of the target computer (RGB565, little-endian,
// at most LCD_W x LCD_H). Writes go to a back buffer; commit swaps it in for the UI.
uint8_t* uiViewBack();                 // back buffer, LCD_W * LCD_H * 2 bytes, or nullptr
void uiViewCommit(uint16_t w, uint16_t h);
void uiShowTarget();                   // switch the display to the target page
