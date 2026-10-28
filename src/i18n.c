#include "i18n.h"

static uint8_t current_lang = LANG_EN;

extern const char *const *const i18n_tables[LANG_COUNT];
extern const char *const i18n_language_names[LANG_COUNT];
extern const char *const i18n_language_codes[LANG_COUNT];

const char *tr(str_id_t id) {
    const char *s;
    if (id >= STR_COUNT) {
        return "";
    }
    s = i18n_tables[current_lang][id];
    if (!s) {
        s = i18n_tables[LANG_EN][id];
    }
    return s ? s : "";
}

void i18n_set_language(uint8_t lang) {
    current_lang = lang < LANG_COUNT ? lang : (uint8_t)LANG_EN;
}

uint8_t i18n_language(void) {
    return current_lang;
}

const char *i18n_language_name(uint8_t lang) {
    return lang < LANG_COUNT ? i18n_language_names[lang] : i18n_language_names[LANG_EN];
}

const char *i18n_language_code(uint8_t lang) {
    return lang < LANG_COUNT ? i18n_language_codes[lang] : i18n_language_codes[LANG_EN];
}
