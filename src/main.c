/*
 * MMS3 Swiatloszczur: Discord notification when the server-room light goes
 * on or off.
 *
 * Every POLL_MS the light state (PC3 digital input of the CH32V003 on the
 * One-Wire HAT, slot 0) is read over the chainbus I2C.
 *   led0 (baseboard) = the light state as read: on = light.
 *   led1 (baseboard) = toggles on every successful read, so it blinks while
 *                      the HAT answers and stops when it doesn't.
 * A new state must hold for STABLE_READS reads in a row before it counts,
 * then a Discord message is queued (src/discord.c sends it).
 */
#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

#include "discord.h"
#include "light_hat.h"
#include "wifi.h"

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define POLL_MS         200
#define STABLE_READS    5       /* 5 x 200 ms = 1 s debounce */
#define OFFLINE_READS   25      /* 5 s of failed reads = HAT offline */

/*
 * PC3 level that means "light on". Light sensor modules with an LM393
 * comparator usually pull their output LOW when lit: set this to 0 then.
 */
#define LIGHT_ACTIVE_HIGH 1

static const struct gpio_dt_spec led_state = GPIO_DT_SPEC_GET(DT_NODELABEL(led0), gpios);
static const struct gpio_dt_spec led_alive = GPIO_DT_SPEC_GET(DT_NODELABEL(led1), gpios);

static void notify(bool light, float pd2_v)
{
	char text[96];

	snprintf(text, sizeof(text), "%s Light %s in the server room",
		 light ? "\U0001F4A1" : "\U0001F311", light ? "ON" : "OFF");
	LOG_INF("%s (PD2 %.2f V)", light ? "light ON" : "light OFF", (double)pd2_v);
	discord_send(text);
}

int main(void)
{
	if (!gpio_is_ready_dt(&led_state) || !gpio_is_ready_dt(&led_alive)) {
		LOG_ERR("baseboard LEDs (PCA9555 @0x25) not ready");
		return 0;
	}
	gpio_pin_configure_dt(&led_state, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_alive, GPIO_OUTPUT_INACTIVE);

	if (light_hat_init() < 0) {
		return 0;
	}
	if (discord_init() < 0) {
		LOG_ERR("Discord disabled (check secrets.h)");
	}
	wifi_start();

	bool known = false;       /* reported state is valid */
	bool reported = false;    /* last state sent to Discord */
	bool candidate = false;
	int stable = 0;
	int failures = 0;
	bool offline_sent = false;

	while (1) {
		struct light_reading r;
		int ret = light_hat_read(&r);

		if (ret < 0) {
			gpio_pin_set_dt(&led_alive, 0);
			if (failures == 0) {
				LOG_WRN("HAT read failed (%d)", ret);
			}
			if (++failures == OFFLINE_READS && !offline_sent) {
				discord_send("⚠️ Light sensor HAT is not answering");
				offline_sent = true;
			}
			k_msleep(POLL_MS);
			continue;
		}

		if (offline_sent) {
			discord_send("✅ Light sensor HAT is back");
			offline_sent = false;
		}
		failures = 0;

		bool light = r.light == LIGHT_ACTIVE_HIGH;

		gpio_pin_toggle_dt(&led_alive);
		gpio_pin_set_dt(&led_state, light);

		if (light != candidate) {
			candidate = light;
			stable = 0;
		}
		if (stable < STABLE_READS && ++stable == STABLE_READS) {
			if (!known || candidate != reported) {
				reported = candidate;
				known = true;
				notify(reported, r.pd2_v);
			}
		}

		k_msleep(POLL_MS);
	}
	return 0;
}
