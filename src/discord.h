#pragma once

/* Start the Discord sender thread (loads the CA certificates). */
int discord_init(void);

/*
 * Queue a message for the webhook. Never blocks: the HTTPS post runs on the
 * Discord thread. Plain text only (no quotes, backslashes or newlines; it is
 * put into JSON as-is). An empty string is not sent (returns 0). Returns
 * -ENOMSG if the queue was full (message dropped).
 */
int discord_send(const char *text);
