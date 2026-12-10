/*
 * CH32V003 "Termoszczur" firmware, I2C slave @0x43, registers (little-endian):
 *   0x00  PD2_V    float32  PD2 voltage [V]
 *   0x04  PD2_RAW  uint16   PD2 raw ADC 0..1023
 *   0x06  PC3      uint8    bit0 = PC3 logic level
 * Reached through the slot 0 I2C bridge (selects the HAT on the chainbus).
 */
#include "light_hat.h"

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

LOG_MODULE_REGISTER(light_hat, LOG_LEVEL_INF);

#define CH32_ADDR    0x43
#define REG_PD2_V    0x00
#define REG_COUNT    7

static const struct device *const bridge = DEVICE_DT_GET(DT_NODELABEL(slot0_i2c));

int light_hat_init(void)
{
	if (!device_is_ready(bridge)) {
		LOG_ERR("slot 0 I2C bridge not ready");
		return -ENODEV;
	}
	return 0;
}

int light_hat_read(struct light_reading *out)
{
	uint8_t reg = REG_PD2_V;
	uint8_t buf[REG_COUNT];

	int ret = i2c_write_read(bridge, CH32_ADDR, &reg, 1, buf, sizeof(buf));
	if (ret < 0) {
		return ret;
	}

	uint32_t v_bits = sys_get_le32(&buf[0]);
	memcpy(&out->pd2_v, &v_bits, sizeof(out->pd2_v));
	out->pd2_raw = sys_get_le16(&buf[4]);
	out->light   = buf[6] & 0x01;
	return 0;
}
