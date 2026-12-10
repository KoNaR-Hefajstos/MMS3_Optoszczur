#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One reading from the CH32V003 on the One-Wire HAT (chainbus SPI) */
struct light_reading {
	bool     light;     /* PC3 logic level (digital light sensor) */
	float    pd2_v;     /* PD2 voltage [V] */
	uint16_t pd2_raw;   /* PD2 raw ADC 0..1023 */
};

int light_hat_init(void);
int light_hat_read(struct light_reading *out);
