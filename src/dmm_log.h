#pragma once

#include <stdint.h>

// Multimeter data logger (pure, host-tested): samples the reading shown on the
// screen at a fixed interval into RAM and renders the samples as a CSV file
// for the internal drive (LOG_nn.CSV). When the buffer fills, the caller saves
// it and recording continues into the next file; the time column keeps
// counting from the start of the recording.
enum {
    DMM_LOG_CAPACITY = 384,   // samples per file (3 KB of RAM)
    DMM_LOG_VALUE_LEN = 7,    // "-12.345", "OPEN"
    DMM_LOG_INTERVAL_MAX_S = 3600,
    DMM_LOG_ROW_MAX = 96,
};

typedef struct {
    char value[DMM_LOG_VALUE_LEN];   // display text, not NUL-terminated when full
    uint8_t unit;                    // index into the log's unit table, 0 = none
} dmm_log_sample_t;

typedef struct {
    uint8_t active;
    uint8_t mode;              // DMM_MODE_* when recording started (CSV header)
    uint8_t first_due;         // the first sample is taken on the next tick
    uint16_t interval_s;
    uint16_t count;            // samples in the buffer
    uint16_t files;            // files saved during this recording
    uint32_t elapsed_ms;       // since the last sample
    uint32_t first_index;      // sample number of samples[0] since the start
    const char *version;       // firmware version for the CSV header
    // CSV render cursor (rendering is sequential; a seek back restarts it)
    uint32_t cur_offset;
    uint16_t cur_row;          // row of the file (0, 1: header lines)
    uint8_t cur_len;
    char cur_text[DMM_LOG_ROW_MAX];
    dmm_log_sample_t samples[DMM_LOG_CAPACITY];
} dmm_log_t;

// Starts a recording; the first sample is taken at once (dmm_log_tick returns 1).
void dmm_log_start(dmm_log_t *log, uint16_t interval_s, uint8_t mode);
void dmm_log_stop(dmm_log_t *log);
// Advances the clock; returns 1 when a sample is due.
uint8_t dmm_log_tick(dmm_log_t *log, uint32_t elapsed_ms);
// Appends the shown reading (value "" for no reading). Returns 1 when the
// buffer is full and must be saved before the next sample.
uint8_t dmm_log_add(dmm_log_t *log, const char *value, const char *unit);
// The buffer was saved: following samples go to a new file.
void dmm_log_saved(dmm_log_t *log);

// CSV of the buffered samples:
//   # OpenScope F2C23T DMM log <version>, mode DCV, interval 1 s
//   index,time_s,value,unit
//   0,0,12.345,V
uint32_t dmm_log_csv_size(dmm_log_t *log, const char *version);
uint8_t dmm_log_csv_render(dmm_log_t *log, uint32_t offset, uint8_t *dst, uint16_t len);
