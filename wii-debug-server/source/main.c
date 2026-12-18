#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>

#include <gccore.h>
#include <wiiuse/wpad.h>
#include <fat.h>
#include <network.h>
#include <poll.h>
#include <ogc/isfs.h>
#include <ogc/system.h>
#include <ogc/es.h>
#include <ogc/ios.h>
#include <ogc/wiilaunch.h>
#include <ogc/cache.h>
#include <ogc/machine/processor.h>
#include <ogc/usb.h>

#define SERVER_PORT    7331
#define NET_CHUNK      4096
#define FILE_BUF_SIZE  32768
#define IO_TIMEOUT_MS  15000
#define POLL_SLICE_MS  200
#define MAX_LINE       512

static void *xfb = NULL;
static GXRModeObj *rmode = NULL;
static volatile int g_exit_requested = 0;

typedef struct {
    s32 sock;
    uint8_t rx_buf[NET_CHUNK];
    size_t rx_pos;
    size_t rx_len;
    uint8_t tx_buf[NET_CHUNK];
    size_t tx_len;
} conn_t;

static void check_home_button(void) {
    WPAD_ScanPads();
    PAD_ScanPads();
    for (int i = 0; i < 4; i++) {
        if ((WPAD_ButtonsDown(i) & WPAD_BUTTON_HOME) ||
            (PAD_ButtonsDown(i) & PAD_BUTTON_START)) {
            g_exit_requested = 1;
            break;
        }
    }
}

static int g_usb_inited = 0;
static s32 g_mon_fd = -1;
static u16 g_mon_vid = 0;
static u16 g_mon_pid = 0;
static u8 g_mon_ep = 0;
static int g_mon_len = 0;
static char g_mon_name[32] = "none";

static void monitor_close(void) {
    if (g_mon_fd >= 0) {
        USB_CloseDevice(&g_mon_fd);
    }
    g_mon_fd = -1;
    g_mon_vid = g_mon_pid = 0;
    g_mon_ep = 0;
    g_mon_len = 0;
    strcpy(g_mon_name, "none");
}

static int monitor_try_open_vidpid(u16 vid, u16 pid, u8 ep, int len, const char *name) {
    usb_device_entry *devs = (usb_device_entry *)memalign(32, 16 * sizeof(usb_device_entry));
    if (!devs) return -1;
    u8 count = 0;
    memset(devs, 0, 16 * sizeof(usb_device_entry));
    if (USB_GetDeviceList(devs, 16, 0, &count) < 0) { free(devs); return -1; }
    s32 fd = -1;
    for (u8 i = 0; i < count; i++) {
        if (devs[i].vid != vid || devs[i].pid != pid) continue;
        if (USB_OpenDevice(devs[i].device_id, devs[i].vid, devs[i].pid, &fd) == 0) {
            g_mon_fd = fd;
            g_mon_vid = vid; g_mon_pid = pid; g_mon_ep = ep; g_mon_len = len;
            strncpy(g_mon_name, name, sizeof(g_mon_name)-1);
            g_mon_name[sizeof(g_mon_name)-1] = 0;
            free(devs);
            return 0;
        }
    }
    free(devs);
    return -1;
}

static u8 s_usb_read_buf[256] ATTRIBUTE_ALIGN(32);
static volatile s32 g_usb_read_ret = -9999;
static s32 usb_read_cb(s32 result, void *userdata) {
    (void)userdata;
    g_usb_read_ret = result;
    return result;
}
static void monitor_usb_gamepad(void) {
    static int last_try_frame = 0;
    static int frame = 0;
    frame++;
    if (!g_usb_inited) { USB_Initialize(); g_usb_inited = 1; }
    if (g_mon_fd < 0) {
        if (last_try_frame != 0 && (frame - last_try_frame) < 120) {
            printf("\x1b[7;0H[USB] Mando no detectado (reintentando...)                      ");
            return;
        }
        last_try_frame = frame;
        if (monitor_try_open_vidpid(0x2345, 0xE02F, 0x83, 32, "G5Pro Dongle") != 0 &&
            monitor_try_open_vidpid(0x2345, 0xE02E, 0x81, 32, "G5Pro DInput") != 0 &&
            monitor_try_open_vidpid(0x0079, 0x181C, 0x81, 32, "G5Pro HID") != 0) {
            printf("\x1b[7;0H[USB] Mando no detectado (esperando 2345:E02F/E02E)          ");
            printf("\x1b[8;0H                                                            ");
            printf("\x1b[9;0H                                                            ");
            printf("\x1b[10;0H                                                           ");
            return;
        }
    }
    static u8 *buf = NULL;
    if (!buf) buf = (u8 *)memalign(32, 64);
    if (!buf) return;
    int got_gamepad = 0;
    for (int tries = 0; tries < 6 && !got_gamepad; tries++) {
        memset(buf, 0, 64);
        g_usb_read_ret = -9999;
        s32 r = USB_ReadIntrMsgAsync(g_mon_fd, g_mon_ep, (u16)g_mon_len, buf, usb_read_cb, NULL);
        if (r < 0) {
            printf("\x1b[7;0H[USB] %04X:%04X ep=%02X err=%d (reconectando)                 ", g_mon_vid, g_mon_pid, g_mon_ep, (int)r);
            monitor_close();
            return;
        }
        int waited = 0;
        while (g_usb_read_ret == -9999 && waited < 40) {
            usleep(4000);
            waited += 4;
        }
        if (g_usb_read_ret == -9999) {
            if (tries == 5) printf("\x1b[7;0H[USB] %s %04X:%04X ep=%02X sin datos (mueve el mando)      ", g_mon_name, g_mon_vid, g_mon_pid, g_mon_ep);
            continue;
        }
        if (g_usb_read_ret < 0) {
            printf("\x1b[7;0H[USB] %s lectura err=%d                                      ", g_mon_name, (int)g_usb_read_ret);
            monitor_close();
            return;
        }
        if (buf[0] == 0x04 || g_mon_vid != 0x2345 || g_mon_pid != 0xE02F) {
            got_gamepad = 1;
        } else if (tries == 5) {
            got_gamepad = 1;
        }
    }
    printf("\x1b[7;0H[USB] %s %04X:%04X ep=%02X bytes=%d id=%02X%s                ", g_mon_name, g_mon_vid, g_mon_pid, g_mon_ep, (int)g_usb_read_ret, buf[0], (buf[0]==0x04)?" GAMEPAD":" (no-gamepad)");
    printf("\x1b[8;0H%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X    ",
           buf[0],buf[1],buf[2],buf[3],buf[4],buf[5],buf[6],buf[7],buf[8],buf[9],buf[10],buf[11],buf[12],buf[13],buf[14],buf[15]);
    if (g_mon_len > 16)
        printf("\x1b[9;0H%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X    ",
               buf[16],buf[17],buf[18],buf[19],buf[20],buf[21],buf[22],buf[23],buf[24],buf[25],buf[26],buf[27],buf[28],buf[29],buf[30],buf[31]);
    else
        printf("\x1b[9;0H                                                            ");
    printf("\x1b[10;0HGAMEPAD LX=%02X LY=%02X RX=%02X RY=%02X B7=%02X B8=%02X B9=%02X           ", buf[3], buf[4], buf[5], buf[6], buf[7], buf[8], buf[9]);
}

static void init_video(void) {
    VIDEO_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
}

static int poll_wait(s32 sock, u32 events, int timeout_ms) {
    int elapsed = 0;
    while (elapsed < timeout_ms) {
        check_home_button();
        if (g_exit_requested) return -1;

        struct pollsd pfd;
        pfd.socket = sock;
        pfd.events = events;
        pfd.revents = 0;
        int slice = timeout_ms - elapsed;
        if (slice > POLL_SLICE_MS) slice = POLL_SLICE_MS;

        s32 r = net_poll(&pfd, 1, slice);
        if (r < 0) return -1;
        if (r > 0) {
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                if ((events & POLLIN) && (pfd.revents & POLLIN)) return 1;
                return -1;
            }
            if (pfd.revents & events) return 1;
        }
        elapsed += slice;
    }
    return 0; /* timeout */
}

static int sock_send_raw(s32 sock, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        int pr = poll_wait(sock, POLLOUT, IO_TIMEOUT_MS);
        if (pr <= 0) return -1;
        size_t chunk = len - sent;
        if (chunk > NET_CHUNK) chunk = NET_CHUNK;
        s32 n = net_send(sock, p + sent, chunk, 0);
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int conn_flush(conn_t *c) {
    if (c->tx_len == 0) return 0;
    int r = sock_send_raw(c->sock, c->tx_buf, c->tx_len);
    c->tx_len = 0;
    return r;
}

static int conn_write(conn_t *c, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0) {
        if (c->tx_len == 0 && len >= NET_CHUNK) {
            size_t chunk = (len > NET_CHUNK) ? NET_CHUNK : len;
            if (sock_send_raw(c->sock, p, chunk) < 0) return -1;
            p += chunk;
            len -= chunk;
            continue;
        }
        size_t space = sizeof(c->tx_buf) - c->tx_len;
        size_t take = (len < space) ? len : space;
        memcpy(c->tx_buf + c->tx_len, p, take);
        c->tx_len += take;
        p += take;
        len -= take;
        if (c->tx_len == sizeof(c->tx_buf)) {
            if (conn_flush(c) < 0) return -1;
        }
    }
    return 0;
}

static int conn_fmt(conn_t *c, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if ((size_t)n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    return conn_write(c, tmp, (size_t)n);
}

static int conn_reply(conn_t *c, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if ((size_t)n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    if (conn_write(c, tmp, (size_t)n) < 0) return -1;
    return conn_flush(c);
}

static int conn_refill(conn_t *c, int timeout_ms) {
    int pr = poll_wait(c->sock, POLLIN, timeout_ms);
    if (pr <= 0) return -1;
    s32 n = net_recv(c->sock, c->rx_buf, sizeof(c->rx_buf), 0);
    if (n <= 0) return -1;
    c->rx_pos = 0;
    c->rx_len = (size_t)n;
    return 0;
}

static int conn_read_line(conn_t *c, char *out, size_t max_len, int timeout_ms) {
    size_t i = 0;
    while (i + 1 < max_len) {
        if (c->rx_pos >= c->rx_len) {
            if (conn_refill(c, timeout_ms) < 0) return -1;
        }
        char ch = (char)c->rx_buf[c->rx_pos++];
        if (ch == '\n') break;
        if (ch != '\r') out[i++] = ch;
    }
    out[i] = '\0';
    return (int)i;
}

static int conn_read_exact(conn_t *c, void *dst, size_t len) {
    uint8_t *p = (uint8_t *)dst;
    size_t got = 0;
    if (c->rx_pos < c->rx_len) {
        size_t avail = c->rx_len - c->rx_pos;
        size_t take = (len < avail) ? len : avail;
        memcpy(p, c->rx_buf + c->rx_pos, take);
        c->rx_pos += take;
        got += take;
    }
    while (got < len) {
        int pr = poll_wait(c->sock, POLLIN, IO_TIMEOUT_MS);
        if (pr <= 0) return -1;
        size_t chunk = len - got;
        if (chunk > NET_CHUNK) chunk = NET_CHUNK;
        s32 n = net_recv(c->sock, p + got, chunk, 0);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}

static void tune_server_socket(s32 sock) {
    int one = 1;
    net_setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
}

static void tune_client_socket(s32 sock) {
    int one = 1;
    net_setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
}

static int is_valid_addr(uint32_t addr, uint32_t len) {
    if (len == 0 || addr + len < addr) return 0;
    uint32_t end = addr + len;
    if ((addr >= 0x80000000 && end <= 0x81800000) ||
        (addr >= 0xC0000000 && end <= 0xC1800000)) return 1;
    if ((addr >= 0x90000000 && end <= 0x94000000) ||
        (addr >= 0xD0000000 && end <= 0xD4000000)) return 1;
    if (addr >= 0xcd000000 && end <= 0xce000000) return 1;
    return 0;
}

static void handle_info(conn_t *c) {
    uint32_t ahbprot = (*(volatile uint32_t *)0xcd800064);
    s32 ios_ver = IOS_GetVersion();
    s32 ios_rev = IOS_GetRevision();
    uint32_t mem1_free = SYS_GetArena1Size();
    uint32_t mem2_free = SYS_GetArena2Size();
    conn_reply(c, "OK IOS=%d(rev%d) AHBPROT=0x%08x MEM1_FREE=%u MEM2_FREE=%u\n",
               ios_ver, ios_rev, ahbprot, mem1_free, mem2_free);
}

static void handle_ls(conn_t *c, const char *path) {
    DIR *d = opendir(path);
    if (!d) {
        conn_reply(c, "ERR opendir(%s): %d\n", path, errno);
        return;
    }
    conn_fmt(c, "OK\n");
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        char full[768];
        struct stat st;
        snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
            conn_fmt(c, "D %llu %s\n", (unsigned long long)st.st_size, ent->d_name);
        } else if (stat(full, &st) == 0) {
            conn_fmt(c, "F %llu %s\n", (unsigned long long)st.st_size, ent->d_name);
        } else {
            conn_fmt(c, "? 0 %s\n", ent->d_name);
        }
    }
    closedir(d);
    conn_reply(c, "END\n");
}

static void handle_get(conn_t *c, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        conn_reply(c, "ERR fopen(%s): %d\n", path, errno);
        return;
    }
    char *fbuf = (char *)malloc(FILE_BUF_SIZE);
    if (fbuf) setvbuf(f, fbuf, _IOFBF, FILE_BUF_SIZE);

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) {
        fclose(f);
        free(fbuf);
        conn_reply(c, "ERR ftell\n");
        return;
    }
    if (conn_reply(c, "OK %ld\n", sz) < 0) {
        fclose(f);
        free(fbuf);
        return;
    }
    uint8_t buf[NET_CHUNK];
    long rem = sz;
    while (rem > 0) {
        size_t chunk = (rem > NET_CHUNK) ? NET_CHUNK : (size_t)rem;
        size_t r = fread(buf, 1, chunk, f);
        if (r == 0) break;
        if (sock_send_raw(c->sock, buf, r) < 0) break;
        rem -= (long)r;
    }
    fclose(f);
    free(fbuf);
}

static void handle_put(conn_t *c, const char *path, long sz) {
    if (sz < 0 || sz > 128 * 1024 * 1024) {
        conn_reply(c, "ERR invalid size\n");
        return;
    }
    char tmp_path[600];
    int use_tmp = (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path) < (int)sizeof(tmp_path));
    const char *target = use_tmp ? tmp_path : path;

    FILE *f = fopen(target, "wb");
    if (!f) {
        conn_reply(c, "ERR fopen(%s): %d\n", target, errno);
        return;
    }
    char *fbuf = (char *)malloc(FILE_BUF_SIZE);
    if (fbuf) setvbuf(f, fbuf, _IOFBF, FILE_BUF_SIZE);

    if (conn_reply(c, "READY\n") < 0) {
        fclose(f);
        free(fbuf);
        if (use_tmp) unlink(tmp_path);
        return;
    }

    uint8_t buf[NET_CHUNK];
    long rem = sz;
    int ok = 1;
    while (rem > 0) {
        size_t chunk = (rem > NET_CHUNK) ? NET_CHUNK : (size_t)rem;
        if (conn_read_exact(c, buf, chunk) < 0) {
            ok = 0;
            break;
        }
        if (fwrite(buf, 1, chunk, f) != chunk) {
            ok = 0;
            break;
        }
        rem -= (long)chunk;
    }
    if (fflush(f) != 0) ok = 0;
    fclose(f);
    free(fbuf);

    if (ok && use_tmp) {
        unlink(path);
        if (rename(tmp_path, path) != 0) {
            unlink(tmp_path);
            conn_reply(c, "ERR rename: %d\n", errno);
            return;
        }
    } else if (!ok && use_tmp) {
        unlink(tmp_path);
    }

    conn_reply(c, ok ? "OK\n" : "ERR write failed\n");
}

static void handle_nand_ls(conn_t *c, const char *path) {
    u32 count = 0;
    s32 ret = ISFS_ReadDir(path, NULL, &count);
    if (ret < 0) {
        conn_reply(c, "ERR ISFS_ReadDir(%s): %d\n", path, ret);
        return;
    }
    if (count == 0) {
        conn_reply(c, "OK\nEND\n");
        return;
    }
    char *names = (char *)memalign(32, count * 13);
    if (!names) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    ret = ISFS_ReadDir(path, names, &count);
    if (ret < 0) {
        free(names);
        conn_reply(c, "ERR ISFS_ReadDir(%s): %d\n", path, ret);
        return;
    }
    conn_fmt(c, "OK\n");
    char *p = names;
    for (u32 i = 0; i < count; i++) {
        conn_fmt(c, "N 0 %s\n", p);
        p += strlen(p) + 1;
    }
    free(names);
    conn_reply(c, "END\n");
}

static void handle_nand_get(conn_t *c, const char *path) {
    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd < 0) {
        conn_reply(c, "ERR ISFS_Open(%s): %d\n", path, fd);
        return;
    }
    fstats st ATTRIBUTE_ALIGN(32);
    if (ISFS_GetFileStats(fd, &st) < 0) {
        ISFS_Close(fd);
        conn_reply(c, "ERR ISFS_GetFileStats\n");
        return;
    }
    if (conn_reply(c, "OK %u\n", st.file_length) < 0) {
        ISFS_Close(fd);
        return;
    }
    uint8_t *buf = (uint8_t *)memalign(32, NET_CHUNK);
    if (!buf) {
        ISFS_Close(fd);
        return;
    }
    u32 rem = st.file_length;
    while (rem > 0) {
        u32 chunk = (rem > NET_CHUNK) ? NET_CHUNK : rem;
        s32 r = ISFS_Read(fd, buf, chunk);
        if (r <= 0) break;
        if (sock_send_raw(c->sock, buf, (size_t)r) < 0) break;
        rem -= (u32)r;
    }
    free(buf);
    ISFS_Close(fd);
}

static void handle_mem_read(conn_t *c, uint32_t addr, uint32_t len) {
    if (len == 0 || len > 65536 || !is_valid_addr(addr, len)) {
        conn_reply(c, "ERR invalid address or length (1..65536)\n");
        return;
    }
    if (conn_reply(c, "OK %u\n", len) < 0) return;
    sock_send_raw(c->sock, (const void *)(uintptr_t)addr, len);
}

static void handle_mem_write(conn_t *c, uint32_t addr, uint32_t len) {
    if (len == 0 || len > 65536 || !is_valid_addr(addr, len)) {
        conn_reply(c, "ERR invalid address or length (1..65536)\n");
        return;
    }
    if (conn_reply(c, "READY\n") < 0) return;
    void *dst = (void *)(uintptr_t)addr;
    if (conn_read_exact(c, dst, len) < 0) {
        conn_reply(c, "ERR recv failed\n");
        return;
    }
    DCFlushRange(dst, len);
    conn_reply(c, "OK\n");
}

static void handle_poke32(conn_t *c, uint32_t addr, uint32_t val) {
    if ((addr & 3) != 0 || !is_valid_addr(addr, 4)) {
        conn_reply(c, "ERR unaligned or invalid address\n");
        return;
    }
    *(volatile uint32_t *)(uintptr_t)addr = val;
    DCFlushRange((void *)(uintptr_t)addr, 4);
    conn_reply(c, "OK\n");
}

static void dump_usb_class(conn_t *c, const char *tag, u8 iface_class) {
    usb_device_entry *devs = (usb_device_entry *)memalign(32, 32 * sizeof(usb_device_entry));
    if (!devs) return;
    u8 cnt = 0;
    s32 ret = USB_GetDeviceList(devs, 32, iface_class, &cnt);
    conn_fmt(c, "%s ret=%d count=%u\n", tag, ret, cnt);
    if (ret >= 0) {
        for (u8 i = 0; i < cnt; i++) {
            conn_fmt(c, "  [%u] dev_id=0x%08x vid=%04x pid=%04x\n",
                     i, (unsigned)devs[i].device_id, devs[i].vid, devs[i].pid);
            s32 fd = -1;
            if (USB_OpenDevice(devs[i].device_id, devs[i].vid, devs[i].pid, &fd) == 0) {
                usb_devdesc udd;
                memset(&udd, 0, sizeof(udd));
                if (USB_GetDescriptors(fd, &udd) == 0) {
                    conn_fmt(c, "      cls=%02x sub=%02x prot=%02x cfgs=%u\n",
                             udd.bDeviceClass, udd.bDeviceSubClass, udd.bDeviceProtocol,
                             udd.bNumConfigurations);
                    for (u8 ci = 0; ci < udd.bNumConfigurations; ci++) {
                        usb_configurationdesc *cfg = &udd.configurations[ci];
                        for (u8 ii = 0; ii < cfg->bNumInterfaces; ii++) {
                            usb_interfacedesc *ifc = &cfg->interfaces[ii];
                            conn_fmt(c, "      if#%u cls=%02x sub=%02x prot=%02x eps=%u\n",
                                     ifc->bInterfaceNumber, ifc->bInterfaceClass,
                                     ifc->bInterfaceSubClass, ifc->bInterfaceProtocol,
                                     ifc->bNumEndpoints);
                            for (u8 ei = 0; ei < ifc->bNumEndpoints; ei++) {
                                usb_endpointdesc *ep = &ifc->endpoints[ei];
                                conn_fmt(c, "        ep=0x%02x attr=0x%02x maxps=%u ivl=%u\n",
                                         ep->bEndpointAddress, ep->bmAttributes,
                                         ep->wMaxPacketSize, ep->bInterval);
                            }
                        }
                    }
                    USB_FreeDescriptors(&udd);
                }
                USB_CloseDevice(&fd);
            }
        }
    }
    free(devs);
}

static void handle_usb_scan(conn_t *c) {
    static int usb_inited = 0;
    if (!usb_inited) {
        s32 r = USB_Initialize();
        if (r < 0) {
            conn_reply(c, "ERR USB_Initialize: %d\n", r);
            return;
        }
        usb_inited = 1;
    }
    conn_fmt(c, "OK\n");
    dump_usb_class(c, "HID", USB_CLASS_HID);
    dump_usb_class(c, "VEN", 0);
    conn_reply(c, "END\n");
}

/* ============ USB diagnostics: HID report descriptors + raw interrupt I/O ============ */

static void hex_dump(conn_t *c, const u8 *buf, u32 len) {
    for (u32 i = 0; i < len; i++) {
        conn_fmt(c, "%02x", buf[i]);
        if ((i + 1) % 32 == 0)
            conn_fmt(c, "\n");
        else if ((i + 1) % 4 == 0)
            conn_fmt(c, " ");
    }
    if (len % 32)
        conn_fmt(c, "\n");
}

static int parse_hex_bytes(const char *s, u8 *out, int max_len) {
    int n = 0;
    while (*s && n < max_len) {
        while (*s == ' ' || *s == '\t' || *s == ',') s++;
        if (!*s) break;
        if (!s[1]) return -1;
        char hb = s[0], lb = s[1];
        int hi = (hb >= '0' && hb <= '9') ? hb - '0' : (hb >= 'a' && hb <= 'f') ? hb - 'a' + 10
                                                  : (hb >= 'A' && hb <= 'F') ? hb - 'A' + 10 : -1;
        int lo = (lb >= '0' && lb <= '9') ? lb - '0' : (lb >= 'a' && lb <= 'f') ? lb - 'a' + 10
                                                  : (lb >= 'A' && lb <= 'F') ? lb - 'A' + 10 : -1;
        if (hi < 0 || lo < 0) return -1;
        out[n++] = (u8)((hi << 4) | lo);
        s += 2;
    }
    return n;
}

static void dump_report_desc(conn_t *c, s32 fd, u8 iface) {
    s32 sz = USB_GetReportDescriptorSize(fd, iface);
    conn_fmt(c, "  if#%u report_desc_size=%d\n", iface, sz);
    if (sz > 0 && sz < 4096) {
        u8 *buf = (u8 *)memalign(32, sz);
        if (buf && USB_GetReportDescriptor(fd, iface, buf, sz) >= 0) {
            hex_dump(c, buf, sz);
        }
        if (buf) free(buf);
    }
}

static void handle_hid_desc(conn_t *c) {
    static int usb_inited = 0;
    if (!usb_inited) {
        USB_Initialize();
        usb_inited = 1;
    }
    usb_device_entry *devs = (usb_device_entry *)memalign(32, 32 * sizeof(usb_device_entry));
    if (!devs) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    u8 cnt = 0;
    s32 ret = USB_GetDeviceList(devs, 32, USB_CLASS_HID, &cnt);
    conn_fmt(c, "OK ret=%d count=%u\n", ret, cnt);
    for (u8 i = 0; i < cnt; i++) {
        conn_fmt(c, "[%u] dev_id=0x%08x vid=%04x pid=%04x\n", i,
                 (unsigned)devs[i].device_id, devs[i].vid, devs[i].pid);
        s32 fd = -1;
        if (USB_OpenDevice(devs[i].device_id, devs[i].vid, devs[i].pid, &fd) == 0) {
            usb_devdesc udd;
            memset(&udd, 0, sizeof(udd));
            if (USB_GetDescriptors(fd, &udd) == 0) {
                for (u8 ci = 0; ci < udd.bNumConfigurations; ci++) {
                    usb_configurationdesc *cfg = &udd.configurations[ci];
                    for (u8 ii = 0; ii < cfg->bNumInterfaces; ii++) {
                        usb_interfacedesc *ifc = &cfg->interfaces[ii];
                        conn_fmt(c, "  if#%u cls=%02x sub=%02x prot=%02x\n",
                                 ifc->bInterfaceNumber, ifc->bInterfaceClass,
                                 ifc->bInterfaceSubClass, ifc->bInterfaceProtocol);
                        if (ifc->bInterfaceClass == USB_CLASS_HID)
                            dump_report_desc(c, fd, ifc->bInterfaceNumber);
                    }
                }
                USB_FreeDescriptors(&udd);
            }
            USB_CloseDevice(&fd);
        }
    }
    free(devs);
    conn_reply(c, "END\n");
}

static s32 find_open_by_ifclass(u8 want_class, u16 vid, u16 pid) {
    usb_device_entry *devs = (usb_device_entry *)memalign(32, 32 * sizeof(usb_device_entry));
    if (!devs) return -1;
    u8 cnt = 0;
    USB_GetDeviceList(devs, 32, 0, &cnt);
    s32 found = -1;
    for (u8 i = 0; i < cnt; i++) {
        if (devs[i].vid != vid || devs[i].pid != pid) continue;
        s32 fd = -1;
        if (USB_OpenDevice(devs[i].device_id, devs[i].vid, devs[i].pid, &fd) != 0) continue;
        usb_devdesc udd;
        memset(&udd, 0, sizeof(udd));
        u8 icls = 0;
        if (USB_GetDescriptors(fd, &udd) == 0) {
            icls = udd.bDeviceClass;
            if (udd.bNumConfigurations && udd.configurations[0].bNumInterfaces)
                icls = udd.configurations[0].interfaces[0].bInterfaceClass;
            USB_FreeDescriptors(&udd);
        }
        if (icls == want_class) {
            found = fd;
            break;
        }
        USB_CloseDevice(&fd);
    }
    free(devs);
    return found;
}


static void handle_usb_read(conn_t *c, const char *args) {
    unsigned cls, vid, pid, ep;
    int len, count;
    if (sscanf(args, "%x %x %x %x %d %d", &cls, &vid, &pid, &ep, &len, &count) != 6) {
        conn_reply(c, "ERR usage: USB_READ <class> <vid> <pid> <ep> <len> <count>\n");
        return;
    }
    static int usb_inited = 0;
    if (!usb_inited) {
        USB_Initialize();
        usb_inited = 1;
    }
    s32 fd = find_open_by_ifclass((u8)cls, (u16)vid, (u16)pid);
    if (fd < 0) {
        conn_reply(c, "ERR device not found (class=%02x vid=%04x pid=%04x)\n", cls, vid, pid);
        return;
    }
    u8 *buf = (u8 *)memalign(32, len);
    if (!buf) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    conn_fmt(c, "OK fd=%d class=%02x vid=%04x pid=%04x ep=0x%02x len=%d count=%d\n",
             fd, cls, vid, pid, ep, len, count);
    for (int i = 0; i < count; i++) {
        g_usb_read_ret = -9999;
        s32 r = USB_ReadIntrMsgAsync(fd, (u8)ep, (u16)len, buf, usb_read_cb, NULL);
        if (r < 0) {
            conn_fmt(c, "  [%d] async_err=%d\n", i, r);
            break;
        }
        int waited = 0;
        while (g_usb_read_ret == -9999 && waited < 3000) {
            usleep(16000);
            waited += 16;
        }
        if (g_usb_read_ret == -9999) {
            conn_fmt(c, "  [%d] timeout\n", i);
            break;
        }
        conn_fmt(c, "  [%d] ret=%d data=", i, g_usb_read_ret);
        hex_dump(c, buf, (u32)len);
    }
    free(buf);
    USB_CloseDevice(&fd);
    conn_reply(c, "END\n");
}

static void handle_usb_read_id(conn_t *c, const char *args) {
    unsigned vid, pid, ep, dev_id = 0;
    int len, count;
    if (sscanf(args, "%x %x %x %d %d", &vid, &pid, &ep, &len, &count) == 5) {
        dev_id = 0;
    } else if (sscanf(args, "%x %x %d %d", &dev_id, &ep, &len, &count) == 4) {
        vid = pid = 0;
    } else {
        conn_reply(c, "ERR usage: USB_READ_ID <vid> <pid> <ep> <len> <count> | <dev_id> <ep> <len> <count>\n");
        return;
    }
    static int usb_inited = 0;
    if (!usb_inited) {
        USB_Initialize();
        usb_inited = 1;
    }
    s32 fd = -1;
    if (dev_id != 0) {
        usb_device_entry *devs = (usb_device_entry *)memalign(32, 32 * sizeof(usb_device_entry));
        if (!devs) {
            conn_reply(c, "ERR oom\n");
            return;
        }
        u8 cnt = 0;
        USB_GetDeviceList(devs, 32, 0, &cnt);
        for (u8 i = 0; i < cnt; i++) {
            if ((u32)devs[i].device_id != dev_id) continue;
            vid = devs[i].vid;
            pid = devs[i].pid;
            if (USB_OpenDevice(devs[i].device_id, vid, pid, &fd) == 0) break;
        }
        free(devs);
    } else {
        fd = find_open_by_ifclass(0xff, (u16)vid, (u16)pid);
    }
    if (fd < 0) {
        conn_reply(c, "ERR device not found (dev_id=%08x vid=%04x pid=%04x)\n",
                   dev_id, vid, pid);
        return;
    }
    u8 *buf = (u8 *)memalign(32, len);
    if (!buf) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    conn_fmt(c, "OK fd=%d dev_id=%08x vid=%04x pid=%04x ep=0x%02x len=%d count=%d\n",
             fd, dev_id, vid, pid, ep, len, count);
    for (int i = 0; i < count; i++) {
        g_usb_read_ret = -9999;
        s32 r = USB_ReadIntrMsgAsync(fd, (u8)ep, (u16)len, buf, usb_read_cb, NULL);
        if (r < 0) {
            conn_fmt(c, "  [%d] async_err=%d\n", i, r);
            break;
        }
        int waited = 0;
        while (g_usb_read_ret == -9999 && waited < 3000) {
            usleep(16000);
            waited += 16;
        }
        if (g_usb_read_ret == -9999) {
            conn_fmt(c, "  [%d] timeout\n", i);
            break;
        }
        conn_fmt(c, "  [%d] ret=%d data=", i, g_usb_read_ret);
        hex_dump(c, buf, (u32)g_usb_read_ret);
    }
    free(buf);
    USB_CloseDevice(&fd);
    conn_reply(c, "END\n");
}

static void handle_usb_read_rid(conn_t *c, const char *args) {
    unsigned vid, pid, ep, rid;
    int len, count;
    if (sscanf(args, "%x %x %x %d %d %x", &vid, &pid, &ep, &len, &count, &rid) != 6) {
        conn_reply(c, "ERR usage: USB_READ_RID <vid> <pid> <ep> <len> <count> <report_id_hex>\n");
        return;
    }
    monitor_close(); /* evitar conflicto con fd del monitor */
    static int usb_inited = 0;
    if (!usb_inited) { USB_Initialize(); usb_inited = 1; }
    usb_device_entry *devs = (usb_device_entry *)memalign(32, 32 * sizeof(usb_device_entry));
    if (!devs) { conn_reply(c, "ERR oom\n"); return; }
    u8 cnt = 0;
    USB_GetDeviceList(devs, 32, 0, &cnt);
    s32 fd = -1;
    for (u8 i = 0; i < cnt; i++) {
        if (devs[i].vid != (u16)vid || devs[i].pid != (u16)pid) continue;
        if (USB_OpenDevice(devs[i].device_id, devs[i].vid, devs[i].pid, &fd) == 0) break;
    }
    free(devs);
    if (fd < 0) {
        conn_reply(c, "ERR device not found (vid=%04x pid=%04x)\n", vid, pid);
        return;
    }
    u8 *buf = (u8 *)memalign(32, len);
    if (!buf) { USB_CloseDevice(&fd); conn_reply(c, "ERR oom\n"); return; }
    conn_fmt(c, "OK vid=%04x pid=%04x ep=0x%02x len=%d count=%d rid=0x%02x\n", vid, pid, ep, len, count, rid);
    int shown = 0;
    for (int i = 0; i < count && shown < count; i++) {
        g_usb_read_ret = -9999;
        s32 r = USB_ReadIntrMsgAsync(fd, (u8)ep, (u16)len, buf, usb_read_cb, NULL);
        if (r < 0) { conn_fmt(c, "  [%d] async_err=%d\n", i, r); break; }
        int waited = 0;
        while (g_usb_read_ret == -9999 && waited < 3000) { usleep(16000); waited += 16; }
        if (g_usb_read_ret == -9999) { conn_fmt(c, "  [%d] timeout\n", i); break; }
        if ((unsigned)buf[0] != rid) continue; /* filtra por report id */
        conn_fmt(c, "  [%d] ret=%d data=", shown, g_usb_read_ret);
        hex_dump(c, buf, (u32)((g_usb_read_ret > 0 && g_usb_read_ret < len) ? g_usb_read_ret : len));
        shown++;
    }
    free(buf);
    USB_CloseDevice(&fd);
    conn_reply(c, "END\n");
}

static void handle_usb_read_all(conn_t *c, const char *args) {
    unsigned vid, pid, ep;
    int len, count;
    if (sscanf(args, "%x %x %x %d %d", &vid, &pid, &ep, &len, &count) != 5) {
        conn_reply(c, "ERR usage: USB_READ_ALL <vid> <pid> <ep> <len> <count>\n");
        return;
    }
    static int usb_inited = 0;
    if (!usb_inited) {
        USB_Initialize();
        usb_inited = 1;
    }
    usb_device_entry *devs = (usb_device_entry *)memalign(32, 32 * sizeof(usb_device_entry));
    if (!devs) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    u8 cnt = 0;
    USB_GetDeviceList(devs, 32, 0, &cnt);
    conn_fmt(c, "OK enumerated=%u vid=%04x pid=%04x ep=0x%02x\n", cnt, vid, pid, ep);
    for (u8 i = 0; i < cnt; i++) {
        if (devs[i].vid != vid || devs[i].pid != pid) continue;
        s32 fd = -1;
        if (USB_OpenDevice(devs[i].device_id, vid, pid, &fd) != 0) continue;
        conn_fmt(c, "  dev_id=%08x fd=%d\n", (unsigned)devs[i].device_id, fd);
        for (int j = 0; j < count; j++) {
            g_usb_read_ret = -9999;
            s32 r = USB_ReadIntrMsgAsync(fd, (u8)ep, (u16)len, s_usb_read_buf, usb_read_cb, NULL);
            if (r < 0) {
                conn_fmt(c, "    [%d] async_err=%d\n", j, r);
                break;
            }
            int waited = 0;
            while (g_usb_read_ret == -9999 && waited < 2000) {
                usleep(16000);
                waited += 16;
            }
            if (g_usb_read_ret == -9999) {
                conn_fmt(c, "    [%d] timeout\n", j);
                break;
            }
            conn_fmt(c, "    [%d] ret=%d data=", j, g_usb_read_ret);
            hex_dump(c, s_usb_read_buf, (u32)g_usb_read_ret);
        }
        USB_CloseDevice(&fd);
    }
    free(devs);
    conn_reply(c, "END\n");
}

static void handle_usb_write(conn_t *c, const char *args) {
    unsigned cls, vid, pid, ep;
    char hex[512];
    if (sscanf(args, "%x %x %x %x %511s", &cls, &vid, &pid, &ep, hex) != 5) {
        conn_reply(c, "ERR usage: USB_WRITE <class> <vid> <pid> <ep> <hexbytes>\n");
        return;
    }
    static int usb_inited = 0;
    if (!usb_inited) {
        USB_Initialize();
        usb_inited = 1;
    }
    s32 fd = find_open_by_ifclass((u8)cls, (u16)vid, (u16)pid);
    if (fd < 0) {
        conn_reply(c, "ERR device not found (class=%02x vid=%04x pid=%04x)\n", cls, vid, pid);
        return;
    }
    u8 buf[256];
    int n = parse_hex_bytes(hex, buf, sizeof(buf));
    if (n <= 0) {
        conn_reply(c, "ERR bad hex\n");
        return;
    }
    s32 r = USB_WriteIntrMsg(fd, (u8)ep, (u16)n, buf);
    conn_reply(c, "OK fd=%d ep=0x%02x len=%d ret=%d\n", fd, ep, n, r);
    USB_CloseDevice(&fd);
}

static void handle_wpad_status(conn_t *c)
{
    WPAD_ScanPads();
    conn_fmt(c, "OK\n");
    for (int i = 0; i < 4; i++) {
        u32 type = 0;
        s32 probe = WPAD_Probe(i, &type);
        u32 held = WPAD_ButtonsHeld(i);
        u32 down = WPAD_ButtonsDown(i);
        conn_fmt(c, "  [%d] probe=%d type=%08x held=%08x down=%08x\n",
                 i, (int)probe, (unsigned)type, held, down);
    }
    conn_reply(c, "END\n");
}

typedef struct {
    u32 text_off[7];
    u32 data_off[11];
    u32 text_addr[7];
    u32 data_addr[11];
    u32 text_size[7];
    u32 data_size[11];
    u32 bss_addr;
    u32 bss_size;
    u32 entry;
} dol_hdr_t;

static void shutdown_for_launch(void) {
    /* Cerrar red/USB/FS antes de saltar a otra app */
    if (g_mon_fd >= 0) { USB_CloseDevice(&g_mon_fd); g_mon_fd = -1; }
    USB_Deinitialize();
    ISFS_Deinitialize();
    net_deinit();
    WPAD_Shutdown();
    VIDEO_SetBlack(TRUE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}


static void handle_tmd(conn_t *c, u64 tid) {
    u32 sz = 0;
    s32 ret = ES_GetStoredTMDSize(tid, &sz);
    if (ret < 0 || sz == 0 || sz > 65536) {
        conn_reply(c, "ERR ES_GetStoredTMDSize(%016llx): %d\n", (unsigned long long)tid, ret);
        return;
    }
    signed_blob *s_tmd = (signed_blob *)memalign(32, sz);
    if (!s_tmd) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    ret = ES_GetStoredTMD(tid, s_tmd, sz);
    if (ret < 0) {
        free(s_tmd);
        conn_reply(c, "ERR ES_GetStoredTMD: %d\n", ret);
        return;
    }
    tmd *p = (tmd *)SIGNATURE_PAYLOAD(s_tmd);
    conn_fmt(c, "OK tid=%016llx ver=%u num_contents=%u boot_idx=%u\n",
             (unsigned long long)p->title_id, p->title_version, p->num_contents, p->boot_index);
    for (u16 i = 0; i < p->num_contents; i++) {
        conn_fmt(c, "  [%u] cid=0x%08x idx=%u size=%llu\n",
                 i, p->contents[i].cid, p->contents[i].index,
                 (unsigned long long)p->contents[i].size);
    }
    free(s_tmd);
    conn_reply(c, "END\n");
}

static void handle_titles(conn_t *c) {
    u32 cnt = 0;
    s32 ret = ES_GetNumTitles(&cnt);
    if (ret < 0) {
        conn_reply(c, "ERR ES_GetNumTitles: %d\n", ret);
        return;
    }
    u64 *titles = (u64 *)memalign(32, cnt * sizeof(u64));
    if (!titles) {
        conn_reply(c, "ERR oom\n");
        return;
    }
    ret = ES_GetTitles(titles, cnt);
    if (ret < 0) {
        free(titles);
        conn_reply(c, "ERR ES_GetTitles: %d\n", ret);
        return;
    }
    conn_fmt(c, "OK %u\n", cnt);
    for (u32 i = 0; i < cnt; i++) {
        conn_fmt(c, "%016llx\n", (unsigned long long)titles[i]);
    }
    free(titles);
    conn_reply(c, "END\n");
}

static int serve_client(s32 client, s32 srv) {
    conn_t c;
    memset(&c, 0, sizeof(c));
    c.sock = client;
    tune_client_socket(client);

    char line[MAX_LINE];
    /* Allow up to 60s idle between commands in shell/batch sessions */
    while (conn_read_line(&c, line, sizeof(line), 60000) >= 0) {
        if (line[0] == '\0') continue;

        if (strcmp(line, "PING") == 0) {
            conn_reply(&c, "PONG\n");
        } else if (strcmp(line, "HELP") == 0) {
            conn_reply(&c,
                "OK commands\n"
                "PING                      - responde PONG (conectividad)\n"
                "INFO                      - info de IOS y memoria\n"
                "LS <path>                 - lista directorio SD/USB (ej: LS sd:/)\n"
                "GET <path>                - descarga archivo\n"
                "PUT <size> <path>         - recibe <size> bytes y guarda en <path>\n"
                "RM <path>                 - borra archivo\n"
                "MKDIR <path>              - crea directorio\n"
                "RMDIR <path>              - borra directorio\n"
                "NAND_LS <path>            - lista NAND (solo lectura)\n"
                "NAND_GET <path>           - lee archivo de NAND\n"
                "MEM <hex_addr> <len>      - lee memoria\n"
                "MEM_WRITE <hex_addr> <len>- escribe memoria (len bytes siguen)\n"
                "POKE32 <hex_addr> <val>   - escribe u32\n"
                "TITLES                    - lista títulos instalados\n"
                "USB_SCAN                  - escanea dispositivos USB HID/VEN\n"
                "USB_HID_DESC              - descriptors HID\n"
                "USB_READ <cls> <vid> <pid> <ep> <len> <count> - lee interrupt IN\n"
                "USB_READ_ID <vid> <pid> <ep> <len> <count>   - lee por vid/pid\n"
                "USB_READ_ALL <vid> <pid> <ep> <len> <count>  - lee todos los devs\n"
                "USB_WRITE <vid> <pid> <ep> <hex...>           - escribe interrupt OUT\n"
                "WPAD_STATUS               - estado WPAD (probe/type/held/down)\n"
                "TMD <title_id_hex>        - muestra TMD (ej: 00000001000000fc)\n"
                "LAUNCH <title_id_hex>     - lanza título (ej. 000100014C554C5A)\n"
                "LAUNCH_DOL <path>         - lanza un .dol (ej. sd:/apps/usbloader_gx/boot.dol)\n"
                "LAUNCH_HBC                - ir al Homebrew Channel\n"
                "LAUNCH_USBLOADER          - abre USB Loader GX\n"
                "RESTART_SELF [path]       - reinicia este server (default sd:/apps/wii-debug-server/boot.dol)\n"
                "WII_MENU                  - ir al menú de Wii\n"
                "IOS_RELOAD <num>          - recarga IOS\n"
                "REBOOT / POWEROFF / MENU  - reinicia/apaga/menu sistema\n"
                "EXIT                      - sale al loader (HBC)\n"
                "QUIT                      - cierra sesión cliente\n"
                "END\n");
        } else if (strcmp(line, "INFO") == 0) {
            handle_info(&c);
        } else if (strncmp(line, "LS ", 3) == 0) {
            handle_ls(&c, line + 3);
        } else if (strncmp(line, "GET ", 4) == 0) {
            handle_get(&c, line + 4);
        } else if (strncmp(line, "PUT ", 4) == 0) {
            char *sp = strchr(line + 4, ' ');
            if (!sp) {
                conn_reply(&c, "ERR usage: PUT <size> <path>\n");
            } else {
                *sp = '\0';
                long sz = strtol(line + 4, NULL, 10);
                handle_put(&c, sp + 1, sz);
            }
        } else if (strncmp(line, "RM ", 3) == 0) {
            conn_reply(&c, unlink(line + 3) == 0 ? "OK\n" : "ERR unlink: %d\n", errno);
        } else if (strncmp(line, "MKDIR ", 6) == 0) {
            conn_reply(&c, mkdir(line + 6, 0777) == 0 ? "OK\n" : "ERR mkdir: %d\n", errno);
        } else if (strncmp(line, "RMDIR ", 6) == 0) {
            conn_reply(&c, rmdir(line + 6) == 0 ? "OK\n" : "ERR rmdir: %d\n", errno);
        } else if (strncmp(line, "NAND_LS ", 8) == 0) {
            handle_nand_ls(&c, line + 8);
        } else if (strncmp(line, "NAND_GET ", 9) == 0) {
            handle_nand_get(&c, line + 9);
        } else if (strncmp(line, "MEM ", 4) == 0) {
            uint32_t addr = 0, len = 0;
            if (sscanf(line + 4, "%x %u", &addr, &len) == 2) {
                handle_mem_read(&c, addr, len);
            } else {
                conn_reply(&c, "ERR usage: MEM <hex_addr> <len>\n");
            }
        } else if (strncmp(line, "MEM_WRITE ", 10) == 0) {
            uint32_t addr = 0, len = 0;
            if (sscanf(line + 10, "%x %u", &addr, &len) == 2) {
                handle_mem_write(&c, addr, len);
            } else {
                conn_reply(&c, "ERR usage: MEM_WRITE <hex_addr> <len>\n");
            }
        } else if (strncmp(line, "POKE32 ", 7) == 0) {
            uint32_t addr = 0, val = 0;
            if (sscanf(line + 7, "%x %x", &addr, &val) == 2) {
                handle_poke32(&c, addr, val);
            } else {
                conn_reply(&c, "ERR usage: POKE32 <hex_addr> <hex_val>\n");
            }
        } else if (strcmp(line, "TITLES") == 0) {
            handle_titles(&c);
        } else if (strcmp(line, "USB_SCAN") == 0) {
            handle_usb_scan(&c);
        } else if (strcmp(line, "USB_HID_DESC") == 0) {
            handle_hid_desc(&c);
        } else if (strncmp(line, "USB_READ ", 9) == 0) {
            handle_usb_read(&c, line + 9);
        } else if (strncmp(line, "USB_READ_ID ", 12) == 0) {
            handle_usb_read_id(&c, line + 12);
        } else if (strncmp(line, "USB_READ_ALL ", 13) == 0) {
            handle_usb_read_all(&c, line + 13);
        } else if (strncmp(line, "USB_READ_RID ", 13) == 0) {
            handle_usb_read_rid(&c, line + 13);
        } else if (strncmp(line, "USB_WRITE ", 10) == 0) {
            handle_usb_write(&c, line + 10);
        } else if (strcmp(line, "WPAD_STATUS") == 0) {
            handle_wpad_status(&c);
        } else if (strncmp(line, "TMD ", 4) == 0) {
            u64 tid = strtoull(line + 4, NULL, 16);
            handle_tmd(&c, tid);
        } else if (strncmp(line, "LAUNCH_DOL ", 11) == 0) {
            char pathcopy[256];
            strncpy(pathcopy, line + 11, sizeof(pathcopy)-1); pathcopy[sizeof(pathcopy)-1]=0;
            FILE *f = fopen(pathcopy, "rb");
            if (!f) { conn_reply(&c, "ERR no se pudo abrir DOL: %s\n", pathcopy); }
            else {
                dol_hdr_t hdr;
                if (fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr)) { fclose(f); conn_reply(&c, "ERR DOL header\n"); }
                else {
                    conn_reply(&c, "OK launching DOL %s\n", pathcopy);
                    net_close(client); net_close(srv); usleep(100000);
                    shutdown_for_launch();
                    for (int i = 0; i < 7; i++) { if (!hdr.text_size[i]||!hdr.text_addr[i]) continue; fseek(f,(long)hdr.text_off[i],SEEK_SET); fread((void*)(uintptr_t)hdr.text_addr[i],1,hdr.text_size[i],f); DCFlushRangeNoSync((void*)(uintptr_t)hdr.text_addr[i],hdr.text_size[i]); ICInvalidateRange((void*)(uintptr_t)hdr.text_addr[i],hdr.text_size[i]); }
                    for (int i = 0; i < 11; i++) { if (!hdr.data_size[i]||!hdr.data_addr[i]) continue; fseek(f,(long)hdr.data_off[i],SEEK_SET); fread((void*)(uintptr_t)hdr.data_addr[i],1,hdr.data_size[i],f); DCFlushRangeNoSync((void*)(uintptr_t)hdr.data_addr[i],hdr.data_size[i]); }
                    if (hdr.bss_addr && hdr.bss_size) { memset((void*)(uintptr_t)hdr.bss_addr,0,hdr.bss_size); DCFlushRangeNoSync((void*)(uintptr_t)hdr.bss_addr,hdr.bss_size); }
                    fclose(f);
                    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
                    { void (*ep)(void) = (void(*)(void))(uintptr_t)hdr.entry; ep(); }
                    return 0;
                }
            }
        } else if (strcmp(line, "LAUNCH_HBC") == 0) {
            conn_reply(&c, "OK launching HBC\n");
            net_close(client); net_close(srv);
            usleep(100000);
            shutdown_for_launch();
            WII_Initialize();
            /* HBC title IDs */
            WII_LaunchTitle(0x000100014C554C5FULL); /* LULZ */
            WII_LaunchTitle(0x000100014A4F4449ULL); /* JODI */
            WII_LaunchTitle(0x0001000141484250ULL); /* AHBP */
            WII_LaunchTitle(0x00010001AF1BF516ULL); /* HAXX */
            /* fallback to system menu */
            WII_ReturnToMenu();
            return 0;
        } else if (strcmp(line, "LAUNCH_USBLOADER") == 0 || strcmp(line, "LAUNCH_USBGX") == 0) {
            /* try common DOL paths */
            const char *paths[] = {
                "sd:/apps/usbloader_gx/boot.dol",
                "usb:/apps/usbloader_gx/boot.dol",
                "sd:/apps/usbloadergx/boot.dol",
                "usb:/apps/usbloadergx/boot.dol",
                NULL
            };
            const char *found = NULL;
            for (int i=0; paths[i]; i++) { FILE *f=fopen(paths[i],"rb"); if(f){fclose(f); found=paths[i]; break;} }
            if (!found) { conn_reply(&c, "ERR no se encontró boot.dol de USB Loader GX\n"); }
            else {
                conn_reply(&c, "OK launching USB Loader GX (%s)\n", found);
                net_close(client); net_close(srv); usleep(100000);
                char pathcopy[256]; strncpy(pathcopy, found, sizeof(pathcopy)-1); pathcopy[sizeof(pathcopy)-1]=0;
                FILE *f=fopen(pathcopy,"rb"); if(!f) return 0; dol_hdr_t hdr; if(fread(&hdr,1,sizeof(hdr),f)!=sizeof(hdr)){fclose(f);return 0;}
                shutdown_for_launch();
                for (int i = 0; i < 7; i++) { if (!hdr.text_size[i]||!hdr.text_addr[i]) continue; fseek(f,(long)hdr.text_off[i],SEEK_SET); fread((void*)(uintptr_t)hdr.text_addr[i],1,hdr.text_size[i],f); DCFlushRangeNoSync((void*)(uintptr_t)hdr.text_addr[i],hdr.text_size[i]); ICInvalidateRange((void*)(uintptr_t)hdr.text_addr[i],hdr.text_size[i]); }
                for (int i = 0; i < 11; i++) { if (!hdr.data_size[i]||!hdr.data_addr[i]) continue; fseek(f,(long)hdr.data_off[i],SEEK_SET); fread((void*)(uintptr_t)hdr.data_addr[i],1,hdr.data_size[i],f); DCFlushRangeNoSync((void*)(uintptr_t)hdr.data_addr[i],hdr.data_size[i]); }
                if (hdr.bss_addr && hdr.bss_size) { memset((void*)(uintptr_t)hdr.bss_addr,0,hdr.bss_size); DCFlushRangeNoSync((void*)(uintptr_t)hdr.bss_addr,hdr.bss_size); }
                fclose(f); SYS_ResetSystem(SYS_SHUTDOWN,0,0); { void (*ep)(void)=(void(*)(void))(uintptr_t)hdr.entry; ep(); }
            }
            return 0;
        } else if (strcmp(line, "RESTART_SELF") == 0 || strncmp(line, "RESTART_SELF ", 13) == 0) {
            const char *p = (strncmp(line, "RESTART_SELF ", 13) == 0) ? (line + 13) : "sd:/apps/wii-debug-server/boot.dol";
            /* verify exists, fallback to usb */
            FILE *f = fopen(p, "rb");
            char pathcopy[256];
            if (f) { fclose(f); strncpy(pathcopy,p,sizeof(pathcopy)-1); }
            else { strncpy(pathcopy, "usb:/apps/wii-debug-server/boot.dol", sizeof(pathcopy)-1); f=fopen(pathcopy,"rb"); if(!f){conn_reply(&c,"ERR no se encontró boot.dol para reinicio\n"); goto _no_restart;} fclose(f); }
            pathcopy[sizeof(pathcopy)-1]=0;
            conn_reply(&c, "OK restarting self (%s)\n", pathcopy);
            net_close(client); net_close(srv); usleep(100000);
            f=fopen(pathcopy,"rb"); if(!f) return 0; dol_hdr_t hdr; if(fread(&hdr,1,sizeof(hdr),f)!=sizeof(hdr)){fclose(f);return 0;}
            shutdown_for_launch();
            for (int i = 0; i < 7; i++) { if (!hdr.text_size[i]||!hdr.text_addr[i]) continue; fseek(f,(long)hdr.text_off[i],SEEK_SET); fread((void*)(uintptr_t)hdr.text_addr[i],1,hdr.text_size[i],f); DCFlushRangeNoSync((void*)(uintptr_t)hdr.text_addr[i],hdr.text_size[i]); ICInvalidateRange((void*)(uintptr_t)hdr.text_addr[i],hdr.text_size[i]); }
            for (int i = 0; i < 11; i++) { if (!hdr.data_size[i]||!hdr.data_addr[i]) continue; fseek(f,(long)hdr.data_off[i],SEEK_SET); fread((void*)(uintptr_t)hdr.data_addr[i],1,hdr.data_size[i],f); DCFlushRangeNoSync((void*)(uintptr_t)hdr.data_addr[i],hdr.data_size[i]); }
            if (hdr.bss_addr && hdr.bss_size) { memset((void*)(uintptr_t)hdr.bss_addr,0,hdr.bss_size); DCFlushRangeNoSync((void*)(uintptr_t)hdr.bss_addr,hdr.bss_size); }
            fclose(f); SYS_ResetSystem(SYS_SHUTDOWN,0,0); { void (*ep)(void)=(void(*)(void))(uintptr_t)hdr.entry; ep(); }
            _no_restart:;
        } else if (strcmp(line, "WII_MENU") == 0) {
            conn_reply(&c, "OK returning to Wii menu\n");
            net_close(client); net_close(srv);
            shutdown_for_launch();
            WII_Initialize();
            WII_ReturnToMenu();
            return 0;
        } else if (strncmp(line, "LAUNCH ", 7) == 0) {
            u64 tid = strtoull(line + 7, NULL, 16);
            conn_reply(&c, "OK launching %016llx\n", (unsigned long long)tid);
            net_close(client);
            net_close(srv);
            shutdown_for_launch();
            WII_Initialize();
            WII_LaunchTitle(tid);
            return 0;
        } else if (strncmp(line, "IOS_RELOAD ", 11) == 0) {
            int ver = atoi(line + 11);
            s32 ret = IOS_ReloadIOS(ver);
            conn_reply(&c, ret >= 0 ? "OK IOS=%d\n" : "ERR IOS_ReloadIOS: %d\n",
                       ret >= 0 ? ver : ret);
        } else if (strcmp(line, "REBOOT") == 0) {
            conn_reply(&c, "OK rebooting\n");
            net_close(client);
            net_close(srv);
            SYS_ResetSystem(SYS_RESTART, 0, 0);
            return 0;
        } else if (strcmp(line, "POWEROFF") == 0) {
            conn_reply(&c, "OK poweroff\n");
            net_close(client);
            net_close(srv);
            SYS_ResetSystem(SYS_POWEROFF, 0, 0);
            return 0;
        } else if (strcmp(line, "MENU") == 0) {
            conn_reply(&c, "OK returning to menu\n");
            net_close(client);
            net_close(srv);
            SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
            return 0;
        } else if (strcmp(line, "EXIT") == 0) {
            conn_reply(&c, "OK exiting to loader\n");
            g_exit_requested = 1;
            break;
        } else if (strcmp(line, "QUIT") == 0) {
            conn_reply(&c, "BYE\n");
            break;
        } else {
            conn_reply(&c, "ERR unknown command\n");
        }
    }
    return 1;
}

int main(int argc, char **argv) {
    s32 ios_ret = IOS_ReloadIOS(252);
    if (ios_ret < 0)
        printf("Aviso: no se pudo recargar IOS 252 (%d)\n", ios_ret);

    init_video();
    WPAD_Init();
    PAD_Init();

    printf("\x1b[2;0H=== Wii Debug Server v0.9.0 (IOS252) ===\n");
    printf("Comandos: HELP por TCP puerto %d\n", SERVER_PORT);
    printf("Inicializando FAT (SD/USB)... ");
    printf(fatInitDefault() ? "OK\n" : "FALLO\n");

    printf("Inicializando ISFS (NAND)... ");
    printf(ISFS_Initialize() >= 0 ? "OK\n" : "FALLO\n");

    printf("Inicializando red (Wi-Fi/LAN)...\n");
    s32 ret = -1;
    for (int attempt = 1; attempt <= 10; attempt++) {
        check_home_button();
        if (g_exit_requested) return 0;
        ret = net_init();
        if (ret == 0) break;
        printf("  Intento %d/10 (cod %d)...\n", attempt, ret);
        usleep(500000);
    }
    if (ret < 0) {
        printf("Error de red: %d.\n", ret);
        printf("Verifica Wi-Fi 2.4GHz en Ajustes de Wii.\n");
        printf("Presiona HOME (Wiimote) o START (GC) para salir.\n");
        while (!g_exit_requested) {
            check_home_button();
            VIDEO_WaitVSync();
        }
        return 0;
    }

    u32 ip_u32 = net_gethostip();
    struct in_addr addr_in;
    addr_in.s_addr = ip_u32;
    printf("IP de la Wii: %s  Puerto: %d\n", inet_ntoa(addr_in), SERVER_PORT);
    printf("Listo. Presiona HOME (Wiimote) o START (GC) para salir.\n");

    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);
    s32 srv = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    tune_server_socket(srv);
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(SERVER_PORT);
    server_addr.sin_addr.s_addr = INADDR_ANY;

    if (net_bind(srv, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0 ||
        net_listen(srv, 4) < 0) {
        printf("Error al abrir puerto %d. Presiona HOME.\n", SERVER_PORT);
        while (!g_exit_requested) {
            check_home_button();
            VIDEO_WaitVSync();
        }
        net_close(srv);
        return 0;
    }

    int client_connected = 0;
    char client_ip[32] = "-";
    while (!g_exit_requested) {
        check_home_button();
        printf("\x1b[4;0H[ESTADO] Servidor v0.9.0 listo (IOS252) %-24s", "");
        if (client_connected)
            printf("\x1b[5;0H[CLIENTE] \x1b[32mCONECTADO\x1b[37m    IP: %-16s      ", client_ip);
        else
            printf("\x1b[5;0H[CLIENTE] \x1b[31mDESCONECTADO\x1b[37m IP: %-16s      ", "-");
        monitor_usb_gamepad();

        struct pollsd pfd;
        pfd.socket = srv;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (net_poll(&pfd, 1, 50) > 0 && (pfd.revents & POLLIN)) {
            client_len = sizeof(client_addr);
            s32 cli = net_accept(srv, (struct sockaddr *)&client_addr, &client_len);
            if (cli >= 0) {
                strncpy(client_ip, inet_ntoa(client_addr.sin_addr), sizeof(client_ip)-1);
                client_ip[sizeof(client_ip)-1] = 0;
                client_connected = 1;
                printf("\x1b[5;0H[CLIENTE] \x1b[32mCONECTADO\x1b[37m    IP: %-16s      ", client_ip);
                int keep = serve_client(cli, srv);
                if (!keep) return 0;
                net_close(cli);
                client_connected = 0;
                printf("\x1b[5;0H[CLIENTE] \x1b[31mDESCONECTADO\x1b[37m IP: %-16s      ", "-");
            }
        }
        VIDEO_WaitVSync();
    }

    net_close(srv);
    ISFS_Deinitialize();
    return 0;
}
