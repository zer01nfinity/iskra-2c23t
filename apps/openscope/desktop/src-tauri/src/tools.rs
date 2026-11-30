// The multimeter tools fed by every reading, kept in the backend so they keep
// working while the window is closed: the reading history (trend, histogram,
// Allan deviation), the CSV recorder, the threshold alarm and the battery
// discharge test.
use crate::notify;
use crate::settings::Settings;
use openscope_core::analysis::alarm::{Alarm, AlarmState};
use openscope_core::analysis::battery_test::{BatteryEnd, BatteryTest};
use openscope_core::analysis::meter::{describe_reading, MeterSample};
use openscope_core::analysis::recorder::Recorder;
use openscope_core::protocol::replies::MeterReading;
use openscope_core::snapshot::unix_ms;
use std::collections::VecDeque;
use std::time::SystemTime;

pub const MAX_SAMPLES: usize = 36_000;

pub struct Tools {
    pub samples: VecDeque<MeterSample>,
    pub recorder: Recorder,
    pub alarm: Alarm,
    pub battery: BatteryTest,
}

impl Default for Tools {
    fn default() -> Self {
        Tools {
            samples: VecDeque::new(),
            recorder: Recorder::default(),
            alarm: Alarm::default(),
            battery: BatteryTest::new(Default::default()),
        }
    }
}

impl Tools {
    /// Every reading: history, recorder, alarm, battery test.
    pub fn received(&mut self, r: &MeterReading, t: SystemTime, settings: &Settings, lang: &str) {
        let sample = MeterSample::from_reading(r, unix_ms(t) as f64);
        if let Some(s) = &sample {
            self.samples.push_back(s.clone());
            while self.samples.len() > MAX_SAMPLES {
                self.samples.pop_front();
            }
        }
        if self.recorder.active() {
            self.recorder.add(sample.as_ref());
        }
        if let Some(change) = self.alarm.update(sample.as_ref()) {
            if change != AlarmState::Ok {
                let d = describe_reading(r);
                if settings.alarm_sound {
                    notify::alarm_sound();
                }
                if settings.alarm_notify {
                    let what = match (change, lang) {
                        (AlarmState::Low, "uk") => "нижче порогу",
                        (AlarmState::Low, _) => "below the limit",
                        (_, "uk") => "вище порогу",
                        _ => "above the limit",
                    };
                    notify::notify(&format!("OpenScope: {} {}", d.text, d.unit), what);
                }
            }
        }
        if self.battery.active() && self.battery.add_sample(sample.as_ref()) == Some(BatteryEnd::Cutoff) {
            let title = if lang == "uk" { "Тест батареї завершено" } else { "Battery test finished" };
            notify::notify(title, &format!("{:.0} mAh · {:.2} Wh", self.battery.m_ah(), self.battery.wh()));
        }
    }

    /// Samples of the last `window_s` seconds (0: all), in the newest reading's unit.
    pub fn window(&self, window_s: f64) -> Vec<&MeterSample> {
        let Some(last) = self.samples.back() else { return Vec::new() };
        let from = if window_s > 0.0 { last.t - window_s * 1000.0 } else { f64::MIN };
        self.samples.iter().filter(|s| s.t >= from && s.base == last.base).collect()
    }
}
