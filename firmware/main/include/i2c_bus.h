// i2c_bus.h —— 板上唯一的 I²C 总线（IO8/IO9），三个器件共用
#pragma once

#include <stddef.h>
#include <stdint.h>

int  i2c_bus_init(void);
int  i2c_write(uint8_t addr, const uint8_t *buf, size_t len, uint32_t timeout_ms);
int  i2c_read(uint8_t addr, uint8_t *buf, size_t len, uint32_t timeout_ms);
int  i2c_write_read(uint8_t addr, const uint8_t *tx, size_t tx_len,
                    uint8_t *rx, size_t rx_len, uint32_t timeout_ms);
int  i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
int  i2c_write_regs(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len);
int  i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *val);
int  i2c_read_regs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
int  i2c_probe(uint8_t addr);
