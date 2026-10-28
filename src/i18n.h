#pragma once

#include <stdint.h>

// User-visible strings of the meter. The ids (STR_*), the languages (LANG_*)
// and the texts are generated from i18n/*.csv by tools/i18n_gen.py into
// i18n_strings.h/.c; `tr()` returns the active language's text (UTF-8), the
// English text where a translation is missing.
#include "i18n_strings.h"

const char *tr(str_id_t id);
void i18n_set_language(uint8_t lang);
uint8_t i18n_language(void);
const char *i18n_language_name(uint8_t lang);   // native name, e.g. "Українська"
const char *i18n_language_code(uint8_t lang);   // "en", "uk", ... (file names of the previews)
