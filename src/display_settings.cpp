#include "display_settings.h"
#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>
#include "portal_page.h"
#include "wifi_provision.h"
#include "bpc.h"

namespace {
DisplaySettings current;
portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
constexpr const char* key = "display";
char token[33];

struct BpcSnapshot {
    uint32_t stamp;
    uint8_t hour, minute, second, duty;
    uint8_t symbols[20];
    int16_t widths[3]; // milliseconds, -1 for missing samples
    uint8_t duties[3];
    bool synced, ready;
};
BpcSnapshot bpc{};

void sendBpcStatus(WebServer& server)
{
    portENTER_CRITICAL(&guard);
    BpcSnapshot snap = bpc;
    portEXIT_CRITICAL(&guard);
    server.sendHeader("Cache-Control", "no-store");
    if (!snap.synced || !snap.ready || millis() - snap.stamp > 2500) {
        const char* state = !snap.synced ? "sync" : !snap.ready ? "error" : "stale";
        char response[40];
        snprintf(response, sizeof(response), R"({"state":"%s"})", state);
        server.send(200, "application/json", response);
        return;
    }
    char frame[21] = {};
    for (int i = 0; i < 20; ++i)
        frame[i] = snap.symbols[i] == BPC_NO_GAP ? '-' : '0' + snap.symbols[i];
    char response[256];
    snprintf(response, sizeof(response),
             R"({"state":"tx","time":"%02d:%02d:%02d","slot":%d,"frame":"%s","hz":%d,"duty":%d,"widths":[%d,%d,%d],"duties":[%d,%d,%d]})",
             snap.hour, snap.minute, snap.second, snap.second % 20, frame, BPC_FREQ_HZ, snap.duty,
             snap.widths[0], snap.widths[1], snap.widths[2],
             snap.duties[0], snap.duties[1], snap.duties[2]);
    server.send(200, "application/json", response);
}

bool storeSettings(const DisplaySettings& value)
{
    Preferences p;
    if (!p.begin("bpc", false)) return false;
    bool ok = p.putBytes(key, &value, sizeof(value)) == sizeof(value);
    p.end();
    if (ok) {
        portENTER_CRITICAL(&guard);
        current = value;
        portEXIT_CRITICAL(&guard);
    }
    return ok;
}

bool parseTime(const String& text, uint16_t& result)
{
    if (text.length() != 5 || text[2] != ':') return false;
    for (int i = 0; i < 5; ++i)
        if (i != 2 && (text[i] < '0' || text[i] > '9')) return false;
    int h = (text[0] - '0') * 10 + text[1] - '0';
    int m = (text[3] - '0') * 10 + text[4] - '0';
    if (h >= 24 || m >= 60) return false;
    result = h * 60 + m;
    return true;
}

bool parseLevel(const String& text, uint8_t& result)
{
    if (text.isEmpty() || text.length() > 3) return false;
    int level = 0;
    for (size_t i = 0; i < text.length(); ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        level = level * 10 + text[i] - '0';
    }
    if (level < 1 || level > 100) return false;
    result = level;
    return true;
}

bool hasControlChars(const String& text)
{
    for (size_t i = 0; i < text.length(); ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c < 0x20 || c == 0x7F) return true;
    }
    return false;
}

// 仅查询当前连接，不扫描周围网络，也不读取 NVS 中的密码。
String connectionInfo()
{
    if (WiFi.status() != WL_CONNECTED) return F("<p>Wi-Fi 已断开，请稍后刷新。</p>");
    String html;
    html.reserve(512);
    html += F("<dl><div class='row'><dt>当前网络</dt><dd><bdi>");
    html += portal::htmlEscape(WiFi.SSID());
    html += F("</bdi></dd></div><div class='row'><dt>设备 IP</dt><dd>");
    html += WiFi.localIP().toString();
    html += F("</dd></div><div class='row'><dt>信号强度</dt><dd>");
    int rssi = WiFi.RSSI();
    if (rssi < 0) {
        html += String(rssi);
        html += F(" dBm");
    } else {
        html += F("暂无数据");
    }
    html += F("</dd></div><div class='row'><dt>频段与信道</dt><dd>2.4 GHz · 信道 ");
    html += String(WiFi.channel());
    html += F("</dd></div></dl>");
    return html;
}

void appendAddWifiSection(String& html, int wifiStatus, const char* wifiNotice, const String& draftSsid)
{
    String ssids[WIFI_MAX_NETS];
    int n = wifiProvisionLoadSsids(ssids, WIFI_MAX_NETS);
    const bool online = WiFi.status() == WL_CONNECTED;
    const String currentSsid = online ? WiFi.SSID() : String("");

    html += portal::wifiAddHead;
    html += String(n);
    html += F(" / ");
    html += String(WIFI_MAX_NETS);
    html += F("</small></div>");
    if (wifiNotice) {
        html += wifiStatus == 200 ? "<p role='status'>" : "<p role='alert'>";
        html += wifiNotice;
        html += "</p>";
    }
    html += portal::wifiAddFormPre;
    html += token;
    html += portal::wifiAddFormMid;
    if (!draftSsid.isEmpty()) html += portal::htmlEscape(draftSsid);
    html += portal::wifiAddFormPost;
    if (n > 0) {
        html += F("<ul>");
        for (int i = 0; i < n; ++i) {
            html += portal::savedWifiItem;
            html += portal::htmlEscape(ssids[i]);
            html += F("</bdi>");
            if (online && ssids[i] == currentSsid) html += F("<span class='tag'>当前</span>");
            html += F("</li>");
        }
        html += F("</ul>");
        if (n == WIFI_MAX_NETS) {
            html += F("<small class='note'>已达 8 个上限，仍可更新已有网络密码；如需删除请长按 BOOT 2 秒进入配网。</small>");
        }
    } else {
        html += F("<p>还没有保存的网络。</p>");
    }
}

void page(WebServer& server, bool onPortal, int status, const char* notice,
          const char* wifiNotice = nullptr, const String& draftSsid = String(""))
{
    const DisplaySettings s = displaySettings();
    String html;
    html.reserve(sizeof(portal::head) + sizeof(portal::display) + 512 +
                 (onPortal ? 0 : sizeof(portal::bpcCard) + sizeof(portal::wifiCard) + sizeof(portal::wifiRefresh) +
                                 sizeof(portal::wifiAddHead) + sizeof(portal::wifiAddFormPre) +
                                 sizeof(portal::wifiAddFormMid) + sizeof(portal::wifiAddFormPost) +
                                 WIFI_MAX_NETS * (sizeof(portal::savedWifiItem) + 64) + 768));
    html += portal::head;
    html.replace("Wi-Fi 设置", onPortal ? "显示设置" : "设备设置");
    if (!onPortal) {
        html += portal::bpcCard;
        html += F("<h2 style='margin-bottom:14px'>显示设置</h2>");
    }
    if (notice) {
        html += status == 200 ? "<p role='status'>" : "<p role='alert'>";
        html += notice;
        html += "</p>";
    }
    html += portal::display;
    char timeText[6];
    snprintf(timeText, sizeof(timeText), "%02d:%02d", s.start / 60, s.start % 60);
    html.replace("@start@", timeText);
    snprintf(timeText, sizeof(timeText), "%02d:%02d", s.end / 60, s.end % 60);
    html.replace("@end@", timeText);
    html.replace("@day@", String(s.day));
    html.replace("@night@", String(s.night));
    html.replace("@led@", s.led ? "checked" : "");
    html.replace("@token@", token);
    if (onPortal) {
        html += F("<a class='note' href='/'>返回 Wi-Fi 设置</a>");
    } else {
        html += portal::wifiCard;
        html += connectionInfo();
        html += portal::wifiRefresh;
        appendAddWifiSection(html, status, wifiNotice, draftSsid);
    }
    html += portal::end;
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Frame-Options", "DENY");
    server.send(status, "text/html; charset=utf-8", html);
}

void save(WebServer& server, bool onPortal)
{
    if (server.arg("token") != token) {
        page(server, onPortal, 403, "页面已过期，请重新设置。");
        return;
    }
    DisplaySettings next;
    next.led = server.hasArg("led");
    if (!parseTime(server.arg("start"), next.start) ||
        !parseTime(server.arg("end"), next.end) ||
        !parseLevel(server.arg("day"), next.day) ||
        !parseLevel(server.arg("night"), next.night) ||
        (next.led && server.arg("led") != "1") || !next.valid()) {
        page(server, onPortal, 400, "未保存，请检查时间和亮度。");
        return;
    }
    if (!storeSettings(next)) {
        page(server, onPortal, 500, "写入失败，原设置已保留。");
        return;
    }
    server.sendHeader("Location", "/settings?saved=1");
    server.send(303, "text/plain", "");
}

void saveWifi(WebServer& server)
{
    String ssid = server.arg("ssid");
    String pass = server.arg("pass");
    ssid.trim();
    if (server.arg("token") != token) {
        page(server, false, 403, nullptr, "页面已过期，请刷新后重试。", ssid);
        return;
    }
    if (ssid.isEmpty() || ssid.length() > 32 || hasControlChars(ssid)) {
        page(server, false, 400, nullptr, "未保存，请检查 Wi-Fi 名称（1 至 32 字节，不能含控制字符）。", ssid);
        return;
    }
    if ((!pass.isEmpty() && (pass.length() < 8 || pass.length() > 64)) || hasControlChars(pass)) {
        page(server, false, 400, nullptr, "未保存，密码请留空（开放网络）或填写 8 至 64 位。", ssid);
        return;
    }
    switch (wifiProvisionSave(ssid, pass)) {
        case WifiSaveResult::Added:
            server.sendHeader("Location", "/settings?wifi=added#add-wifi");
            server.send(303, "text/plain", "");
            return;
        case WifiSaveResult::Updated:
            server.sendHeader("Location", "/settings?wifi=updated#add-wifi");
            server.send(303, "text/plain", "");
            return;
        case WifiSaveResult::Full:
            page(server, false, 409, nullptr, "网络列表已满（最多 8 个）。可更新已有网络密码，或长按 BOOT 2 秒进入配网删除旧网络。", ssid);
            return;
        case WifiSaveResult::Invalid:
            page(server, false, 400, nullptr, "未保存，请检查 Wi-Fi 名称和密码。", ssid);
            return;
        case WifiSaveResult::Failed:
            page(server, false, 500, nullptr, "写入失败，原有网络已保留。", ssid);
            return;
    }
}

// 让慢速 HTTP 客户端在独立任务中等待，避免阻塞主循环的 BPC 脉冲。
void settingsTask(void*)
{
    WebServer server(80);
    attachDisplayPage(server, false);
    bool active = false;
    for (;;) {
        if (WiFi.status() != WL_CONNECTED) {
            if (active) {
                server.stop();
                MDNS.end();
                active = false;
            }
            delay(300);
            continue;
        }
        if (!active) {
            server.begin();
            if (MDNS.begin("bpc")) {
                MDNS.addService("http", "tcp", 80);
                Serial.println("[settings] http://bpc.local/");
            }
            Serial.printf("[settings] http://%s/\n", WiFi.localIP().toString().c_str());
            active = true;
        }
        server.handleClient();
        delay(5);
    }
}
} // namespace

void publishBpcStatus(const struct tm& local, const uint8_t (&symbols)[20],
                      uint8_t duty, bool ready)
{
    BpcSnapshot next{};
    next.stamp = millis();
    next.hour = local.tm_hour;
    next.minute = local.tm_min;
    next.second = local.tm_sec;
    next.duty = duty;
    next.ready = ready;
    next.synced = true;
    memcpy(next.symbols, symbols, sizeof(symbols));
    portENTER_CRITICAL(&guard);
    const auto symbol = symbols[next.second % 20];
    next.widths[2] = symbol == BPC_NO_GAP ? 0 : (symbol + 1) * 100;
    next.duties[2] = duty;
    next.widths[0] = next.widths[1] = -1;
    const int prev = (bpc.hour * 60 + bpc.minute) * 60 + bpc.second;
    const int now = (next.hour * 60 + next.minute) * 60 + next.second;
    if (bpc.ready && next.stamp - bpc.stamp < 2000 && (prev + 1) % 86400 == now) {
        for (int i = 0; i < 2; ++i) {
            next.widths[i] = bpc.widths[i + 1];
            next.duties[i] = bpc.duties[i + 1];
        }
    }
    bpc = next;
    portEXIT_CRITICAL(&guard);
}

void loadDisplaySettings()
{
    Preferences p;
    if (!p.begin("bpc", true)) return;
    DisplaySettings saved;
    if (p.getBytesLength(key) == sizeof(saved) &&
        p.getBytes(key, &saved, sizeof(saved)) == sizeof(saved) && saved.valid())
        current = saved;
    p.end();
}

DisplaySettings displaySettings()
{
    portENTER_CRITICAL(&guard);
    DisplaySettings snapshot = current;
    portEXIT_CRITICAL(&guard);
    return snapshot;
}

void attachDisplayPage(WebServer& server, bool onPortal)
{
    for (size_t i = 0; i < 32; i += 8)
        snprintf(token + i, 9, "%08lx", (unsigned long)esp_random());
    auto get = [&server, onPortal]() {
        const char* notice = server.arg("saved") == "1" ? "设置已保存" : nullptr;
        const char* wifiNotice = nullptr;
        if (!onPortal) {
            String w = server.arg("wifi");
            if (w == "added") wifiNotice = "已添加 Wi-Fi";
            else if (w == "updated") wifiNotice = "密码已更新";
        }
        page(server, onPortal, 200, notice, wifiNotice);
    };
    if (!onPortal) {
        server.on("/", HTTP_GET, get);
        server.on("/bpc", HTTP_GET, [&server]() { sendBpcStatus(server); });
        server.on("/led-test", HTTP_POST, [&server]() {
            if (server.arg("token") != token) {
                server.send(403, "text/plain", "expired");
                return;
            }
            if (!displaySettings().led) {
                server.send(409, "text/plain", "disabled");
                return;
            }
            startLedTest();
            server.send(200, "text/plain", "started");
        });
        server.on("/pulse", HTTP_POST, [&server]() {
            if (server.arg("token") != token) {
                server.send(403, "text/plain", "expired");
                return;
            }
            String raw = server.arg("duty");
            long duty = raw.toInt();
            if (raw != String(duty) || duty < 0 || duty > 64) {
                server.send(400, "text/plain", "invalid");
                return;
            }
            bool ok = savePulseDuty((uint8_t)duty);
            server.send(ok ? 200 : 400, "text/plain", ok ? "saved" : "rejected");
        });
        server.on("/connection", HTTP_GET, [&server]() {
            server.sendHeader("Cache-Control", "no-store");
            server.send(200, "text/html; charset=utf-8", connectionInfo());
        });
        server.on("/wifi", HTTP_POST, [&server]() { saveWifi(server); });
    }
    server.on("/settings", HTTP_GET, get);
    server.on("/settings", HTTP_POST, [&server, onPortal]() { save(server, onPortal); });
}

void startSettingsServer()
{
    if (xTaskCreate(settingsTask, "display-web", 8192, nullptr, 1, nullptr) != pdPASS)
        Serial.println("[settings] server task failed");
}
