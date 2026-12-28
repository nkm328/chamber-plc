#include "modbus_rtu.h"

namespace plc {

uint16_t modbus_crc16(const uint8_t* data, std::size_t len) {
    uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x0001) {
                crc = static_cast<uint16_t>((crc >> 1) ^ 0xA001);
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

ModbusRtuSlave::ModbusRtuSlave(uint8_t slave_id, PlcController& plc)
    : slave_id_(slave_id), plc_(plc) {}

std::size_t ModbusRtuSlave::finalize_crc(uint8_t* buf, std::size_t payload_len, std::size_t cap) {
    if (payload_len + 2 > cap) return 0;
    const uint16_t crc = modbus_crc16(buf, payload_len);
    buf[payload_len]     = static_cast<uint8_t>(crc & 0xFF);
    buf[payload_len + 1] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    return payload_len + 2;
}

std::size_t ModbusRtuSlave::make_exception(uint8_t fc, uint8_t code, uint8_t* resp, std::size_t cap) const {
    if (cap < 5) return 0;
    resp[0] = slave_id_;
    resp[1] = static_cast<uint8_t>(fc | 0x80);
    resp[2] = code;
    return finalize_crc(resp, 3, cap);
}

bool ModbusRtuSlave::read_coil(uint16_t addr) const {
    const auto& c = plc_.coils();
    switch (addr) {
        case 0: return c.auto_mode;
        case 1: return c.cmd_run;
        case 2: return c.cmd_purge;
        case 3: return c.cmd_reset;
        case 4: return c.man_led;
        case 5: return c.man_fan_pwr;
        case 6: return c.man_alarm;
        case 7: return c.man_exh_high;
        default: return false;
    }
}

bool ModbusRtuSlave::write_coil(uint16_t addr, bool val) {
    auto& c = plc_.coils();
    switch (addr) {
        case 0: c.auto_mode    = val; return true;
        case 1: c.cmd_run      = val; return true;
        case 2: c.cmd_purge    = val; return true;
        case 3: c.cmd_reset    = val; return true;
        case 4: c.man_led      = val; return true;
        case 5: c.man_fan_pwr  = val; return true;
        case 6: c.man_alarm    = val; return true;
        case 7: c.man_exh_high = val; return true;
        default: return false;
    }
}

bool ModbusRtuSlave::read_input_reg(uint16_t addr, uint16_t& val) const {
    const auto& s = plc_.snapshot();
    switch (addr) {
        case 0: val = static_cast<uint16_t>(s.state); return true;
        case 1: val = s.fault_mask; return true;
        case 2: val = static_cast<uint16_t>(s.temp_x10); return true;
        case 3: val = s.humid_x10; return true;
        case 4: val = s.voc_index; return true;
        case 5: val = s.curr_ma; return true;
        case 6: val = s.di_bits; return true;
        case 7: val = s.do_bits; return true;
        case 8: val = s.exh_pwm_pct; return true;
        case 9: val = s.purge_rem_s; return true;
        default: return false;
    }
}

bool ModbusRtuSlave::read_holding_reg(uint16_t addr, uint16_t& val) const {
    const auto& cfg = plc_.config();
    switch (addr) {
        case 0: val = static_cast<uint16_t>(cfg.target_temp_x10); return true;
        case 1: val = static_cast<uint16_t>(cfg.overtemp_lim_x10); return true;
        case 2: val = cfg.voc_lim; return true;
        case 3: val = cfg.overcurr_ma; return true;
        case 4: val = cfg.purge_sec; return true;
        case 5: val = plc_.heartbeat(); return true;
        default: return false;
    }
}

bool ModbusRtuSlave::write_holding_reg(uint16_t addr, uint16_t val) {
    auto& cfg = plc_.config();
    switch (addr) {
        case 0:
            if (val < 200 || val > 500) return false;
            cfg.target_temp_x10 = static_cast<int16_t>(val);
            return true;
        case 1:
            if (val < 400 || val > 700) return false;
            cfg.overtemp_lim_x10 = static_cast<int16_t>(val);
            return true;
        case 2:
            if (val < 50 || val > 500) return false;
            cfg.voc_lim = val;
            return true;
        case 3:
            if (val < 500 || val > 5000) return false;
            cfg.overcurr_ma = val;
            return true;
        case 4:
            if (val > 3600) return false;
            cfg.purge_sec = val;
            return true;
        case 5:
            plc_.set_heartbeat(val);
            return true;
        default:
            return false;
    }
}

std::size_t ModbusRtuSlave::handle_frame(
    const uint8_t* req,
    std::size_t req_len,
    uint8_t* resp,
    std::size_t resp_cap
) {
    if (req_len < 8) return 0;
    if (req[0] != slave_id_) return 0;

    const uint16_t rx_crc = static_cast<uint16_t>(req[req_len - 2] | (req[req_len - 1] << 8));
    if (modbus_crc16(req, req_len - 2) != rx_crc) return 0;

    const uint8_t fc = req[1];
    const uint16_t addr = static_cast<uint16_t>((req[2] << 8) | req[3]);
    const uint16_t arg  = static_cast<uint16_t>((req[4] << 8) | req[5]);

    if (fc == 0x01) { // Read Coils
        if (arg == 0 || addr + arg > 8) return make_exception(fc, 0x02, resp, resp_cap);
        const uint8_t byte_cnt = static_cast<uint8_t>((arg + 7) / 8);
        if (3U + byte_cnt + 2U > resp_cap) return 0;
        resp[0] = slave_id_;
        resp[1] = fc;
        resp[2] = byte_cnt;
        for (uint8_t b = 0; b < byte_cnt; ++b) resp[3 + b] = 0;
        for (uint16_t i = 0; i < arg; ++i) {
            if (read_coil(static_cast<uint16_t>(addr + i))) {
                resp[3 + (i / 8)] |= static_cast<uint8_t>(1U << (i % 8));
            }
        }
        return finalize_crc(resp, 3U + byte_cnt, resp_cap);
    }

    if (fc == 0x03 || fc == 0x04) { // Read Holding / Input Registers
        const uint16_t max_regs = (fc == 0x03) ? 6 : 10;
        if (arg == 0 || addr + arg > max_regs) return make_exception(fc, 0x02, resp, resp_cap);
        const uint8_t byte_cnt = static_cast<uint8_t>(arg * 2);
        if (3U + byte_cnt + 2U > resp_cap) return 0;
        resp[0] = slave_id_;
        resp[1] = fc;
        resp[2] = byte_cnt;
        for (uint16_t i = 0; i < arg; ++i) {
            uint16_t v = 0;
            const bool ok = (fc == 0x03)
                ? read_holding_reg(static_cast<uint16_t>(addr + i), v)
                : read_input_reg(static_cast<uint16_t>(addr + i), v);
            if (!ok) return make_exception(fc, 0x02, resp, resp_cap);
            resp[3 + i * 2]     = static_cast<uint8_t>((v >> 8) & 0xFF);
            resp[3 + i * 2 + 1] = static_cast<uint8_t>(v & 0xFF);
        }
        return finalize_crc(resp, 3U + byte_cnt, resp_cap);
    }

    if (fc == 0x05) { // Write Single Coil
        if (arg != 0x0000 && arg != 0xFF00) return make_exception(fc, 0x03, resp, resp_cap);
        if (!write_coil(addr, arg == 0xFF00)) return make_exception(fc, 0x02, resp, resp_cap);
        if (resp_cap < 8) return 0;
        for (int i = 0; i < 6; ++i) resp[i] = req[i];
        return finalize_crc(resp, 6, resp_cap);
    }

    if (fc == 0x06) { // Write Single Holding Register
        if (!write_holding_reg(addr, arg)) return make_exception(fc, 0x03, resp, resp_cap);
        if (resp_cap < 8) return 0;
        for (int i = 0; i < 6; ++i) resp[i] = req[i];
        return finalize_crc(resp, 6, resp_cap);
    }

    return make_exception(fc, 0x01, resp, resp_cap);
}

} // namespace plc
