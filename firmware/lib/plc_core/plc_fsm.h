#pragma once

#include "plc_types.h"

namespace plc {

class PlcController {
public:
    explicit PlcController(const Config& cfg = Config{});

    // Execute one deterministic PLC scan step (default dt_ms = 100ms).
    Snapshot tick(const RawInputs& raw, uint32_t dt_ms);

    // Modbus / HMI interaction
    HmiCoils& coils() { return coils_; }
    const HmiCoils& coils() const { return coils_; }
    Config& config() { return cfg_; }
    const Config& config() const { return cfg_; }

    void set_heartbeat(uint16_t seq);
    uint16_t heartbeat() const { return last_hb_; }

    const Snapshot& snapshot() const { return snap_; }

private:
    Config   cfg_;
    HmiCoils coils_{};
    Snapshot snap_{};

    State    state_           = State::IDLE;
    uint16_t active_faults_   = FAULT_NONE;
    uint16_t latched_faults_  = FAULT_NONE;

    // Debounce & timers
    bool     reset_debounced_ = false;
    uint16_t reset_cnt_ms_    = 0;
    bool     prev_reset_      = false;

    bool     exh_high_latched_ = false;
    bool     auto_started_     = false; // RUN_AUTO entered by temperature (not by HMI)
    uint32_t cool_ms_          = 0;     // time spent below the auto-stop temperature
    uint16_t sensor_fail_cnt_  = 0;
    uint32_t fan_on_low_curr_ms_ = 0;
    uint32_t purge_rem_ms_     = 0;

    uint16_t last_hb_          = 0;
    uint32_t hb_elapsed_ms_    = 0;
    bool     hb_seen_          = false;

    void update_debounce(const RawInputs& raw, uint32_t dt_ms);
    uint16_t evaluate_safety(const RawInputs& raw, uint32_t dt_ms);
    void compute_outputs(Outputs& out);
};

} // namespace plc
