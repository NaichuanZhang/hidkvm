// Round debug screen + touch + BOOT button, running in its own task on core 0.
#pragma once
#include <stdint.h>

void uiInit();
const uint16_t* uiFramebuffer();  // RGB565, LCD_W x LCD_H, or nullptr
int uiPage();
