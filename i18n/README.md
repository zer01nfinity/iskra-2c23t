# Translations

One set of tables for the meter's firmware and the macOS app. Edit the CSV
files in any spreadsheet (UTF-8); `make i18n` turns them into code.

| File | What |
|---|---|
| `languages.csv` | one row per language: `code`, native `name` (shown in the language menus), `english` name, `firmware` / `app` (1 = included) |
| `firmware.csv` | the meter's strings: `key` (the `STR_<key>` id in `src/`), `section`, one column per language |
| `app.csv` | the app's strings, keyed by the English text of the `t("українською", "in English")` calls of the desktop app |

Empty cells fall back to English.

## Adding a language

1. Add a row at the **end** of `languages.csv` (the row order is the language
   number the meter saves in its settings, so existing rows keep their place).
2. Add a column with the same `code` to `firmware.csv` and `app.csv` and fill it.
3. `make i18n` — regenerates `src/i18n_strings.{h,c}` and
   `apps/openscope/desktop/src/i18n/strings.json`, and reports:
   - **errors**: a firmware string uses a character the meter's fonts do not have
     (the fonts hold ASCII, Latin-1 letters, Ukrainian/Bulgarian Cyrillic,
     ¡ ¿ « » Œ œ and a few symbols; for another script add its range to
     `FULL_RANGES` in `tools/gen_font.py` and run it — mind the flash budget);
   - **warnings**: a firmware string much longer than its English / Ukrainian
     original (the screens were laid out for those), or a missing translation.
4. Check the screens: `make -C tools/preview shots-all` renders every device
   screen in every language to `tools/preview/out-all/<scene>_<code>.png`.
5. `make check`, then `make release` for the firmware and
   `make app` for the desktop app.

## Adding a string

- Firmware: add a row to `firmware.csv` (key, section, English and the other
  languages), `make i18n`, then use `tr(STR_<key>)` in `src/`.
- App: write `t("українською", "in English")` in the Vue/TypeScript (or the
  backend's Rust) code, run
  `python3 tools/i18n_gen.py --extract` (adds the new English keys to
  `app.csv`), translate the new rows, `make i18n`. Use `fill(t(...), …)` with
  `%d` / `%@` / `%.1f` placeholders for values — interpolation inside `t()`
  cannot be looked up.

Several translators can work at once by writing
`{"code": "fr", "firmware": {"KEY": "…"}, "app": {"English text": "…"}}` files
and merging them with `python3 tools/i18n_gen.py --merge fr.json` (it locks the
tables while it writes).
