#include "display_settings.h"
#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>
#include "portal_page.h"

namespace {
DisplaySettings current;
portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
constexpr const char* key = "display";
char token[33];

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

void page(WebServer& server, bool onPortal, int status, const char* notice)
{
    const DisplaySettings s = displaySettings();
    String html;
    html.reserve(sizeof(portal::head) + sizeof(portal::display) + 512);
    html += portal::head;
    html.replace("Wi-Fi 设置", "显示设置");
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
    if (onPortal) html += F("<a class='note' href='/'>返回 Wi-Fi 设置</a>");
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
        page(server, onPortal, 200, server.arg("saved") == "1" ? "设置已保存" : nullptr);
    };
    if (!onPortal) server.on("/", HTTP_GET, get);
    server.on("/settings", HTTP_GET, get);
    server.on("/settings", HTTP_POST, [&server, onPortal]() { save(server, onPortal); });
}

void startSettingsServer()
{
    if (xTaskCreate(settingsTask, "display-web", 8192, nullptr, 1, nullptr) != pdPASS)
        Serial.println("[settings] server task failed");
}
