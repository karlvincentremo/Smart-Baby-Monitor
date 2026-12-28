// IP network on top of the RW007 link, and the HTTP upload of readings.
#include "net.h"
#include "eventlog.h"
#include "wifi_config.h"
#include "aht21_probe.h"
#include "sensor_probe.h"
#include "mic_probe.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/dhcp.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "lwip/etharp.h"
#include "lwip/sys.h"
#include "netif/ethernet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

volatile uint8_t g_ip[4] = {};
volatile uint32_t g_http_status = 0, g_http_ok = 0;
volatile uint32_t g_cry_tick = 0;

#define LOUD_PEAK     400      // raw mic level that starts recording; tune in your room
#define LISTEN_MS     6000     // keep recording this long after the last loud sound
#define CRY_NEED      2        // same as NEED in server.py
#define CRY_ALARM_MS  10000    // same as the alarm time in main.cpp

struct BoardEvent { uint32_t kind, tick; };
static QueueHandle_t s_events = nullptr;
static bool s_is_event = false;

void Net_Init() { if (!s_events) s_events = xQueueCreate(16, sizeof(BoardEvent)); }

void Net_QueueEvent(uint32_t kind)
{
    EventLog_Add(kind);
    Net_Init();
    const BoardEvent e = {kind, HAL_GetTick()};
    if (s_events) xQueueSend(s_events, &e, 0);   // if full, the newest is dropped
}

static char s_reply[320];      // server reply; headers and body can arrive separately
static uint32_t s_reply_len = 0;

extern "C" u32_t sys_now(void) { return HAL_GetTick(); }
extern "C" uint32_t bm_rand(void)
{
    static uint32_t x = 2463534242u;
    x ^= HAL_GetTick();
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

static struct netif s_netif;
static uint8_t s_mac[6];

// Outgoing frames wait here until the Wi-Fi task sends them.
static const int SLOTS = 4;
static uint8_t s_frame[SLOTS][1516];
static uint16_t s_len[SLOTS];
static int s_head = 0, s_count = 0;

static err_t LinkOutput(struct netif *, struct pbuf *p)
{
    if (s_count == SLOTS || p->tot_len > sizeof(s_frame[0])) return ERR_MEM;
    const int tail = (s_head + s_count) % SLOTS;
    s_len[tail] = pbuf_copy_partial(p, s_frame[tail], p->tot_len, 0);
    ++s_count;
    return ERR_OK;
}

static err_t NetifInit(struct netif *n)
{
    n->name[0] = 'w';
    n->name[1] = '0';
    n->output = etharp_output;
    n->linkoutput = LinkOutput;
    n->mtu = 1500;
    n->hwaddr_len = 6;
    memcpy(n->hwaddr, s_mac, 6);
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    return ERR_OK;
}

void Net_Start(const uint8_t mac[6])
{
    memcpy(s_mac, mac, 6);
    lwip_init();
    netif_add(&s_netif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4,
              nullptr, NetifInit, ethernet_input);
    netif_set_default(&s_netif);
    netif_set_up(&s_netif);
    dhcp_start(&s_netif);
}

void Net_Link(bool up)
{
    if (up) netif_set_link_up(&s_netif);
    else netif_set_link_down(&s_netif);
}

void Net_Input(const uint8_t *frame, uint16_t len)
{
    struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_POOL);
    if (!p) return;
    pbuf_take(p, frame, len);
    if (s_netif.input(p, &s_netif) != ERR_OK) pbuf_free(p);
}

uint16_t Net_NextFrame(const uint8_t **frame)
{
    if (!s_count) return 0;
    *frame = s_frame[s_head];
    return s_len[s_head];
}

void Net_FrameSent()
{
    s_head = (s_head + 1) % SLOTS;
    --s_count;
}

// ---- HTTP POST /readings, /audio and /event ----
volatile uint32_t g_clips_sent = 0;
static struct tcp_pcb *s_pcb = nullptr;
static uint32_t s_started = 0;
static char s_head_text[320];
static char s_json[128];
static const uint8_t *s_body = nullptr;
static uint32_t s_body_len = 0, s_body_sent = 0;
static bool s_is_audio = false;

// Called once per request, however it ends.
static void Finish()
{
    s_pcb = nullptr;
    if (s_is_audio) Mic_ClipDone();
    s_is_audio = false;
}

static err_t Close(struct tcp_pcb *pcb)
{
    Finish();
    tcp_recv(pcb, nullptr);
    tcp_sent(pcb, nullptr);
    tcp_err(pcb, nullptr);
    if (tcp_close(pcb) != ERR_OK) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    return ERR_OK;
}

static void OnError(void *, err_t) { Finish(); }

static void HandleReply()
{
    s_reply[s_reply_len] = 0;
    EventLog_Sync(s_reply);
    unsigned status = 0;
    if (sscanf(s_reply, "HTTP/%*s %u", &status) != 1) return;
    g_http_status = status;
    if (status != 200) return;
    if (s_is_event) {                      // delivered: remove it from the queue
        BoardEvent e;
        xQueueReceive(s_events, &e, 0);
        return;
    }
    if (!s_is_audio) { ++g_http_ok; return; }
    ++g_clips_sent;
    const char *c = strstr(s_reply, "\"consecutive\": ");
    if (c && atoi(c + 15) >= CRY_NEED) {
        if (!g_cry_tick || HAL_GetTick() - g_cry_tick >= CRY_ALARM_MS) EventLog_Add(3);
        g_cry_tick = HAL_GetTick();
    }
}

// The server closes the connection after its reply.
static err_t OnReply(void *, struct tcp_pcb *pcb, struct pbuf *p, err_t)
{
    if (!p) {
        HandleReply();
        return Close(pcb);
    }
    s_reply_len += pbuf_copy_partial(p, s_reply + s_reply_len,
                                     sizeof(s_reply) - 1 - s_reply_len, 0);
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

// Queues as much of the body as TCP has room for.
static void SendMore(struct tcp_pcb *pcb)
{
    while (s_body_sent < s_body_len) {
        uint32_t n = s_body_len - s_body_sent;
        if (n > tcp_sndbuf(pcb)) n = tcp_sndbuf(pcb);
        if (n > TCP_MSS) n = TCP_MSS;
        if (!n || tcp_write(pcb, s_body + s_body_sent, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK)
            break;
        s_body_sent += n;
    }
    tcp_output(pcb);
}

static err_t OnSent(void *, struct tcp_pcb *pcb, u16_t)
{
    s_started = HAL_GetTick();             // still making progress
    SendMore(pcb);
    return ERR_OK;
}

static err_t OnConnected(void *, struct tcp_pcb *pcb, err_t)
{
    tcp_write(pcb, s_head_text, (u16_t)strlen(s_head_text), TCP_WRITE_FLAG_COPY);
    SendMore(pcb);
    return ERR_OK;
}

static void Post(const char *path, const char *type, const void *body, uint32_t len, bool audio)
{
    ip_addr_t server;
    if (!ipaddr_aton(SERVER_IP, &server)) return;
    s_pcb = tcp_new();
    if (!s_pcb) return;
    snprintf(s_head_text, sizeof(s_head_text),
        "POST %s HTTP/1.0\r\nHost: " SERVER_IP "\r\n"
        "Authorization: Bearer " BM_TOKEN "\r\n"
        "Content-Type: %s\r\nContent-Length: %lu\r\n\r\n",
        path, type, (unsigned long)len);
    s_body = static_cast<const uint8_t *>(body);
    s_body_len = len;
    s_body_sent = 0;
    s_reply_len = 0;
    s_is_event = false;
    s_is_audio = audio;
    s_started = HAL_GetTick();
    tcp_recv(s_pcb, OnReply);
    tcp_sent(s_pcb, OnSent);
    tcp_err(s_pcb, OnError);
    if (tcp_connect(s_pcb, &server, 8000, OnConnected) != ERR_OK)
        tcp_abort(s_pcb);                  // OnError calls Finish()
}

static void SendEvent(const BoardEvent &e)
{
    static const char *const names[] = {"temperature", "device_moved", "blocked"};
    const int n = snprintf(s_json, sizeof(s_json), "{\"kind\":\"%s\",\"age_s\":%lu}",
        names[e.kind], (unsigned long)((HAL_GetTick() - e.tick) / 1000));
    Post("/event", "application/json", s_json, (uint32_t)n, false);
    if (s_pcb) s_is_event = true;
}

static void SendReading()
{
    const int32_t t = g_aht_temperature_centi_c;
    const int n = snprintf(s_json, sizeof(s_json),
        "{\"temp_c\":%s%ld.%02ld,\"rh\":%lu.%02lu,\"light_raw\":%lu,\"proximity_raw\":%lu,\"moved\":%lu}",
        t < 0 ? "-" : "", (long)((t < 0 ? -t : t) / 100), (long)((t < 0 ? -t : t) % 100),
        (unsigned long)(g_aht_humidity_centi_pct / 100),
        (unsigned long)(g_aht_humidity_centi_pct % 100),
        (unsigned long)g_ap3216c_als_raw, (unsigned long)g_ap3216c_ps_raw,
        (unsigned long)g_device_moved);
    Post("/readings", "application/json", s_json, (uint32_t)n, false);
}

// DOWN button (PC1): hold it to record even when the room is quiet.
static bool DownPressed()
{
    static bool ready = false;
    if (!ready) {
        GPIO_InitTypeDef key = {};
        key.Pin = GPIO_PIN_1;
        key.Mode = GPIO_MODE_INPUT;
        key.Pull = GPIO_PULLUP;
        HAL_GPIO_Init(GPIOC, &key);
        ready = true;
    }
    return HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_1) == GPIO_PIN_RESET;
}

void Net_Poll()
{
    static uint32_t last = 0;
    sys_check_timeouts();

    const uint32_t ip = ip4_addr_get_u32(netif_ip4_addr(&s_netif));
    for (int i = 0; i < 4; ++i) g_ip[i] = (uint8_t)(ip >> (8 * i));

    const uint32_t now = HAL_GetTick();
    static uint32_t loud = 0;
    if (g_mic_peak_left > LOUD_PEAK) loud = now;
    // Do not record our own cry alarm. UP (mute) clears g_cry_tick.
    const bool alarming = g_cry_tick && now - g_cry_tick < CRY_ALARM_MS;
    if (!alarming && (DownPressed() || (loud && now - loud < LISTEN_MS)))
        Mic_StartClip();
    if (s_pcb && now - s_started > 10000)
        tcp_abort(s_pcb);                  // OnError calls Finish()
    if (!ip || s_pcb) return;

    if (const int16_t *clip = Mic_Clip()) {
        Post("/audio", "application/octet-stream", clip, MIC_CLIP_SAMPLES * 2, true);
    } else if (g_aht_sample_valid && now - last >= 5000) {
        last = now;
        SendReading();
    } else {
        static uint32_t tried = 0;
        BoardEvent e;
        if (s_events && now - tried >= 2000 && xQueuePeek(s_events, &e, 0) == pdTRUE) {
            tried = now;
            SendEvent(e);
        }
    }
}