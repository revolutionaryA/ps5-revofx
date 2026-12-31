/* revo_web.h - RevoFX V3.1 zero-thread, zero-malloc phone LAN WebUI & diagnostics server.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Canonical location: src/ui/web/revo_web.h.
 *
 * Uses the EXACT same 17-item revo_config.h schema & bilingual texts as GTA VI's native REVO-FX tab.
 * Persists exclusively to <base_dir>/revofx.cfg via atomic tmp+fsync+rename with monotonic revision merge.
 * Zero legacy ps5-fg-* switch creation.
 *
 * Endpoints:
 *   GET  /                               responsive CN/EN V3.1 mobile UI
 *   GET  /api/state?k=PIN                unified JSON: version, config, status, vrr, cache, budget, hitch, run
 *   POST /api/config?k=PIN&key=K&v=V     validate, merge newer, atomic-save revofx.cfg
 *   POST /api/restore?k=PIN&confirm=1    explicit confirmed restore defaults (preserves cache/reports/VRR)
 *   POST /api/cache-clear?k=PIN          409 while game is running; clears shader cache when exited
 *   POST /api/vrr?k=PIN&sw=F&v=0|1       allowlisted lfc-even / lfc-off toggle
 *   GET  /api/log?k=PIN&f=<tag>          tail last <= 12 KiB of allowlisted log
 *   GET  /report.zip?k=PIN               stream report.zip in 16 KiB chunks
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

#include "../../config/revo_config.h"
#include "../../graphics/revo_cache.h"
#include "../../display/revo_vrr.h"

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
    char cfg_path[224];
    char status_path[256];
    char vrr_dir[160];
    char vrr_log[160];
    char key[REVO_WEB_KEY_LEN + 2];
    char addr[32];
    int wrong_tries;
    int64_t locked_until_ms;
    int64_t next_ip_ms;
    struct revo_config cfg;
    struct revo_web_client c[REVO_WEB_MAX_CLIENTS];
};

static const char k_revo_web_html[] =
    "<!doctype html><html lang=zh><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>RevoFX V3.2</title><style>"
    ":root{color-scheme:dark;--bg:#0b0e16;--card:#141a28;--bd:#27324a;--tx:#e8edf7;--mu:#8e9bb6;--ac:#4cc9f0;--ok:#34d399;--er:#f87171}"
    "*{box-sizing:border-box}body{margin:0;padding:12px;font:14px/1.45 system-ui,sans-serif;background:var(--bg);color:var(--tx)}"
    "h1{margin:0 0 8px;font-size:18px}h2{margin:0 0 8px;font-size:12px;color:var(--mu);text-transform:uppercase;letter-spacing:.5px}"
    ".card{background:var(--card);border:1px solid var(--bd);border-radius:12px;padding:12px;margin-bottom:12px}"
    ".row{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:7px 0;border-bottom:1px solid #1e273a}"
    ".row:last-child{border:0}.kv{font-size:12px;color:var(--mu)}"
    "select,.btn,.pill{background:#1b2336;color:var(--tx);border:1px solid var(--bd);border-radius:8px;padding:5px 9px;font-size:12px;cursor:pointer}"
    ".pill{border-radius:99px;font-weight:600}.pill.on{background:#12382b;border-color:var(--ok);color:var(--ok)}"
    ".btn.act{border-color:var(--ac);color:var(--ac)}.btn.warn{border-color:#92400e;color:#fbbf24}"
    ".tabs{display:flex;gap:6px;flex-wrap:wrap;margin-bottom:8px}"
    "pre{margin:0;max-height:240px;overflow:auto;background:#090c13;padding:8px;border-radius:8px;font:11.5px/1.35 ui-monospace,monospace;white-space:pre-wrap;word-break:break-all}"
    ".ok{color:var(--ok)}.er{color:var(--er)}input{width:105px;padding:5px 8px;border-radius:8px;border:1px solid var(--bd);background:#090c13;color:var(--tx)}"
    "</style></head><body>"
    "<h1>RevoFX V3.2 <span class=kv id=st>...</span></h1>"
    "<div class=card><h2 id=h_st>实时状态</h2>"
    "<div id=pinbox style='display:none;margin-bottom:8px'>PIN: <input id=pin maxlength=6> <button class=btn onclick='savePin()'>OK</button></div>"
    "<pre id=sum>Loading...</pre></div>"
    "<div class=card><h2 id=h_s1>画质与显示</h2><div id=s1></div></div>"
    "<div class=card><h2 id=h_s2>镜头与视觉效果</h2><div id=s2></div></div>"
    "<div class=card><h2 id=h_s3>界面与系统</h2><div id=s3></div></div>"
    "<div class=card><h2>VRR / FreeSync (vrr-on.elf)</h2><div class=kv id=vrrst style='margin-bottom:6px'>-</div><div id=swv></div></div>"
    "<div class=card><h2 id=h_diag>诊断与维护</h2><div class=tabs id=tabs></div>"
    "<div style='display:flex;gap:6px;flex-wrap:wrap;margin-bottom:8px'>"
    "<button class=btn onclick='loadLog(cur)'>Refresh</button>"
    "<a class=btn id=dl href='#'>report.zip</a>"
    "<button class=btn onclick='clearCache()'>Clear Cache</button>"
    "<button class=btn onclick='restoreDef()'>Restore Defaults</button>"
    "<span class=kv id=msg></span></div><pre id=log>-</pre></div>"
    "<script>"
    "const L=[['upscaling','超分辨率','Upscaling',['自动','FSR4 FULL','FSR4 SOLIZ','游戏 TAA','关闭'],['Auto','FSR4 FULL','FSR4 SOLIZ','Game TAA','Off'],0,'默认自动为FSR4 SOLIZ(4K 1152p/2K原生)，可切FULL(4K 1080p/2K 1260p)','Default Auto=SOLIZ (4K 1152p/2K Native); FULL=4K 1080p/2K 1260p',0],"
    "['texture_detail','纹理细节','Texture Detail',['关闭','自动'],['Off','Auto'],0,'自动LOD补偿增强纹理清晰度','Auto mip LOD bias compensation',0],"
    "['sharpness','锐化强度','Sharpness',['关闭','低','中','高'],['Off','Low','Med','High'],0,'自适应RCAS锐化，关闭则跳过','Adaptive RCAS; Off skips pass',0],"
    "['prefer_hfr','优先高刷新率','Prefer HFR',['关闭','开启'],['Off','On'],0,'4K60/2K120冲突时优先2K120','Prefer 1440p120 on HDMI conflict',1],"
    "['refresh_mode','刷新率模式','Refresh Mode',['自动','强制 60Hz','全程 30 FPS'],['Auto','Force 60Hz','Fixed 30'],0,'游戏30FPS，菜单允许高刷','30 FPS play, high-Hz menus',1],"
    "['antilag','低延迟模式','Anti-Lag',['关闭','开启'],['Off','On'],0,'按帧进度优化输入响应','Adjust input timing to frame pace',0],"
    "['fov','第三人称视野','FOV',['70%','80%','90%','100%','110%','120%','130%','140%'],['70%','80%','90%','100%','110%','120%','130%','140%'],1,'第三人称镜头视野比例','Third-person camera FOV scale',0],"
    "['vignette','暗角','Vignette',['关闭','原版'],['Off','Original'],1,'常规边缘暗化效果','Screen edge darkening effect',0],"
    "['chromatic_aberration','色差','Chromatic Aberr.',['关闭','原版'],['Off','Original'],1,'模拟镜头边缘彩色色散','Lens edge color fringing',0],"
    "['film_grain','胶片颗粒','Film Grain',['关闭','原版'],['Off','Original'],1,'暗部与纯色颗粒噪点','Film grain noise overlay',0],"
    "['motion_blur','动态模糊','Motion Blur',['关闭','开启'],['Off','On'],1,'改善30FPS运动连续性','Smooths 30 FPS motion',1],"
    "['dynamic_weather','动态天气','Dynamic Weather',['关闭','开启'],['Off','On'],1,'启用世界动态天气变化','Dynamic weather cycles',1],"
    "['skip_intro','跳过片头','Skip Intro',['关闭','开启'],['Off','On'],2,'跳过部分启动片头画面','Skip supported startup intros',1],"
    "['perf_overlay','性能统计','Perf Overlay',['关闭','顶部','底部','游戏 FPS'],['Off','Top','Bottom','Game FPS'],2,'实时帧率与状态统计条','Stats bar or game FPS counter',0],"
    "['loading_indicator','FSR4 加载提示','Loading Card',['关闭','开启'],['Off','On'],2,'显示FSR4加载与编译进度','Show FSR4 load/compile card',0],"
    "['language','界面语言','Language',['跟随游戏','简体中文','English'],['Follow Game','简体中文','English'],2,'仅影响RevoFX界面语言','RevoFX UI language only',0]];"
    "const UN=[['自动','FSR4 FULL','FSR4 SOLIZ','游戏 TAA','关闭'],['Auto','FSR4 FULL','FSR4 SOLIZ','Game TAA','Off']];"
    "const ST=[['已生效','已自动保存','正在应用','下次启动生效','当前不可用','当前设备不支持','正在加载','保存失败','应用失败','已恢复默认设置'],['Applied','Saved','Applying','Restart Required','Unavailable','Unsupported','Loading','Save Failed','Apply Failed','Defaults Restored']];"
    "const LOGS=['hitch','vrr','cache','budget','watersun','run','fsr4','loader','auto'];let cur='hitch',G=0;"
    "let K=new URLSearchParams(location.search).get('k')||localStorage.getItem('rk')||'';"
    "if(K)localStorage.setItem('rk',K);"
    "function savePin(){K=document.getElementById('pin').value.trim();localStorage.setItem('rk',K);refresh();}"
    "function renderCfg(d){const c=d.config||{},s=d.status||{},en=c.language===2?1:0;"
    "const gs=['s1','s2','s3'].map(id=>{const e=document.getElementById(id);e.innerHTML='';return e;});"
    "document.getElementById('h_st').textContent=en?'Live Status':'实时状态';"
    "document.getElementById('h_s1').textContent=en?'Display & Quality':'画质与显示';"
    "document.getElementById('h_s2').textContent=en?'Camera & Visuals':'镜头与视觉效果';"
    "document.getElementById('h_s3').textContent=en?'Interface & System':'界面与系统';"
    "document.getElementById('h_diag').textContent=en?'Diagnostics & Maintenance':'诊断与维护';"
    "const eff=s.effective_upscaling!=null?s.effective_upscaling:(c.upscaling===0?2:c.upscaling);"
    "L.forEach(([k,zh,el,vz,ve,g,hz,he,rs])=>{"
    "if(k==='prefer_hfr'&&s.output_w>0&&s.prefer_hfr_visible===0)return;"
    "let dis=false,why='';"
    "if(k==='prefer_hfr'&&(c.refresh_mode!==0||s.prefer_hfr_enabled===0)){dis=true;why=en?'Locked by refresh mode':'受刷新率模式限制';}"
    "if(k==='sharpness'&&(eff===3||eff===4)){dis=true;why=en?'Requires FSR4 active':'仅FSR4生效时可用';}"
    "if(k==='texture_detail'&&eff===4){dis=true;why=en?'Upscaler is Off':'超分已关闭';}"
    "const r=document.createElement('div');r.className='row';r.style.flexWrap='wrap';"
    "const lf=document.createElement('div');lf.style.flex='1 1 55%';"
    "const sp=document.createElement('div');sp.textContent=(en?el:zh)+(rs?(en?' [Restart]':' [下次启动]'):'');"
    "const hp=document.createElement('div');hp.className='kv';hp.textContent=why||(en?he:hz);"
    "lf.append(sp,hp);"
    "const sel=document.createElement('select');sel.disabled=dis;const vs=en?ve:vz;"
    "vs.forEach((t,i)=>{const o=document.createElement('option');o.value=i;o.textContent=t;if(c[k]===i)o.selected=true;sel.append(o);});"
    "sel.onchange=()=>setCfg(k,sel.value);r.append(lf,sel);gs[g].append(r);});"
    "const rr=document.createElement('div');rr.className='row';"
    "const rl=document.createElement('div');const rt=document.createElement('div');rt.textContent=en?'Restore Defaults':'恢复默认设置';"
    "const rh=document.createElement('div');rh.className='kv';rh.textContent=en?'Keeps shader cache, logs & VRR':'保留着色器缓存、日志与VRR设置';rl.append(rt,rh);"
    "const rb=document.createElement('button');rb.className='btn warn';rb.textContent=en?'Restore':'恢复默认';rb.onclick=restoreDef;rr.append(rl,rb);gs[2].append(rr);"
    "const ve=document.getElementById('swv');ve.innerHTML='';document.getElementById('vrrst').textContent=d.vrr||'vrr: absent';"
    "[['lfc-even','LFC Even (防闪烁)',!!d.vrr_even],['lfc-off','Disable LFC',!!d.vrr_off]].forEach(([id,t,on])=>{"
    "const r=document.createElement('div');r.className='row';const sp=document.createElement('span');sp.textContent=t;"
    "const b=document.createElement('button');b.className='pill'+(on?' on':'');b.textContent=on?'ON':'OFF';"
    "b.onclick=()=>setVrr(id,on?0:1);r.append(sp,b);ve.append(r);});}"
    "async function refresh(){try{const r=await fetch('/api/state?k='+encodeURIComponent(K));"
    "if(r.status===401||r.status===429){document.getElementById('pinbox').style.display='block';"
    "document.getElementById('st').textContent=r.status===429?'LOCKED':'PIN?';return;}"
    "document.getElementById('pinbox').style.display='none';const d=await r.json();G=d.game_running||0;"
    "const c=d.config||{},s=d.status||{},en=c.language===2?1:0;"
    "document.getElementById('st').innerHTML=G?'<span class=ok>IN GAME</span>':'IDLE';"
    "const pick=UN[en][c.upscaling||0]||'-',eff=UN[en][s.effective_upscaling!=null?s.effective_upscaling:(c.upscaling===0?2:c.upscaling)]||'-';"
    "const stt=(ST[en][s.status_code]||ST[en][0]);"
    "const hw=['--','FIXED','VRR'][s.vrr_hw||0]||'--',ws=['OFF','SCANNING','ACTIVE','PARTIAL','--'][s.watersun!=null?s.watersun:4]||'--';"
    "const gpu=s.fsr4_gpu_us?(s.fsr4_gpu_us/1000).toFixed(2)+'ms':'--';"
    "const gb=(s.gpu_busy_pct!=null&&s.gpu_busy_pct>=0)?s.gpu_busy_pct+'%':'--';"
    "const vr=s.vram_budget_mib?(s.vram_used_mib+'/'+s.vram_budget_mib+'MiB'):'--';"
    "const lines=['RevoFX V'+d.version+(s.safe_mode?' [SAFE MODE]':'')+' · rev '+(c.revision||0)+' · '+stt+' · '+(d.healthy?'HEALTHY':'PENDING'),"
    "(en?'Upscale: ':'超分: ')+pick+' -> '+eff,"
    "'Res: '+(s.render_w||'-')+'x'+(s.render_h||'-')+' -> '+(s.output_w||'-')+'x'+(s.output_h||'-')+' @ '+(s.display_hz||'-')+'Hz HDR:'+(s.hdr?'ON':'OFF')+' HW-VRR:'+hw,"
    "'FPS: '+(s.real_fps_x10?(s.real_fps_x10/10).toFixed(1):'--')+' · GPU '+gpu+' ('+gb+') · VRAM '+vr+' · P95 '+(s.p95_ft_us?(s.p95_ft_us/1000).toFixed(1):'--')+'ms · P99 '+(s.p99_ft_us?(s.p99_ft_us/1000).toFixed(1):'--')+'ms',"
    "'WaterSun: '+ws+' · '+(d.watersun||'watersun: -'),"
    "(d.vrr||'vrr: -'),(d.cache||'cache: -'),(d.budget||'budget: -'),(d.hitch||'hitch: -')];"
    "document.getElementById('sum').textContent=lines.join('\\n');renderCfg(d);"
    "document.getElementById('dl').href='/report.zip?k='+encodeURIComponent(K);"
    "}catch(e){document.getElementById('st').textContent='OFFLINE';}}"
    "async function setCfg(k,v){const r=await fetch('/api/config?k='+encodeURIComponent(K)+'&key='+k+'&v='+v,{method:'POST'});"
    "document.getElementById('msg').textContent=r.ok?'Saved':'HTTP '+r.status;refresh();}"
    "async function setVrr(id,v){await fetch('/api/vrr?k='+encodeURIComponent(K)+'&sw='+id+'&v='+v,{method:'POST'});refresh();}"
    "async function clearCache(){if(G){document.getElementById('msg').textContent='Close game first';return;}"
    "if(!confirm('Clear shader cache?'))return;const r=await fetch('/api/cache-clear?k='+encodeURIComponent(K),{method:'POST'});"
    "const j=r.ok?await r.json():null;document.getElementById('msg').textContent=j?('Cleared '+j.cleared):('HTTP '+r.status);refresh();}"
    "async function restoreDef(){if(!confirm('Restore all 17 settings to defaults?'))return;"
    "const r=await fetch('/api/restore?k='+encodeURIComponent(K)+'&confirm=1',{method:'POST'});"
    "document.getElementById('msg').textContent=r.ok?'Defaults restored':'HTTP '+r.status;refresh();}"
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
            for (int i = 0; i < REVO_WEB_KEY_LEN; i++)
                if (b[i] < '0' || b[i] > '9')
                    ok = 0;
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
    const int n = snprintf(msg, sizeof(msg), "RevoFX V3.2 WebUI:\nhttp://%s/?k=%s\n", w->addr, w->key);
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
    snprintf(w->cfg_path, sizeof(w->cfg_path), "%s/revofx.cfg", base_dir);
    snprintf(w->status_path, sizeof(w->status_path), "%s/ps5-framegen-logs/revofx-status.json", base_dir);
    snprintf(w->vrr_dir, sizeof(w->vrr_dir), "%s", REVO_VRR_DIR);
    snprintf(w->vrr_log, sizeof(w->vrr_log), "%s", REVO_VRR_LOG);
    revo_cfg_defaults(&w->cfg);
    (void)revo_cfg_load(w->cfg_path, &w->cfg);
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

static inline void revo_web_sync_cfg_disk(struct revo_web *w) {
    struct revo_config disk;
    if (revo_cfg_load(w->cfg_path, &disk) == 1)
        (void)revo_cfg_merge_newer(&w->cfg, &disk);
}

static inline void revo_web_build_state(struct revo_web *w, struct revo_web_client *cl,
                                        int game_running, int healthy, int64_t now) {
    revo_web_sync_cfg_disk(w);

    char p[256], hraw[384], rraw[384], braw[256], craw[256], vraw[256], wsraw[128], sjson[896];
    char hesc[512], resc[512], besc[384], cesc[384], vesc[384], wsesc[192];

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
        char cdir[256];
        struct revo_cache_stats cs;
        memset(&cs, 0, sizeof(cs));
        snprintf(cdir, sizeof(cdir), "%s/ps5-shader-cache", w->base_dir);
        (void)revo_cache_scan_dir(cdir, &cs);
        snprintf(craw, sizeof(craw), "revo_cache: %s files=%u size=%lluKiB",
                 cs.warm ? "WARM" : "COLD", (unsigned)cs.files, (unsigned long long)(cs.bytes >> 10));
    }
    revo_web_json_esc(craw, cesc, sizeof(cesc));

    snprintf(p, sizeof(p), "%s/ps5-framegen-logs/ps5-revo-watersun.txt", w->base_dir);
    revo_web_read_first_line(p, wsraw, sizeof(wsraw));
    revo_web_json_esc(wsraw, wsesc, sizeof(wsesc));

    revo_web_read_first_line(w->status_path, sjson, sizeof(sjson));
    if (sjson[0] != '{')
        snprintf(sjson, sizeof(sjson), "{}");

    size_t pos = 0;
    int n = snprintf(
        cl->body, sizeof(cl->body),
        "{\"version\":\"3.2\",\"game_running\":%d,\"healthy\":%d,\"port\":%d,"
        "\"vrr\":\"%s\",\"vrr_active\":%d,\"vrr_even\":%d,\"vrr_off\":%d,"
        "\"cache\":\"%s\",\"budget\":\"%s\",\"watersun\":\"%s\",\"hitch\":\"%s\",\"run\":\"%s\","
        "\"status\":%s,\"config\":{\"schema_version\":%u,\"revision\":%llu",
        game_running ? 1 : 0, healthy ? 1 : 0, w->port,
        vesc, vst.lfc_active ? 1 : 0, vst.lfc_even ? 1 : 0, vst.lfc_off ? 1 : 0,
        cesc, besc, wsesc, hesc, resc, sjson,
        (unsigned)w->cfg.schema_version, (unsigned long long)w->cfg.revision);
    if (n > 0)
        pos = (size_t)n < sizeof(cl->body) ? (size_t)n : sizeof(cl->body) - 1;
    for (int i = 0; i < RCFG_RESTORE_DEFAULTS && pos + 48 < sizeof(cl->body); i++) {
        const char *k = revo_cfg_id_to_key(i);
        if (!k)
            continue;
        n = snprintf(cl->body + pos, sizeof(cl->body) - pos, ",\"%s\":%d", k, revo_cfg_get_item(&w->cfg, i));
        if (n > 0)
            pos += (size_t)n;
    }
    if (pos + 4 < sizeof(cl->body)) {
        n = snprintf(cl->body + pos, sizeof(cl->body) - pos, "}}\n");
        if (n > 0)
            pos += (size_t)n;
    }
    revo_web_prep_reply(cl, 200, "OK", "application/json; charset=utf-8", cl->body, pos, now);
}

static inline const char *revo_web_log_file(const char *tag) {
    if (strcmp(tag, "hitch") == 0)    return "ps5-revo-hitch.txt";
    if (strcmp(tag, "cache") == 0)    return "ps5-revo-cache.txt";
    if (strcmp(tag, "budget") == 0)   return "ps5-revo-budget.txt";
    if (strcmp(tag, "watersun") == 0) return "ps5-revo-watersun.txt";
    if (strcmp(tag, "run") == 0)    return "ps5-lsfg-run.txt";
    if (strcmp(tag, "fsr4") == 0)   return "ps5-fsr4-f4.txt";
    if (strcmp(tag, "loader") == 0) return "ps5-fg-loader.txt";
    if (strcmp(tag, "auto") == 0)   return "ps5-fg-auto.txt";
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

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/config") == 0) {
        char key[64], vs[16];
        if (!revo_web_query_get(query, "key", key, sizeof(key)) ||
            !revo_web_query_get(query, "v", vs, sizeof(vs))) {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "missing key/v\n", 14, now);
            return;
        }
        char *endp = NULL;
        const long val = strtol(vs, &endp, 10);
        if (endp == vs || *endp != '\0') {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "invalid value\n", 14, now);
            return;
        }
        revo_web_sync_cfg_disk(w);
        const int rc = revo_cfg_set_by_key(&w->cfg, key, (int)val);
        if (rc < 0) {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "invalid setting\n", 16, now);
            return;
        }
        if (rc > 0 && revo_cfg_save_atomic(w->cfg_path, &w->cfg) != 0) {
            revo_web_prep_reply(cl, 500, "Internal Server Error", "text/plain", "save failed\n", 12, now);
            return;
        }
        revo_web_build_state(w, cl, game_running, healthy, now);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/restore") == 0) {
        char cf[16];
        if (!revo_web_query_get(query, "confirm", cf, sizeof(cf)) || strcmp(cf, "1") != 0) {
            revo_web_prep_reply(cl, 400, "Bad Request", "text/plain", "confirmation required\n", 22, now);
            return;
        }
        revo_web_sync_cfg_disk(w);
        revo_cfg_reset_defaults(&w->cfg);
        if (revo_cfg_save_atomic(w->cfg_path, &w->cfg) != 0) {
            revo_web_prep_reply(cl, 500, "Internal Server Error", "text/plain", "save failed\n", 12, now);
            return;
        }
        revo_web_build_state(w, cl, game_running, healthy, now);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/cache-clear") == 0) {
        if (game_running) {
            static const char k_busy[] = "{\"ok\":0,\"error\":\"game running\"}\n";
            revo_web_prep_reply(cl, 409, "Conflict", "application/json; charset=utf-8",
                                k_busy, sizeof(k_busy) - 1, now);
            return;
        }
        char cdir[256], clog[256];
        uint32_t removed = 0u;
        snprintf(cdir, sizeof(cdir), "%s/ps5-shader-cache", w->base_dir);
        snprintf(clog, sizeof(clog), "%s/ps5-framegen-logs/ps5-revo-cache.txt", w->base_dir);
        (void)revo_cache_clear_dir(cdir, &removed);
        (void)unlink(clog);
        const int bn = snprintf(cl->body, sizeof(cl->body), "{\"ok\":1,\"cleared\":%u}\n", (unsigned)removed);
        revo_web_prep_reply(cl, 200, "OK", "application/json; charset=utf-8",
                            cl->body, bn > 0 ? (size_t)bn : 0u, now);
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
