// UI strings (Ukrainian and English) and the language setting.

export const STRINGS = {
  uk: {
    subtitle: 'F2C23T · ПУЛЬТ', tabDmm: 'МУЛЬТИМЕТР', tabScope: 'ОСЦИЛОГРАФ', tabGen: 'ГЕНЕРАТОР',
    disconnected: 'НЕМАЄ ПРИСТРОЮ', connecting: 'ПІДКЛЮЧЕННЯ…', connected: 'ПІДКЛЮЧЕНО', demo: 'ДЕМО',
    autoRange: 'АВТОДІАПАЗОН', lockedRange: 'ДІАПАЗОН ЗАФІКСОВАНО', perSecond: 'вим./с', trend: 'ТРЕНД', all: 'УСЕ',
    w30: '30 с', w120: '2 хв', w600: '10 хв',
    function: 'ФУНКЦІЯ', controls: 'КЕРУВАННЯ', hold: 'ФІКСАЦІЯ', rel: 'ВІДНОСНО', lock: 'ДІАПАЗОН',
    stats: 'СТАТИСТИКА', reset: 'СКИНУТИ', min: 'МІН', avg: 'СЕР', max: 'МАКС',
    logging: 'ЗАПИС', record: 'ЗАПИСАТИ', stop: 'ЗУПИНИТИ', samples: 'точок', exportCsv: 'ЕКСПОРТ CSV', clear: 'ОЧИСТИТИ',
    device: 'ПРИЛАД', screenshot: 'ЗНІМОК ЕКРАНА', bootloader: 'ЗАВАНТАЖУВАЧ', battery: 'батарея',
    hvDanger: '⚠ НЕБЕЗПЕЧНА НАПРУГА', hvWarn: 'НАПРУГА ≥ 30 В', overload: 'ПЕРЕВАНТАЖЕННЯ', beyondRange: 'ПОЗА ДІАПАЗОНОМ',
    notDmm: 'Прилад не на екрані мультиметра — натисніть, щоб перейти',
    bootConfirm: 'Перезавантажити прилад у режим оновлення (bootloader)?\n\nПрограма буде стерта до наступної прошивки: після цього запустіть scripts/flash_macos.py.',
    bootDone: 'Прилад перейшов у bootloader. Прошийте: python3 scripts/flash_macos.py <образ>',
    bootUnsupported: 'Ця прошивка або апаратна версія не вміє входити в bootloader з USB',
    shotSaved: 'Збережено', shotHint: 'Клацніть на знімок, щоб зберегти PNG', exported: 'CSV збережено',
    noData: 'Немає даних для експорту', lost: 'Зʼєднання втрачено', err: 'Помилка', connectHint: 'Натисніть, щоб підключити',
    pickPort: 'Підключіть OpenScope по USB', saveFailed: 'Не вдалося зберегти',
    m_AUTO: 'авто', m_DCV: 'пост. U', m_ACV: 'змін. U', m_RES: 'опір', m_DIODE: 'діод', m_CAP: 'ємність', m_LIVE: 'фаза',
    m_TEMP: 'темп.', m_AC10A: 'змін. 10A', m_DC10A: 'пост. 10A', m_ACMA: 'змін. mA', m_DCMA: 'пост. mA',
    d_short: 'КОРОТКЕ / ПРОДЗВІН', d_schottky: 'ШОТТКІ / Ge', d_si: 'КРЕМНІЄВИЙ', d_double: 'ДВА ПЕРЕХОДИ',
    d_led: 'СВІТЛОДІОД', d_high: 'ВИЩЕ 3.6 В', d_open: 'ОБРИВ / ЗВОРОТНО',
    live_yes: 'ФАЗА ВИЯВЛЕНА', live_no: 'фази немає',
  },
  en: {
    subtitle: 'F2C23T · REMOTE', tabDmm: 'MULTIMETER', tabScope: 'SCOPE', tabGen: 'GENERATOR',
    disconnected: 'NO DEVICE', connecting: 'CONNECTING…', connected: 'CONNECTED', demo: 'DEMO',
    autoRange: 'AUTO RANGE', lockedRange: 'RANGE LOCKED', perSecond: 'rdg/s', trend: 'TREND', all: 'ALL',
    w30: '30 s', w120: '2 min', w600: '10 min',
    function: 'FUNCTION', controls: 'CONTROLS', hold: 'HOLD', rel: 'REL', lock: 'RANGE',
    stats: 'STATISTICS', reset: 'RESET', min: 'MIN', avg: 'AVG', max: 'MAX',
    logging: 'LOGGING', record: 'RECORD', stop: 'STOP', samples: 'samples', exportCsv: 'EXPORT CSV', clear: 'CLEAR',
    device: 'DEVICE', screenshot: 'SCREENSHOT', bootloader: 'BOOTLOADER', battery: 'battery',
    hvDanger: '⚠ HAZARDOUS VOLTAGE', hvWarn: 'VOLTAGE ≥ 30 V', overload: 'OVERLOAD', beyondRange: 'BEYOND RANGE',
    notDmm: 'The meter is not on the DMM screen — click to switch',
    bootConfirm: 'Reboot the device into the update mode (bootloader)?\n\nThe app is erased until you flash again: run scripts/flash_macos.py afterwards.',
    bootDone: 'Device is in the bootloader. Flash: python3 scripts/flash_macos.py <image>',
    bootUnsupported: 'This firmware or hardware cannot enter the bootloader over USB',
    shotSaved: 'Saved', shotHint: 'Click the screenshot to save it as PNG', exported: 'CSV saved',
    noData: 'Nothing to export', lost: 'Connection lost', err: 'Error', connectHint: 'Click to connect',
    pickPort: 'Plug OpenScope in over USB', saveFailed: 'Could not save',
    m_AUTO: 'auto', m_DCV: 'DC volts', m_ACV: 'AC volts', m_RES: 'ohms', m_DIODE: 'diode', m_CAP: 'capacit.', m_LIVE: 'live wire',
    m_TEMP: 'temp.', m_AC10A: 'AC 10A', m_DC10A: 'DC 10A', m_ACMA: 'AC mA', m_DCMA: 'DC mA',
    d_short: 'SHORT / CONTINUITY', d_schottky: 'SCHOTTKY / Ge', d_si: 'SILICON', d_double: 'TWO JUNCTIONS',
    d_led: 'LED', d_high: 'ABOVE 3.6 V', d_open: 'OPEN / REVERSED',
    live_yes: 'LIVE WIRE DETECTED', live_no: 'no live wire',
  },
};

export const LANGS = Object.keys(STRINGS);

// storage: {getItem, setItem} or null (tests / blocked storage).
export function createI18n({ storage = null, preferred = null } = {}) {
  const read = () => {
    try {
      return storage?.getItem('lang');
    } catch {
      return null;
    }
  };
  let lang = [preferred, read(), 'uk'].find((l) => LANGS.includes(l));
  return {
    get lang() {
      return lang;
    },
    setLang(next) {
      if (!LANGS.includes(next)) return;
      lang = next;
      try {
        storage?.setItem('lang', next);
      } catch {
        /* ignore */
      }
    },
    t(key) {
      return STRINGS[lang][key] ?? STRINGS.en[key] ?? key;
    },
  };
}
