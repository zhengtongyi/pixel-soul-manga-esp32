#include "app_network_dns.h"

#include <string.h>
#include "esp_log.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"

static const char *TAG = "net_dns";

#define DNS_PORT          53
#define DNS_MAX_PACKET    512
#define DNS_HEADER_LEN    12
#define DNS_TYPE_A        1
#define DNS_CLASS_IN      1
#define DNS_ANSWER_LEN    16
#define DNS_TTL_SECONDS   30

typedef struct {
    uint16_t qtype;
    uint16_t qclass;
    size_t   question_end;
    char     qname[128];
} dns_question_t;

static struct udp_pcb *s_dns_pcb;
static ip4_addr_t      s_dns_ip;
static bool            s_running;

static bool dns_parse_question(const uint8_t *msg, size_t msg_len, dns_question_t *question)
{
    size_t pos = DNS_HEADER_LEN;
    size_t qname_len = 0;

    if (msg == NULL || question == NULL || msg_len < DNS_HEADER_LEN) {
        return false;
    }

    question->qname[0] = '\0';
    uint16_t qdcount = (uint16_t)((msg[4] << 8) | msg[5]);
    if (qdcount != 1) {
        return false;
    }

    while (pos < msg_len) {
        uint8_t label_len = msg[pos++];

        if (label_len == 0) {
            break;
        }

        if ((label_len & 0xC0) != 0) {
            return false;
        }

        if ((pos + label_len) > msg_len) {
            return false;
        }

        if (qname_len > 0 && qname_len < (sizeof(question->qname) - 1)) {
            question->qname[qname_len++] = '.';
        }

        if (qname_len < (sizeof(question->qname) - 1)) {
            size_t copy_len = label_len;
            size_t remain = (sizeof(question->qname) - 1) - qname_len;
            if (copy_len > remain) {
                copy_len = remain;
            }
            memcpy(&question->qname[qname_len], &msg[pos], copy_len);
            qname_len += copy_len;
        }

        pos += label_len;
    }

    if (pos >= msg_len || msg[pos - 1] != 0) {
        return false;
    }

    if ((pos + 4) > msg_len) {
        return false;
    }

    question->qtype = (uint16_t)((msg[pos] << 8) | msg[pos + 1]);
    question->qclass = (uint16_t)((msg[pos + 2] << 8) | msg[pos + 3]);
    question->question_end = pos + 4;

    if (qname_len == 0) {
        strncpy(question->qname, "<root>", sizeof(question->qname) - 1);
        question->qname[sizeof(question->qname) - 1] = '\0';
    } else {
        question->qname[qname_len] = '\0';
    }

    return true;
}

static void dns_recv_cb(void *arg, struct udp_pcb *pcb,
                        struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
    (void)arg;

    if (p == NULL || pcb == NULL || addr == NULL) {
        return;
    }

    uint8_t req[DNS_MAX_PACKET] = {0};
    size_t req_len = p->tot_len;
    if (req_len > DNS_MAX_PACKET) {
        req_len = DNS_MAX_PACKET;
    }

    if (pbuf_copy_partial(p, req, (u16_t)req_len, 0) != (u16_t)req_len) {
        pbuf_free(p);
        return;
    }

    if (req_len < DNS_HEADER_LEN) {
        pbuf_free(p);
        return;
    }

    if ((req[2] & 0x80U) != 0U) {
        pbuf_free(p);
        return;
    }

    dns_question_t question = {0};
    if (!dns_parse_question(req, req_len, &question)) {
        pbuf_free(p);
        return;
    }

    size_t question_len = question.question_end - DNS_HEADER_LEN;
    bool answerable = (question.qtype == DNS_TYPE_A) && (question.qclass == DNS_CLASS_IN);
    size_t resp_len = DNS_HEADER_LEN + question_len + (answerable ? DNS_ANSWER_LEN : 0);

    if (resp_len > DNS_MAX_PACKET) {
        pbuf_free(p);
        return;
    }

    uint8_t resp[DNS_MAX_PACKET] = {0};
    resp[0] = req[0];
    resp[1] = req[1];
    resp[2] = 0x81;
    resp[3] = 0x80;
    resp[4] = req[4];
    resp[5] = req[5];
    resp[6] = 0x00;
    resp[7] = answerable ? 0x01 : 0x00;
    resp[8] = 0x00;
    resp[9] = 0x00;
    resp[10] = 0x00;
    resp[11] = 0x00;

    memcpy(&resp[DNS_HEADER_LEN], &req[DNS_HEADER_LEN], question_len);

    if (answerable) {
        size_t ap = DNS_HEADER_LEN + question_len;
        resp[ap + 0] = 0xC0;
        resp[ap + 1] = 0x0C;
        resp[ap + 2] = 0x00;
        resp[ap + 3] = DNS_TYPE_A;
        resp[ap + 4] = 0x00;
        resp[ap + 5] = DNS_CLASS_IN;
        resp[ap + 6] = 0x00;
        resp[ap + 7] = 0x00;
        resp[ap + 8] = 0x00;
        resp[ap + 9] = DNS_TTL_SECONDS;
        resp[ap + 10] = 0x00;
        resp[ap + 11] = 0x04;
        resp[ap + 12] = ip4_addr1(&s_dns_ip);
        resp[ap + 13] = ip4_addr2(&s_dns_ip);
        resp[ap + 14] = ip4_addr3(&s_dns_ip);
        resp[ap + 15] = ip4_addr4(&s_dns_ip);
    }

    struct pbuf *resp_pbuf = pbuf_alloc(PBUF_TRANSPORT, (u16_t)resp_len, PBUF_RAM);
    if (resp_pbuf == NULL) {
        pbuf_free(p);
        return;
    }

    if (pbuf_take(resp_pbuf, resp, (u16_t)resp_len) != ERR_OK) {
        pbuf_free(resp_pbuf);
        pbuf_free(p);
        return;
    }

    udp_sendto(pcb, resp_pbuf, addr, port);
    pbuf_free(resp_pbuf);
    pbuf_free(p);
}

esp_err_t app_network_dns_start(const uint8_t ip[4])
{
    if (s_running) {
        return ESP_OK;
    }

    if (ip != NULL) {
        IP4_ADDR(&s_dns_ip, ip[0], ip[1], ip[2], ip[3]);
    } else {
        IP4_ADDR(&s_dns_ip, 192, 168, 4, 1);
    }

    s_dns_pcb = udp_new();
    if (s_dns_pcb == NULL) {
        ESP_LOGE(TAG, "failed to create UDP PCB");
        return ESP_ERR_NO_MEM;
    }

    if (udp_bind(s_dns_pcb, IP_ADDR_ANY, DNS_PORT) != ERR_OK) {
        ESP_LOGE(TAG, "failed to bind DNS port %d", DNS_PORT);
        udp_remove(s_dns_pcb);
        s_dns_pcb = NULL;
        return ESP_FAIL;
    }

    udp_recv(s_dns_pcb, dns_recv_cb, NULL);
    s_running = true;

    ESP_LOGI(TAG, "DNS server started on port %d", DNS_PORT);
    return ESP_OK;
}

esp_err_t app_network_dns_stop(void)
{
    if (!s_running) {
        return ESP_OK;
    }

    if (s_dns_pcb != NULL) {
        udp_remove(s_dns_pcb);
        s_dns_pcb = NULL;
    }

    s_running = false;
    ESP_LOGI(TAG, "DNS server stopped");
    return ESP_OK;
}

bool app_network_dns_is_running(void)
{
    return s_running;
}
