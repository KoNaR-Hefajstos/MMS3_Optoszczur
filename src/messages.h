#pragma once

/*
 * All text sent to Discord, in one place.
 * Plain text only: no quotes, backslashes or newlines (put into JSON as-is).
 * Set a message to "" to stop sending it.
 */

/* Boot (main.c). %s = reset reason, one of MSG_RESET_* */
#define MSG_BOOT             "Szczur się budzi"

#define MSG_RESET_BROWNOUT   ""
#define MSG_RESET_POR        ""
#define MSG_RESET_WATCHDOG   ""
#define MSG_RESET_LOCKUP     ""
#define MSG_RESET_SOFTWARE   ""
#define MSG_RESET_PIN        ""
#define MSG_RESET_UNKNOWN    ""

/* Light state change (main.c) */
#define MSG_LIGHT_ON         "🟢 Szczur widzi człowieka (: "
#define MSG_LIGHT_OFF        "🔴 Szczur zostaje sam ): "

/* HAT stopped / started answering (main.c) */
#define MSG_HAT_OFFLINE      "Płytka z czujnikami się odpięła albo zimne luty moment lol"
#define MSG_HAT_BACK         "Dobra już git [:"

/* Wi-Fi reconnected after a drop (wifi.c). %d = minutes, %d = seconds */
#define MSG_WIFI_BACK        "... Ktoś mi wyłączył wi fi na %d minut"

/* Appended to a message sent late (discord.c). %d = minutes */
#define MSG_LATE_SUFFIX      " (%d minut temu)"
