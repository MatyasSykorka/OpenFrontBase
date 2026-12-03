#include "hw_controls.h"
#include "src/ui/ui.h"
#include <driver/i2c.h>
#include <Preferences.h>
#include <stdarg.h>

// Externí funkce a proměnné z openfrontbase_firmware.ino
extern bool isBacklightOn;
extern unsigned long lastStatTimeMs;
extern void setBacklight(bool enable);
extern void updateUiWidgets();
extern "C" void persist_screen_selection(enum ScreensEnum screenId);
extern void persist_user_settings(uint8_t uiColorIdx, uint8_t indicatorColorIdx, uint8_t bgColorIdx, uint8_t langIdx);

// Výpis do Serial Monitoru na oba porty (CH343 UART0 i nativní USB CDC, pokud je zapnutý)
static void hwLogf(const char *fmt, ...) {
    char buf[160];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

#if ARDUINO_USB_CDC_ON_BOOT
    Serial0.println(buf);
    Serial.println(buf);
#else
    Serial.println(buf);
#endif
}

static const char *screenName(enum ScreensEnum s) {
    switch (s) {
        case SCREEN_ID_MAIN:         return "Main";
        case SCREEN_ID_ALL:          return "All";
        case SCREEN_ID_CPU:          return "CPU";
        case SCREEN_ID_GPU:          return "GPU";
        case SCREEN_ID_RAM_AND_DISK: return "RAM & Disk";
        case SCREEN_ID_NET:          return "Net";
        case SCREEN_ID_AGENT_STATUS: return "Agent status";
        case SCREEN_ID_WALLPAPER:    return "Wallpaper";
        case SCREEN_ID_SETTINGS:     return "Settings";
        default:                     return "Unknown";
    }
}

static const char *settingRowName(int8_t idx) {
    switch (idx) {
        case 0: return "Colour";
        case 1: return "Indicator colour";
        case 2: return "Background colour";
        case 3: return "Language";
        default: return "?";
    }
}

// === I2C nastavení sdílené sběrnice (I2C_NUM_0 již inicializoval ESP32_Display_Panel) ===
static constexpr i2c_port_t AW_I2C_PORT    = I2C_NUM_0;
static constexpr TickType_t AW_I2C_TIMEOUT = pdMS_TO_TICKS(15);

// === Registry AW9523B ===
static constexpr uint8_t AW_REG_INPUT_P0  = 0x00;
static constexpr uint8_t AW_REG_INPUT_P1  = 0x01;
static constexpr uint8_t AW_REG_CONFIG_P0 = 0x04;
static constexpr uint8_t AW_REG_CONFIG_P1 = 0x05;
static constexpr uint8_t AW_REG_ID        = 0x10;
static constexpr uint8_t AW_REG_MODE_P0   = 0x12;
static constexpr uint8_t AW_REG_MODE_P1   = 0x13;
static constexpr uint8_t AW_EXPECTED_ID   = 0x23;

// === Mapování pinů (PA = Port 0, PB = Port 1) ===
static constexpr uint8_t BIT_BTN_RED   = 1; // PA1 -> Červené tlačítko (Status Agenta)
static constexpr uint8_t BIT_BTN_MID   = 2; // PA2 -> Bílé prostřední (krátce Wallpaper / dlouze zhasnout)
static constexpr uint8_t BIT_BTN_LEFT  = 3; // PA3 -> Bílé levé (Nastavení / zpět na poslední stránku)

static constexpr uint8_t BIT_ENC_SW    = 1; // PB1 -> Enkodér SW (výběr/uložení v Nastavení)
static constexpr uint8_t BIT_ENC_DT    = 2; // PB2 -> Enkodér DT
static constexpr uint8_t BIT_ENC_CLK   = 3; // PB3 -> Enkodér CLK

// === Časování ===
static constexpr uint32_t DEBOUNCE_MS   = 30;
static constexpr uint32_t LONG_PRESS_MS = 700;

// === Stránky pro cyklické přepínání enkodérem (přeskakuje se SCREEN_ID_MAIN) ===
static const enum ScreensEnum ENCODER_PAGES[] = {
    SCREEN_ID_ALL,
    SCREEN_ID_CPU,
    SCREEN_ID_GPU,
    SCREEN_ID_RAM_AND_DISK,
    SCREEN_ID_NET,
    SCREEN_ID_AGENT_STATUS,
    SCREEN_ID_WALLPAPER
};
static constexpr size_t ENCODER_PAGE_COUNT = sizeof(ENCODER_PAGES) / sizeof(ENCODER_PAGES[0]);

// === Možnosti pro stránku Nastavení (4 řádky) ===
enum ColorId : uint8_t {
    COLOR_RED = 0,
    COLOR_BLUE,
    COLOR_GREEN,
    COLOR_CYAN,
    COLOR_ORANGE,
    COLOR_PURPLE,
    COLOR_WHITE
};

struct AccentPalette {
    ColorId id;
    const char *en;
    const char *cz;
    uint32_t lineHex;
    uint32_t outlineHex;
    uint32_t containerBgHex;
};

static const AccentPalette OPT_UI_COLOR[] = {
    {COLOR_RED,    "Red",    "Cervena",   0x900000, 0x7A0000, 0x220000},
    {COLOR_BLUE,   "Blue",   "Modra",     0x0055AA, 0x004499, 0x00152A},
    {COLOR_GREEN,  "Green",  "Zelena",    0x008833, 0x00772A, 0x00220D},
    {COLOR_CYAN,   "Cyan",   "Tyrkysova", 0x008899, 0x007788, 0x002026},
    {COLOR_ORANGE, "Orange", "Oranzova",  0xB85500, 0x994400, 0x2A1400},
    {COLOR_PURPLE, "Purple", "Fialova",   0x7722AA, 0x661199, 0x1E082A},
    {COLOR_WHITE,  "White",  "Bila",      0xCCCCCC, 0xAAAAAA, 0x262626},
};
static constexpr uint8_t OPT_UI_COLOR_COUNT = sizeof(OPT_UI_COLOR) / sizeof(OPT_UI_COLOR[0]);

struct IndicatorPalette {
    ColorId id;
    const char *en;
    const char *cz;
    uint32_t hex;
};

// Indikátory: BEZ červené, oranžové a žluté (aby nepletly s přehříváním / 100% varováním)
static const IndicatorPalette OPT_IND_COLOR[] = {
    {COLOR_WHITE,  "White",  "Bila",      0xFFFFFF},
    {COLOR_CYAN,   "Cyan",   "Tyrkysova", 0x00D4FF},
    {COLOR_BLUE,   "Blue",   "Modra",     0x3399FF},
    {COLOR_GREEN,  "Green",  "Zelena",    0x00E676},
    {COLOR_PURPLE, "Purple", "Fialova",   0xB366FF},
};
static constexpr uint8_t OPT_IND_COLOR_COUNT = sizeof(OPT_IND_COLOR) / sizeof(OPT_IND_COLOR[0]);

struct BgPalette {
    const char *en;
    const char *cz;
    uint32_t bgHex;
    uint32_t textHex;
};

// Pozadí: pouze Tmavé, Černé a Světlé
static const BgPalette OPT_BG_COLOR[] = {
    {"Dark",  "Tmave",  0x1A1A1A, 0xFFFFFF},
    {"Black", "Cerne",  0x000000, 0xFFFFFF},
    {"Light", "Svetle", 0xE8E8E8, 0x111111},
};
static constexpr uint8_t OPT_BG_COLOR_COUNT = sizeof(OPT_BG_COLOR) / sizeof(OPT_BG_COLOR[0]);

// Výchozí jazyk = 0 (English)
static const char *const OPT_LANG[] = {"English", "Cestina"};
static constexpr uint8_t OPT_LANG_COUNT = sizeof(OPT_LANG) / sizeof(OPT_LANG[0]);

// === Stav HW ovladače ===
static uint8_t awAddr = 0;
static bool awReady = false;

static volatile bool manualSleepMode = false;
static bool touchWakeSwallow = false;

static enum ScreensEnum lastNonSettingsScreen = SCREEN_ID_ALL;

// Stav stránky Nastavení
static int8_t  settingsSelectedIdx = 0;    // 0..3
static bool    settingsEditMode    = false; // false = výběr řádku, true = úprava hodnoty
static uint8_t settingValues[4]    = {0, 0, 0, 0};

// Debounce struktura pro 4 tlačítka
struct DebouncedButton {
    uint8_t port; // 0 = PA, 1 = PB
    uint8_t bit;
    bool stableHigh;
    bool lastRawHigh;
    uint32_t lastEdgeMs;
    uint32_t pressedAtMs;
    bool longPressFired;
    bool swallowUntilRelease;
};

static DebouncedButton btnRed  = {0, BIT_BTN_RED,  true, true, 0, 0, false, false};
static DebouncedButton btnMid  = {0, BIT_BTN_MID,  true, true, 0, 0, false, false};
static DebouncedButton btnLeft = {0, BIT_BTN_LEFT, true, true, 0, 0, false, false};
static DebouncedButton btnSw   = {1, BIT_ENC_SW,   true, true, 0, 0, false, false};

// Kvadraturní dekodér pro KY-040
static uint8_t encPrevAB = 0;
static int8_t  encQuarterSteps = 0;
static const int8_t ENC_TABLE[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

// === Nízkoúrovňové I2C operace přes ESP-IDF driver/i2c.h ===
static bool awWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
    uint8_t buf[2] = {reg, val};
    return (i2c_master_write_to_device(AW_I2C_PORT, addr, buf, sizeof(buf), AW_I2C_TIMEOUT) == ESP_OK);
}

static bool awReadReg(uint8_t addr, uint8_t reg, uint8_t &outVal) {
    return (i2c_master_write_read_device(AW_I2C_PORT, addr, &reg, 1, &outVal, 1, AW_I2C_TIMEOUT) == ESP_OK);
}

static bool awReadPorts(uint8_t &p0, uint8_t &p1) {
    return awReadReg(awAddr, AW_REG_INPUT_P0, p0) &&
           awReadReg(awAddr, AW_REG_INPUT_P1, p1);
}

// === Pomocné funkce pro zjištění aktuální obrazovky ===
static enum ScreensEnum getActiveScreenEnum() {
    lv_obj_t *act = lv_scr_act();
    if (act == objects.main)         return SCREEN_ID_MAIN;
    if (act == objects.all)          return SCREEN_ID_ALL;
    if (act == objects.cpu)          return SCREEN_ID_CPU;
    if (act == objects.gpu)          return SCREEN_ID_GPU;
    if (act == objects.ram_and_disk) return SCREEN_ID_RAM_AND_DISK;
    if (act == objects.net)          return SCREEN_ID_NET;
    if (act == objects.agent_status) return SCREEN_ID_AGENT_STATUS;
    if (act == objects.wallpaper)    return SCREEN_ID_WALLPAPER;
    if (act == objects.settings)     return SCREEN_ID_SETTINGS;
    return SCREEN_ID_ALL;
}

static inline bool isCzech() {
    return (settingValues[3] % OPT_LANG_COUNT) == 1;
}

static inline void setStaticOrDynText(lv_obj_t *obj, const char *txt) {
    if (obj != nullptr && txt != nullptr) {
        const char *cur = lv_label_get_text(obj);
        if (cur == nullptr || strcmp(cur, txt) != 0) {
            lv_label_set_text(obj, txt);
        }
    }
}

lv_color_t hw_controls_get_indicator_color() {
    const IndicatorPalette &ind = OPT_IND_COLOR[settingValues[1] % OPT_IND_COLOR_COUNT];
    return lv_color_hex(ind.hex);
}

// Aplikace všech 4 položek nastavení přímo na LVGL widgety
static void applyAllUserSettings() {
    // 1) Colour -> mění POUZE barvu containerů a line
    const AccentPalette &acc = OPT_UI_COLOR[settingValues[0] % OPT_UI_COLOR_COUNT];
    lv_obj_t *containers[] = {
        objects.cpu_conteiner_1,
        objects.gpu_conteiner_1,
        objects.disk_conteiner_1,
        objects.ram_conteiner_1,
        objects.net_conteiner_1
    };
    for (lv_obj_t *c : containers) {
        if (c != nullptr) {
            lv_obj_set_style_bg_color(c, lv_color_hex(acc.containerBgHex), LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_outline_color(c, lv_color_hex(acc.outlineHex), LV_PART_MAIN | LV_STATE_DEFAULT);
            // Text uvnitř tmavých kontejnerů vždy bílý (čitelný i při světlém pozadí)
            lv_obj_set_style_text_color(c, lv_color_hex(0xFFFFFF), LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }

    lv_obj_t *lines[] = {
        objects.cpu_bottom_line,
        objects.gpu_bottom_line,
        objects.ram_disk_between_line,
        objects.net_bottom_line,
        objects.net_bottom_line_1,
        objects.set_bottom_line
    };
    for (lv_obj_t *l : lines) {
        if (l != nullptr) {
            lv_obj_set_style_bg_color(l, lv_color_hex(acc.lineHex), LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }
    // Okraj grafu internetu se počítá jako container/line
    if (objects.net_traffic_chart != nullptr) {
        lv_obj_set_style_border_color(objects.net_traffic_chart, lv_color_hex(acc.lineHex), LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    // 2) Indicator colour -> indikátory arc (CPU/GPU) + bary (RAM/Disk)
    lv_color_t indColor = hw_controls_get_indicator_color();
    lv_obj_t *arcs[] = {
        objects.cpu_arc_normal_usage,
        objects.cpu_arc_temp,
        objects.cpu_arc_clock,
        objects.gpu_arc_normal_usage,
        objects.gpu_arc_temp,
        objects.gpu_arc_clock
    };
    for (lv_obj_t *a : arcs) {
        if (a != nullptr) {
            lv_obj_set_style_arc_color(a, indColor, LV_PART_INDICATOR | LV_STATE_DEFAULT);
        }
    }
    lv_obj_t *bars[] = {
        objects.bar_ram_usage_indicator,
        objects.bar_disk_usage_indicator
    };
    for (lv_obj_t *b : bars) {
        if (b != nullptr) {
            lv_obj_set_style_bg_color(b, indColor, LV_PART_INDICATOR | LV_STATE_DEFAULT);
        }
    }

    // 3) Background -> pouze Tmavé, Černé a Světlé (na všech stránkách kromě Wallpaper)
    const BgPalette &bg = OPT_BG_COLOR[settingValues[2] % OPT_BG_COLOR_COUNT];
    lv_obj_t *screens[] = {
        objects.main,
        objects.all,
        objects.cpu,
        objects.gpu,
        objects.ram_and_disk,
        objects.net,
        objects.agent_status,
        objects.settings
    };
    for (lv_obj_t *scr : screens) {
        if (scr != nullptr) {
            lv_obj_set_style_bg_color(scr, lv_color_hex(bg.bgHex), LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_text_color(scr, lv_color_hex(bg.textHex), LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }

    // 4) Language -> English / Cestina (zachovává zkratky: CPU, GPU, RAM, VRAM, Disk, Net...)
    bool cz = isCzech();

    // All screen
    setStaticOrDynText(objects.cpu_power_label_1,      cz ? "Spotreba"      : "Power");
    setStaticOrDynText(objects.cpu_clock_label_1,      cz ? "Takt"          : "Clock");
    setStaticOrDynText(objects.cpu_temp_label_1,       cz ? "Teplota"       : "Temperature");
    setStaticOrDynText(objects.cpu_fan_label_1,        cz ? "Otacky"        : "Fan speed");
    setStaticOrDynText(objects.gpu_fan_label_1,        cz ? "Otacky"        : "Fan speed");
    setStaticOrDynText(objects.gpu_temp_label_1,       cz ? "Teplota"       : "Temperature");
    setStaticOrDynText(objects.gpu_clock_label_1,      cz ? "Takt"          : "Clock");
    setStaticOrDynText(objects.gpu_power_label_1,      cz ? "Spotreba"      : "Power");
    setStaticOrDynText(objects.gpu_vram_usage_label_1, cz ? "Vyuziti VRAM"  : "VRAM usage");
    setStaticOrDynText(objects.disk_title_label_1,     cz ? "Systemovy disk": "System disk");
    setStaticOrDynText(objects.disk_temp_label_1,      cz ? "Teplota"       : "Temperature");
    setStaticOrDynText(objects.disk_used_label_1,      cz ? "Vyuzito"       : "Used");
    setStaticOrDynText(objects.disk_capacity_label_1,  cz ? "Kapacita"      : "Capacity");
    setStaticOrDynText(objects.ram_used_label_1,       cz ? "Vyuzito"       : "Used");
    setStaticOrDynText(objects.ram_capacity_label_1,   cz ? "Kapacita"      : "Capacity");
    setStaticOrDynText(objects.net_download_label_1,   cz ? "Stahovani"     : "Download");
    setStaticOrDynText(objects.net_upload_label_1,     cz ? "Nahravani"     : "Upload");

    // CPU screen
    setStaticOrDynText(objects.cpu_usage_label, cz ? "Vyuziti"  : "Usage");
    setStaticOrDynText(objects.cpu_temp_label,  cz ? "Teplota"  : "Temperature");
    setStaticOrDynText(objects.cpu_clock_label, cz ? "Takt"     : "Clock");
    setStaticOrDynText(objects.cpu_fan_label,   cz ? "Otacky"   : "Fan speed");
    setStaticOrDynText(objects.cpu_power_label, cz ? "Spotreba" : "Power");

    // GPU screen
    setStaticOrDynText(objects.gpu_vram_usage_label, cz ? "Vyuziti VRAM" : "VRAM usage");
    setStaticOrDynText(objects.gpu_usage_label,      cz ? "Vyuziti"      : "Usage");
    setStaticOrDynText(objects.gpu_temp_label,       cz ? "Teplota"      : "Temperature");
    setStaticOrDynText(objects.gpu_fan_label,        cz ? "Otacky"       : "Fan speed");
    setStaticOrDynText(objects.gpu_power_label,      cz ? "Spotreba"     : "Power");
    setStaticOrDynText(objects.gpu_clock_label,      cz ? "Takt jadra"   : "Core clock");

    // RAM & Disk screen
    setStaticOrDynText(objects.ram_capacity_label,  cz ? "Kapacita"       : "Capacity");
    setStaticOrDynText(objects.ram_used_label,      cz ? "Vyuzito"        : "Used");
    setStaticOrDynText(objects.disk_title_label,    cz ? "Systemovy disk" : "System disk");
    setStaticOrDynText(objects.disk_temp_label,     cz ? "Teplota"        : "Temperature");
    setStaticOrDynText(objects.disk_used_label,     cz ? "Vyuzito"        : "Used");
    setStaticOrDynText(objects.disk_capacity_label, cz ? "Kapacita"       : "Capacity");

    // Net screen
    setStaticOrDynText(objects.net_download_label,  cz ? "Stahovani" : "Download");
    setStaticOrDynText(objects.net_upload_label,    cz ? "Nahravani" : "Upload");
    setStaticOrDynText(objects.net_down_peak_label, cz ? "Max"       : "Peak");
    setStaticOrDynText(objects.net_up_peak_label,   cz ? "Max"       : "Peak");

    // Agent status screen
    setStaticOrDynText(objects.ai_agent_status_label, cz ? "Stav agenta"       : "Agent status");
    setStaticOrDynText(objects.llm_status_label,      cz ? "Stav"              : "Status");
    setStaticOrDynText(objects.llm_tool_label,        cz ? "Nastroj"           : "Tool calling");
    setStaticOrDynText(objects.llm_tok_per_sec_label, cz ? "Tokeny za sekundu" : "Tokens per second");
    setStaticOrDynText(objects.llm_mem_usage_label,   cz ? "Vyuziti pameti"    : "Memory usage");
    setStaticOrDynText(objects.llm_context_win_label, cz ? "Kontextove okno"   : "Context window");

    // Settings screen
    setStaticOrDynText(objects.set_label,                      cz ? "Nastaveni"        : "Settings");
    setStaticOrDynText(objects.set_colour_all_pages_ui_label,  cz ? "Barva"            : "Colour");
    setStaticOrDynText(objects.set_colour_indicator_label,     cz ? "Barva indikatoru" : "Indicator colour");
    setStaticOrDynText(objects.set_colour_bg_label,            cz ? "Barva pozadi"     : "Background colour");
    setStaticOrDynText(objects.set_lang_label,                 cz ? "Jazyk"            : "Language");
}

static const char *getSettingValueText(int8_t idx) {
    bool cz = isCzech();
    switch (idx) {
        case 0: return cz ? OPT_UI_COLOR[settingValues[0] % OPT_UI_COLOR_COUNT].cz
                          : OPT_UI_COLOR[settingValues[0] % OPT_UI_COLOR_COUNT].en;
        case 1: return cz ? OPT_IND_COLOR[settingValues[1] % OPT_IND_COLOR_COUNT].cz
                          : OPT_IND_COLOR[settingValues[1] % OPT_IND_COLOR_COUNT].en;
        case 2: return cz ? OPT_BG_COLOR[settingValues[2] % OPT_BG_COLOR_COUNT].cz
                          : OPT_BG_COLOR[settingValues[2] % OPT_BG_COLOR_COUNT].en;
        case 3: return OPT_LANG[settingValues[3] % OPT_LANG_COUNT];
        default: return "?";
    }
}

// === Vizuální aktualizace stránky Nastavení ===
static void refreshSettingsUI() {
    lv_obj_t *labels[4] = {
        objects.set_colour_all_pages_ui_label,
        objects.set_colour_indicator_label,
        objects.set_colour_bg_label,
        objects.set_lang_label
    };
    lv_obj_t *values[4] = {
        objects.set_colour_all_pages_ui_text,
        objects.set_colour_indicator_text,
        objects.set_colour_bg_text,
        objects.set_lang_text
    };

    const BgPalette &bg = OPT_BG_COLOR[settingValues[2] % OPT_BG_COLOR_COUNT];
    bool isLightBg = ((settingValues[2] % OPT_BG_COLOR_COUNT) == 2);
    lv_color_t normalTextCol = lv_color_hex(bg.textHex);
    lv_color_t focusBorderCol = isLightBg ? lv_color_hex(0x111111) : lv_color_hex(0xFFFFFF);
    lv_color_t editAccentCol  = isLightBg ? lv_color_hex(0x0066CC) : lv_color_hex(0x00D4FF);

    for (int i = 0; i < 4; ++i) {
        setStaticOrDynText(values[i], getSettingValueText(i));

        bool isSelected = (i == settingsSelectedIdx);

        // Zvýraznění názvu řádku (režim výběru řádku)
        if (labels[i] != nullptr) {
            lv_obj_set_style_pad_hor(labels[i], 8, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_pad_ver(labels[i], 4, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_radius(labels[i], 6, LV_PART_MAIN | LV_STATE_DEFAULT);
            if (isSelected && !settingsEditMode) {
                lv_obj_set_style_border_width(labels[i], 2, LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_border_color(labels[i], focusBorderCol, LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_border_opa(labels[i], LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
            } else {
                lv_obj_set_style_border_width(labels[i], 0, LV_PART_MAIN | LV_STATE_DEFAULT);
            }
        }

        // Zvýraznění hodnoty (režim editace po 1. kliku SW)
        if (values[i] != nullptr) {
            lv_obj_set_style_pad_hor(values[i], 8, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_pad_ver(values[i], 4, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_radius(values[i], 6, LV_PART_MAIN | LV_STATE_DEFAULT);
            if (isSelected && settingsEditMode) {
                lv_obj_set_style_border_width(values[i], 2, LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_border_color(values[i], editAccentCol, LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_border_opa(values[i], LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_text_color(values[i], editAccentCol, LV_PART_MAIN | LV_STATE_DEFAULT);
            } else {
                lv_obj_set_style_border_width(values[i], 0, LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_text_color(values[i], normalTextCol, LV_PART_MAIN | LV_STATE_DEFAULT);
            }
        }
    }
}

static void switchToScreen(enum ScreensEnum target, bool persist = true) {
    enum ScreensEnum current = getActiveScreenEnum();
    if (current != SCREEN_ID_SETTINGS && target == SCREEN_ID_SETTINGS) {
        lastNonSettingsScreen = current;
    }

    if (target != SCREEN_ID_SETTINGS) {
        settingsEditMode = false;
    }

    loadScreen(target);
    if (target == SCREEN_ID_SETTINGS) {
        refreshSettingsUI();
    } else {
        updateUiWidgets();
    }

    if (persist && target != SCREEN_ID_SETTINGS) {
        persist_screen_selection(target);
    }
}

static void wakeDisplay(const char *source) {
    manualSleepMode = false;
    setBacklight(true);
    if (lastStatTimeMs > 0) {
        lastStatTimeMs = millis();
    }
    hwLogf("[HW] Displej rozsvicen (%s)", source);
}

static bool isColorComboValid(uint8_t uiIdx, uint8_t indIdx, uint8_t bgIdx) {
    ColorId uiId  = OPT_UI_COLOR[uiIdx % OPT_UI_COLOR_COUNT].id;
    ColorId indId = OPT_IND_COLOR[indIdx % OPT_IND_COLOR_COUNT].id;
    bool isLightBg = ((bgIdx % OPT_BG_COLOR_COUNT) == 2);

    // Žádné 2 stejné barvy mezi Colour a Indicator colour
    if (uiId == indId) {
        return false;
    }
    // Na světlém pozadí zakázat bílou barvu (byla by nečitelná / splývala by s pozadím)
    if (isLightBg && (uiId == COLOR_WHITE || indId == COLOR_WHITE)) {
        return false;
    }
    return true;
}

static void ensureValidColorCombo() {
    uint8_t bg = settingValues[2] % OPT_BG_COLOR_COUNT;
    if (isColorComboValid(settingValues[0], settingValues[1], bg)) {
        return;
    }
    // Nejdřív zkusit posunout barvu indikátoru na nejbližší platnou
    for (uint8_t step = 1; step < OPT_IND_COLOR_COUNT; ++step) {
        uint8_t cand = (uint8_t)((settingValues[1] + step) % OPT_IND_COLOR_COUNT);
        if (isColorComboValid(settingValues[0], cand, bg)) {
            settingValues[1] = cand;
            return;
        }
    }
    // Pokud koliduje Colour (např. White na Light pozadí), posunout Colour
    for (uint8_t step = 1; step < OPT_UI_COLOR_COUNT; ++step) {
        uint8_t cand = (uint8_t)((settingValues[0] + step) % OPT_UI_COLOR_COUNT);
        if (isColorComboValid(cand, settingValues[1], bg)) {
            settingValues[0] = cand;
            return;
        }
    }
}

static void cycleSettingValue(int8_t dir) {
    static const uint8_t counts[4] = {
        OPT_UI_COLOR_COUNT,
        OPT_IND_COLOR_COUNT,
        OPT_BG_COLOR_COUNT,
        OPT_LANG_COUNT
    };
    uint8_t cnt = counts[settingsSelectedIdx];

    if (settingsSelectedIdx == 0 || settingsSelectedIdx == 1) {
        // Přeskočit kombinace se 2 stejnými barvami (nebo bílou na světlém pozadí)
        uint8_t nextVal = settingValues[settingsSelectedIdx];
        for (uint8_t attempt = 0; attempt < cnt; ++attempt) {
            nextVal = (uint8_t)((nextVal + dir + cnt) % cnt);
            uint8_t uiIdx  = (settingsSelectedIdx == 0) ? nextVal : settingValues[0];
            uint8_t indIdx = (settingsSelectedIdx == 1) ? nextVal : settingValues[1];
            if (isColorComboValid(uiIdx, indIdx, settingValues[2])) {
                settingValues[settingsSelectedIdx] = nextVal;
                break;
            }
        }
    } else {
        settingValues[settingsSelectedIdx] = (uint8_t)((settingValues[settingsSelectedIdx] + dir + cnt) % cnt);
        if (settingsSelectedIdx == 2) {
            // Při přepnutí na světlé pozadí automaticky vyřešit případný konflikt s bílou
            ensureValidColorCombo();
        }
    }

    applyAllUserSettings();
    refreshSettingsUI();
    hwLogf("[HW] Settings zmena hodnoty: %s = %s",
           settingRowName(settingsSelectedIdx), getSettingValueText(settingsSelectedIdx));
}

static void handleEncoderStep(int8_t dir) {
    if (!isBacklightOn) {
        wakeDisplay("enkoder");
        return; // První pootočení jen probudí displej
    }

    enum ScreensEnum active = getActiveScreenEnum();
    if (active == SCREEN_ID_SETTINGS) {
        if (!settingsEditMode) {
            settingsSelectedIdx = (int8_t)((settingsSelectedIdx + dir + 4) % 4);
            refreshSettingsUI();
            hwLogf("[HW] Settings kurzor (%+d): %s [%s]",
                   (int)dir, settingRowName(settingsSelectedIdx), getSettingValueText(settingsSelectedIdx));
        } else {
            cycleSettingValue(dir);
        }
        return;
    }

    // Cyklické přepínání 7 stránek (bez SCREEN_ID_MAIN)
    int foundIdx = -1;
    for (size_t i = 0; i < ENCODER_PAGE_COUNT; ++i) {
        if (ENCODER_PAGES[i] == active) {
            foundIdx = (int)i;
            break;
        }
    }

    int nextIdx = 0;
    if (foundIdx >= 0) {
        nextIdx = (foundIdx + dir + (int)ENCODER_PAGE_COUNT) % (int)ENCODER_PAGE_COUNT;
    } else {
        // Z obrazovky Main: doprava -> All, doleva -> Wallpaper
        nextIdx = (dir > 0) ? 0 : (int)(ENCODER_PAGE_COUNT - 1);
    }

    enum ScreensEnum target = ENCODER_PAGES[nextIdx];
    hwLogf("[HW] Enkoder %+d -> %s (id=%d)", (int)dir, screenName(target), (int)target);
    switchToScreen(target, true);
}

// Debounce helper: vrací true při změně stabilního stavu
static bool updateButton(DebouncedButton &b, uint8_t p0, uint8_t p1, uint32_t now, bool &outPressedEdge, bool &outReleasedEdge) {
    outPressedEdge = false;
    outReleasedEdge = false;

    bool rawHigh = (((b.port == 0 ? p0 : p1) >> b.bit) & 1) != 0;
    if (rawHigh != b.lastRawHigh) {
        b.lastRawHigh = rawHigh;
        b.lastEdgeMs = now;
    }

    if ((now - b.lastEdgeMs) >= DEBOUNCE_MS && rawHigh != b.stableHigh) {
        b.stableHigh = rawHigh;
        if (!b.stableHigh) {
            b.pressedAtMs = now;
            b.longPressFired = false;
            outPressedEdge = true;
        } else {
            outReleasedEdge = true;
        }
        return true;
    }
    return false;
}

// === Veřejné API ===
bool hw_controls_init() {
    awAddr = 0;
    awReady = false;

    // Načtení uložených voleb nastavení z NVS (zabalené v 1x uint32_t)
    Preferences p;
    p.begin("openfront", true);
    uint32_t packed = p.getUInt("user_set", 0);
    p.end();
    settingValues[0] = (uint8_t)((packed & 0xFFu) % OPT_UI_COLOR_COUNT);
    settingValues[1] = (uint8_t)(((packed >> 8) & 0xFFu) % OPT_IND_COLOR_COUNT);
    settingValues[2] = (uint8_t)(((packed >> 16) & 0xFFu) % OPT_BG_COLOR_COUNT);
    settingValues[3] = (uint8_t)(((packed >> 24) & 0xFFu) % OPT_LANG_COUNT);
    ensureValidColorCombo();

    applyAllUserSettings();
    refreshSettingsUI();

    // Vyhledání AW9523B v rozsahu 0x58..0x5B a ověření Chip ID (0x23)
    for (uint8_t addr = 0x58; addr <= 0x5B; ++addr) {
        uint8_t id = 0;
        if (awReadReg(addr, AW_REG_ID, id) && id == AW_EXPECTED_ID) {
            awAddr = addr;
            break;
        }
    }

    if (awAddr == 0) {
        hwLogf("[HW] AW9523B nenalezen na I2C (0x58..0x5B) - tlacitka/enkoder vypnuty.");
        return false;
    }

    // BEZPEČNÁ KONFIGURACE: okamžitě přepnout všech 16 pinů do režimu GPIO INPUT
    bool ok = true;
    ok &= awWriteReg(awAddr, AW_REG_MODE_P0,   0xFF);
    ok &= awWriteReg(awAddr, AW_REG_MODE_P1,   0xFF);
    ok &= awWriteReg(awAddr, AW_REG_CONFIG_P0, 0xFF);
    ok &= awWriteReg(awAddr, AW_REG_CONFIG_P1, 0xFF);

    uint8_t cfg0 = 0, cfg1 = 0;
    ok &= awReadReg(awAddr, AW_REG_CONFIG_P0, cfg0);
    ok &= awReadReg(awAddr, AW_REG_CONFIG_P1, cfg1);

    if (!ok || cfg0 != 0xFF || cfg1 != 0xFF) {
        hwLogf("[HW] Chyba konfigurace AW9523B (cfg0=0x%02X, cfg1=0x%02X)", cfg0, cfg1);
        return false;
    }

    uint8_t p0 = 0xFF, p1 = 0xFF;
    if (!awReadPorts(p0, p1)) {
        hwLogf("[HW] Nelze precist pocatecni stav AW9523B.");
        return false;
    }

    uint32_t now = millis();
    auto initBtn = [&](DebouncedButton &b) {
        bool high = (((b.port == 0 ? p0 : p1) >> b.bit) & 1) != 0;
        b.stableHigh = high;
        b.lastRawHigh = high;
        b.lastEdgeMs = now;
        b.pressedAtMs = 0;
        b.longPressFired = false;
        b.swallowUntilRelease = false;
    };
    initBtn(btnRed);
    initBtn(btnMid);
    initBtn(btnLeft);
    initBtn(btnSw);

    uint8_t clk = (p1 >> BIT_ENC_CLK) & 1;
    uint8_t dt  = (p1 >> BIT_ENC_DT)  & 1;
    encPrevAB = (clk << 1) | dt;
    encQuarterSteps = 0;

    awReady = true;
    hwLogf("[HW] AW9523B inicializovan na adrese 0x%02X (vsech 16 pinu = INPUT).", awAddr);
    return true;
}

void hw_controls_on_screen_changed(enum ScreensEnum newScreen) {
    if (newScreen != SCREEN_ID_SETTINGS) {
        lastNonSettingsScreen = newScreen;
        settingsEditMode = false;
    } else {
        refreshSettingsUI();
    }
}

bool hw_controls_handle_touch_wake(bool pressed) {
    if (pressed) {
        if (!isBacklightOn) {
            wakeDisplay("dotyk");
            touchWakeSwallow = true;
            return true;
        }
        if (touchWakeSwallow) {
            return true; // Spolknout celý probouzecí dotyk až do uvolnění prstu
        }
        return false;
    } else {
        touchWakeSwallow = false;
        return false;
    }
}

bool hw_controls_is_manual_sleep() {
    return manualSleepMode;
}

void hw_controls_poll_lvgl() {
    if (!awReady) {
        return;
    }

    uint8_t p0 = 0xFF, p1 = 0xFF;
    if (!awReadPorts(p0, p1)) {
        return;
    }

    uint32_t now = millis();
    bool pressed = false, released = false;

    // 1) Červené tlačítko (PA1) -> Krátce All / Dlouze Agent status
    updateButton(btnRed, p0, p1, now, pressed, released);
    if (pressed) {
        if (!isBacklightOn) {
            wakeDisplay("cervene tlacitko");
            btnRed.swallowUntilRelease = true;
        }
    }
    if (!btnRed.stableHigh && !btnRed.swallowUntilRelease && !btnRed.longPressFired) {
        if ((now - btnRed.pressedAtMs) >= LONG_PRESS_MS) {
            btnRed.longPressFired = true;
            hwLogf("[HW] Cervene tlacitko (PA1, dlouhy stisk) -> Agent status");
            switchToScreen(SCREEN_ID_AGENT_STATUS, true);
        }
    }
    if (released) {
        if (!btnRed.swallowUntilRelease && !btnRed.longPressFired) {
            hwLogf("[HW] Cervene tlacitko (PA1, kratky stisk) -> All");
            switchToScreen(SCREEN_ID_ALL, true);
        }
        btnRed.swallowUntilRelease = false;
        btnRed.longPressFired = false;
    }

    // 2) Bílé prostřední tlačítko (PA2) -> Krátce Wallpaper / Dlouze zhasnout displej
    updateButton(btnMid, p0, p1, now, pressed, released);
    if (pressed) {
        if (!isBacklightOn) {
            wakeDisplay("stredni tlacitko");
            btnMid.swallowUntilRelease = true;
        }
    }
    if (!btnMid.stableHigh && !btnMid.swallowUntilRelease && !btnMid.longPressFired) {
        if ((now - btnMid.pressedAtMs) >= LONG_PRESS_MS) {
            btnMid.longPressFired = true;
            manualSleepMode = true;
            setBacklight(false);
            hwLogf("[HW] Stredni tlacitko (PA2, dlouhy stisk) -> Zhasnuti displeje");
        }
    }
    if (released) {
        if (!btnMid.swallowUntilRelease && !btnMid.longPressFired) {
            hwLogf("[HW] Stredni tlacitko (PA2, kratky stisk) -> Wallpaper");
            switchToScreen(SCREEN_ID_WALLPAPER, true);
        }
        btnMid.swallowUntilRelease = false;
        btnMid.longPressFired = false;
    }

    // 3) Bílé levé tlačítko (PA3) -> Nastavení / návrat na poslední stránku
    updateButton(btnLeft, p0, p1, now, pressed, released);
    if (pressed) {
        if (!isBacklightOn) {
            wakeDisplay("leve tlacitko");
            btnLeft.swallowUntilRelease = true;
        } else {
            if (getActiveScreenEnum() != SCREEN_ID_SETTINGS) {
                hwLogf("[HW] Leve tlacitko (PA3) -> Settings (navrat bude na: %s)",
                       screenName(getActiveScreenEnum()));
                settingsEditMode = false;
                switchToScreen(SCREEN_ID_SETTINGS, false);
            } else {
                enum ScreensEnum back = (lastNonSettingsScreen >= _SCREEN_ID_FIRST &&
                                         lastNonSettingsScreen <= _SCREEN_ID_LAST &&
                                         lastNonSettingsScreen != SCREEN_ID_SETTINGS)
                                            ? lastNonSettingsScreen
                                            : SCREEN_ID_ALL;
                hwLogf("[HW] Leve tlacitko (PA3) -> Zpet na %s (id=%d)", screenName(back), (int)back);
                settingsEditMode = false;
                switchToScreen(back, true);
            }
        }
    }
    if (released) {
        btnLeft.swallowUntilRelease = false;
    }

    // 4) Tlačítko enkodéru SW (PB1) -> V Nastavení 1. klik = výběr, 2. klik = uložení
    updateButton(btnSw, p0, p1, now, pressed, released);
    if (pressed) {
        if (!isBacklightOn) {
            wakeDisplay("enkoder SW");
            btnSw.swallowUntilRelease = true;
        } else if (getActiveScreenEnum() == SCREEN_ID_SETTINGS) {
            if (!settingsEditMode) {
                settingsEditMode = true;
                refreshSettingsUI();
                hwLogf("[HW] Enkoder SW (PB1) -> Editace: %s [%s]",
                       settingRowName(settingsSelectedIdx), getSettingValueText(settingsSelectedIdx));
            } else {
                settingsEditMode = false;
                refreshSettingsUI();
                persist_user_settings(settingValues[0], settingValues[1], settingValues[2], settingValues[3]);
                hwLogf("[HW] Enkoder SW (PB1) -> Ulozeno: %s = %s (vse: col=%u, ind=%u, bg=%u, lang=%u)",
                       settingRowName(settingsSelectedIdx), getSettingValueText(settingsSelectedIdx),
                       settingValues[0], settingValues[1], settingValues[2], settingValues[3]);
            }
        } else {
            hwLogf("[HW] Enkoder SW (PB1) -> ignorovano (aktivni jen v Settings)");
        }
    }
    if (released) {
        btnSw.swallowUntilRelease = false;
    }

    // 5) Rotační enkodér (CLK = PB3, DT = PB2)
    uint8_t clk = (p1 >> BIT_ENC_CLK) & 1;
    uint8_t dt  = (p1 >> BIT_ENC_DT)  & 1;
    uint8_t currAB = (clk << 1) | dt;
    if (currAB != encPrevAB) {
        int8_t delta = ENC_TABLE[(encPrevAB << 2) | currAB];
        encPrevAB = currAB;
        if (delta != 0) {
            encQuarterSteps += delta;
            if (encQuarterSteps >= 4) {
                encQuarterSteps = 0;
                handleEncoderStep(+1);
            } else if (encQuarterSteps <= -4) {
                encQuarterSteps = 0;
                handleEncoderStep(-1);
            }
        }
    }
}
