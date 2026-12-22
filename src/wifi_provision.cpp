/*
 * wifi_provision.cpp - 热点 + 网页配网实现（多组 Wi-Fi）
 *
 * NVS(namespace "bpcwifi", key "list") 中保存多组凭据：
 *   每组一行 "ssid\tpass"，组间用 '\n' 分隔。
 * 开机/断线时扫描周围网络，按信号强度自动连接已知网络。
 */
#include "wifi_provision.h"
#include "portal_page.h"
#include "display_settings.h"
#include "config.h"

#include <WiFi.h>
#include <esp_wifi.h>
#include <atomic>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

/* --------------------------------------------------------------- 状态 ---- */
static ProvisionDisplayFn g_disp = nullptr;
static WebServer*  g_server = nullptr;
static DNSServer*  g_dns    = nullptr;
static bool        g_configured = false;
static String      g_newSsid;
static String      g_newPass;
static String      g_options;      /* 扫描得到的 <option> 列表 */

static void show(WifiScreen page, const char* detail, const char* footer)
{
    if (g_disp) g_disp(page, detail, footer);
}

/* --------------------------------------------------------------- 存储 ---- */
static const char* NVS_NS  = "bpcwifi";
static const char* NVS_KEY = "list";

#if defined(ESP_PLATFORM)
struct NvsLock {
    static SemaphoreHandle_t mutex() {
        static StaticSemaphore_t storage;
        static SemaphoreHandle_t handle = xSemaphoreCreateMutexStatic(&storage);
        return handle;
    }
    NvsLock() { xSemaphoreTake(mutex(), portMAX_DELAY); }
    ~NvsLock() { xSemaphoreGive(mutex()); }
};
#else
struct NvsLock {};
#endif

static bool hasControlChars(const String& s)
{
    for (size_t i = 0; i < s.length(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) return true;
    }
    return false;
}

static String loadRaw()
{
    Preferences p;
    p.begin(NVS_NS, true);
    String s = p.getString(NVS_KEY, "");
    if (s.isEmpty()) {
        /* 兼容旧的单组存储 */
        String o = p.getString("ssid", "");
        if (!o.isEmpty()) s = o + "\t" + p.getString("pass", "");
    }
    p.end();
    return s;
}

static bool saveRaw(const String& s)
{
    Preferences p;
    if (!p.begin(NVS_NS, false)) return false;
    // 空字符串的 putString 返回值无法区分成功与失败。最后一组删除后移除键。
    if (s.isEmpty()) {
        bool ok = (!p.isKey("ssid") || p.remove("ssid")) &&
                  (!p.isKey("pass") || p.remove("pass")) &&
                  (!p.isKey(NVS_KEY) || p.remove(NVS_KEY));
        p.end();
        return ok;
    }
    if (p.putString(NVS_KEY, s) != s.length()) {
        p.end();
        return false;
    }
    p.remove("ssid");
    p.remove("pass");
    p.end();
    return true;
}

static int loadListUnlocked(String ssids[], String passes[], int maxN)
{
    String raw = loadRaw();
    int n = 0, pos = 0;
    while (pos < (int)raw.length() && n < maxN) {
        int nl = raw.indexOf('\n', pos);
        String line = (nl < 0) ? raw.substring(pos) : raw.substring(pos, nl);
        pos = (nl < 0) ? raw.length() : nl + 1;
        if (line.isEmpty()) continue;
        int tab = line.indexOf('\t');
        String s = (tab < 0) ? line : line.substring(0, tab);
        String p = (tab < 0) ? String("") : line.substring(tab + 1);
        s.trim();
        if (s.isEmpty()) continue;
        ssids[n] = s;
        if (passes) passes[n] = p;
        ++n;
    }
    return n;
}

int wifiProvisionLoadList(String ssids[], String passes[], int maxN)
{
    NvsLock lock;
    return loadListUnlocked(ssids, passes, maxN);
}

int wifiProvisionLoadSsids(String ssids[], int maxN)
{
    NvsLock lock;
    return loadListUnlocked(ssids, nullptr, maxN);
}

int wifiProvisionCount()
{
    String ss[WIFI_MAX_NETS];
    return wifiProvisionLoadSsids(ss, WIFI_MAX_NETS);
}

bool wifiProvisionHasRoom(const String& ssid)
{
    String ss[WIFI_MAX_NETS];
    int n = wifiProvisionLoadSsids(ss, WIFI_MAX_NETS);
    for (int i = 0; i < n; ++i) if (ss[i] == ssid) return true;
    return n < WIFI_MAX_NETS;
}

WifiSaveResult wifiProvisionSave(const String& ssid, const String& pass)
{
    String clean = ssid;
    clean.trim();
    if (clean.isEmpty() || clean.length() > 32 || pass.length() > 64 ||
        hasControlChars(clean) || hasControlChars(pass)) {
        return WifiSaveResult::Invalid;
    }

    NvsLock lock;
    String ss[WIFI_MAX_NETS], pp[WIFI_MAX_NETS];
    int n = loadListUnlocked(ss, pp, WIFI_MAX_NETS);

    int idx = -1;
    for (int i = 0; i < n; ++i) if (ss[i] == clean) { idx = i; break; }

    const bool updated = idx >= 0;
    if (!updated) {
        if (n >= WIFI_MAX_NETS) return WifiSaveResult::Full;
        idx = n++;
    }
    ss[idx] = clean;
    pp[idx] = pass;

    String raw;
    for (int i = 0; i < n; ++i) {
        if (i) raw += '\n';
        raw += ss[i];
        raw += '\t';
        raw += pp[i];
    }
    if (!saveRaw(raw)) return WifiSaveResult::Failed;
    Serial.printf("WiFi %s (%d): %s\n", updated ? "updated" : "saved", n, clean.c_str());
    return updated ? WifiSaveResult::Updated : WifiSaveResult::Added;
}

bool wifiProvisionAdd(const String& ssid, const String& pass)
{
    WifiSaveResult r = wifiProvisionSave(ssid, pass);
    return r == WifiSaveResult::Added || r == WifiSaveResult::Updated;
}

bool wifiProvisionSkipBuiltin()
{
    NvsLock lock;
    Preferences p;
    if (!p.begin(NVS_NS, true)) return false;
    bool skip = p.getString("forgotBuiltin", "") == WIFI_SSID;
    p.end();
    return skip;
}

// 按名称查找，防止另一个页面删除网络后旧列表中的序号指向其他记录。
static bool forgetNetwork(const String& ssid)
{
    if (ssid.isEmpty()) return false;
    NvsLock lock;
    String raw = loadRaw();
    int start = 0;
    while (start < (int)raw.length()) {
        int end = raw.indexOf('\n', start);
        if (end < 0) end = raw.length();
        int tab = raw.indexOf('\t', start);
        if (tab < 0 || tab > end) tab = end;
        String name = raw.substring(start, tab);
        name.trim();
        if (name == ssid) {
            if (ssid == WIFI_SSID) {
                Preferences p;
                if (!p.begin(NVS_NS, false)) return false;
                bool ok = p.putString("forgotBuiltin", ssid) == ssid.length();
                p.end();
                if (!ok) return false;
            }
            if (end < (int)raw.length()) ++end;
            else if (start > 0) --start;
            raw.remove(start, end - start);
            return saveRaw(raw);
        }
        start = end + 1;
    }
    return false;
}

void wifiProvisionSetDisplay(ProvisionDisplayFn fn) { g_disp = fn; }

/* ------------------------------------------------------------- 连接 ------ */
static const char* disconnectReason(unsigned reason)
{
    switch (reason) {
        case WIFI_REASON_UNSPECIFIED: return "UNSPECIFIED";
        case WIFI_REASON_AUTH_EXPIRE: return "AUTH_EXPIRE";
        case WIFI_REASON_AUTH_LEAVE: return "AUTH_LEAVE";
        case 4: return "DISASSOC_DUE_TO_INACTIVITY"; // ASSOC_EXPIRE on older IDF
        case WIFI_REASON_ASSOC_LEAVE: return "ASSOC_LEAVE";
        case WIFI_REASON_ASSOC_TOOMANY: return "ASSOC_TOOMANY";
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: return "4WAY_HANDSHAKE_TIMEOUT";
        case WIFI_REASON_GROUP_KEY_UPDATE_TIMEOUT: return "GROUP_KEY_UPDATE_TIMEOUT";
        case WIFI_REASON_BEACON_TIMEOUT: return "BEACON_TIMEOUT";
        case WIFI_REASON_NO_AP_FOUND: return "NO_AP_FOUND";
        case WIFI_REASON_AUTH_FAIL: return "AUTH_FAIL";
        case WIFI_REASON_ASSOC_FAIL: return "ASSOC_FAIL";
        case WIFI_REASON_HANDSHAKE_TIMEOUT: return "HANDSHAKE_TIMEOUT";
        case WIFI_REASON_CONNECTION_FAIL: return "CONNECTION_FAIL";
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: return "NO_AP_FOUND_W_COMPATIBLE_SECURITY";
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: return "NO_AP_FOUND_IN_AUTHMODE_THRESHOLD";
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "NO_AP_FOUND_IN_RSSI_THRESHOLD";
        default: return "OTHER";
    }
}

// Wi-Fi 事件在独立任务中回调。只传递原因码，不在回调中操作 OLED。
static std::atomic<unsigned> lastReason{0};

static void showFailure(unsigned reason)
{
    const char* title = "TIMEOUT";
    switch (reason) {
        case WIFI_REASON_NO_AP_FOUND: title = "NO AP"; break;
        case WIFI_REASON_AUTH_EXPIRE: title = "AUTH T/O"; break;
        case WIFI_REASON_AUTH_FAIL: title = "AUTH FAIL"; break;
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT: title = "HANDSHAKE"; break;
        default: if (reason) title = "LINK ERROR"; break;
    }
    char code[16];
    snprintf(code, sizeof(code), "CODE %u", reason);
    show(WifiScreen::Failed, title, reason ? code : "NO RESPONSE");
}

void wifiProvisionInit()
{
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
        switch (event) {
            case ARDUINO_EVENT_WIFI_STA_CONNECTED:
                lastReason = 0;
                Serial.printf("[wifi] associated channel=%u, waiting for IP\n",
                              (unsigned)info.wifi_sta_connected.channel);
                break;
            case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: {
                unsigned reason = info.wifi_sta_disconnected.reason;
                // 本机主动结束尝试产生的离开事件不能覆盖实际失败原因。
                if (reason != WIFI_REASON_ASSOC_LEAVE && reason != 36) lastReason = reason;
                Serial.printf("[wifi] disconnected reason=%u (%s)\n",
                              reason, disconnectReason(reason));
                break;
            }
            case ARDUINO_EVENT_WIFI_STA_GOT_IP:
                Serial.println("[wifi] got IP");
                break;
            case ARDUINO_EVENT_WIFI_STA_LOST_IP:
                Serial.println("[wifi] lost IP");
                break;
            default: break;
        }
    });
}

bool wifiProvisionStart(const String& ssid, const String& pass)
{
    if (!WiFi.mode(WIFI_STA)) {
        Serial.println("[wifi] STA mode failed");
        return false;
    }
    WiFi.setSleep(false);
    // 即使还没关联，驱动也可能正在连接。先取消上一次尝试，再设置新凭据。
    esp_err_t err = esp_wifi_disconnect();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT) {
        Serial.printf("[wifi] disconnect error=0x%x (%s)\n", (unsigned)err, esp_err_to_name(err));
        return false;
    }
    lastReason = 0;
    wl_status_t status = WiFi.begin(ssid.c_str(), pass.c_str());
    Serial.printf("[wifi] begin status=%d\n", (int)status);
    return status != WL_CONNECT_FAILED;
}

bool wifiProvisionConnect(const String& ssid, const String& pass, uint32_t timeoutMs)
{
    Serial.printf("WiFi connect -> \"%s\"\n", ssid.c_str());

    if (!wifiProvisionStart(ssid, pass)) {
        show(WifiScreen::Failed, "WIFI INIT", "START ERROR");
        return false;
    }

    uint32_t start = millis();
    uint32_t lastDisp = 0;
    // 内置西文字库不能显示 UTF-8 网络名，避免在屏幕上显示乱码。
    bool printable = true;
    for (size_t i = 0; i < ssid.length(); ++i) {
        if (ssid[i] < 32 || ssid[i] > 126) printable = false;
    }

    while (millis() - start < timeoutMs) {
        if (WiFi.status() == WL_CONNECTED) {
            show(WifiScreen::Online, "ONLINE", WiFi.localIP().toString().c_str());
            Serial.printf("WiFi connected, IP = %s\n", WiFi.localIP().toString().c_str());
            return true;
        }
        if (!lastDisp || millis() - lastDisp >= 400) {
            lastDisp = millis();
            uint32_t elapsed = lastDisp - start;
            unsigned seconds = elapsed < timeoutMs ? (timeoutMs - elapsed + 999) / 1000 : 0;
            char countdown[16];
            snprintf(countdown, sizeof(countdown), "%us LEFT", seconds);
            show(WifiScreen::Connecting, printable ? ssid.c_str() : "WI-FI", countdown);
        }
        delay(50);
    }

    Serial.printf("[wifi] timeout after %lu ms, status=%d\n",
                  (unsigned long)timeoutMs, (int)WiFi.status());
    unsigned reason = lastReason.load();
    esp_wifi_disconnect();
    showFailure(reason);
    Serial.printf("WiFi connect to \"%s\" failed\n", ssid.c_str());
    return false;
}

/* 扫描周围网络，自动连接已知网络中信号最好的一组 */
bool wifiProvisionConnectAny(uint32_t perNetTimeoutMs, String& outSsid, String& outPass)
{
    String ss[WIFI_MAX_NETS], pp[WIFI_MAX_NETS];
    int n = wifiProvisionLoadList(ss, pp, WIFI_MAX_NETS);
    if (n <= 0) return false;

    WiFi.mode(WIFI_STA);
    delay(50);
    int found = WiFi.scanNetworks();

    int rssi[WIFI_MAX_NETS];
    for (int i = 0; i < n; ++i) rssi[i] = -1000;
    for (int j = 0; j < found; ++j) {
        String s = WiFi.SSID(j);
        int r = WiFi.RSSI(j);
        for (int i = 0; i < n; ++i) if (ss[i] == s && r > rssi[i]) rssi[i] = r;
    }
    WiFi.scanDelete();

    /* 已知网络中：范围内按信号从强到弱，范围外的排后面（可能是隐藏 SSID） */
    int order[WIFI_MAX_NETS];
    for (int i = 0; i < n; ++i) order[i] = i;
    for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b)
            if (rssi[order[b]] > rssi[order[a]]) { int t = order[a]; order[a] = order[b]; order[b] = t; }

    for (int k = 0; k < n; ++k) {
        int i = order[k];
        Serial.printf("try WiFi \"%s\" (rssi=%d)\n", ss[i].c_str(), rssi[i]);
        if (wifiProvisionConnect(ss[i], pp[i], perNetTimeoutMs)) {
            outSsid = ss[i];
            outPass = pp[i];
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------- 网页 ------ */
static void sendPage(int status, const String& html)
{
    g_server->sendHeader("Cache-Control", "no-store");
    g_server->send(status, "text/html; charset=utf-8", html);
}

static void handleRoot()
{
    String ss[WIFI_MAX_NETS], pp[WIFI_MAX_NETS];
    int n = wifiProvisionLoadList(ss, pp, WIFI_MAX_NETS);
    String h;
    h.reserve(sizeof(portal::head) + sizeof(portal::form) + sizeof(portal::controls)
              + g_options.length() + n * (sizeof(portal::network) + sizeof(portal::removeForm) + sizeof(portal::confirm) + 96) + 768);
    h += portal::head;
    h += portal::form;
    h += g_options;
    h += portal::controls;
    h += String(n);
    h += F(" / ");
    h += String(WIFI_MAX_NETS);
    h += F("</small></div>");
    if (n) {
        h += F("<ul>");
        for (int i = 0; i < n; ++i) {
            h += portal::network;
            String name = portal::htmlEscape(ss[i]);
            h += name;
            h += portal::removeForm;
            h += name;
            h += portal::confirm;
        }
        h += F("</ul>");
        if (n == WIFI_MAX_NETS) h += F("<p>列表已满。请先删除一个网络，或更新已有网络的密码。</p>");
    } else {
        h += F("<p>还没有保存的网络。</p>");
    }
    h += portal::end;
    sendPage(200, h);
}

static void messagePage(int status, const char* title, const char* body, bool back = true)
{
    String h;
    h.reserve(sizeof(portal::head) + 512);
    h += portal::head;
    h += F("<h2>");
    h += title;
    h += F("</h2><p>");
    h += body;
    h += F("</p>");
    if (back) h += F("<a href=\"/\">返回 Wi-Fi 设置</a>");
    h += portal::end;
    sendPage(status, h);
}

static void handleSave()
{
    g_newSsid = g_server->arg("ssid");
    g_newPass = g_server->arg("pass");
    g_newSsid.trim();
    if (g_newSsid.isEmpty() || g_newSsid.length() > 32 || hasControlChars(g_newSsid)) {
        messagePage(400, "请检查网络名称", "Wi-Fi 名称不能为空，最长为 32 字节，且不能包含控制字符。");
        return;
    }
    if (g_newPass.length() > 64 || hasControlChars(g_newPass)) {
        messagePage(400, "请检查 Wi-Fi 密码", "密码最长为 64 字节，且不能包含控制字符。");
        return;
    }
    if (!wifiProvisionHasRoom(g_newSsid)) {
        messagePage(409, "网络列表已满", "请先删除一个不再使用的网络，再添加新网络。");
        return;
    }
    g_configured = true;
    messagePage(200, "正在连接 Wi-Fi", "配网热点将暂时关闭。请查看授时站屏幕，连接成功后会自动保存。若连接失败，请重新加入配网热点，再试一次。", false);
    Serial.printf("Provisioned: SSID=\"%s\"\n", g_newSsid.c_str());
}

static void handleForget()
{
    if (g_server->arg("confirm") != "yes" || !g_server->arg("ssid").length()) {
        messagePage(400, "未选择网络", "请在网络列表中确认要删除的 Wi-Fi。");
        return;
    }
    if (!forgetNetwork(g_server->arg("ssid"))) {
        messagePage(409, "未能删除网络", "请刷新列表，确认该网络仍然存在。");
        return;
    }
    g_server->sendHeader("Location", "/");
    g_server->send(303, "text/plain", "");
}

/* ------------------------------------------------------------- 配网热点 -- */
bool wifiProvisionRunPortal(uint32_t timeoutMs, String& outSsid, String& outPass)
{
    g_configured = false;
    g_newSsid = "";
    g_newPass = "";

    /* 先扫描可用网络，供页面下拉选择 */
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(50);
    int n = WiFi.scanNetworks();
    g_options = "";
    if (n > 0) {
        for (int i = 0; i < n && i < 24; ++i) {
            String s = WiFi.SSID(i);
            if (s.isEmpty()) continue;
            g_options += F("<option value=\"");
            g_options += portal::htmlEscape(s);
            g_options += F("\"></option>");
        }
    }
    WiFi.scanDelete();
    Serial.printf("Scan found %d networks\n", n);

    /* 开启开放热点 */
    uint32_t mac = (uint32_t)ESP.getEfuseMac();
    char ap[40];
    snprintf(ap, sizeof(ap), "%s-%04X", AP_SSID_PREFIX, (unsigned)(mac & 0xFFFF));

    WiFi.mode(WIFI_AP);
    bool apOk = WiFi.softAP(ap);
    delay(100);
    IPAddress ip = WiFi.softAPIP();
    const String ipText = ip.toString();

    g_server = new WebServer(80);
    g_dns    = new DNSServer();
    g_dns->start(53, "*", ip);
    g_server->on("/", HTTP_GET, handleRoot);
    g_server->on("/save", HTTP_POST, handleSave);
    g_server->on("/forget", HTTP_POST, handleForget);
    attachDisplayPage(*g_server, true);
    g_server->onNotFound(handleRoot);       /* 捕获门户探测请求 */
    g_server->begin();

    Serial.printf("[portal] softAP(\"%s\")=%d ip=%s mac=%s\n",
                  ap, (int)apOk, ip.toString().c_str(),
                  WiFi.softAPmacAddress().c_str());

    uint32_t start = millis();
    uint32_t lastDisp = 0;
    uint32_t lastLog = 0;
    bool ok = false;

    for (;;) {
        g_dns->processNextRequest();
        g_server->handleClient();

        if (g_configured) { delay(250); ok = true; break; }
        if (millis() - start > timeoutMs) break;

        if (millis() - lastDisp >= 60) {
            lastDisp = millis();
            show(WifiScreen::Portal, ap, ipText.c_str());
        }
        if (millis() - lastLog > 3000) {
            lastLog = millis();
            Serial.printf("[portal] waiting... clients=%d\n", WiFi.softAPgetStationNum());
        }
        delay(2);
    }

    g_server->stop();
    delete g_server; g_server = nullptr;
    g_dns->stop();
    delete g_dns; g_dns = nullptr;
    WiFi.softAPdisconnect(true);

    if (ok) { outSsid = g_newSsid; outPass = g_newPass; }
    return ok;
}
