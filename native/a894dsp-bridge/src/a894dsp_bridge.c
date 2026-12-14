/*
 * a894dsp_bridge.c - ponte BLE <-> stdin/stdout per Axton A894DSP (BTstack + libusb).
 *
 * Protocollo testuale (una riga per messaggio):
 *   stdin : "TX <hex>"   invia i byte alla characteristic FFE1 (write without response)
 *           "QUIT"       esce
 *   stdout: "READY"      connesso e notifiche attive
 *           "RX <hex>"   dati ricevuti dalle notifiche di FFE1
 *           "DISCONNECTED", "ERR <testo>"
 * I log di BTstack vanno su stderr. Variabile opzionale A894DSP_ADDR=aa:bb:cc:dd:ee:ff.
 *
 * Modalita' servizio: a894dsp_bridge <socket-path> [gid]
 *   crea un socket Unix (0660, gruppo gid; senza gid 0666) e usa lo stesso protocollo testuale su
 *   un client alla volta. In questa modalita' stdin non viene letto.
 */
#define BTSTACK_FILE__ "a894dsp_bridge.c"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include "btstack.h"

#undef printf
#define printf(...) fprintf(stderr, __VA_ARGS__)

#define DEVICE_NAME      "A894DSP"
#define NUM_CHARS        1
#define QN               32
#define MAX_FRAME        20
#define WRITE_PACE_MS    20

typedef enum { ST_OFF, ST_SCAN, ST_CONNECT, ST_DISCOVER, ST_READY } st_t;

/* 0000FFE0-0000-1000-8000-00805F9B34FB / 0000FFE1-... */
static const uuid128_t SVC_UUID  = { 0x00,0x00,0xFF,0xE0,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0x80,0x5F,0x9B,0x34,0xFB };
static const uuid128_t CHR_UUIDS[NUM_CHARS] = {
    { 0x00,0x00,0xFF,0xE1,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0x80,0x5F,0x9B,0x34,0xFB } };

typedef struct {
    gatt_service_client_connection_t basic_connection;
    gatt_service_client_characteristic_t characteristics_storage[NUM_CHARS];
} conn_t;

static gatt_service_client_t client;
static conn_t conn;
static st_t state = ST_OFF;
static hci_con_handle_t connection_handle = HCI_CON_HANDLE_INVALID;
static bd_addr_t target_addr;       static bd_addr_type_t target_type;
static bd_addr_t cmdline_addr;      static int cmdline_addr_found;

static btstack_packet_callback_registration_t hci_cb;
static btstack_context_callback_registration_t wreq;
static btstack_timer_source_t pace;
static btstack_data_source_t stdin_ds;

static uint8_t q[QN][MAX_FRAME]; static uint8_t qlen[QN]; static int qh, qc;
static int wreq_pending, pacing, hci_working, hci_bad;
static btstack_timer_source_t watch;

static int use_stdin = 1, srv_fd = -1, cli_fd = -1;
static btstack_data_source_t srv_ds, cli_ds;

static void out(const char *s){
    if (use_stdin){ fputs(s, stdout); fputc('\n', stdout); fflush(stdout); }
    if (cli_fd >= 0){
        char buf[4 + 2 * 255 + 4]; int n = snprintf(buf, sizeof buf, "%s\n", s);
        if (n > 0 && send(cli_fd, buf, (size_t) n, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN) { /* client perso: lo chiude il read handler */ }
    }
}

/* ---------- coda di scrittura con pacing ---------- */
static void request_write(void);
static void pace_handler(btstack_timer_source_t *ts){ UNUSED(ts); pacing = 0; request_write(); }

static void can_write(void *ctx){
    UNUSED(ctx);
    wreq_pending = 0;
    if (qc == 0 || state != ST_READY) return;
    uint8_t st = gatt_client_write_value_of_characteristic_without_response(
        connection_handle, conn.characteristics_storage[0].value_handle, qlen[qh], q[qh]);
    if (st){ char m[40]; snprintf(m, sizeof m, "ERR write %02x", st); out(m); }
    qh = (qh + 1) % QN; qc--;
    pacing = 1;
    btstack_run_loop_set_timer_handler(&pace, &pace_handler);
    btstack_run_loop_set_timer(&pace, WRITE_PACE_MS);
    btstack_run_loop_add_timer(&pace);
}

static void request_write(void){
    if (wreq_pending || pacing || qc == 0 || state != ST_READY) return;
    wreq.callback = &can_write; wreq.context = NULL;
    wreq_pending = 1;
    gatt_client_request_to_write_without_response(&wreq, connection_handle);
}

/* ---------- stdin ---------- */
static void handle_line(char *l){
    if (!strncmp(l, "QUIT", 4)){ exit(0); }
    if (strncmp(l, "TX ", 3)) { out("ERR comando sconosciuto"); return; }
    if (state != ST_READY){ out("ERR non connesso"); return; }
    if (qc >= QN){ out("ERR coda piena"); return; }
    int tail = (qh + qc) % QN, n = 0;
    char *p = l + 3;
    while (*p && n < MAX_FRAME){
        unsigned v;
        while (*p == ' ') p++;
        if (!*p) break;
        if (sscanf(p, "%2x", &v) != 1){ out("ERR hex"); return; }
        q[tail][n++] = (uint8_t) v; p += 2;
    }
    if (!n){ out("ERR vuoto"); return; }
    qlen[tail] = (uint8_t) n; qc++;
    request_write();
}

static void feed(const char *tmp, ssize_t n){
    static char buf[160]; static int len;
    for (ssize_t i = 0; i < n; i++){
        char c = tmp[i];
        if (c == '\r') continue;
        if (c == '\n'){ buf[len] = 0; if (len) handle_line(buf); len = 0; }
        else if (len < (int) sizeof buf - 1) buf[len++] = c;
    }
}

static void stdin_handler(btstack_data_source_t *ds, btstack_data_source_callback_type_t type){
    if (type != DATA_SOURCE_CALLBACK_READ) return;
    char tmp[64];
    ssize_t n = read(ds->source.fd, tmp, sizeof tmp);
    if (n <= 0) exit(0);                       /* il processo padre e' terminato */
    feed(tmp, n);
}

static void cli_close(void){
    if (cli_fd < 0) return;
    btstack_run_loop_remove_data_source(&cli_ds);
    close(cli_fd); cli_fd = -1;
}

static void cli_handler(btstack_data_source_t *ds, btstack_data_source_callback_type_t type){
    if (type != DATA_SOURCE_CALLBACK_READ) return;
    char tmp[64];
    ssize_t n = read(ds->source.fd, tmp, sizeof tmp);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)){ cli_close(); return; }
    if (n > 0) feed(tmp, n);
}

static void srv_handler(btstack_data_source_t *ds, btstack_data_source_callback_type_t type){
    if (type != DATA_SOURCE_CALLBACK_READ) return;
    int fd = accept(ds->source.fd, NULL, NULL);
    if (fd < 0) return;
    cli_close();                               /* un client alla volta: il nuovo sostituisce il vecchio */
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    cli_fd = fd;
    btstack_run_loop_set_data_source_fd(&cli_ds, fd);
    btstack_run_loop_set_data_source_handler(&cli_ds, &cli_handler);
    btstack_run_loop_enable_data_source_callbacks(&cli_ds, DATA_SOURCE_CALLBACK_READ);
    btstack_run_loop_add_data_source(&cli_ds);
    out(state == ST_READY ? "READY" : "DISCONNECTED");
}

static int serve(const char *path, int gid){
    struct sockaddr_un a; memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof a.sun_path) return -1;
    strcpy(a.sun_path, path);
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (bind(fd, (struct sockaddr *) &a, sizeof a) < 0 || listen(fd, 2) < 0){ close(fd); return -1; }
    if (gid >= 0){ if (chown(path, (uid_t) -1, (gid_t) gid) == 0) chmod(path, 0660); else chmod(path, 0600); }
    else chmod(path, 0666);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    srv_fd = fd;
    btstack_run_loop_set_data_source_fd(&srv_ds, fd);
    btstack_run_loop_set_data_source_handler(&srv_ds, &srv_handler);
    btstack_run_loop_enable_data_source_callbacks(&srv_ds, DATA_SOURCE_CALLBACK_READ);
    btstack_run_loop_add_data_source(&srv_ds);
    return 0;
}

/* ---------- BLE ---------- */
static bool adv_has_name(const char *name, uint8_t adv_len, const uint8_t *adv){
    size_t nl = strlen(name);
    ad_context_t c;
    for (ad_iterator_init(&c, adv_len, adv); ad_iterator_has_more(&c); ad_iterator_next(&c)){
        uint8_t t = ad_iterator_get_data_type(&c);
        if (t != BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME && t != BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME) continue;
        if (ad_iterator_get_data_len(&c) >= nl && !memcmp(ad_iterator_get_data(&c), name, nl)) return true;
    }
    return false;
}

static void start(void){
    qh = qc = 0; wreq_pending = 0;
    if (cmdline_addr_found){
        printf("Connect to %s\n", bd_addr_to_str(cmdline_addr));
        state = ST_CONNECT; gap_connect(cmdline_addr, 0);
    } else {
        printf("Scanning for %s\n", DEVICE_NAME);
        state = ST_SCAN;
        gap_set_scan_parameters(0, 0x0030, 0x0030);
        gap_start_scan();
    }
}

static void connect_service(void){
    state = ST_DISCOVER;
    uint8_t st = gatt_service_client_connect_primary_service_with_uuid128(
        connection_handle, &client, &conn.basic_connection, &SVC_UUID,
        conn.characteristics_storage, NUM_CHARS);
    if (st != ERROR_CODE_SUCCESS){
        char m[48]; snprintf(m, sizeof m, "ERR discovery %02x", st); out(m);
        state = ST_OFF; gap_disconnect(connection_handle);
    }
}

static void hci_handler(uint8_t type, uint16_t ch, uint8_t *pkt, uint16_t size){
    UNUSED(ch); UNUSED(size);
    if (type != HCI_EVENT_PACKET) return;
    switch (hci_event_packet_get_type(pkt)){
        case BTSTACK_EVENT_STATE:
            if (btstack_event_state_get_state(pkt) == HCI_STATE_WORKING){ hci_working = 1; start(); }
            else { hci_working = 0; state = ST_OFF; }
            break;
        case GAP_EVENT_ADVERTISING_REPORT:
            if (state != ST_SCAN) return;
            if (!adv_has_name(DEVICE_NAME, gap_event_advertising_report_get_data_length(pkt),
                              gap_event_advertising_report_get_data(pkt))) return;
            gap_event_advertising_report_get_address(pkt, target_addr);
            target_type = gap_event_advertising_report_get_address_type(pkt);
            state = ST_CONNECT; gap_stop_scan();
            printf("Found %s, connecting\n", bd_addr_to_str(target_addr));
            gap_connect(target_addr, target_type);
            break;
        case HCI_EVENT_META_GAP:
            if (hci_event_gap_meta_get_subevent_code(pkt) == GAP_SUBEVENT_LE_CONNECTION_COMPLETE && state == ST_CONNECT){
                connection_handle = gap_subevent_le_connection_complete_get_connection_handle(pkt);
                connect_service();   /* l'app originale non fa pairing */
            }
            break;
        default: break;
    }
}

static void gatt_handler(uint8_t type, uint16_t ch, uint8_t *pkt, uint16_t size){
    UNUSED(ch); UNUSED(size);
    if (type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(pkt) == HCI_EVENT_GATTSERVICE_META){
        switch (hci_event_gattservice_meta_get_subevent_code(pkt)){
            case GATTSERVICE_SUBEVENT_CLIENT_CONNECTED:
                if (gattservice_subevent_client_connected_get_status(pkt) != ERROR_CODE_SUCCESS){
                    out("ERR servizio FFE0/FFE1 non trovato");
                    state = ST_OFF; gap_disconnect(connection_handle); return;
                }
                state = ST_READY; out("READY");
                break;
            case GATTSERVICE_SUBEVENT_CLIENT_DISCONNECTED:
                connection_handle = HCI_CON_HANDLE_INVALID;
                out("DISCONNECTED");
                if (state != ST_OFF) start();
                break;
            default: break;
        }
    }
    if (hci_event_packet_get_type(pkt) == GATT_EVENT_NOTIFICATION){
        uint16_t n = gatt_event_notification_get_value_length(pkt);
        const uint8_t *v = gatt_event_notification_get_value(pkt);
        char line[4 + 2 * 255 + 1]; int o = snprintf(line, sizeof line, "RX ");
        for (uint16_t i = 0; i < n && o + 3 < (int) sizeof line; i++) o += snprintf(line + o, 3, "%02x", v[i]);
        out(line);
    }
}

/* Nessun controller per ~20 s (dongle assente o scollegato): esce, il servizio viene riavviato. */
static void watch_handler(btstack_timer_source_t *ts){
    if (hci_working) hci_bad = 0;
    else if (++hci_bad >= 4){ fprintf(stderr, "no Bluetooth controller, exiting\n"); exit(2); }
    btstack_run_loop_set_timer(ts, 5000);
    btstack_run_loop_add_timer(ts);
}

int btstack_main(int argc, const char *argv[]);
int btstack_main(int argc, const char *argv[]){
    const char *a = getenv("A894DSP_ADDR");
    if (a) cmdline_addr_found = sscanf_bd_addr(a, cmdline_addr);

    l2cap_init();
    sm_init();
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gatt_client_init();
    gatt_service_client_init();
    gatt_service_client_register_client_with_uuid128s(&client, &gatt_handler, CHR_UUIDS, NUM_CHARS);

    hci_cb.callback = &hci_handler;
    hci_add_event_handler(&hci_cb);

    if (argc >= 2 && argv[1][0] == '/'){
        use_stdin = 0;
        int gid = (argc >= 3) ? atoi(argv[2]) : -1;
        if (serve(argv[1], gid) < 0){ fprintf(stderr, "socket %s: %s\n", argv[1], strerror(errno)); return 1; }
        fprintf(stderr, "listening on %s (gid %d)\n", argv[1], gid);
    } else {
        btstack_run_loop_set_data_source_fd(&stdin_ds, STDIN_FILENO);
        btstack_run_loop_set_data_source_handler(&stdin_ds, &stdin_handler);
        btstack_run_loop_enable_data_source_callbacks(&stdin_ds, DATA_SOURCE_CALLBACK_READ);
        btstack_run_loop_add_data_source(&stdin_ds);
    }

    btstack_run_loop_set_timer_handler(&watch, &watch_handler);
    btstack_run_loop_set_timer(&watch, 5000);
    btstack_run_loop_add_timer(&watch);

    hci_power_control(HCI_POWER_ON);
    return 0;
}
