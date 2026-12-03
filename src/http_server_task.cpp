#include <Arduino.h>
#include <reboot_utils.hpp>
#include <WiFi.h>
#include <resource_manager.hpp>
#include <LMDS.hpp>
#include <LittleFS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <data_store.hpp>
#include <runtime_store.hpp>
#include <logger.hpp>
#include <version.hpp>
#include <mqtt_task.h>
#include <mqtt_discovery.hpp>
#include <web_ui.hpp>
#include <security_utils.hpp>
#include <task_registry.hpp>
#include <esp_timer.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <sensor_history_store.hpp>
#include <config_backup.hpp>
#include <time_valid.hpp>

// Handlers defined in other translation units
void handle_push();
void handle_actions();
void handle_messages();
void handle_status_page();
void handle_status_set();
void handle_status_cancel();
void handle_status_info();
void handle_update_get();
void handle_update_post();
void handle_update_upload();
void handle_wifi_get();
void handle_wifi_post();
void handle_forget_wifi();

// ── / (home dashboard) ────────────────────────────────────────────────────────

// Dashboard "Last 24 h" card: the browser fetches /api/history and draws one
// SVG chart per measurement that has data: a grid with rounded value ticks,
// hour lines every 3 h (labelled every 6 h, browser time), a soft fill under
// the line, and a readout of the nearest sample under the pointer. Gaps
// longer than 3 buckets break the line. All drawing happens client-side with
// plain SVG (no library: the page works offline / on the fallback AP); the
// device only streams numbers. Drawn at the card's pixel width, so the text
// stays readable on a phone.
static const char HISTORY_CARD[] PROGMEM = R"html(<h2>&#128200; Last 24 h</h2>
<style>
.hc{margin:2px 0 18px}.hc:last-child{margin-bottom:0}
.hc-h{display:flex;justify-content:space-between;align-items:baseline;gap:12px;margin-bottom:2px}
.hc-h b{font-size:.9rem;font-weight:600}
.hc-v{font-family:monospace;font-size:.95rem;white-space:nowrap}
.hc-v small{color:#94a3b8;margin-left:8px;font-size:.8rem}
.hc svg{display:block;touch-action:pan-y}
.hc text{font:10.5px -apple-system,'Segoe UI',sans-serif;fill:#94a3b8}
.hc .g{stroke:#eef2f6}.hc .g0{stroke:#cbd5e1}
</style>
<div class='card' id='hist'><span style='color:#94a3b8'>Loading&hellip;</span></div>
<script>
(()=>{
const S=[['temp','Temperature','°C','#f97316',1],['rh','Humidity','%','#0ea5e9',0],
 ['hpa','Pressure','hPa','#8b5cf6',1],['co2','CO₂','ppm','#16a34a',0]];
const box=document.getElementById('hist'),H=150,L=44,R=10,T=10,B=22,PH=H-T-B;
const p2=n=>String(n).padStart(2,'0'),hm=s=>{const x=new Date(s*1000);return p2(x.getHours())+':'+p2(x.getMinutes())};
const f=x=>x.toFixed(1);
function nice(lo,hi){if(hi-lo<1e-9){lo-=.5;hi+=.5}
 let st=Math.pow(10,Math.floor(Math.log10((hi-lo)/4)));const m=(hi-lo)/4/st;st*=m>5?10:m>2?5:m>1?2:1;
 lo=Math.floor(lo/st+1e-9)*st;hi=Math.ceil(hi/st-1e-9)*st;if(hi-lo<st)hi=lo+st;return[lo,hi,st]}
fetch('/api/history').then(r=>r.json()).then(d=>{
 const W=Math.max(280,box.clientWidth-40),PW=W-L-R,t1=d.now,t0=t1-86400,X=s=>L+(s-t0)/86400*PW,base=T+PH;
 box.innerHTML='';
 for(const[k,n,u,c,dp]of S){const v=d[k];if(!v)continue;
  const p=v.map((x,i)=>[d.t[i],x]).filter(q=>q[1]!==null&&q[0]>=t0);if(!p.length)continue;
  const vals=p.map(q=>q[1]),mn=Math.min(...vals),mx=Math.max(...vals),[lo,hi,st]=nice(mn,mx);
  const Y=x=>T+PH-(x-lo)/(hi-lo)*PH,yd=st<1?1:0;
  let g='';
  for(let i=0;lo+i*st<=hi+st/1e3;i++){const y=lo+i*st,yy=f(Y(y));
   g+=`<line class='g' x1='${L}' x2='${W-R}' y1='${yy}' y2='${yy}'/><text x='${L-7}' y='${f(+yy+3.5)}' text-anchor='end'>${y.toFixed(yd)}</text>`}
  for(let s=Math.ceil(t0/3600)*3600;s<=t1;s+=3600){const h=new Date(s*1000).getHours();if(h%3)continue;const xx=f(X(s));
   g+=`<line class='g' x1='${xx}' x2='${xx}' y1='${T}' y2='${base}'/>`;
   if(h%6==0)g+=`<text x='${xx}' y='${H-6}' text-anchor='middle'>${p2(h)}:00</text>`}
  const segs=[];let cur=[],prev=null;
  for(const[s,x]of p){if(prev!==null&&s-prev>d.step*3){segs.push(cur);cur=[]}cur.push([f(X(s)),f(Y(x))]);prev=s}
  segs.push(cur);
  let line='',area='',dots='';
  for(const sg of segs){const pts=sg.map(q=>q[0]+' '+q[1]).join('L');line+='M'+pts;
   area+=`M${sg[0][0]} ${base}L${pts}L${sg[sg.length-1][0]} ${base}Z`;
   if(sg.length==1)dots+=`<circle cx='${sg[0][0]}' cy='${sg[0][1]}' r='1.8' fill='${c}'/>`}
  const last=p[p.length-1],head=`${last[1].toFixed(dp)} ${u}<small>${mn.toFixed(dp)}&ndash;${mx.toFixed(dp)}</small>`;
  const card=document.createElement('div');card.className='hc';
  card.innerHTML=`<div class='hc-h'><b style='color:${c}'>${n}</b><span class='hc-v'>${head}</span></div>`+
   `<svg width='${W}' height='${H}' viewBox='0 0 ${W} ${H}'><defs><linearGradient id='hg${k}' x1='0' y1='0' x2='0' y2='1'>`+
   `<stop offset='0' stop-color='${c}' stop-opacity='.25'/><stop offset='1' stop-color='${c}' stop-opacity='0'/></linearGradient></defs>`+
   `${g}<line class='g g0' x1='${L}' x2='${W-R}' y1='${base}' y2='${base}'/>`+
   `<path d='${area}' fill='url(#hg${k})'/><path d='${line}' fill='none' stroke='${c}' stroke-width='2' stroke-linejoin='round' stroke-linecap='round'/>${dots}`+
   `<circle cx='${f(X(last[0]))}' cy='${f(Y(last[1]))}' r='3.5' fill='${c}' stroke='#fff' stroke-width='1.5'/>`+
   `<g class='cur' visibility='hidden'><line y1='${T}' y2='${base}' stroke='#94a3b8' stroke-dasharray='3 3'/><circle r='4' fill='${c}' stroke='#fff' stroke-width='1.5'/></g>`+
   `<rect x='${L}' y='0' width='${PW}' height='${H}' fill='transparent'/></svg>`;
  box.append(card);
  const svg=card.querySelector('svg'),cg=svg.querySelector('.cur'),cl=cg.firstChild,cc=cg.lastChild,hv=card.querySelector('.hc-v');
  const mv=e=>{const r=svg.getBoundingClientRect(),ts=t0+((e.clientX-r.left)/r.width*W-L)/PW*86400;
   let b=p[0];for(const q of p)if(Math.abs(q[0]-ts)<Math.abs(b[0]-ts))b=q;
   const x=f(X(b[0]));cl.setAttribute('x1',x);cl.setAttribute('x2',x);cc.setAttribute('cx',x);cc.setAttribute('cy',f(Y(b[1])));
   cg.setAttribute('visibility','visible');hv.innerHTML=`${b[1].toFixed(dp)} ${u}<small>${hm(b[0])}</small>`};
  svg.addEventListener('pointermove',mv);svg.addEventListener('pointerdown',mv);
  svg.addEventListener('pointerleave',()=>{cg.setAttribute('visibility','hidden');hv.innerHTML=head});
 }
 if(!box.childElementCount)box.innerHTML=`<span style='color:#94a3b8'>No sensor history yet (one sample every ${d.step/60} min)</span>`;
}).catch(()=>{box.textContent='History unavailable'});
})();
</script>)html";

void handle_home()
{
    // The dashboard shows network identity (SSID, IP, hostname) and live values:
    // same policy as /api/status, so a device with web_password set is not
    // readable by every client on the LAN.
    if (!is_authenticated()) return;

    char uptime[32], heap[24], rssiStr[20];
    getStatusFields(uptime, sizeof(uptime), heap, sizeof(heap), rssiStr, sizeof(rssiStr));

    auto& ds = DataStore::getInstance();
    std::string mqttServer = ds.get_value("mqtt_server", "");
    // mqtt_server is config data (settable over MQTT): escaped.
    String mqttStatus;
    if (mqttServer.empty())
        mqttStatus = "<span style='color:#94a3b8'>not configured</span>";
    else if (mqtt_is_connected())
        mqttStatus = "&#10003; connected to " + htmlEscaped(mqttServer);
    else
        mqttStatus = "&#9888; disconnected (" + htmlEscaped(mqttServer) + ")";

    char brightStr[4];
    snprintf(brightStr, sizeof(brightStr), "%d",
             ds.get_value<int>("brightness", 7));

    sendPageHead("Home");
    sendPageNav("/");
    sendDeprecationBanner();

    server.sendContent_P(PSTR("<h2>&#9881;&#65039; Device status</h2>"
                               "<table style='margin-bottom:24px'>"
                               "<tr><th colspan='2'>&#127760; Network</th></tr>"));
    sendRow("IP address", WiFi.localIP().toString().c_str());
    sendRow("Hostname",   WiFi.getHostname());
    sendRow("SSID",       WiFi.SSID().c_str());
    server.sendContent_P(PSTR("<tr><td class='label'>Signal</td><td id='rssi'>"));
    server.sendContent(rssiStr);
    server.sendContent_P(PSTR("</td></tr>\n<tr><th colspan='2'>&#128421;&#65039; System</th></tr>"));
    {
        char fw[64];
        snprintf(fw, sizeof(fw), APP_VERSION " &bull; built %s", BUILD_DATE);
        sendRowHtml("Firmware", fw);
    }
    server.sendContent_P(PSTR("<tr><td class='label'>Uptime</td><td id='uptime'>"));
    server.sendContent(uptime);
    server.sendContent_P(PSTR("</td></tr>\n<tr><td class='label'>Free heap</td><td id='heap'>"));
    server.sendContent(heap);
    server.sendContent_P(PSTR("</td></tr>\n"));
    sendRow("Chip",       ESP.getChipModel());
    server.sendContent_P(PSTR("<tr><th colspan='2'>&#128225; MQTT</th></tr>"
                               "<tr><td class='label'>Status</td><td id='mqtt'>"));
    server.sendContent(mqttStatus);
    server.sendContent_P(PSTR("</td></tr>\n"));
    server.sendContent_P(PSTR("</table>"));
    server.sendContent_P(HISTORY_CARD);
    server.sendContent_P(PSTR("<h2>&#9889;&#65039; Actions</h2>"
                               "<div class='card'>"
                               "<h3 class='card-title'>&#128172; Push message</h3>"
                               "<form method='POST' action='/actions'>"
                               "<input type='hidden' name='action' value='push'>"
                               "<input name='message' type='text' placeholder='Message to scroll&hellip;' "
                               "class='form-input'>"
                               "<button class='btn btn-primary' type='submit'>&#9654; Send</button>"
                               "</form></div>"
                               "<div class='card'>"
                               "<h3 class='card-title'>&#9728;&#65039; Brightness (0&ndash;15)</h3>"
                               "<form method='POST' action='/actions'>"
                               "<input type='hidden' name='action' value='brightness'>"
                               "<div class='flex-between'>"
                               "<input name='level' type='range' min='0' max='15' value='"));
    server.sendContent(brightStr);
    server.sendContent_P(PSTR("' oninput='this.nextElementSibling.textContent=this.value'>"
                               "<span>"));
    server.sendContent(brightStr);
    server.sendContent_P(PSTR("</span></div>"
                               "<button class='btn btn-primary' type='submit'>Set</button>"
                               "</form></div>"
                               "<div class='card'>"
                               "<h3 class='card-title'>"
                               "&#128260; Reboot</h3>"
                               "<form method='POST' action='/reboot'>"
                               "<button class='btn btn-danger' type='submit'>Reboot device</button>"
                               "</form></div>"
                               "<script>"
                               "function startPolling(e,t,o){let l=t,n=async function(){try{let s=await fetch(e);if(!s.ok)throw new Error(s.status);o(await s.json()),l=t}catch(e){l=Math.min(1.5*l,3e4)}setTimeout(n,l)};n()}"
                               "startPolling('/api/status',2000,function(d){"
                               "document.getElementById('uptime').textContent=d.uptime;"
                               "document.getElementById('heap').textContent=d.heap;"
                               "document.getElementById('rssi').textContent=d.rssi;"
                               "});"
                               "</script>"));
    sendPageFoot();
}

// ── Task list helper ──────────────────────────────────────────────────────────

static void sendTasksSection()
{
    TaskRegistry& reg = TaskRegistry::getInstance();
    int n = reg.count();
    if (n == 0) return;

    char dropBuf[64];
    snprintf(dropBuf, sizeof(dropBuf), "%lu",
             (unsigned long)ResourceManager<LMDS>::getInstance().getDropCount());
    server.sendContent_P(PSTR("<tr><th colspan='2'>&#129529; Tasks</th></tr>"
                               "<tr><td class='label'>Display drops</td><td>"));
    server.sendContent(dropBuf);
    server.sendContent_P(PSTR("</td></tr>\n"));

    // Display scheduling diagnostics (refreshed on page reload only)
    {
        auto& rmd = ResourceManager<LMDS>::getInstance();
        const char* holderName = rmd.getCurrentHolder();
        char dispBuf[96], fhBuf[64];
        snprintf(dispBuf, sizeof(dispBuf), "%s &middot; fast %u / normal %u",
                 holderName ? holderName : "idle",
                 (unsigned)rmd.getQueueDepth(true),
                 (unsigned)rmd.getQueueDepth(false));
        server.sendContent_P(PSTR("<tr><td class='label'>Display holder</td><td>"));
        server.sendContent(dispBuf);
        server.sendContent_P(PSTR("</td></tr>\n"));

        uint32_t fhCount = rmd.getForceHandoverCount();
        if (fhCount)
            snprintf(fhBuf, sizeof(fhBuf), "%lu &middot; last %lus ago",
                     (unsigned long)fhCount,
                     (unsigned long)((millis() - rmd.getLastForceHandoverMs()) / 1000));
        else
            snprintf(fhBuf, sizeof(fhBuf), "0");
        server.sendContent_P(PSTR("<tr><td class='label'>Force handovers</td><td>"));
        server.sendContent(fhBuf);
        server.sendContent_P(PSTR("</td></tr>\n"));
    }

    char buf[128];
    for (int i = 0; i < n; ++i) {
        char taskName[16];
        uint32_t totalStack = 0;
        if (!reg.entryInfo(i, taskName, sizeof(taskName), totalStack)) continue;
        // An exited task's stack is freed: there is no watermark to read.
        uint32_t freeBytes = 0;
        if (!reg.stackFreeBytes(i, freeBytes)) {
            snprintf(buf, sizeof(buf),
                "<tr><td class='label mono'>%s</td><td>exited</td></tr>\n", taskName);
            server.sendContent(buf);
            continue;
        }
        snprintf(buf, sizeof(buf),
            "<tr><td class='label mono'>%s</td>"
            "<td>stack&nbsp;hwm&nbsp;%u&nbsp;/&nbsp;%u&nbsp;B</td></tr>\n",
            taskName, freeBytes, totalStack);
        server.sendContent(buf);
    }
}

// ── /status ───────────────────────────────────────────────────────────────────

void handle_status()
{
    // Device diagnostics (network identity, task list, stack watermarks) are
    // behind the same auth as /api/status and /api/history.
    if (!is_authenticated()) return;

    char uptime[32], heap[24], rssiStr[20];
    getStatusFields(uptime, sizeof(uptime), heap, sizeof(heap), rssiStr, sizeof(rssiStr));

    sendPageHead("Status");
    sendPageNav("/status");
    server.sendContent_P(PSTR("<h2>Device status</h2><table>"
                               "<tr><th colspan='2'>&#127760; Network</th></tr>"));
    sendRow("IP address",  WiFi.localIP().toString().c_str());
    sendRow("Hostname",    WiFi.getHostname());
    sendRow("SSID",        WiFi.SSID().c_str());
    server.sendContent_P(PSTR("<tr><td class='label'>Signal</td><td id='rssi'>"));
    server.sendContent(rssiStr);
    server.sendContent_P(PSTR("</td></tr>\n"));
    sendRow("MAC address", WiFi.macAddress().c_str());
    server.sendContent_P(PSTR("<tr><th colspan='2'>&#9881;&#65039; System</th></tr>"));
    {
        char fw[64];
        snprintf(fw, sizeof(fw), APP_VERSION " &bull; built %s %s", BUILD_DATE, BUILD_TIME);
        sendRowHtml("Firmware", fw);
    }
    server.sendContent_P(PSTR("<tr><td class='label'>Uptime</td><td id='uptime'>"));
    server.sendContent(uptime);
    server.sendContent_P(PSTR("</td></tr>\n<tr><td class='label'>Free heap</td><td id='heap'>"));
    server.sendContent(heap);
    server.sendContent_P(PSTR("</td></tr>\n"));
    sendRow("Chip",        ESP.getChipModel());

    auto rtSnap = RuntimeStore::getInstance().snapshot();
    if (!rtSnap.empty())
    {
        server.sendContent_P(PSTR("<tr><th colspan='2'>&#9889;&#65039; Runtime values</th></tr>"));
        for (const auto& kv : rtSnap) {
            server.sendContent_P(PSTR("<tr><td class='label'>"));
            sendEscaped(kv.first);
            server.sendContent_P(PSTR("</td><td id='rt-"));
            sendEscaped(kv.first);
            server.sendContent_P(PSTR("'>"));
            sendEscaped(kv.second);
            server.sendContent_P(PSTR("</td></tr>\n"));
        }
    }

    sendTasksSection();

    server.sendContent_P(PSTR("</table>"
                               "<script>"
                               "function startPolling(e,t,o){let l=t,n=async function(){try{let s=await fetch(e);if(!s.ok)throw new Error(s.status);o(await s.json()),l=t}catch(e){l=Math.min(1.5*l,3e4)}setTimeout(n,l)};n()}"
                               "startPolling('/api/status',2000,function(d){"
                               "document.getElementById('uptime').textContent=d.uptime;"
                               "document.getElementById('heap').textContent=d.heap;"
                               "document.getElementById('rssi').textContent=d.rssi;"
                               "});"
                               "startPolling('/api/runtime',2000,function(d){"
                               "for(let k in d.entries){let e=document.getElementById('rt-'+k);e&&(e.textContent=d.entries[k])}"
                               "});"
                               "</script>"));
    sendPageFoot();
}

// ── /log ──────────────────────────────────────────────────────────────────────

void handle_log()
{
    if (!is_authenticated()) return;

    char seqAttr[32];
    snprintf(seqAttr, sizeof(seqAttr), "%u", getLogSeq());

    sendPageHead("Log", "");
    sendPageNav("/log");
    server.sendContent_P(PSTR("<h2>Log <small style='font-weight:400;color:#94a3b8'>"
                               "(newest first, last 40 entries, live)</small></h2>"
                               "<table><tr><th>Timestamp</th><th>Tag</th><th>Message</th></tr>"
                               "<tbody id='log-body' data-seq='"));
    server.sendContent(seqAttr);
    server.sendContent_P(PSTR("'>\n"));

    // Render from a snapshot: other tasks push_back()/pop_front() on the shared
    // deque while this page streams, which invalidates iterators and frees the
    // entries an unlocked walk would still point at.
    std::vector<LogEntry> history;
    history.reserve(40);
    copyLogHistory(history, 40);
    for (const auto& entry : history)
    {
        // A stalled client can hold each sendContent() for seconds: beat
        // between rows so the supervisor does not reboot mid-page.
        task_heartbeat();
        const String& line = entry.line;
        int tagOpen  = line.indexOf('[');
        int tagClose = line.indexOf(']');

        if (tagOpen > 0 && tagClose > tagOpen)
        {
            server.sendContent_P(PSTR("<tr><td class='mono' style='white-space:nowrap'>"));
            sendEscaped(line.substring(0, tagOpen - 1));
            server.sendContent_P(PSTR("</td><td><span class='tag tag-info'>"));
            sendEscaped(line.substring(tagOpen + 1, tagClose));
            server.sendContent_P(PSTR("</span></td><td class='mono'>"));
            sendEscaped(line.substring(tagClose + 2));
            server.sendContent_P(PSTR("</td></tr>\n"));
        }
        else
        {
            server.sendContent_P(PSTR("<tr><td colspan='3' class='mono'>"));
            sendEscaped(line);
            server.sendContent_P(PSTR("</td></tr>\n"));
        }
    }

    server.sendContent_P(PSTR("</tbody></table>"
        "<script>"
        "setInterval(function(){"
          "var tb=document.getElementById('log-body');"
          "if(!tb)return;"
          "var since=tb.dataset.seq||0;"
          "fetch('/log/entries?since='+since,{credentials:'include'})"
          ".then(function(r){return r.ok?r.json():null;})"
          ".then(function(d){"
            "if(!d)return;"
            "if(d.seq)tb.dataset.seq=d.seq;"
            "if(!d.entries||!d.entries.length)return;"
            "d.entries.forEach(function(e){"
              "var tr=document.createElement('tr');"
              "var t=tr.insertCell();t.className='mono';t.style.whiteSpace='nowrap';t.textContent=e.ts;"
              "var g=tr.insertCell();var sp=document.createElement('span');sp.className='tag tag-info';sp.textContent=e.tag;g.appendChild(sp);"
              "var m=tr.insertCell();m.className='mono';m.textContent=e.msg;"
              "tb.insertBefore(tr,tb.firstChild);"
            "});"
            "while(tb.rows.length>40)tb.lastElementChild.remove();"
          "});"
        "},5000);"
        "</script>"));
    sendPageFoot();
}

// ── /log/entries ──────────────────────────────────────────────────────────────

// Append a JSON-escaped version of 's' into buf[cap], advancing pos.
// Valid UTF-8 multi-byte sequences are passed through unchanged (legal in JSON/UTF-8).
// Lone high bytes that are not valid UTF-8 lead bytes are escaped as \u00XX.
// Stops writing (but keeps pos accurate) if buffer is nearly full.
static void jsonAppendEscaped(char* buf, size_t cap, size_t& pos, const String& s)
{
    unsigned i = 0;
    while (i < s.length()) {
        if (pos + 7 >= cap) return;
        unsigned char c = (unsigned char)s[i];

        if (c < 0x80) {
            // ASCII
            if      (c == '"')  { buf[pos++] = '\\'; buf[pos++] = '"';  }
            else if (c == '\\') { buf[pos++] = '\\'; buf[pos++] = '\\'; }
            else if (c == '\n') { buf[pos++] = '\\'; buf[pos++] = 'n';  }
            else if (c == '\r') { buf[pos++] = '\\'; buf[pos++] = 'r';  }
            else if (c == '\t') { buf[pos++] = '\\'; buf[pos++] = 't';  }
            else if (c < 0x20)  { pos += snprintf(buf + pos, cap - pos, "\\u%04x", c); }
            else                  buf[pos++] = (char)c;
            ++i;
        } else {
            // Determine expected UTF-8 sequence length from lead byte
            int seqLen = 0;
            if      ((c & 0xE0) == 0xC0) seqLen = 2;
            else if ((c & 0xF0) == 0xE0) seqLen = 3;
            else if ((c & 0xF8) == 0xF0) seqLen = 4;

            // Validate all continuation bytes
            bool valid = (seqLen >= 2);
            for (int j = 1; j < seqLen && valid; ++j) {
                if (i + j >= s.length() || ((unsigned char)s[i + j] & 0xC0) != 0x80)
                    valid = false;
            }

            if (valid && pos + seqLen < cap) {
                for (int j = 0; j < seqLen; ++j) buf[pos++] = s[i + j];
                i += seqLen;
            } else {
                // Invalid or truncated sequence — escape the lone byte
                pos += snprintf(buf + pos, cap - pos, "\\u%04x", c);
                ++i;
            }
        }
    }
}

// GET /log/entries[?since=<seq>] — returns JSON {"seq":N,"entries":[{"ts":"...","tag":"...","msg":"..."},...]}
// Newest entry first (matches the initial HTML render order).
// When ?since=N is given, only entries with seq > N are returned (delta polling).
// Streams one entry at a time so there is no fixed buffer size limit.
static void handle_log_entries()
{
    if (!is_authenticated()) return;

    uint32_t since = 0;
    if (server.hasArg("since"))
        since = (uint32_t)server.arg("since").toInt();

    // Copy relevant entries under mutex so the HTTP task sees updates from other cores.
    std::vector<LogEntry> entries;
    uint32_t currentSeq = copyLogEntriesSince(since, entries);

    server.sendHeader("Cache-Control", "no-store");
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "application/json", "");

    char seqBuf[32];
    snprintf(seqBuf, sizeof(seqBuf), "{\"seq\":%u,\"entries\":[", currentSeq);
    server.sendContent(seqBuf);

    char entryBuf[600]; // sized for worst-case single entry (see comment in jsonAppendEscaped)
    bool first = true;

    for (const auto& entry : entries) {
        const String& line = entry.line;
        int tagOpen  = line.indexOf('[');
        int tagClose = line.indexOf(']');

        size_t pos = 0;
        if (!first) entryBuf[pos++] = ',';
        first = false;

        pos += snprintf(entryBuf + pos, sizeof(entryBuf) - pos, "{\"ts\":\"");
        if (tagOpen > 1)
            jsonAppendEscaped(entryBuf, sizeof(entryBuf), pos,
                              line.substring(0, tagOpen - 1));
        pos += snprintf(entryBuf + pos, sizeof(entryBuf) - pos, "\",\"tag\":\"");
        if (tagOpen >= 0 && tagClose > tagOpen)
            jsonAppendEscaped(entryBuf, sizeof(entryBuf), pos,
                              line.substring(tagOpen + 1, tagClose));
        pos += snprintf(entryBuf + pos, sizeof(entryBuf) - pos, "\",\"msg\":\"");
        if (tagClose >= 0)
            jsonAppendEscaped(entryBuf, sizeof(entryBuf), pos,
                              line.substring(tagClose + 2));
        pos += snprintf(entryBuf + pos, sizeof(entryBuf) - pos, "\"}");

        server.sendContent(entryBuf);
    }

    server.sendContent("]}");
}

// ── /edit ─────────────────────────────────────────────────────────────────────

static const char* FILENAME = "/config.txt";

void handle_file_edit()
{
    if (!is_authenticated()) return;

    if (server.method() == HTTP_GET)
    {
        sendPageHead("Config editor");
        sendPageNav("/edit");
        sendDeprecationBanner();
        server.sendContent_P(PSTR("<h2>Config editor <small style='font-weight:400;color:#94a3b8'>"
                                   "/config.txt</small></h2>"
                                   "<form method='POST' action='/edit'>"
                                   "<textarea id='cfg' name='content' rows='22' spellcheck='false'>"));
        File file = LittleFS.open(FILENAME, "r");
        if (file) {
            char buf[256];
            while (file.available()) {
                // A slow client can block each sendContent() for seconds: beat
                // between chunks so the supervisor does not reboot mid-page.
                task_heartbeat();
                int n = file.readBytes(buf, sizeof(buf));
                // Escape: a "</textarea>" in a value must not break out of
                // the editor (config values can come from MQTT / messages).
                String esc;
                esc.reserve(n + 16);
                for (int i = 0; i < n; i++) {
                    switch (buf[i]) {
                        case '&': esc += "&amp;";  break;
                        case '<': esc += "&lt;";   break;
                        case '>': esc += "&gt;";   break;
                        default:  esc += buf[i];   break;
                    }
                }
                if (esc.length()) server.sendContent(esc);
            }
            file.close();
        }
        server.sendContent_P(PSTR("</textarea>"
                                   "<div class='actions'>"
                                   "<button class='btn btn-primary' type='submit'>&#128190; Save &amp; reload</button>"
                                   "<a class='btn btn-light' href='/config/download'>&#11015; Download backup</a>"
                                   "<label class='btn btn-light'>&#11014; Load from file"
                                   "<input type='file' id='cfgFile' accept='.txt,text/plain' hidden></label>"
                                   "<span id='cfgMsg' style='color:#64748b;font-size:.85rem'>Changes take effect immediately.</span>"
                                   "</div></form>"
                                   "<p style='color:#64748b;font-size:.85rem'>The backup is the whole "
                                   "<code>/config.txt</code>, passwords and API keys included: keep it private. "
                                   "Loading a file only fills the editor; review it, then Save.</p>"
                                   // Restore: read the chosen file into the editor (nothing is sent until Save).
                                   "<script>"
                                   "document.getElementById('cfgFile').onchange=function(){"
                                   "var f=this.files[0];if(!f)return;"
                                   "var m=document.getElementById('cfgMsg');"
                                   "if(f.size>24576){m.textContent='File too large (max 24 KB).';this.value='';return;}"
                                   "var r=new FileReader();"
                                   "r.onload=function(){document.getElementById('cfg').value=r.result;"
                                   "m.textContent='Loaded '+f.name+' - review it, then Save & reload.';};"
                                   "r.readAsText(f);this.value='';};"
                                   "</script>"));
        sendPageFoot();
        return;
    }

    if (server.method() == HTTP_POST)
    {
        // Judge size by the real Content-Length: on the device a large body
        // may not be parsed at all, leaving "content" empty or missing, so its
        // parsed length can't be trusted (urlencoding can triple the size).
        if (bodyTooLarge((size_t)server.clientContentLength(), kMaxConfigBody * 3 + 64) ||
            bodyTooLarge(server.arg("content").length(), kMaxConfigBody))
        {
            server.send(413, "text/plain", "Config too large");
            return;
        }
        // The device's WebServer may not parse a large body at all, leaving
        // "content" missing or empty: report that as too large, not as 400.
        const bool contentEmpty = !server.hasArg("content") || server.arg("content").length() == 0;
        if (contentEmpty && bodyTooLarge((size_t)server.clientContentLength(), kMaxConfigBody))
        {
            server.send(413, "text/plain", "Config too large");
            return;
        }
        if (!server.hasArg("content")) { server.send(400, "text/plain", "Bad Request"); return; }
        // An empty config is never valid, and writing one would erase every
        // setting (Wi-Fi credentials included) on flash and, via the reload,
        // in memory. Refuse it and keep the current file.
        if (server.arg("content").length() == 0)
        {
            logPrintf("WEB", "/edit refused an empty config; nothing changed");
            server.send(400, "text/plain", "Empty config refused");
            return;
        }

        // One API, one lock: the whole-file replace goes through DataStore so a
        // concurrent save (Wi-Fi, actions, MQTT) cannot interleave into the
        // same temp file, and the reload reports its real result below.
        const std::string configText = server.arg("content").c_str();
        bool reloaded = false;
        if (!DataStore::getInstance().replace_config(FILENAME, configText, &reloaded))
        {
            logPrintf("WEB", "/edit could not replace the config file; previous config kept");
            server.send(500, "text/plain", "Save failed; config unchanged");
            return;
        }
        logPrintf("WEB", "config saved via /edit%s", reloaded ? " and reloaded" : " but reload failed");

        sendPageHead("Config editor");
        sendPageNav("/edit");
        sendDeprecationBanner();
        if (reloaded)
            server.sendContent_P(PSTR("<h2>Config editor</h2><div class='card'>"
                                      "<p style='color:#15803d;font-weight:500'>&#10003; Saved and reloaded.</p>"));
        else
            server.sendContent_P(PSTR("<h2>Config editor</h2><div class='card'>"
                                      "<p style='color:#b45309;font-weight:500'>&#9888; Saved, but the "
                                      "reload failed &mdash; the device still runs the previous settings.</p>"));
        server.sendContent_P(PSTR("<div class='actions'>"
                                  "<a class='btn btn-primary' href='/edit'>&#8592; Back to editor</a>"
                                  "</div></div>"));
        sendPageFoot();
        return;
    }

    server.send(405, "text/plain", "Method Not Allowed");
}

// ── /config/download ──────────────────────────────────────────────────────────
// The raw /config.txt as a file download (backup). Same auth as /edit, which
// shows the same content; secrets are included so a restore is complete.

void handle_config_download()
{
    if (!is_authenticated()) return;

    File file = LittleFS.open(FILENAME, "r");
    if (!file) {
        server.send(404, "text/plain", "No /config.txt on the device yet (all settings are defaults)");
        return;
    }
    const std::string name = configBackupFilename(
        DataStore::getInstance().get_value("hostname", "infoclock32"), time(nullptr), wall_time_valid());
    server.sendHeader("Content-Disposition", String("attachment; filename=\"") + name.c_str() + "\"");
    server.sendHeader("Cache-Control", "no-store");
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "text/plain; charset=utf-8", "");
    char buf[512];
    while (file.available()) {
        const int n = file.readBytes(buf, sizeof(buf));
        if (n <= 0) break;
        server.sendContent(buf, n);
    }
    file.close();
    logPrintf("WEB", "config downloaded as %s", name.c_str());
}

// ── /reboot ───────────────────────────────────────────────────────────────────

void handle_reboot()
{
    if (!is_authenticated()) return;

    sendPageHead("Rebooting");
    sendPageNav("/");
    server.sendContent_P(PSTR("<h2>Rebooting&hellip;</h2><div class='card'>"
                               "<p>The device is restarting. "
                               "<a href='/status'>Reload status</a> in a few seconds.</p>"
                               "</div>"));
    sendPageFoot();

    vTaskDelay(200 / portTICK_PERIOD_MS);
    reboot_with_message();
}

// ── /api/status ───────────────────────────────────────────────────────────────

// ── /api/history ──────────────────────────────────────────────────────────────
// 24 h of sensor samples for the dashboard chart:
// {"now":<epoch>,"step":<s>,"t":[...],"temp":[...],"rh":[...],"hpa":[...],"co2":[...]}
// (null where a sample lacks the value). The ring is copied to a temporary
// buffer first (~3.4 KB), so every series has the same length and the sensor
// task never waits on a slow client.
void handle_api_history()
{
    if (!is_authenticated()) {
        server.send(401, "application/json", "{\"error\":\"unauthorized\"}");
        return;
    }
    HistorySample* snap = (HistorySample*)malloc(sizeof(HistorySample) * SensorHistory::kCapacity);
    if (!snap) {
        server.send(503, "application/json", "{\"error\":\"low memory\"}");
        return;
    }
    const size_t n = SensorHistoryStore::getInstance().snapshot(snap, SensorHistory::kCapacity);

    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "application/json", "");
    char buf[320];
    int len = snprintf(buf, sizeof(buf), "{\"now\":%lu,\"step\":%lu",
                       (unsigned long)time(nullptr), (unsigned long)history_step_s());
    server.sendContent(buf, len);

    static const char* const kSeries[] = {"t", "temp", "rh", "hpa", "co2"};
    for (int f = -1; f < 4; f++) {
        len = snprintf(buf, sizeof(buf), ",\"%s\":[", kSeries[f + 1]);
        for (size_t i = 0; i < n; i++) {
            if (len > (int)sizeof(buf) - 24) { server.sendContent(buf, len); len = 0; }
            if (i) buf[len++] = ',';
            if (f < 0)
                len += snprintf(buf + len, sizeof(buf) - len, "%lu", (unsigned long)snap[i].t);
            else
                len += history_value_json(snap[i], f, buf + len, sizeof(buf) - len);
        }
        buf[len++] = ']';
        server.sendContent(buf, len);
    }
    server.sendContent("}");
    free(snap);
}

void handle_api_status()
{
    if (!is_authenticated()) {
        server.send(401, "application/json", "{\"error\":\"unauthorized\"}");
        return;
    }

    char uptime[32], heap[24], rssi[20];
    getStatusFields(uptime, sizeof(uptime), heap, sizeof(heap), rssi, sizeof(rssi));

    std::string mqttServer = DataStore::getInstance().get_value("mqtt_server", "");
    bool mqttConnected = !mqttServer.empty() && mqtt_is_connected();

    auto& rmd = ResourceManager<LMDS>::getInstance();
    const char* holderName = rmd.getCurrentHolder();
    uint32_t lastFh = rmd.getLastForceHandoverMs();
    uint32_t fhAgeS = lastFh ? (millis() - lastFh) / 1000 : 0;

    // The SSID is chosen by whoever runs the access point and the hostname is
    // editable in config.txt: both can contain a quote or a backslash, which
    // would break the JSON the Home and Status pages poll every 2 s.
    const std::string ssidJson   = ha_discovery::json_escape(WiFi.SSID().c_str());
    const std::string hostJson   = ha_discovery::json_escape(WiFi.getHostname());
    const std::string holderJson = ha_discovery::json_escape(holderName ? holderName : "");

    char json[1024];
    snprintf(json, sizeof(json),
        "{\"uptime\":\"%s\",\"heap\":\"%s\",\"rssi\":\"%s\","
        "\"ip\":\"%s\",\"hostname\":\"%s\",\"ssid\":\"%s\","
        "\"mqtt\":%s,\"firmware\":\"" APP_VERSION "\",\"chip\":\"%s\","
        "\"display\":{\"holder\":\"%s\",\"fastq\":%u,\"normq\":%u,"
        "\"drops\":%lu,\"force\":%lu,\"force_age_s\":%lu}}",
        uptime, heap, rssi,
        WiFi.localIP().toString().c_str(),
        hostJson.c_str(),
        ssidJson.c_str(),
        mqttConnected ? "true" : "false",
        ESP.getChipModel(),
        holderJson.c_str(),
        (unsigned)rmd.getQueueDepth(true),
        (unsigned)rmd.getQueueDepth(false),
        (unsigned long)rmd.getDropCount(),
        (unsigned long)rmd.getForceHandoverCount(),
        (unsigned long)fhAgeS);

    server.send(200, "application/json", json);
}

// ── /api/runtime ──────────────────────────────────────────────────────────────

void handle_api_runtime()
{
    if (!is_authenticated()) {
        server.send(401, "application/json", "{\"error\":\"unauthorized\"}");
        return;
    }

    auto rtSnap = RuntimeStore::getInstance().snapshot();

    // Built as a std::string with JSON escaping: values come from remote
    // sources (weather description, MQTT) and may contain quotes or be long.
    std::string json = "{\"entries\":{";
    bool first = true;
    for (const auto& kv : rtSnap) {
        if (!first) json += ',';
        first = false;
        json += '"' + ha_discovery::json_escape(kv.first) + "\":\"" +
                ha_discovery::json_escape(kv.second) + '"';
    }
    json += "}}";

    server.send(200, "application/json", json.c_str());
}

// ── /metrics (Prometheus scrape format, unauthenticated like / and /status) ───

// Metric names claimed by the fixed system metrics below; a RuntimeStore key
// mapping to one of these is skipped so HELP/TYPE lines never collide.
static bool metrics_name_reserved(const std::string& name)
{
    static const char* kReserved[] = {
        "build_info", "uptime_seconds", "heap_free_bytes", "heap_min_free_bytes",
        "heap_largest_block_bytes",
        "wifi_rssi_dbm", "mqtt_connected", "display_drops_total",
        "display_force_handovers_total", "display_queue_depth"
    };
    for (const char* r : kReserved)
        if (name == r) return true;
    return false;
}

void handle_metrics()
{
    auto& rmd = ResourceManager<LMDS>::getInstance();

    std::string out;
    out.reserve(1536);
    // The fixed system block below is ~1.2 KB of HELP/TYPE text; a 192-byte
    // buffer silently cut /metrics off after the first few lines.
    char sys[2048];
    char line[192];

    snprintf(sys, sizeof(sys),
             "# HELP infoclock_build_info Firmware build metadata.\n"
             "# TYPE infoclock_build_info gauge\n"
             "infoclock_build_info{version=\"" APP_VERSION "\",chip=\"%s\"} 1\n"
             "# HELP infoclock_uptime_seconds Seconds since boot.\n"
             "# TYPE infoclock_uptime_seconds counter\n"
             "infoclock_uptime_seconds %llu\n"
             "# HELP infoclock_heap_free_bytes Currently free heap.\n"
             "# TYPE infoclock_heap_free_bytes gauge\n"
             "infoclock_heap_free_bytes %u\n"
             "# HELP infoclock_heap_min_free_bytes Lowest free heap seen since boot.\n"
             "# TYPE infoclock_heap_min_free_bytes gauge\n"
             "infoclock_heap_min_free_bytes %u\n"
             "# HELP infoclock_heap_largest_block_bytes Largest free heap block (a TLS handshake needs one big block).\n"
             "# TYPE infoclock_heap_largest_block_bytes gauge\n"
             "infoclock_heap_largest_block_bytes %u\n"
             "# HELP infoclock_wifi_rssi_dbm WiFi signal strength.\n"
             "# TYPE infoclock_wifi_rssi_dbm gauge\n"
             "infoclock_wifi_rssi_dbm %d\n"
             "# HELP infoclock_display_drops_total Display acquire attempts refused (queue or pending table full).\n"
             "# TYPE infoclock_display_drops_total counter\n"
             "infoclock_display_drops_total %lu\n"
             "# HELP infoclock_display_force_handovers_total Display taken away from a wedged holder.\n"
             "# TYPE infoclock_display_force_handovers_total counter\n"
             "infoclock_display_force_handovers_total %lu\n"
             "# HELP infoclock_display_queue_depth Display requests waiting per lane.\n"
             "# TYPE infoclock_display_queue_depth gauge\n"
             "infoclock_display_queue_depth{lane=\"fast\"} %u\n"
             "infoclock_display_queue_depth{lane=\"normal\"} %u\n",
             ESP.getChipModel(),
             (unsigned long long)(esp_timer_get_time() / 1000000ULL),
             (unsigned)esp_get_free_heap_size(),
             (unsigned)esp_get_minimum_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             WiFi.RSSI(),
             (unsigned long)rmd.getDropCount(),
             (unsigned long)rmd.getForceHandoverCount(),
             (unsigned)rmd.getQueueDepth(true),
             (unsigned)rmd.getQueueDepth(false));
    out += sys;

    std::string mqttServer = DataStore::getInstance().get_value("mqtt_server", "");
    if (!mqttServer.empty())
        out += std::string("# HELP infoclock_mqtt_connected MQTT broker connectivity.\n"
                           "# TYPE infoclock_mqtt_connected gauge\n"
                           "infoclock_mqtt_connected ") +
               (mqtt_is_connected() ? "1\n" : "0\n");

    // Passthrough: every RuntimeStore entry whose value parses as a number is
    // published as infoclock_<key>. Values are strings ("22.5°C", "1013", "+0.85"),
    // so the parser accepts an optional trailing "°C" unit before failing a key.
    auto snap = RuntimeStore::getInstance().snapshot();
    for (const auto& kv : snap)
    {
        const char* p   = kv.second.c_str();
        char*       end = nullptr;
        double      v   = strtod(p, &end);
        if (end == p) continue;
        while (*end == ' ' || *end == '\t') ++end;
        if (*end != '\0' && std::strcmp(end, "\xc2\xb0" "C") != 0) continue;
        if (!std::isfinite(v)) continue;

        std::string name;
        name.reserve(kv.first.size());
        for (const char* k = kv.first.c_str(); *k; ++k)
            name += (std::isalnum((unsigned char)*k) || *k == '_') ? *k : '_';
        if (metrics_name_reserved(name)) continue;

        snprintf(line, sizeof(line), "%.6g", v);
        out += "# TYPE infoclock_" + name + " gauge\n"
               "infoclock_" + name + " " + line + "\n";
    }

    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/plain; version=0.0.4; charset=utf-8", out.c_str());
}

// ── /frame (diagnostic: what is on the matrix right now) ─────────────────────
// Reads the LMDS framebuffer via getPixel() — RAM only, no SPI traffic — so it
// is safe to call without holding the display. Plain-text ASCII art, one char
// per pixel ('#' lit). Useful for verifying custom faces remotely.

void handle_frame()
{
    if (!is_authenticated()) return;

    auto& display = ResourceManager<LMDS>::getInstance().getResourceRef();
    const int w = display.getSegments() * 8;
    std::string art;
    art.reserve(w * 9 + 32);
    for (int y = 0; y < 8; y++)
    {
        for (int x = 0; x < w; x++)
            art += display.getPixel(x, y) ? '#' : '.';
        art += '\n';
    }
    server.send(200, "text/plain", art.c_str());
}

#ifdef INFOCLOCK_TEST_HOOKS
// ── /debug/https (test builds only) ─────────────────────────────────────────
// GET /debug/https?url=https://...&verify=0|1 fetches the URL with
// HttpUtils::httpGet, temporarily overriding tls_verify (in memory only), and
// reports the result. Used to check certificate verification on hardware
// (e.g. against badssl.com). Compiled only with -DINFOCLOCK_TEST_HOOKS.
#include <http_utils.hpp>

static void handle_debug_https()
{
    if (!is_authenticated()) return;
    String url = server.arg("url");
    if (!url.startsWith("https://")) { server.send(400, "text/plain", "url must start with https://"); return; }

    auto& ds = DataStore::getInstance();
    const bool had = ds.has_key("tls_verify");
    const std::string prev = ds.get_value("tls_verify", "");
    if (server.hasArg("verify"))
        ds.set_value("tls_verify", server.arg("verify") == "1" ? "1" : "0");
    const std::string mode = ds.get_value("tls_verify", "0");

    String body;
    const uint32_t t0 = millis();
    const int code = HttpUtils::httpGet(url, body, true);
    const uint32_t ms = millis() - t0;

    if (had) ds.set_value("tls_verify", prev); else ds.remove_value("tls_verify");

    char line[160];
    snprintf(line, sizeof(line), "tls_verify=%s code=%d bytes=%u ms=%lu\n",
             mode.c_str(), code, (unsigned)body.length(), (unsigned long)ms);
    logPrintf("DBG", "https %s -> %s", url.c_str(), line);
    server.send(200, "text/plain", line);
}
#endif

// ── Server task / routing ─────────────────────────────────────────────────────

void web_server_task(void* pvParameters)
{
    registerTask("WebServer", 10240, 180000);
    server.on("/push",               handle_push);
    server.on("/",          handle_home);
    server.on("/style.css", HTTP_GET, handle_style_css);
    server.on("/status",    HTTP_GET, handle_status);
    server.on("/edit",               handle_file_edit);
    server.on("/config/download", HTTP_GET, handle_config_download);
    server.on("/reboot",  HTTP_POST, handle_reboot);
    server.on("/log",         HTTP_GET,  handle_log);
    server.on("/log/entries", HTTP_GET,  handle_log_entries);
    server.on("/api/status",  HTTP_GET, handle_api_status);
    server.on("/api/runtime", HTTP_GET, handle_api_runtime);
    server.on("/api/history", HTTP_GET, handle_api_history);
    server.on("/metrics",     HTTP_GET, handle_metrics);
    server.on("/frame",       HTTP_GET, handle_frame);
#ifdef INFOCLOCK_TEST_HOOKS
    server.on("/debug/https", HTTP_GET, handle_debug_https);
#endif
    server.on("/actions",            handle_actions);
    server.on("/messages",           handle_messages);
    server.on("/s",                  handle_status_page);
    server.on("/status/set",         handle_status_set);
    server.on("/status/cancel",      handle_status_cancel);
    server.on("/status/info", HTTP_GET, handle_status_info);
    server.on("/update",  HTTP_GET,  handle_update_get);
    server.on("/update",  HTTP_POST, handle_update_post, handle_update_upload);
    server.on("/wifi",    HTTP_GET,  handle_wifi_get);
    server.on("/wifi",    HTTP_POST, handle_wifi_post);
    server.on("/forget_wifi", HTTP_POST, handle_forget_wifi);
    // Authorization is always collected; Origin/Referer feed the CSRF check,
    // Content-Type lets /update tell a real upload from a bare POST.
    // Must precede begin(), which only installs the default list when empty.
    static const char* kHeaders[] = { "Origin", "Referer", "Content-Type" };
    server.collectHeaders(kHeaders, 3);
    server.begin();

    while (true)
    {
        task_heartbeat();
        server.handleClient();
        vTaskDelay(2 / portTICK_PERIOD_MS);
    }
}
