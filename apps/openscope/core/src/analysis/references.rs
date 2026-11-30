// Reference waveforms (REF A / REF B): copies of a capture drawn dimmed
// under the live trace, exportable as JSON ("openscope-ref" version 1, the
// same file the desktop app and the Swift app write and read).
use super::js_format;
use crate::protocol::replies::WaveCapture;
use serde::{Deserialize, Serialize, Serializer};
use serde_json::Value;
use std::collections::BTreeMap;
use std::time::SystemTime;

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
pub enum RefSlot {
    A,
    B,
}

impl RefSlot {
    pub const ALL: [RefSlot; 2] = [RefSlot::A, RefSlot::B];

    pub fn as_str(self) -> &'static str {
        match self {
            RefSlot::A => "A",
            RefSlot::B => "B",
        }
    }
}

/// Numbers as JavaScript and Swift's JSONEncoder write them: 3 rather than 3.0.
fn js_number(v: f64) -> Value {
    if v == v.trunc() && v.abs() < 1e15 {
        Value::from(v as i64)
    } else {
        serde_json::Number::from_f64(v).map_or(Value::Null, Value::Number)
    }
}

fn js_numbers<S: Serializer>(v: &[f64], s: S) -> Result<S::Ok, S::Error> {
    s.collect_seq(v.iter().map(|x| js_number(*x)))
}

fn js_f64<S: Serializer>(v: &f64, s: S) -> Result<S::Ok, S::Error> {
    js_number(*v).serialize(s)
}

/// Fields in key order, as the Swift app sorted them.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RefWaveform {
    #[serde(serialize_with = "js_numbers")]
    pub ch1: Vec<f64>,
    #[serde(serialize_with = "js_numbers")]
    pub ch2: Vec<f64>,
    pub label: String,
    #[serde(serialize_with = "js_f64")]
    pub sample_ns: f64,
    #[serde(serialize_with = "js_numbers")]
    pub vdiv_mv: Vec<f64>,
}

#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum RefError {
    #[error("not an OpenScope reference file")]
    NotReferenceFile,
    #[error("bad reference {}", .0.as_str())]
    BadReference(RefSlot),
}

#[derive(Serialize)]
struct RefFile<'a> {
    format: &'a str,
    refs: BTreeMap<&'static str, &'a RefWaveform>,
    version: i64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct RefStore {
    pub slots: BTreeMap<RefSlot, RefWaveform>,
    pub visible: bool,
}

impl Default for RefStore {
    fn default() -> Self {
        RefStore { slots: BTreeMap::new(), visible: true }
    }
}

impl RefStore {
    pub const FORMAT: &'static str = "openscope-ref";

    pub fn new() -> Self {
        Self::default()
    }

    pub fn get(&self, slot: RefSlot) -> Option<&RefWaveform> {
        self.slots.get(&slot)
    }

    /// Stores a copy of a capture; an empty label becomes the UTC time "HH:MM:SS" of `now`.
    pub fn save(&mut self, slot: RefSlot, wave: &WaveCapture, label: &str, now: SystemTime) {
        let label = if label.is_empty() {
            js_format::iso_timestamp(now).chars().skip(11).take(8).collect()
        } else {
            label.to_string()
        };
        self.slots.insert(
            slot,
            RefWaveform {
                ch1: wave.ch1.clone(),
                ch2: wave.ch2.clone(),
                label,
                sample_ns: wave.sample_ns,
                vdiv_mv: wave.vdiv_mv.to_vec(),
            },
        );
    }

    /// Clears one slot, or both when `slot` is None.
    pub fn clear(&mut self, slot: Option<RefSlot>) {
        match slot {
            Some(s) => {
                self.slots.remove(&s);
            }
            None => self.slots.clear(),
        }
    }

    pub fn any(&self) -> bool {
        !self.slots.is_empty()
    }

    /// The export file: {"format":"openscope-ref","refs":{"A":{...}},"version":1}
    pub fn json_string(&self) -> String {
        let refs = self.slots.iter().map(|(k, v)| (k.as_str(), v)).collect();
        serde_json::to_string(&RefFile { format: Self::FORMAT, refs, version: 1 }).unwrap_or_default()
    }

    /// Loads refs from exported JSON; returns the slots loaded. Fails with
    /// `RefError` for another file or a malformed reference (slots loaded
    /// before the bad one stay loaded, like the JS version).
    pub fn load_json(&mut self, data: &[u8]) -> Result<Vec<RefSlot>, RefError> {
        let file: Value = serde_json::from_slice(data).map_err(|_| RefError::NotReferenceFile)?;
        let format = file.get("format").and_then(Value::as_str);
        let refs = file.get("refs").and_then(Value::as_object);
        let (Some(Self::FORMAT), Some(refs)) = (format, refs) else { return Err(RefError::NotReferenceFile) };
        let numbers =
            |e: &Value, key: &str| -> Option<Vec<f64>> { e.get(key)?.as_array()?.iter().map(Value::as_f64).collect() };
        let mut loaded = Vec::new();
        for s in RefSlot::ALL {
            let Some(e) = refs.get(s.as_str()).filter(|e| !e.is_null()) else { continue };
            let ch1 = numbers(e, "ch1");
            let ch2 = numbers(e, "ch2");
            let sample_ns = e.get("sampleNs").and_then(Value::as_f64);
            let (Some(ch1), Some(ch2), Some(sample_ns)) = (ch1, ch2, sample_ns) else {
                return Err(RefError::BadReference(s));
            };
            if ch1.len() <= 1
                || ch1.len() > 65536
                || ch1.len() != ch2.len()
                || !sample_ns.is_finite()
                || sample_ns <= 0.0
            {
                return Err(RefError::BadReference(s));
            }
            let label = match e.get("label") {
                Some(Value::String(l)) => Some(l.clone()),
                Some(Value::Number(n)) => n.as_f64().filter(|l| *l != 0.0).map(js_format::number),
                _ => None,
            };
            let label = label.filter(|l| !l.is_empty()).unwrap_or_else(|| s.as_str().to_string());
            let vdiv_mv = numbers(e, "vdivMv").map_or(vec![0.0, 0.0], |v| v.into_iter().take(2).collect());
            self.slots.insert(s, RefWaveform { ch1, ch2, label: label.chars().take(40).collect(), sample_ns, vdiv_mv });
            loaded.push(s);
        }
        Ok(loaded)
    }
}
