#pragma once

#include <cstddef>
#include <cstdint>
#include "plc_fsm.h"

namespace plc {

uint16_t modbus_crc16(const uint8_t* data, std::size_t len);

class ModbusRtuSlave {
public:
    ModbusRtuSlave(uint8_t slave_id, PlcController& plc);

    // Process one raw RTU request frame; returns response length (0 if ignored/invalid CRC).
    std::size_t handle_frame(
        const uint8_t* req,
        std::size_t req_len,
        uint8_t* resp,
        std::size_t resp_cap
    );

private:
    uint8_t slave_id_;
    PlcController& plc_;

    bool read_coil(uint16_t addr) const;
    bool write_coil(uint16_t addr, bool val);
    bool read_input_reg(uint16_t addr, uint16_t& val) const;
    bool read_holding_reg(uint16_t addr, uint16_t& val) const;
    bool write_holding_reg(uint16_t addr, uint16_t val);

    std::size_t make_exception(uint8_t fc, uint8_t code, uint8_t* resp, std::size_t cap) const;
    static std::size_t finalize_crc(uint8_t* buf, std::size_t payload_len, std::size_t cap);
};

} // namespace plc
