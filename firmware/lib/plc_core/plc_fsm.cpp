#include "plc_fsm.h"

namespace plc {

PlcController::PlcController(const Config& cfg) : cfg_(cfg) {}

void PlcController::set_heartbeat(uint16_t seq) {
    if (!hb_seen_ || seq != last_hb_) {
        last_hb_ = seq;
        hb_elapsed_ms_ = 0;
        hb_seen_ = true;
    }
}

void PlcController::update_debounce(const RawInputs& raw, uint32_t dt_ms) {
    constexpr uint16_t DEBOUNCE_MS = 50;

    if (raw.reset_btn_pressed != reset_debounced_) {
        reset_cnt_ms_ = static_cast<uint16_t>(reset_cnt_ms_ + dt_ms);
        if (reset_cnt_ms_ >= DEBOUNCE_MS) {
            reset_debounced_ = raw.reset_btn_pressed;
            reset_cnt_ms_ = 0;
        }
    } else {
        reset_cnt_ms_ = 0;
    }
}

uint16_t PlcController::evaluate_safety(const RawInputs& raw, uint32_t dt_ms) {
    uint16_t f = FAULT_NONE;

    // E-Stop NC: NO debounce delay on tripping — immediate fail-safe!
    if (raw.estop_nc_open) {
        f |= FAULT_ESTOP;
    }

    if (!raw.sensor_ok) {
        if (sensor_fail_cnt_ < 0xFFFF) {
            sensor_fail_cnt_++;
        }
        if (sensor_fail_cnt_ >= cfg_.sensor_fail_limit) {
            f |= FAULT_SENSOR_TIMEOUT;
        }
    } else {
        sensor_fail_cnt_ = 0;
        if (raw.temp_x10 >= cfg_.overtemp_lim_x10) {
            f |= FAULT_OVERTEMP;
        }
        if (raw.curr_ma >= cfg_.overcurr_ma) {
            f |= FAULT_OVERCURRENT;
        }
    }

    // Open-fan detection when fan power relay is active
    if (snap_.outputs.ch2_fan_pwr && raw.sensor_ok && raw.curr_ma < cfg_.fan_open_min_ma) {
        fan_on_low_curr_ms_ += dt_ms;
        if (fan_on_low_curr_ms_ >= cfg_.fan_open_delay_ms) {
            f |= FAULT_FAN_OPEN;
        }
    } else {
        fan_on_low_curr_ms_ = 0;
    }

    return f;
}

void PlcController::compute_outputs(Outputs& out) {
    out = Outputs{};

    switch (state_) {
        // CH1 powers the ARGB status light bar; its colour is chosen from the
        // state by the firmware (IDLE white, RUN_AUTO green, PURGE blue,
        // MANUAL amber, FAULT red).
        case State::IDLE:
            out.ch1_led      = coils_.man_led;
            out.ch2_fan_pwr  = false;
            out.ch3_alarm    = false;
            out.ch4_exh_high = false;
            out.exh_pwm_pct  = 0;
            break;

        case State::RUN_AUTO:
            out.ch1_led      = true;
            out.ch2_fan_pwr  = true;
            out.ch3_alarm    = false;
            out.ch4_exh_high = exh_high_latched_;
            out.exh_pwm_pct  = exh_high_latched_ ? 100 : 50;
            break;

        case State::PURGE:
            out.ch1_led      = true;
            out.ch2_fan_pwr  = true;
            out.ch3_alarm    = false;
            out.ch4_exh_high = true;
            out.exh_pwm_pct  = 100;
            break;

        case State::MANUAL:
            out.ch1_led      = coils_.man_led;
            out.ch2_fan_pwr  = coils_.man_fan_pwr;
            out.ch3_alarm    = coils_.man_alarm;
            out.ch4_exh_high = coils_.man_exh_high && coils_.man_fan_pwr;
            out.exh_pwm_pct  = out.ch2_fan_pwr ? (out.ch4_exh_high ? 100 : 50) : 0;
            break;

        case State::FAULT: {
            const bool estop_or_oc =
                (latched_faults_ & (FAULT_ESTOP | FAULT_OVERCURRENT)) != 0;
            const bool overtemp = (latched_faults_ & FAULT_OVERTEMP) != 0;
            out.ch1_led      = true; // Keep light on for visual inspection
            out.ch2_fan_pwr  = overtemp && !estop_or_oc; // Emergency cooling if safe
            out.ch3_alarm    = true;
            out.ch4_exh_high = overtemp && !estop_or_oc;
            out.exh_pwm_pct  = out.ch2_fan_pwr ? 100 : 0;
            break;
        }
    }
}

Snapshot PlcController::tick(const RawInputs& raw, uint32_t dt_ms) {
    // 1. Input debounce
    update_debounce(raw, dt_ms);
    const bool reset_edge = (reset_debounced_ && !prev_reset_) || coils_.cmd_reset;
    prev_reset_ = reset_debounced_;
    coils_.cmd_reset = false; // One-shot coil

    // 2. Safety interlock evaluation (highest priority)
    active_faults_ = evaluate_safety(raw, dt_ms);
    if (active_faults_ != FAULT_NONE) {
        latched_faults_ |= active_faults_;
        state_ = State::FAULT;
        coils_.cmd_run = false;
        coils_.cmd_purge = false;
    }

    // 3. FSM transitions
    if (state_ == State::FAULT) {
        if (reset_edge && active_faults_ == FAULT_NONE) {
            latched_faults_ = FAULT_NONE;
            exh_high_latched_ = false;
            auto_started_ = false;
            cool_ms_ = 0;
            purge_rem_ms_ = 0;
            coils_.auto_mode = true;
            state_ = State::IDLE;
        }
    } else if (!coils_.auto_mode) {
        // MANUAL mode with HMI heartbeat watchdog
        if (hb_seen_) {
            hb_elapsed_ms_ += dt_ms;
            if (hb_elapsed_ms_ >= cfg_.hmi_timeout_ms) {
                coils_.auto_mode = true;
                state_ = State::IDLE;
            } else {
                state_ = State::MANUAL;
            }
        } else {
            state_ = State::MANUAL;
        }
    } else {
        // AUTO mode (IDLE / RUN_AUTO / PURGE)
        if (state_ == State::MANUAL) {
            state_ = State::IDLE;
        }

        if (coils_.cmd_purge) {
            coils_.cmd_purge = false;
            coils_.cmd_run = false;
            purge_rem_ms_ = static_cast<uint32_t>(cfg_.purge_sec) * 1000U;
            state_ = State::PURGE;
        }

        switch (state_) {
            case State::IDLE:
                if (coils_.cmd_run) {
                    auto_started_ = false;          // HMI start: runs until HMI stop
                    cool_ms_ = 0;
                    state_ = State::RUN_AUTO;
                } else if (raw.sensor_ok && raw.temp_x10 >= cfg_.auto_start_temp_x10) {
                    coils_.cmd_run = true;
                    auto_started_ = true;           // temperature start: auto-stop allowed
                    cool_ms_ = 0;
                    state_ = State::RUN_AUTO;
                }
                break;

            case State::RUN_AUTO: {
                // Hysteresis control for 7.5V <-> 12V exhaust fan
                const bool need_high =
                    raw.temp_x10 >= cfg_.target_temp_x10 ||
                    raw.voc_index >= cfg_.voc_lim;
                const bool can_low =
                    raw.temp_x10 <= (cfg_.target_temp_x10 - cfg_.temp_hyst_x10) &&
                    raw.voc_index <= (cfg_.voc_lim > cfg_.voc_hyst ? cfg_.voc_lim - cfg_.voc_hyst : 0);
                if (need_high) {
                    exh_high_latched_ = true;
                } else if (can_low) {
                    exh_high_latched_ = false;
                }

                // Auto-stop: a temperature-started run ends once the chamber has
                // stayed at or below (start - hyst) for auto_stop_sec -> PURGE.
                const int16_t stop_x10 =
                    static_cast<int16_t>(cfg_.auto_start_temp_x10 - cfg_.temp_hyst_x10);
                if (auto_started_ && raw.sensor_ok && raw.temp_x10 <= stop_x10) {
                    cool_ms_ += dt_ms;
                    if (cool_ms_ >= static_cast<uint32_t>(cfg_.auto_stop_sec) * 1000U) {
                        coils_.cmd_run = false;
                        auto_started_ = false;
                        cool_ms_ = 0;
                    }
                } else {
                    cool_ms_ = 0;
                }

                if (!coils_.cmd_run) {
                    purge_rem_ms_ = static_cast<uint32_t>(cfg_.purge_sec) * 1000U;
                    state_ = State::PURGE;
                }
                break;
            }

            case State::PURGE:
                if (coils_.cmd_run) {
                    state_ = State::RUN_AUTO;
                    break;
                }
                if (purge_rem_ms_ > dt_ms) {
                    purge_rem_ms_ -= dt_ms;
                } else {
                    purge_rem_ms_ = 0;
                    state_ = State::IDLE;
                }
                break;

            default:
                break;
        }
    }

    // 4. Outputs & telemetry snapshot
    Outputs out{};
    compute_outputs(out);

    snap_.state       = state_;
    snap_.fault_mask  = latched_faults_;
    snap_.temp_x10    = raw.temp_x10;
    snap_.humid_x10   = raw.humid_x10;
    snap_.voc_index   = raw.voc_index;
    snap_.curr_ma     = raw.curr_ma;
    snap_.di_bits     = static_cast<uint16_t>(
        (raw.estop_nc_open ? 0x01 : 0) |
        // bit1 (0x02) reserved: door switch removed
        (reset_debounced_  ? 0x04 : 0)
    );
    snap_.do_bits     = static_cast<uint16_t>(
        (out.ch1_led      ? 0x01 : 0) |
        (out.ch2_fan_pwr  ? 0x02 : 0) |
        (out.ch3_alarm    ? 0x04 : 0) |
        (out.ch4_exh_high ? 0x08 : 0)
    );
    snap_.exh_pwm_pct = out.exh_pwm_pct;
    snap_.purge_rem_s = static_cast<uint16_t>((purge_rem_ms_ + 999U) / 1000U);
    snap_.outputs     = out;
    return snap_;
}

} // namespace plc
