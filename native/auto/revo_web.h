/* revo_web.h - zero-thread, zero-malloc phone LAN WebUI & telemetry server for RevoFX.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Adapted from Swordpdf/ps5-fgng (loader/web.c; GPL-3.0-or-later).
 * Pure POSIX (poll + non-blocking sockets, fixed buffers, zero threads, zero malloc/free).
 * Runs inside ps5fg_auto.c's nap() waits; host-tested end-to-end over loopback in revofx_test.cpp.
 *
 * Endpoints:
 *   GET  /                       responsive bilingual CN/EN mobile UI (no external assets)
 *   GET  /api/state?k=PIN        live JSON status, switches, hitch & run summaries
 *   POST /api/set?k=PIN&sw=&v=   toggle an allowlisted /data/viceFx/ps5-fg-<sw> switch
 *   GET  /api/log?k=PIN&f=<tag>  tail last <= 12 KiB of allowlisted log (hitch|run|fsr4|loader|auto)
 *   GET  /report.zip?k=PIN       stream <base_dir>/ps5-fg/report.zip in fixed 16 KiB chunks
 */
#ifndef REVO_WEB_H
#define REVO_WEB_H

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../m3b3/revo_cache.h"
#include "../m3b3/revo_vrr.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define REVO_WEB_PORT        6160
#define REVO_WEB_MAX_CLIENTS 4
#define REVO_WEB_KEY_LEN     6
#define REVO_WEB_MAX_TRIES   5
#define REVO_WEB_LOCK_MS     60000ll
#define REVO_WEB_READ_MS     5000ll
#define REVO_WEB_SEND_MS     20000ll
#define REVO_WEB_LOG_TAIL    12288u
#define REVO_WEB_CHUNK       16384u

struct revo_web_client {
    int fd;
    int sending;
    int64_t since_ms;
    size_t req_len;
    char req[1024];
    char head[384];
    size_t head_len;
    size_t head_sent;
    const char *body_ptr;
    char body[14336];
    size_t body_len;
    size_t body_sent;
    int file_fd;
    int64_t file_left;
    size_t chunk_len;
    size_t chunk_sent;
    char chunk[REVO_WEB_CHUNK];
};

struct revo_web {
    int active;
    int listen_fd;
    int port;
    char base_dir[160];
    char vrr_dir[160];
    char vrr_log[160];
    char key[REVO_WEB_KEY_LEN + 2];
    char addr[32];
    int wrong_tries;
    int64_t locked_until_ms;
    int64_t next_ip_ms;
    struct revo_web_client c[REVO_WEB_MAX_CLIENTS];
};

static const char *const k_revo_web_switches[] = {
    /* Core upscaler & frame rate */
    "antilag",
    "revo-60hz",
    "revo-fixed30",
    "revo-2k-only",
    "output-4k",
    "render-1080",
    "render-720",
    /* Independent visual cleanup & patches */
    "revo-vig-on",
    "revo-ca-on",
    "revo-grain-on",
    "patch-noblur",
    "patch-weather-off",
    "patch-skipintro",
    /* Emergency A5 overrides (hidden from in-game menu) */
    "fsr4-run-taa",
    "upscale-reset",
    "stab-off",
    "vkdbg",
    "nocache",
};
#define REVO_WEB_NSWITCHES (sizeof(k_revo_web_switches) / sizeof(k_revo_web_switches[0]))

static const char k_revo_web_html[] =
    "<!doctype html><html lang=zh><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>RevoFX V2.4</title><style>"
    ":root{color-scheme:dark;--bg:#0b0e16;--card:#141a28;--bd:#27324a;--tx:#e8edf7;--mu:#8e9bb6;--ac:#4cc9f0;--ok:#34d399;--er:#f87171}"
    "*{box-sizing:border-box}body{margin:0;padding:12px;font:14px/1.45 system-ui,sans-serif;background:var(--bg);color:var(--tx)}"
    "h1{margin:0 0 8px;font-size:18px;letter-spacing:.4px}h2{margin:0 0 8px;font-size:13px;color:var(--mu);text-transform:uppercase}"
    ".card{background:var(--card);border:1px solid var(--bd);border-radius:12px;padding:12px;margin-bottom:12px}"
    ".row{display:flex;justify-content:space-between;align-items:center;padding:8px 0;border-bottom:1px solid #1e273a}"
    ".row:last-child{border:0}.pill{padding:4px 12px;border-radius:99px;border:1px solid var(--bd);background:#1b2336;color:var(--tx);font-weight:600;cursor:pointer}"
    ".pill.on{background:#12382b;border-color:var(--ok);color:var(--ok)}"
    ".tabs{display:flex;gap:6px;flex-wrap:wrap;margin-bottom:8px}"
    ".btn{padding:6px 10px;border-radius:8px;border:1px solid var(--bd);background:#1b2336;color:var(--tx);font-size:12px;cursor:pointer;text-decoration:none}"
    ".btn.act{border-color:var(--ac);color:var(--ac)}"
    "pre{margin:0;max-height:280px;overflow:auto;background:#090c13;padding:8px;border-radius:8px;font:11.5px/1.35 ui-monospace,monospace;white-space:pre-wrap;word-break:break-all}"
    ".st{font-size:12px;color:var(--mu)}.ok{color:var(--ok)}.er{color:var(--er)}"
    "input{width:110px;padding:5px 8px;border-radius:8px;border:1px solid var(--bd);background:#090c13;color:var(--tx)}"
    "</style></head><body>"
    "<h1>RevoFX V2.4 <span class=st id=st>...</span></h1>"
    "<div class=card><h2>Status / 实时状态</h2>"
    "<div id=pinbox style='display:none;margin-bottom:8px'>PIN: <input id=pin maxlength=6> <button class=btn onclick='savePin()'>OK</button></div>"
    "<div class=st id=info>Loading...</div><pre id=sum style='margin-top:8px;max-height:130px'></pre>"
    "<div style='margin-top:8px'><button class=btn onclick='clearCache()'>Clear Shader Cache / 清空缓存</button> <span class=st id=cmsg></span></div></div>"
    "<div class=card><h2>Core / 核心超分与帧率</h2><div id=sw1></div></div>"
    "<div class=card><h2>VRR / FreeSync (vrr-on.elf)</h2><div class=st id=vrrst style='margin-bottom:6px'>-</div><div id=swv></div></div>"
    "<div class=card><h2>Visuals / 画面净化与补丁</h2><div id=sw2></div></div>"
    "<div class=card><h2>Emergency / 高级应急 (A5)</h2><div id=sw3></div></div>"
    "<div class=card><h2>Logs / 实时日志</h2><div class=tabs id=tabs></div>"
    "<div style='display:flex;gap:8px;margin-bottom:8px'>"
    "<button class=btn onclick='loadLog(cur)'>Refresh / 刷新</button>"
    "<a class=btn id=dl href='#'>report.zip</a></div><pre id=log>-</pre></div>"
    "<script>"
    "const G1=[['antilag','Anti-Lag (低延迟)'],['revo-60hz','Force 60Hz (强制60Hz, 默认启动自动120Hz)'],"
    "['revo-fixed30','Fixed 30 ALL (全30帧)'],['revo-2k-only','2K-Only VRAM (仅2K显存)'],"
    "['output-4k','Output 4K (输出4K)'],['render-1080','Render 1080P (渲染1080P)'],['render-720','Render 720P (渲染720P)']];"
    "const GV=[['lfc-even','LFC Even Cadence (防闪烁/OLED推荐)'],['lfc-off','Disable LFC (仅保留FreeSync, 关LFC)']];"
    "const G2=[['revo-vig-on','保留原版暗角 (默认关)'],['revo-ca-on','保留原版色差 (默认关)'],"
    "['revo-grain-on','保留原版胶片颗粒 (默认关)'],['patch-noblur','关闭动态模糊 (默认开)'],"
    "['patch-weather-off','关闭动态天气 (默认开)'],['patch-skipintro','跳过片头']];"
    "const G3=[['fsr4-run-taa','应急: 不跳过原生 TAA'],['upscale-reset','应急: 重启重置超分'],['stab-off','关闭原生暂停设置页'],['vkdbg','应急: 开启驱动 ISA 调试日志'],['nocache','应急: 禁用 Shader 磁盘缓存']];"
    "const LOGS=['hitch','vrr','cache','budget','run','fsr4','loader','auto'];let cur='hitch';"
    "let K=new URLSearchParams(location.search).get('k')||localStorage.getItem('rk')||'';"
    "if(K)localStorage.setItem('rk',K);"
    "function savePin(){K=document.getElementById('pin').value.trim();localStorage.setItem('rk',K);refresh();}"
    "function fillGrp(elId,list,d){const el=document.getElementById(elId);el.innerHTML='';"
    "list.forEach(([id,lbl])=>{const on=!!(d.switches&&d.switches[id]);"
    "const row=document.createElement('div');row.className='row';"
    "const sp=document.createElement('span');sp.textContent=lbl;"
    "const bt=document.createElement('button');bt.className='pill'+(on?' on':'');bt.textContent=on?'ON':'OFF';"
    "bt.onclick=()=>setSw(id,on?0:1);row.append(sp,bt);el.append(row);});}"
    "function fillVrr(d){const el=document.getElementById('swv');el.innerHTML='';"
    "document.getElementById('vrrst').textContent=d.vrr||'vrr: absent';"
    "const m={'lfc-even':!!d.vrr_even,'lfc-off':!!d.vrr_off};"
    "GV.forEach(([id,lbl])=>{const on=!!m[id];"
    "const row=document.createElement('div');row.className='row';"
    "const sp=document.createElement('span');sp.textContent=lbl;"
    "const bt=document.createElement('button');bt.className='pill'+(on?' on':'');bt.textContent=on?'ON':'OFF';"
    "bt.onclick=()=>setVrr(id,on?0:1);row.append(sp,bt);el.append(row);});}"
    "async function setVrr(id,v){await fetch('/api/vrr?k='+encodeURIComponent(K)+'&sw='+id+'&v='+v,{method:'POST'});refresh();}"
    "async function refresh(){"
    "try{const r=await fetch('/api/state?k='+encodeURIComponent(K));"
    "if(r.status===401||r.status===429){document.getElementById('pinbox').style.display='block';"
    "document.getElementById('st').textContent=r.status===429?'LOCKED (60s)':'PIN?';return;}"
    "document.getElementById('pinbox').style.display='none';"
    "const d=await r.json();"
    "document.getElementById('st').innerHTML=d.game_running?'<span class=ok>IN GAME</span>':'IDLE';"
    "document.getElementById('info').textContent='Health: '+(d.healthy?'OK (>=300f)':'Pending')+' · Port '+d.port;"
    "document.getElementById('sum').textContent=(d.vrr||'vrr: pending')+'\\n'+(d.cache||'cache: pending')+'\\n'+(d.budget||'budget: pending')+'\\n'+(d.hitch||'no hitch log')+'\\n'+(d.run||'no run log');"
    "fillGrp('sw1',G1,d);fillVrr(d);fillGrp('sw2',G2,d);fillGrp('sw3',G3,d);"
    "document.getElementById('dl').href='/report.zip?k='+encodeURIComponent(K);"
    "}catch(e){document.getElementById('st').textContent='OFFLINE';}}"
    "async function clearCache(){if(!confirm('清空 Shader 缓存？下次启动会重新编译一次。'))return;"
    "const r=await fetch('/api/cache-clear?k='+encodeURIComponent(K),{method:'POST'});"
    "const j=r.ok?await r.json():null;document.getElementById('cmsg').textContent=j?('Cleared '+j.cleared+' files'):('HTTP '+r.status);refresh();}"
    "async function setSw(id,v){await fetch('/api/set?k='+encodeURIComponent(K)+'&sw='+id+'&v='+v,{method:'POST'});refresh();}"
    "async function loadLog(f){cur=f;document.querySelectorAll('#tabs .btn').forEach(b=>b.classList.toggle('act',b.dataset.f===f));"
    "const r=await fetch('/api/log?k='+encodeURIComponent(K)+'&f='+f);"
    "document.getElementById('log').textContent=r.ok?await r.text():('HTTP '+r.status);}"
    "const tb=document.getElementById('tabs');LOGS.forEach(f=>{const b=document.createElement('button');"
    "b.className='btn'+(f===cur?' act':'');b.dataset.f=f;b.textContent=f;b.onclick=()=>loadLog(f);tb.append(b);});"
    "refresh();loadLog(cur);setInterval(refresh,3000);"
    "</script></body></html>";

static inline int64_t revo_web_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (int64_t)ts.tv_sec * 1000ll + (int64_t)(ts.tv_nsec / 1000000l);
}

static inline int revo_web_nonblock(int fd) {
    const int f = fcntl(fd, F_GETFL, 0);
    return f < 0 ? -1 : fcntl(fd, F_SETFL, f | O_NONBLOCK);
}

static inline int revo_web_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static inline void revo_web_close_client(struct revo_web_client *cl) {
    if (cl->fd >= 0) {
        close(cl->fd);
        cl->fd = -1;
    }
    if (cl->file_fd >= 0) {
        close(cl->file_fd);
        cl->file_fd = -1;
    }
    cl->sending = 0;
    cl->req_len = 0;
    cl->head_len = cl->head_sent = 0;
    cl->body_len = cl->body_sent = 0;
    cl->body_ptr = NULL;
    cl->file_left = 0;
    cl->chunk_len = cl->chunk_sent = 0;
}

static inline void revo_web_load_or_make_key(struct revo_web *w) {
    char kpath[224];
    snprintf(kpath, sizeof(kpath), "%s/revo-web-key.txt", w->base_dir);
    int fd = open(kpath, O_RDONLY);
    if (fd >= 0) {
        char b[16];
        const ssize_t n = read(fd, b, sizeof(b) - 1);
        close(fd);
        if (n >= REVO_WEB_KEY_LEN) {
            int ok = 1;
            for (int i = 0; i < REVO_WEB_KEY_LEN; i++) {
                if (b[i] < '0' || b[i] > '9')
                    ok = 0;
            }
            if (ok) {
                memcpy(w->key, b, REVO_WEB_KEY_LEN);
                w->key[REVO_WEB_KEY_LEN] = '\0';
                return;
            }
        }
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    uint64_t h = 14695981039346656037ull;
    const uint64_t mix[3] = {(uint64_t)ts.tv_sec, (uint64_t)ts.tv_nsec,
                             (uint64_t)(uintptr_t)&ts ^ ((uint64_t)getpid() << 16)};
    for (int i = 0; i < 3; i++) {
        uint64_t v = mix[i];
        for (int b = 0; b < 8; b++) {
            h ^= (v & 0xffu);
            h *= 1099511628211ull;
            v >>= 8;
        }
    }
    snprintf(w->key, sizeof(w->key), "%06u", (unsigned)(h % 1000000ull));
    fd = open(kpath, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        (void)!write(fd, w->key, REVO_WEB_KEY_LEN);
        close(fd);
    }
}

static inline uint32_t revo_web_local_ip(void) {
    static const uint32_t far[3] = {0xc0000201u, 0x0affffffu, 0xc0a80001u};
    for (int i = 0; i < 3; i++) {
        const int s = socket(AF_INET, SOCK_DGRAM, 0);
        if (s < 0)
            continue;
        struct sockaddr_in to, me;
        memset(&to, 0, sizeof(to));
        memset(&me, 0, sizeof(me));
        to.sin_family = AF_INET;
        to.sin_port = htons(80);
        to.sin_addr.s_addr = htonl(far[i]);
        socklen_t len = sizeof(me);
        const int ok = connect(s, (const struct sockaddr *)&to, sizeof(to)) == 0 &&
                       getsockname(s, (struct sockaddr *)&me, &len) == 0;
        close(s);
        if (ok) {
            const uint32_t ip = ntohl(me.sin_addr.s_addr);
            if (ip != 0 && (ip >> 24) != 127u)
                return ip;
        }
    }
    return 0;
}

static inline void revo_web_set_ip(struct revo_web *w, uint32_t ip) {
    if (ip == 0 || (ip >> 24) == 127u)
        return;
    char next[32];
    snprintf(next, sizeof(next), "%u.%u.%u.%u:%d",
             (ip >> 24) & 255u, (ip >> 16) & 255u, (ip >> 8) & 255u, ip & 255u, w->port);
    if (strcmp(next, w->addr) == 0)
        return;
    snprintf(w->addr, sizeof(w->addr), "%s", next);
    char path[224], msg[192];
    snprintf(path, sizeof(path), "%s/revo-web.txt", w->base_dir);
    const int n = snprintf(msg, sizeof(msg), "RevoFX WebUI:\nhttp://%s/?k=%s\n", w->addr, w->key);
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0 && n > 0) {
        (void)!write(fd, msg, (size_t)n);
        close(fd);
    }
}

static inline void revo_web_refresh_ip(struct revo_web *w, int64_t now) {
    if (now < w->next_ip_ms)
        return;
    w->next_ip_ms = now + 5000ll;
    const uint32_t ip = revo_web_local_ip();
    if (ip != 0)
        revo_web_set_ip(w, ip);
}

static inline int revo_web_init(struct revo_web *w, const char *base_dir, int port) {
    memset(w, 0, sizeof(*w));
    w->listen_fd = -1;
    w->port = port;
    snprintf(w->base_dir, sizeof(w->base_dir), "%s", base_dir);
    snprintf(w->vrr_dir, sizeof(w->vrr_dir), "%s", REVO_VRR_DIR);
    snprintf(w->vrr_log, sizeof(w->vrr_log), "%s", REVO_VRR_LOG);
    for (int i = 0; i < REVO_WEB_MAX_CLIENTS; i++) {
        w->c[i].fd = -1;
        w->c[i].file_fd = -1;
    }
    char off_path[224];
    snprintf(off_path, sizeof(off_path), "%s/ps5-fg-web-off", w->base_dir);
    if (revo_web_exists(off_path))
        return 0;

    revo_web_load_or_make_key(w);
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return -1;
    const int one = 1;
    (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (const struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 8) != 0 || revo_web_nonblock(s) != 0) {
        close(s);
        return -1;
    }
    socklen_t alen = sizeof(a);
    if (getsockname(s, (struct sockaddr *)&a, &alen) == 0)
        w->port = (int)ntohs(a.sin_port);
    w->listen_fd = s;
    w->active = 1;
    revo_web_refresh_ip(w, revo_web_now_ms());
    return 1;
}

static inline void revo_web_stop(struct revo_web *w) {
    for (int i = 0; i < REVO_WEB_MAX_CLIENTS; i++)
        revo_web_close_client(&w->c[i]);
    if (w->listen_fd >= 0) {
        close(w->listen_fd);
        w->listen_fd = -1;
    }
    w->active = 0;
}

static inline int revo_web_query_get(const char *query, const char *name, char *out, size_t cap) {
    if (!query || cap == 0)
        return 0;
    const size_t nlen = strlen(name);
    const char *p = query;
    while (*p) {
        if (strncmp(p, name, nlen) == 0 && p[nlen] == '=') {
            const char *v = p + nlen + 1;
            size_t len = 0;
            while (v[len] && v[len] != '&' && len + 1 < cap) {
                out[len] = v[len];
                len++;
            }
            out[len] = '\0';
            return 1;
        }
        const char *amp = strchr(p, '&');
        if (!amp)
            break;
        p = amp + 1;
    }
    return 0;
}

static inline int revo_web_pin_ok(struct revo_web *w, const char *query, int64_t now, int *out_locked) {
    *out_locked = 0;
    if (w->locked_until_ms > 0 && now < w->locked_until_ms) {
        *out_locked = 1;
        return 0;
    }
    if (w->locked_until_ms > 0 && now >= w->locked_until_ms) {
        w->locked_until_ms = 0;
        w->wrong_tries = 0;
    }
    char got[32];
    if (!revo_web_query_get(query, "k", got, sizeof(got)) || strcmp(got, w->key) != 0) {
        w->wrong_tries++;
        if (w->wrong_tries >= REVO_WEB_MAX_TRIES) {
            w->locked_until_ms = now + REVO_WEB_LOCK_MS;
            *out_locked = 1;
        }
        return 0;
    }
    w->wrong_tries = 0;
    return 1;
}

static inline void revo_web_json_esc(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 2 < cap; i++) {
        const unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = (char)c;
        } else if (c == '\r' || c == '\n') {
            break;
        } else if (c >= 0x20u) {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

static inline void revo_web_read_first_line(const char *path, char *out, size_t cap) {
    out[0] = '\0';
    const int fd = open(path, O_RDONLY);
    if (fd < 0)
        return;
    const ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) {
        out[0] = '\0';
        return;
    }
    out[n] = '\0';
    char *nl = strpbrk(out, "\r\n");
    if (nl)
        *nl = '\0';
}

static inline void revo_web_prep_reply(struct revo_web_client *cl, int code, const char *status,
                                       const char *ctype, const char *body, size_t body_len, int64_t now) {
    cl->sending = 1;
    cl->since_ms = now;
    cl->head_sent = 0;
    cl->body_sent = 0;
    cl->body_ptr = body;
    cl->body_len = body_len;
    cl->file_fd = -1;
    cl->file_left = 0;
    const int n = snprintf(
        cl->head, sizeof(cl->head),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        code, status, ctype, body_len);
    cl->head_len = n > 0 ? (size_t)n : 0;
}

static inline void revo_web_build_state(struct revo_web *w, struct revo_web_client *cl,
                                        int game_running, int healthy, int64_t now) {
    char p[256], hraw[384], rraw[384], braw[256], craw[256], vraw[256], hesc[512], resc[512], besc[384], cesc[384], vesc[384];
    struct revo_vrr_status vst;
    memset(&vst, 0, sizeof(vst));
    (void)revo_vrr_probe(w->vrr_dir, &vst);
    snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-revo-vrr.txt", w->base_dir);
    revo_web_read_first_line(p, vraw, sizeof(vraw));
    if (vraw[0] == '\0') {
        (void)revo_vrr_format_summary(&vst, 0u, 0.0, vraw, sizeof(vraw));
        char *nl = strpbrk(vraw, "\r\n");
        if (nl)
            *nl = '\0';
    }
    revo_web_json_esc(vraw, vesc, sizeof(vesc));
    snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-revo-hitch.txt", w->base_dir);
    revo_web_read_first_line(p, hraw, sizeof(hraw));
    revo_web_json_esc(hraw, hesc, sizeof(hesc));
    snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-lsfg-run.txt", w->base_dir);
    revo_web_read_first_line(p, rraw, sizeof(rraw));
    revo_web_json_esc(rraw, resc, sizeof(resc));
    snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-revo-budget.txt", w->base_dir);
    revo_web_read_first_line(p, braw, sizeof(braw));
    revo_web_json_esc(braw, besc, sizeof(besc));
    snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-revo-cache.txt", w->base_dir);
    revo_web_read_first_line(p, craw, sizeof(craw));
    if (craw[0] == '\0') {
        char cdir[256], noff[256];
        struct revo_cache_stats cs;
        memset(&cs, 0, sizeof(cs));
        snprintf(cdir, sizeof(cdir), "%s/ps5-shader-cache", w->base_dir);
        snprintf(noff, sizeof(noff), "%s/ps5-fg-nocache", w->base_dir);
        const int en = !revo_web_exists(noff);
        if (en)
            (void)revo_cache_scan_dir(cdir, &cs);
        snprintf(craw, sizeof(craw), "revo_cache: %s files=%u size=%lluKiB",
                 !en ? "OFF" : (cs.warm ? "WARM" : "COLD"),
                 (unsigned)cs.files, (unsigned long long)(cs.bytes >> 10));
    }
    revo_web_json_esc(craw, cesc, sizeof(cesc));

    size_t pos = 0;
    int n = snprintf(cl->body, sizeof(cl->body),
                     "{\"game_running\":%d,\"healthy\":%d,\"port\":%d,"
                     "\"vrr\":\"%s\",\"vrr_active\":%d,\"vrr_even\":%d,\"vrr_off\":%d,"
                     "\"cache\":\"%s\",\"budget\":\"%s\",\"hitch\":\"%s\",\"run\":\"%s\",\"switches\":{",
                     game_running ? 1 : 0, healthy ? 1 : 0, w->port,
                     vesc, vst.lfc_active ? 1 : 0, vst.lfc_even ? 1 : 0, vst.lfc_off ? 1 : 0,
                     cesc, besc, hesc, resc);
    pos = n > 0 ? (size_t)n : 0;
    for (size_t i = 0; i < REVO_WEB_NSWITCHES && pos + 64 < sizeof(cl->body); i++) {
        snprintf(p, sizeof(p), "%s/ps5-fg-%s", w->base_dir, k_revo_web_switches[i]);
        n = snprintf(cl->body + pos, sizeof(cl->body) - pos, "%s\"%s\":%d",
                     i ? "," : "", k_revo_web_switches[i], revo_web_exists(p) ? 1 : 0);
        if (n > 0)
            pos += (size_t)n;
    }
    n = snprintf(cl->body + pos, sizeof(cl->body) - pos, "}}\n");
    if (n > 0)
        pos += (size_t)n;
    revo_web_prep_reply(cl, 200, "OK", "application/json; charset=utf-8", cl->body, pos, now);
}

static inline int revo_web_switch_allowed(const char *sw) {
    for (size_t i = 0; i < REVO_WEB_NSWITCHES; i++) {
        if (strcmp(sw, k_revo_web_switches[i]) == 0)
            return 1;
    }
    return 0;
}

static inline const char *revo_web_log_file(const char *tag) {
    if (strcmp(tag, "hitch") == 0)
        return "ps5-revo-hitch.txt";
    if (strcmp(tag, "cache") == 0)
        return "ps5-revo-cache.txt";
    if (strcmp(tag, "budget") == 0)
        return "ps5-revo-budget.txt";
    if (strcmp(tag, "run") == 0)
        return "ps5-lsfg-run.txt";
    if (strcmp(tag, "fsr4") == 0)
        return "ps5-fsr4-f4.txt";
    if (strcmp(tag, "loader") == 0)
        return "ps5-fg-loader.txt";
    if (strcmp(tag, "auto") == 0)
        return "ps5-fg-auto.txt";
    return NULL;
}

static inline void revo_web_handle_request(struct revo_web *w, struct revo_web_client *cl,
                                           int game_running, int healthy, int64_t now) {
    char method[16] = {0}, target[512] = {0};
    if (sscanf(cl->req, "%15s %511s", method, target) != 2) {
        revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "bad request\n", 12, now);
        return;
    }
    char *q = strchr(target, '?');
    const char *query = "";
    if (q) {
        *q = '\0';
        query = q + 1;
    }

    if (strcmp(method, "GET") == 0 && strcmp(target, "/") == 0) {
        revo_web_prep_reply(cl, 200, "OK", "text/html; charset=utf-8",
                            k_revo_web_html, sizeof(k_revo_web_html) - 1, now);
        return;
    }

    int locked = 0;
    if (!revo_web_pin_ok(w, query, now, &locked)) {
        if (locked)
            revo_web_prep_reply(cl, 429, "Too Many Requests", "text/plain", "locked\n", 7, now);
        else
            revo_web_prep_reply(cl, 401, "Unauthorized", "text/plain", "unauthorized\n", 13, now);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(target, "/api/state") == 0) {
        revo_web_build_state(w, cl, game_running, healthy, now);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/cache-clear") == 0) {
        char cdir[256], clog[256];
        uint32_t removed = 0u;
        snprintf(cdir, sizeof(cdir), "%s/ps5-shader-cache", w->base_dir);
        snprintf(clog, sizeof(clog), "%s/ps5-framegen-logs/ps5-revo-cache.txt", w->base_dir);
        (void)revo_cache_clear_dir(cdir, &removed);
        (void)unlink(clog);
        const int bn = snprintf(cl->body, sizeof(cl->body), "{\"ok\":1,\"cleared\":%u}\n", (unsigned)removed);
        revo_web_prep_reply(cl, 200, "OK", "application/json; charset=utf-8", cl->body, bn > 0 ? (size_t)bn : 0u, now);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/set") == 0) {
        char sw[64], vs[8];
        if (!revo_web_query_get(query, "sw", sw, sizeof(sw)) ||
            !revo_web_query_get(query, "v", vs, sizeof(vs)) ||
            !revo_web_switch_allowed(sw) ||
            (strcmp(vs, "0") != 0 && strcmp(vs, "1") != 0)) {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "invalid switch\n", 15, now);
            return;
        }
        char p[256];
        snprintf(p, sizeof(p), "%s/ps5-fg-%s", w->base_dir, sw);
        if (vs[0] == '1') {
            (void)mkdir(p, 0777);
        } else {
            if (rmdir(p) != 0)
                (void)unlink(p);
        }
        revo_web_build_state(w, cl, game_running, healthy, now);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/vrr") == 0) {
        char sw[64], vs[8];
        if (!revo_web_query_get(query, "sw", sw, sizeof(sw)) ||
            !revo_web_query_get(query, "v", vs, sizeof(vs)) ||
            !revo_vrr_flag_allowed(sw) ||
            (strcmp(vs, "0") != 0 && strcmp(vs, "1") != 0)) {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "invalid vrr flag\n", 17, now);
            return;
        }
        (void)revo_vrr_set_flag(w->vrr_dir, sw, vs[0] == '1');
        revo_web_build_state(w, cl, game_running, healthy, now);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(target, "/api/log") == 0) {
        char tag[32];
        if (!revo_web_query_get(query, "f", tag, sizeof(tag))) {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "missing f\n", 10, now);
            return;
        }
        int fd = -1;
        if (strcmp(tag, "vrr") == 0) {
            fd = open(w->vrr_log, O_RDONLY);
            if (fd < 0) {
                char p[256];
                snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-revo-vrr.txt", w->base_dir);
                fd = open(p, O_RDONLY);
            }
        } else {
            const char *fname = revo_web_log_file(tag);
            if (!fname) {
                revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "unknown log\n", 12, now);
                return;
            }
            char p[256];
            snprintf(p, sizeof(p), "%s/ps5-framegen-logs/%s", w->base_dir, fname);
            fd = open(p, O_RDONLY);
        }
        if (fd < 0) {
            revo_web_prep_reply(cl, 404, "Not Found", "text/plain", "log not found\n", 14, now);
            return;
        }
        struct stat st;
        size_t len = 0;
        if (fstat(fd, &st) == 0 && st.st_size > 0) {
            const off_t off = st.st_size > (off_t)REVO_WEB_LOG_TAIL ? st.st_size - (off_t)REVO_WEB_LOG_TAIL : 0;
            (void)lseek(fd, off, SEEK_SET);
            const ssize_t r = read(fd, cl->body, REVO_WEB_LOG_TAIL);
            if (r > 0)
                len = (size_t)r;
        }
        close(fd);
        revo_web_prep_reply(cl, 200, "OK", "text/plain; charset=utf-8", cl->body, len, now);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(target, "/report.zip") == 0) {
        char p[256];
        snprintf(p, sizeof(p), "%s/ps5-fg/report.zip", w->base_dir);
        const int fd = open(p, O_RDONLY);
        struct stat st;
        if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < 0) {
            if (fd >= 0)
                close(fd);
            revo_web_prep_reply(cl, 404, "Not Found", "text/plain", "report.zip not found\n", 21, now);
            return;
        }
        revo_web_prep_reply(cl, 200, "OK", "application/zip", NULL, (size_t)st.st_size, now);
        cl->file_fd = fd;
        cl->file_left = (int64_t)st.st_size;
        return;
    }

    revo_web_prep_reply(cl, 404, "Not Found", "text/plain", "not found\n", 10, now);
}

static inline void revo_web_service_client_read(struct revo_web *w, struct revo_web_client *cl,
                                                int game_running, int healthy, int64_t now) {
    if (cl->req_len + 1 >= sizeof(cl->req)) {
        revo_web_prep_reply(cl, 413, "Payload Too Large", "text/plain", "too large\n", 10, now);
        return;
    }
    const ssize_t r = recv(cl->fd, cl->req + cl->req_len, sizeof(cl->req) - 1 - cl->req_len, 0);
    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
        revo_web_close_client(cl);
        return;
    }
    if (r > 0) {
        cl->req_len += (size_t)r;
        cl->req[cl->req_len] = '\0';
        if (strstr(cl->req, "\r\n\r\n") != NULL || strstr(cl->req, "\n\n") != NULL)
            revo_web_handle_request(w, cl, game_running, healthy, now);
    }
}

static inline void revo_web_service_client_write(struct revo_web_client *cl) {
    if (cl->head_sent < cl->head_len) {
        const ssize_t s = send(cl->fd, cl->head + cl->head_sent, cl->head_len - cl->head_sent, MSG_NOSIGNAL);
        if (s > 0)
            cl->head_sent += (size_t)s;
        else if (s < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
            revo_web_close_client(cl);
        return;
    }
    if (cl->body_ptr && cl->body_sent < cl->body_len) {
        const ssize_t s = send(cl->fd, cl->body_ptr + cl->body_sent, cl->body_len - cl->body_sent, MSG_NOSIGNAL);
        if (s > 0)
            cl->body_sent += (size_t)s;
        else if (s < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
            revo_web_close_client(cl);
        if (cl->fd >= 0 && cl->body_sent >= cl->body_len && cl->file_fd < 0)
            revo_web_close_client(cl);
        return;
    }
    if (cl->file_fd >= 0) {
        if (cl->chunk_sent >= cl->chunk_len) {
            if (cl->file_left <= 0) {
                revo_web_close_client(cl);
                return;
            }
            const size_t want = cl->file_left > (int64_t)REVO_WEB_CHUNK ? REVO_WEB_CHUNK : (size_t)cl->file_left;
            const ssize_t r = read(cl->file_fd, cl->chunk, want);
            if (r <= 0) {
                revo_web_close_client(cl);
                return;
            }
            cl->chunk_len = (size_t)r;
            cl->chunk_sent = 0;
            cl->file_left -= r;
        }
        const ssize_t s = send(cl->fd, cl->chunk + cl->chunk_sent, cl->chunk_len - cl->chunk_sent, MSG_NOSIGNAL);
        if (s > 0)
            cl->chunk_sent += (size_t)s;
        else if (s < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
            revo_web_close_client(cl);
        if (cl->fd >= 0 && cl->chunk_sent >= cl->chunk_len && cl->file_left <= 0)
            revo_web_close_client(cl);
        return;
    }
    revo_web_close_client(cl);
}

static inline void revo_web_wait_ms(struct revo_web *w, unsigned ms, int game_running, int healthy) {
    if (!w || !w->active || w->listen_fd < 0) {
        struct timespec ts = {(time_t)(ms / 1000u), (long)((ms % 1000u) * 1000000u)};
        (void)nanosleep(&ts, NULL);
        return;
    }
    const int64_t start = revo_web_now_ms();
    const int64_t end = start + (int64_t)ms;
    for (;;) {
        const int64_t now = revo_web_now_ms();
        if (now >= end)
            break;
        revo_web_refresh_ip(w, now);

        struct pollfd pfd[1 + REVO_WEB_MAX_CLIENTS];
        int map[REVO_WEB_MAX_CLIENTS];
        int np = 0;
        pfd[np].fd = w->listen_fd;
        pfd[np].events = POLLIN;
        pfd[np].revents = 0;
        np++;
        for (int i = 0; i < REVO_WEB_MAX_CLIENTS; i++) {
            struct revo_web_client *cl = &w->c[i];
            if (cl->fd < 0)
                continue;
            const int64_t limit = cl->sending ? REVO_WEB_SEND_MS : REVO_WEB_READ_MS;
            if (now - cl->since_ms > limit) {
                revo_web_close_client(cl);
                continue;
            }
            map[np - 1] = i;
            pfd[np].fd = cl->fd;
            pfd[np].events = cl->sending ? POLLOUT : POLLIN;
            pfd[np].revents = 0;
            np++;
        }

        const int64_t rem = end - now;
        const int timeout = rem > 250ll ? 250 : (int)(rem > 0 ? rem : 0);
        const int pr = poll(pfd, (nfds_t)np, timeout);
        if (pr <= 0)
            continue;

        if (pfd[0].revents & POLLIN) {
            for (;;) {
                int slot = -1;
                for (int i = 0; i < REVO_WEB_MAX_CLIENTS; i++) {
                    if (w->c[i].fd < 0) {
                        slot = i;
                        break;
                    }
                }
                if (slot < 0)
                    break;
                struct sockaddr_in peer;
                socklen_t plen = sizeof(peer);
                const int cfd = accept(w->listen_fd, (struct sockaddr *)&peer, &plen);
                if (cfd < 0)
                    break;
                if (revo_web_nonblock(cfd) != 0) {
                    close(cfd);
                    continue;
                }
                if (w->addr[0] == '\0') {
                    struct sockaddr_in me;
                    socklen_t mlen = sizeof(me);
                    if (getsockname(cfd, (struct sockaddr *)&me, &mlen) == 0)
                        revo_web_set_ip(w, ntohl(me.sin_addr.s_addr));
                }
                w->c[slot].fd = cfd;
                w->c[slot].sending = 0;
                w->c[slot].since_ms = revo_web_now_ms();
                w->c[slot].req_len = 0;
                w->c[slot].file_fd = -1;
            }
        }

        const int64_t tnow = revo_web_now_ms();
        for (int k = 1; k < np; k++) {
            struct revo_web_client *cl = &w->c[map[k - 1]];
            if (cl->fd < 0)
                continue;
            if (pfd[k].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                revo_web_close_client(cl);
                continue;
            }
            if (!cl->sending && (pfd[k].revents & POLLIN))
                revo_web_service_client_read(w, cl, game_running, healthy, tnow);
            if (cl->fd >= 0 && cl->sending && (pfd[k].revents & POLLOUT))
                revo_web_service_client_write(cl);
        }
    }
}

#endif /* REVO_WEB_H */
