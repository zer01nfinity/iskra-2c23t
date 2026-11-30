// Recording of samples and CSV export.
use super::js_format::{self, CSV_BOM};
use super::meter::MeterSample;
use std::collections::VecDeque;
use std::time::SystemTime;

#[derive(Debug, Clone, PartialEq)]
pub struct Recorder {
    limit: usize,
    rows: VecDeque<MeterSample>,
    start: f64,
    active: bool,
    pending_note: String,
    marks: usize,
}

impl Default for Recorder {
    fn default() -> Self {
        Self::new(2_000_000)
    }
}

impl Recorder {
    pub fn new(limit: usize) -> Self {
        Recorder {
            limit: limit.max(1),
            rows: VecDeque::new(),
            start: 0.0,
            active: false,
            pending_note: String::new(),
            marks: 0,
        }
    }

    pub fn limit(&self) -> usize {
        self.limit
    }

    pub fn rows(&self) -> &VecDeque<MeterSample> {
        &self.rows
    }

    /// Start of the recording, ms.
    pub fn start(&self) -> f64 {
        self.start
    }

    pub fn active(&self) -> bool {
        self.active
    }

    /// Marker text waiting for the next sample.
    pub fn pending_note(&self) -> &str {
        &self.pending_note
    }

    /// Markers placed since the last clear.
    pub fn marks(&self) -> usize {
        self.marks
    }

    pub fn count(&self) -> usize {
        self.rows.len()
    }

    /// Starts or pauses recording; a new recording starts its clock at `now` (ms).
    pub fn toggle(&mut self, now: f64) {
        self.active = !self.active;
        if self.active && self.rows.is_empty() {
            self.start = now;
        }
    }

    pub fn add(&mut self, sample: Option<&MeterSample>) {
        let Some(sample) = sample.filter(|_| self.active) else { return };
        let mut sample = sample.clone();
        if self.rows.len() >= self.limit {
            self.rows.pop_front();
        }
        if !self.pending_note.is_empty() {
            sample.note = Some(std::mem::take(&mut self.pending_note));
        }
        self.rows.push_back(sample);
    }

    /// A marker: the text goes into the "note" column of the next sample.
    /// False (ignored) while not recording.
    pub fn mark(&mut self, text: &str) -> bool {
        if !self.active {
            return false;
        }
        self.pending_note =
            if self.pending_note.is_empty() { text.to_string() } else { format!("{}; {text}", self.pending_note) };
        self.marks += 1;
        true
    }

    pub fn clear(&mut self, now: f64) {
        self.rows.clear();
        self.start = now;
        self.pending_note.clear();
        self.marks = 0;
    }

    /// Whole seconds from the start to the last sample.
    pub fn duration_s(&self) -> i64 {
        match self.rows.back() {
            Some(last) => js_format::round((last.t - self.start) / 1000.0) as i64,
            None => 0,
        }
    }

    pub fn csv(&self) -> String {
        Self::csv_of(&self.rows, self.start)
    }

    fn field(s: &str) -> String {
        if s.contains(['"', ',', '\n', '\r']) {
            format!("\"{}\"", s.replace('"', "\"\""))
        } else {
            s.to_string()
        }
    }

    /// UTF-8 with a BOM so spreadsheet apps show "Ω", "µ" and "°C" correctly.
    /// time,elapsed_s,value,unit,value_si,unit_si,mode,relative,note
    pub fn csv_of<'a>(rows: impl IntoIterator<Item = &'a MeterSample>, start: f64) -> String {
        let mut out = String::from(CSV_BOM);
        out.push_str("time,elapsed_s,value,unit,value_si,unit_si,mode,relative,note");
        for r in rows {
            let cells = [
                js_format::iso_timestamp_ms(r.t),
                js_format::fixed((r.t - start) / 1000.0, 3),
                r.raw.clone(),
                r.unit.clone(),
                js_format::precision(r.v, 7),
                r.base.clone(),
                r.mode.clone(),
                if r.rel { "1" } else { "0" }.to_string(),
                r.note.clone().unwrap_or_default(),
            ];
            out.push('\n');
            out.push_str(&cells.iter().map(|c| Self::field(c)).collect::<Vec<_>>().join(","));
        }
        out.push('\n');
        out
    }

    /// File name stamp: "2026-10-28-12-34-56" (UTC).
    pub fn file_stamp(date: SystemTime) -> String {
        js_format::iso_timestamp(date).chars().take(19).collect::<String>().replace([':', 'T'], "-")
    }
}
