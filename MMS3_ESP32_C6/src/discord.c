/*
 * Discord webhook sender: one thread, one message queue.
 *
 * Each message = one HTTPS POST to DISCORD_WEBHOOK_URL (secrets.h) with
 * {"content": "<text>"}. Discord answers 204 (or 200). The server certificate
 * is verified against the root CAs in ca_certs.h.
 *
 * A message that fails is retried (waits for Wi-Fi first); after
 * MAX_ATTEMPTS it is dropped so a dead network can't block newer messages.
 */
#include "discord.h"
#include "ca_certs.h"
#include "messages.h"
#include "secrets.h"
#include "wifi.h"

#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/net/http/client.h>

LOG_MODULE_REGISTER(discord, LOG_LEVEL_INF);

#define MSG_LEN        128
#define QUEUE_LEN      8
#define MAX_ATTEMPTS   5
#define RETRY_S        10
#define HTTP_TIMEOUT_MS 15000

#define URL_PREFIX "https://"

enum {
	TAG_GTS_R4 = 1,
	TAG_GTS_R1,
	TAG_ISRG_X1,
	TAG_ISRG_X2,
};
static const sec_tag_t sec_tags[] = { TAG_GTS_R4, TAG_GTS_R1, TAG_ISRG_X1, TAG_ISRG_X2 };

struct msg {
	char text[MSG_LEN];
	int64_t queued_ms;   /* uptime when discord_send() was called */
};

/* A message sent this much later than it happened gets "(N min ago)" */
#define LATE_MS (60 * 1000)
K_MSGQ_DEFINE(msgq, sizeof(struct msg), QUEUE_LEN, 4);

static char host[64];
static const char *path;
static int http_status;

/* Split DISCORD_WEBHOOK_URL into host and path */
static int parse_url(void)
{
	const char *url = DISCORD_WEBHOOK_URL;

	if (strncmp(url, URL_PREFIX, strlen(URL_PREFIX)) != 0) {
		LOG_ERR("DISCORD_WEBHOOK_URL must start with https://");
		return -EINVAL;
	}
	url += strlen(URL_PREFIX);
	path = strchr(url, '/');
	if (path == NULL || (size_t)(path - url) >= sizeof(host)) {
		LOG_ERR("bad DISCORD_WEBHOOK_URL");
		return -EINVAL;
	}
	memcpy(host, url, path - url);
	host[path - url] = '\0';
	return 0;
}

static int response_cb(struct http_response *rsp, enum http_final_call final, void *user_data)
{
	if (final == HTTP_DATA_FINAL) {
		http_status = rsp->http_status_code;
	}
	return 0;
}

static int connect_tls(void)
{
	struct zsock_addrinfo hints = {
		.ai_family = NET_AF_INET,
		.ai_socktype = NET_SOCK_STREAM,
	};
	struct zsock_addrinfo *res;
	int ret = zsock_getaddrinfo(host, "443", &hints, &res);

	if (ret != 0) {
		LOG_WRN("DNS lookup of %s failed (%d)", host, ret);
		return -EHOSTUNREACH;
	}

	int sock = zsock_socket(res->ai_family, NET_SOCK_STREAM, NET_IPPROTO_TLS_1_2);
	if (sock < 0) {
		ret = -errno;
		goto out;
	}

	int verify = ZSOCK_TLS_PEER_VERIFY_REQUIRED;
	if (zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_SEC_TAG_LIST, sec_tags, sizeof(sec_tags)) ||
	    zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_HOSTNAME, host, strlen(host) + 1) ||
	    zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_PEER_VERIFY, &verify, sizeof(verify))) {
		ret = -errno;
		LOG_ERR("TLS setup failed (%d)", ret);
		zsock_close(sock);
		goto out;
	}

	if (zsock_connect(sock, res->ai_addr, res->ai_addrlen) < 0) {
		ret = -errno;
		LOG_WRN("connect/TLS handshake failed (%d)", ret);
		zsock_close(sock);
		goto out;
	}
	ret = sock;
out:
	zsock_freeaddrinfo(res);
	return ret;
}

/* Returns the HTTP status (204 = OK) or a negative errno */
static int post(const char *text, int64_t queued_ms)
{
	static char payload[MSG_LEN + 64];
	static uint8_t recv_buf[512];
	static const char *const headers[] = { "Connection: close\r\n", NULL };

	int64_t age = k_uptime_get() - queued_ms;

	if (age >= LATE_MS) {
		snprintk(payload, sizeof(payload), "{\"content\":\"%s" MSG_LATE_SUFFIX "\"}", text,
			 (int)(age / 60000));
	} else {
		snprintk(payload, sizeof(payload), "{\"content\":\"%s\"}", text);
	}

	int sock = connect_tls();
	if (sock < 0) {
		return sock;
	}

	struct http_request req = {
		.method = HTTP_POST,
		.url = path,
		.host = host,
		.protocol = "HTTP/1.1",
		.header_fields = headers,
		.content_type_value = "application/json",
		.payload = payload,
		.payload_len = strlen(payload),
		.response = response_cb,
		.recv_buf = recv_buf,
		.recv_buf_len = sizeof(recv_buf),
	};

	http_status = 0;
	int ret = http_client_req(sock, &req, HTTP_TIMEOUT_MS, NULL);
	zsock_close(sock);
	return ret < 0 ? ret : http_status;
}

static void discord_thread(void *a, void *b, void *c)
{
	struct msg m;

	while (1) {
		k_msgq_get(&msgq, &m, K_FOREVER);

		for (int attempt = 1; attempt <= MAX_ATTEMPTS; attempt++) {
			while (!wifi_is_up()) {
				k_sleep(K_SECONDS(1));
			}

			int status = post(m.text, m.queued_ms);
			if (status == 200 || status == 204) {
				LOG_INF("sent: %s", m.text);
				break;
			}
			/* 429 = rate limited; anything else: network or server error */
			LOG_WRN("send failed (%d), attempt %d/%d", status, attempt, MAX_ATTEMPTS);
			if (attempt == MAX_ATTEMPTS) {
				LOG_ERR("dropped: %s", m.text);
			} else {
				k_sleep(K_SECONDS(RETRY_S));
			}
		}
	}
}

K_THREAD_STACK_DEFINE(discord_stack, 6144);
static struct k_thread discord_tid;

int discord_init(void)
{
	static const struct {
		sec_tag_t tag;
		const char *pem;
		size_t len;
	} cas[] = {
		{ TAG_GTS_R4,  ca_gts_root_r4,  sizeof(ca_gts_root_r4) },
		{ TAG_GTS_R1,  ca_gts_root_r1,  sizeof(ca_gts_root_r1) },
		{ TAG_ISRG_X1, ca_isrg_root_x1, sizeof(ca_isrg_root_x1) },
		{ TAG_ISRG_X2, ca_isrg_root_x2, sizeof(ca_isrg_root_x2) },
	};
	int ret = parse_url();

	if (ret) {
		return ret;
	}

	for (size_t i = 0; i < ARRAY_SIZE(cas); i++) {
		/* PEM: length includes the terminating NUL */
		ret = tls_credential_add(cas[i].tag, TLS_CREDENTIAL_CA_CERTIFICATE,
					 cas[i].pem, cas[i].len);
		if (ret < 0) {
			LOG_ERR("CA %d not loaded (%d)", cas[i].tag, ret);
			return ret;
		}
	}

	k_thread_create(&discord_tid, discord_stack, K_THREAD_STACK_SIZEOF(discord_stack),
			discord_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(8), 0, K_NO_WAIT);
	k_thread_name_set(&discord_tid, "discord");
	return 0;
}

int discord_send(const char *text)
{
	struct msg m;

	/* An empty message (e.g. MSG_* set to "") is switched off */
	if (text == NULL || text[0] == '\0') {
		return 0;
	}

	strncpy(m.text, text, sizeof(m.text) - 1);
	m.text[sizeof(m.text) - 1] = '\0';
	m.queued_ms = k_uptime_get();

	if (k_msgq_put(&msgq, &m, K_NO_WAIT) != 0) {
		LOG_WRN("queue full, dropped: %s", text);
		return -ENOMSG;
	}
	return 0;
}
