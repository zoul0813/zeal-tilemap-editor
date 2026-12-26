#ifndef SUITE_UI_H
#define SUITE_UI_H
#include "zeal_ui.h"
extern zui editor_ui;
void suite_button(uint16_t x, uint8_t y, uint16_t w, const char *text, uint8_t active);
void suite_dialog(uint16_t x, uint8_t y, uint16_t w, uint8_t h, const char *title);
#endif
