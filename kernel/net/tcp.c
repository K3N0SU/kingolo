#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "net/netpriv.h"

#define TCP_N 4
#define RXCAP 65535
#define TXCAP 65536
#define LOCAL_MSS 1460
#define RTO_INIT 1000
#define RTO_MAX 8000
#define MAX_RETRIES 8

enum { F_FIN = 1, F_SYN = 2, F_RST = 4, F_PSH = 8, F_ACK = 16 };
enum { CLOSED, SYN_SENT, ESTAB, FIN_WAIT1, FIN_WAIT2, CLOSING, TIME_WAIT, CLOSE_WAIT, LAST_ACK };

#define SEQ_LT(a, b) ((int32_t)((a) - (b)) < 0)
#define SEQ_LE(a, b) ((int32_t)((a) - (b)) <= 0)

typedef struct {
    int used, state, failed, reset, established;
    uint32_t rip;
    uint16_t lport, rport;
    uint32_t iss, snd_una, snd_nxt, snd_wnd;
    uint16_t mss;
    uint32_t rcv_nxt;
    uint32_t adv_wnd;
    uint8_t *tx;
    size_t txlen;
    uint8_t *rx;
    size_t rxlen;
    int fin_pending, fin_sent, fin_acked, peer_fin;
    uint32_t fin_seq;
    uint64_t rto_at;
    uint32_t rto;
    int retries;
} Tcb;

static Tcb tcbs[TCP_N];
static uint16_t next_port;

static Tcb *get(int h) { return h >= 0 && h < TCP_N && tcbs[h].used ? &tcbs[h] : NULL; }

static int raw_send(uint32_t dst, uint16_t sport, uint16_t dport, uint32_t seq, uint32_t ack,
                    uint8_t flags, uint16_t wnd, int mss_opt, const void *data, size_t len)
{
    uint8_t p[24 + LOCAL_MSS];
    size_t hl = mss_opt ? 24 : 20;
    if (len > LOCAL_MSS) return -1;
    wr16(p, sport);
    wr16(p + 2, dport);
    wr32(p + 4, seq);
    wr32(p + 8, ack);
    p[12] = (uint8_t)((hl / 4) << 4);
    p[13] = flags;
    wr16(p + 14, wnd);
    wr16(p + 16, 0);
    wr16(p + 18, 0);
    if (mss_opt) {
        p[20] = 2;
        p[21] = 4;
        wr16(p + 22, LOCAL_MSS);
    }
    if (len) memcpy(p + hl, data, len);
    size_t n = hl + len;
    wr16(p + 16, csum_fold(csum_add(csum_pseudo(g_net.ip, dst, IP_TCP, n), p, n)));
    return ip_send(dst, IP_TCP, p, n);
}

static void seg(Tcb *t, uint8_t flags, uint32_t seq, const void *data, size_t len)
{
    t->adv_wnd = (uint32_t)(RXCAP - t->rxlen);
    raw_send(t->rip, t->lport, t->rport, seq, (flags & F_ACK) ? t->rcv_nxt : 0, flags,
             (uint16_t)t->adv_wnd, (flags & F_SYN) != 0, data, len);
}

static void send_ack(Tcb *t) { seg(t, F_ACK, t->snd_nxt, NULL, 0); }

static void arm(Tcb *t)
{
    if (!t->rto_at) t->rto_at = time_ms() + t->rto;
}

static size_t sent_data(const Tcb *t)
{
    uint32_t inflight = t->snd_nxt - t->snd_una;
    if (t->fin_sent && inflight) inflight--;
    return MIN((size_t)inflight, t->txlen);
}

static void output(Tcb *t, int probe)
{
    if (t->state != ESTAB && t->state != CLOSE_WAIT && t->state != FIN_WAIT1 && t->state != LAST_ACK) return;
    if (!t->fin_sent) {
        size_t off = sent_data(t);
        uint32_t wnd = t->snd_wnd ? t->snd_wnd : (probe ? 1 : 0);
        while (off < t->txlen && off < wnd) {
            size_t n = MIN((size_t)t->mss, MIN(t->txlen - off, wnd - off));
            seg(t, F_ACK | F_PSH, t->snd_una + (uint32_t)off, t->tx + off, n);
            off += n;
            t->snd_nxt = t->snd_una + (uint32_t)off;
            arm(t);
        }
        if (off < t->txlen) arm(t);
        if (t->fin_pending && off == t->txlen) {
            t->fin_seq = t->snd_una + (uint32_t)t->txlen;
            seg(t, F_FIN | F_ACK, t->fin_seq, NULL, 0);
            t->snd_nxt = t->fin_seq + 1;
            t->fin_sent = 1;
            if (t->state == ESTAB) t->state = FIN_WAIT1;
            else if (t->state == CLOSE_WAIT) t->state = LAST_ACK;
            arm(t);
        }
    }
}

static void fail(Tcb *t)
{
    t->failed = 1;
    t->state = CLOSED;
    t->rto_at = 0;
}

int tcp_connect(uint32_t ip, uint16_t port)
{
    if (!g_net.up) return -1;
    int h = -1;
    for (int i = 0; i < TCP_N; i++) if (!tcbs[i].used) { h = i; break; }
    if (h < 0) return -1;
    uint8_t *tx = malloc(TXCAP), *rx = malloc(RXCAP);
    if (!tx || !rx) {
        free(tx);
        free(rx);
        return -1;
    }
    if (!next_port) next_port = (uint16_t)(49152 + net_random() % 16000);
    Tcb *t = &tcbs[h];
    memset(t, 0, sizeof *t);
    t->used = 1;
    t->tx = tx;
    t->rx = rx;
    t->rip = ip;
    t->rport = port;
    t->lport = next_port++;
    if (next_port < 49152) next_port = 49152;
    t->iss = net_random();
    t->snd_una = t->iss;
    t->snd_nxt = t->iss + 1;
    t->mss = 536;
    t->rto = RTO_INIT;
    t->state = SYN_SENT;
    seg(t, F_SYN, t->iss, NULL, 0);
    arm(t);
    return h;
}

int tcp_status(int h)
{
    Tcb *t = get(h);
    if (!t || (t->failed && !t->established)) return TCP_FAILED;
    if (t->established) return TCP_OPEN;
    return TCP_PENDING;
}

int tcp_send(int h, const void *data, size_t len)
{
    Tcb *t = get(h);
    if (!t || t->failed || t->reset || t->fin_pending) return -1;
    if (t->state != SYN_SENT && t->state != ESTAB && t->state != CLOSE_WAIT) return -1;
    size_t n = MIN(len, TXCAP - t->txlen);
    memcpy(t->tx + t->txlen, data, n);
    t->txlen += n;
    output(t, 0);
    return (int)n;
}

size_t tcp_recv(int h, void *buf, size_t cap)
{
    Tcb *t = get(h);
    if (!t || !t->rxlen) return 0;
    size_t n = MIN(cap, t->rxlen);
    memcpy(buf, t->rx, n);
    memmove(t->rx, t->rx + n, t->rxlen - n);
    t->rxlen -= n;
    if (t->state != CLOSED && !t->peer_fin && RXCAP - t->rxlen >= t->adv_wnd + RXCAP / 4) send_ack(t);
    return n;
}

int tcp_eof(int h)
{
    Tcb *t = get(h);
    if (!t) return 1;
    return t->rxlen == 0 && (t->peer_fin || t->reset || t->failed || t->state == CLOSED);
}

void tcp_close(int h)
{
    Tcb *t = get(h);
    if (!t || t->fin_pending) return;
    t->fin_pending = 1;
    output(t, 0);
}

int tcp_closed(int h)
{
    Tcb *t = get(h);
    return !t || t->fin_acked || t->state == CLOSED || t->state == TIME_WAIT;
}

void tcp_release(int h)
{
    Tcb *t = get(h);
    if (!t) return;
    if (t->state != CLOSED && t->state != TIME_WAIT && t->state != SYN_SENT)
        seg(t, F_RST | F_ACK, t->snd_nxt, NULL, 0);
    free(t->tx);
    free(t->rx);
    memset(t, 0, sizeof *t);
}

static void reply_rst(uint32_t src, uint16_t sport, uint16_t dport, uint32_t seq, uint32_t ack, uint8_t flags, size_t dlen)
{
    if (flags & F_RST) return;
    if (flags & F_ACK) {
        raw_send(src, dport, sport, ack, 0, F_RST, 0, 0, NULL, 0);
    } else {
        uint32_t end = seq + (uint32_t)dlen + ((flags & F_SYN) ? 1 : 0) + ((flags & F_FIN) ? 1 : 0);
        raw_send(src, dport, sport, 0, end, F_RST | F_ACK, 0, 0, NULL, 0);
    }
}

static void parse_mss(Tcb *t, const uint8_t *opt, size_t len)
{
    for (size_t i = 0; i < len;) {
        uint8_t k = opt[i];
        if (k == 0) break;
        if (k == 1) { i++; continue; }
        if (i + 1 >= len || opt[i + 1] < 2 || i + opt[i + 1] > len) break;
        if (k == 2 && opt[i + 1] == 4) {
            uint16_t m = rd16(opt + i + 2);
            t->mss = (uint16_t)CLAMP(m, 64, LOCAL_MSS);
        }
        i += opt[i + 1];
    }
}

static void got_fin(Tcb *t)
{
    t->rcv_nxt++;
    t->peer_fin = 1;
    switch (t->state) {
    case ESTAB: t->state = CLOSE_WAIT; break;
    case FIN_WAIT1: t->state = t->fin_acked ? TIME_WAIT : CLOSING; break;
    case FIN_WAIT2: t->state = TIME_WAIT; break;
    }
}

void tcp_input(uint32_t src, uint32_t dst, const uint8_t *p, size_t len)
{
    if (len < 20) return;
    if (csum_fold(csum_add(csum_pseudo(src, dst, IP_TCP, len), p, len)) != 0) return;
    uint16_t sport = rd16(p), dport = rd16(p + 2);
    uint32_t seq = rd32(p + 4), ack = rd32(p + 8);
    size_t hl = (size_t)(p[12] >> 4) * 4;
    uint8_t flags = p[13];
    uint16_t wnd = rd16(p + 14);
    if (hl < 20 || hl > len) return;
    const uint8_t *data = p + hl;
    size_t dlen = len - hl;

    Tcb *t = NULL;
    for (int i = 0; i < TCP_N; i++)
        if (tcbs[i].used && tcbs[i].rip == src && tcbs[i].rport == sport && tcbs[i].lport == dport) t = &tcbs[i];
    if (!t || t->state == CLOSED) {
        reply_rst(src, sport, dport, seq, ack, flags, dlen);
        return;
    }

    if (t->state == SYN_SENT) {
        int ack_ok = (flags & F_ACK) && ack == t->iss + 1;
        if ((flags & F_ACK) && !ack_ok) {
            reply_rst(src, sport, dport, seq, ack, flags, dlen);
            return;
        }
        if (flags & F_RST) {
            if (ack_ok) { t->reset = 1; fail(t); }
            return;
        }
        if (!(flags & F_SYN) || !ack_ok) return;
        parse_mss(t, p + 20, hl - 20);
        t->rcv_nxt = seq + 1;
        t->snd_una = ack;
        t->snd_wnd = wnd;
        t->state = ESTAB;
        t->established = 1;
        t->rto_at = 0;
        t->rto = RTO_INIT;
        t->retries = 0;
        send_ack(t);
        output(t, 0);
        return;
    }

    if (flags & F_RST) {
        if (SEQ_LE(t->rcv_nxt, seq) && SEQ_LT(seq, t->rcv_nxt + MAX(t->adv_wnd, 1u))) {
            t->reset = 1;
            t->state = CLOSED;
            t->rto_at = 0;
        }
        return;
    }
    if (flags & F_SYN) {
        send_ack(t);
        return;
    }
    if (!(flags & F_ACK)) return;

    if (SEQ_LT(t->snd_una, ack) && SEQ_LE(ack, t->snd_nxt)) {
        uint32_t acked = ack - t->snd_una;
        size_t d = MIN((size_t)acked, t->txlen);
        memmove(t->tx, t->tx + d, t->txlen - d);
        t->txlen -= d;
        t->snd_una = ack;
        t->retries = 0;
        t->rto = RTO_INIT;
        t->rto_at = 0;
        if (t->fin_sent && ack == t->fin_seq + 1) {
            t->fin_acked = 1;
            if (t->state == FIN_WAIT1) t->state = FIN_WAIT2;
            else if (t->state == CLOSING) t->state = TIME_WAIT;
            else if (t->state == LAST_ACK) t->state = CLOSED;
        }
        if (t->snd_nxt != t->snd_una) arm(t);
    }
    if (SEQ_LE(t->snd_una, ack)) t->snd_wnd = wnd;

    int fin = (flags & F_FIN) != 0;
    if (dlen || fin) {
        int receiving = t->state == ESTAB || t->state == FIN_WAIT1 || t->state == FIN_WAIT2;
        if (receiving && SEQ_LE(seq, t->rcv_nxt)) {
            uint32_t skip = t->rcv_nxt - seq;
            if (skip <= dlen) {
                data += skip;
                dlen -= skip;
                size_t room = RXCAP - t->rxlen, n = MIN(dlen, room);
                memcpy(t->rx + t->rxlen, data, n);
                t->rxlen += n;
                t->rcv_nxt += (uint32_t)n;
                if (fin && n == dlen) got_fin(t);
            }
        }
        send_ack(t);
    }
    output(t, 0);
}

void tcp_tick(void)
{
    uint64_t now = time_ms();
    for (int i = 0; i < TCP_N; i++) {
        Tcb *t = &tcbs[i];
        if (!t->used || !t->rto_at || now < t->rto_at) continue;
        if (++t->retries > MAX_RETRIES) {
            fail(t);
            continue;
        }
        t->rto = MIN(t->rto * 2, RTO_MAX);
        t->rto_at = 0;
        if (t->state == SYN_SENT) {
            seg(t, F_SYN, t->iss, NULL, 0);
            arm(t);
            continue;
        }
        t->snd_nxt = t->snd_una;
        if (t->fin_sent && !t->fin_acked) t->fin_sent = 0;
        output(t, 1);
    }
}
