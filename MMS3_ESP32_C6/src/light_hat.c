/*
 * CH32V003 "Termoszczur" firmware on the One-Wire HAT, chainbus SPI slave.
 * One transaction = one 9-byte frame, SPI mode 0, MSB first:
 *   0      0x5A marker
 *   1..4   float32 LE  PD2 voltage [V]
 *   5..6   uint16  LE  PD2 raw ADC 0..1023
 *   7      uint8       bit0 = PC3 logic level
 *   8      uint8       XOR of bytes 0..7
 * The CH32 arms its SPI in the CS interrupt: wait CS_DELAY_US after CS low.
 * Reached through the slot 0 SPI bridge (selects the HAT on the chainbus).
 */
#include "light_hat.h"

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

LOG_MODULE_REGISTER(light_hat, LOG_LEVEL_INF);

#define BRIDGE        DT_NODELABEL(slot0_spi)
#define FRAME_MARKER  0x5A
#define FRAME_LEN     9
#define SPI_HZ        500000
#define CS_DELAY_US   30

static const struct device *const bridge = DEVICE_DT_GET(BRIDGE);

static const struct spi_config cfg = {
	.frequency = SPI_HZ,
	.operation = SPI_WORD_SET(8) | SPI_TRANSFER_MSB,   /* mode 0 */
	.peripheral = 0,
	.cs = {
		.gpio = GPIO_DT_SPEC_GET_BY_IDX(BRIDGE, cs_gpios, 0),
		.delay = CS_DELAY_US,
		.cs_is_gpio = true,
	},
};

int light_hat_init(void)
{
	if (!device_is_ready(bridge)) {
		LOG_ERR("slot 0 SPI bridge not ready");
		return -ENODEV;
	}
	return 0;
}

int light_hat_read(struct light_reading *out)
{
	uint8_t f[FRAME_LEN];
	struct spi_buf rx = { .buf = f, .len = sizeof(f) };
	struct spi_buf_set rxs = { .buffers = &rx, .count = 1 };

	int ret = spi_transceive(bridge, &cfg, NULL, &rxs);
	if (ret < 0) {
		return ret;
	}

	uint8_t x = 0;
	for (int i = 0; i < FRAME_LEN - 1; i++) {
		x ^= f[i];
	}
	if (f[0] != FRAME_MARKER || x != f[8]) {
		/* 0xFF.. = MISO floating (no CH32), 0x00.. = MISO stuck low */
		return -EIO;
	}

	uint32_t v_bits = sys_get_le32(&f[1]);
	memcpy(&out->pd2_v, &v_bits, sizeof(out->pd2_v));
	out->pd2_raw = sys_get_le16(&f[5]);
	out->light   = f[7] & 0x01;
	return 0;
}
