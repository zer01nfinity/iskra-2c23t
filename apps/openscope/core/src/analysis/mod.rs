// Pure analysis of readings and waveforms (no I/O). Ported from the Swift
// app's OpenScopeCore/Analysis, with the same tests.
pub mod alarm;
pub mod battery_test;
pub mod bus_decoder;
pub mod js_format;
pub mod mask;
pub mod meter;
pub mod power;
pub mod pwl;
pub mod recorder;
pub mod references;
pub mod servo;
pub mod spectrum;
pub mod statistics;
pub mod test_script;
pub mod trend_buffer;
pub mod vi_curve;
pub mod wave_measurements;
