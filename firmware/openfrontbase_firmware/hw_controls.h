#pragma once

#include <Arduino.h>
#include "src/ui/screens.h"

// Inicializace AW9523B na sdílené I2C sběrnici (I2C_NUM_0, již spuštěné deskou Waveshare).
// Bezpečně nastaví všech 16 pinů jako GPIO INPUT a připraví stav tlačítek, enkodéru a Settings.
bool hw_controls_init();

// Voláno z LVGL timeru (každých ~5 ms) uvnitř LVGL tasku -> nulový I2C konflikt s GT911
// a nulové zamykání LVGL mutexu.
void hw_controls_poll_lvgl();

// Voláno při přepnutí obrazovky dotykem (z Main menu / Home tlačítka), aby si ovládání
// udržovalo přehled o aktuální obrazovce a vizuálním stavu Settings.
void hw_controls_on_screen_changed(enum ScreensEnum newScreen);

// Voláno z touchpad_read() v lvgl_v8_port.cpp.
// Pokud je displej zhasnutý, první dotyk displej rozsvítí a tato funkce vrátí true,
// aby se dotyk "spolkl" až do zvednutí prstu.
bool hw_controls_handle_touch_wake(bool pressed);

// Vrací true, pokud uživatel zhasl displej dlouhým stiskem prostředního tlačítka.
bool hw_controls_is_manual_sleep();

// Vrací aktuálně zvolenou barvu indikátoru arc (používá i blikání teploty v openfrontbase_firmware.ino).
lv_color_t hw_controls_get_indicator_color();
