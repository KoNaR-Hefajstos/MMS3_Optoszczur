/*
 * Wi-Fi station with DHCP. Credentials from secrets.h (not in git).
 * After a disconnect or a failed connect it retries every RETRY_S seconds.
 */
#include "wifi.h"
#include "discord.h"
#include "messages.h"
#include "secrets.h"

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/dhcpv4.h>

LOG_MODULE_REGISTER(wifi, LOG_LEVEL_INF);

#define RETRY_S 10

static struct net_mgmt_event_callback wifi_cb;
static struct net_mgmt_event_callback ipv4_cb;
static atomic_t up;

/* Uptime (ms) when an established connection was lost, -1 = not down */
static int64_t down_since = -1;

static void connect_work_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(connect_work, connect_work_fn);

static void connect_work_fn(struct k_work *work)
{
	struct net_if *iface = net_if_get_wifi_sta();
	struct wifi_connect_req_params p = {
		.ssid        = (const uint8_t *)WIFI_SSID,
		.ssid_length = strlen(WIFI_SSID),
		.psk         = (const uint8_t *)WIFI_PSK,
		.psk_length  = strlen(WIFI_PSK),
		.security    = strlen(WIFI_PSK) ? WIFI_SECURITY_TYPE_PSK : WIFI_SECURITY_TYPE_NONE,
		.channel     = WIFI_CHANNEL_ANY,
		.band        = WIFI_FREQ_BAND_2_4_GHZ,
		.mfp         = WIFI_MFP_OPTIONAL,
	};

	if (iface == NULL) {
		iface = net_if_get_default();
	}

	LOG_INF("connecting to \"%s\"", WIFI_SSID);
	int ret = net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &p, sizeof(p));
	if (ret) {
		LOG_WRN("connect request failed (%d), retry in %d s", ret, RETRY_S);
		k_work_reschedule(&connect_work, K_SECONDS(RETRY_S));
	}
}

static void wifi_event(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *iface)
{
	const struct wifi_status *st = (const struct wifi_status *)cb->info;

	if (event == NET_EVENT_WIFI_CONNECT_RESULT) {
		if (st->status) {
			LOG_WRN("connect failed (%d), retry in %d s", st->status, RETRY_S);
			k_work_reschedule(&connect_work, K_SECONDS(RETRY_S));
		} else {
			LOG_INF("associated, waiting for DHCP");
		}
	} else if (event == NET_EVENT_WIFI_DISCONNECT_RESULT) {
		if (atomic_set(&up, 0) && down_since < 0) {
			down_since = k_uptime_get();
		}
		LOG_WRN("disconnected, retry in %d s", RETRY_S);
		k_work_reschedule(&connect_work, K_SECONDS(RETRY_S));
	}
}

static void ipv4_event(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *iface)
{
	if (event == NET_EVENT_IPV4_ADDR_ADD) {
		char buf[NET_IPV4_ADDR_LEN] = "?";

		if (cb->info != NULL && cb->info_length >= sizeof(struct net_in_addr)) {
			net_addr_ntop(NET_AF_INET, cb->info, buf, sizeof(buf));
		}
		LOG_INF("online, IP %s", buf);
		atomic_set(&up, 1);

		/* DHCP renewals also land here: only report after a real drop */
		if (down_since >= 0) {
			char text[96];
			int64_t s = (k_uptime_get() - down_since) / 1000;

			snprintk(text, sizeof(text), MSG_WIFI_BACK, (int)(s / 60), (int)(s % 60));
			discord_send(text);
			down_since = -1;
		}
	}
}

int wifi_start(void)
{
	net_mgmt_init_event_callback(&wifi_cb, wifi_event,
				     NET_EVENT_WIFI_CONNECT_RESULT | NET_EVENT_WIFI_DISCONNECT_RESULT);
	net_mgmt_add_event_callback(&wifi_cb);
	net_mgmt_init_event_callback(&ipv4_cb, ipv4_event, NET_EVENT_IPV4_ADDR_ADD);
	net_mgmt_add_event_callback(&ipv4_cb);

	k_work_reschedule(&connect_work, K_NO_WAIT);
	return 0;
}

bool wifi_is_up(void)
{
	return atomic_get(&up) != 0;
}
