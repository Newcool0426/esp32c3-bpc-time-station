/*
 * ============================================================================
 *  ESP32-C3 BPC 68.5 kHz 授时站 / Time-signal station
 * ----------------------------------------------------------------------------
 *  - 载波：68.5 kHz (LEDC) 从 GPIO0 经串联电阻驱动磁耦合线圈天线
 *  - 时间：Wi-Fi 连接 + NTP 同步（中国标准时间 UTC+8）
 *  - 显示：0.42" OLED (SSD1306 128x64 显存, 可见 72x40, 偏移 30,12)
 *          点阵字体显示 时:分:秒
 *  - 指示：板载 LED (GPIO8, 低电平点亮) 指示授时状态
 *  - 信号：每 20 秒一帧的 BPC 四进制时间码
 *
 *  编译在 GitHub Actions 上完成；本地用 tools/flash.ps1 直接刷写。
 * ============================================================================
 */
#include <Arduino.h>
#if !defined(ESP_ARDUINO_VERSION_MAJOR)
#  include <esp_arduino_version.h>
#endif
#if !defined(ESP_ARDUINO_VERSION_MAJOR)
#  define ESP_ARDUINO_VERSION_MAJOR 2
#endif

#include <WiFi.h>
#include <esp_system.h>
#include <esp_attr.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <time.h>
#include <sys/time.h>
#include <Preferences.h>

#include "config.h"
#include "bpc.h"
#include "wifi_provision.h"

/* ---------------------------------------------------------------- OLED --- */
/* 使用软件 I2C（bit-bang），避免 ESP32-C3 新版 I2C 驱动在 begin() 中卡死。
 * 注意：SW-I2C 构造函数参数顺序为 (rotation, clock, data, reset)，
 *       与 HW-I2C 的 (rotation, reset, clock, data) 不同。 */
static U8G2_SSD1306_128X64_NONAME_F_SW_I2C u8g2(
    U8G2_R0, /* clock=*/ OLED_SCL, /* data=*/ OLED_SDA, /* reset=*/ U8X8_PIN_NONE);

/* --------------------------------------------------------------- 状态 ---- */
static uint8_t  bpcSym[20];          /* 当前帧 20 个四进制符号 */
static bool     timeValid    = false; /* NTP 时间是否已同步 */
static bool     wifiUp       = false;
static time_t   lastSec      = 0;

static bool     carrierOff   = false; /* 当前是否处于负脉冲(关断)期 */
static uint32_t offUntilUs   = 0;

static uint32_t lastWifiTry  = 0;
static uint8_t  g_wifiRotate = 0;      /* 断线重连时轮换到的网络序号 */
static uint32_t lastNtpPollMs  = 0;
static uint32_t lastNtpForceMs = 0;
static uint32_t lastHouseMs  = 0;
static uint32_t lastLogMs    = 0;
static int      lastStatus   = -1;

/* 仅在 BOOT 触发的软件重启后跳过一次自动连接。 */
static constexpr uint32_t PORTAL_MAGIC = 0x42504357;
RTC_NOINIT_ATTR static uint32_t portalRequest;
static uint32_t btnDownMs    = 0;

static String   g_ssid;   /* 当前使用的 Wi-Fi 凭据 */
static String   g_pass;

/* 负脉冲占空比：运行时可用 BOOT 短按调节，保存在 NVS */
static const uint8_t PULSE_PRESETS[] = {0, 8, 12, 20, 28, 36, 48, 64};
#define PULSE_PRESET_COUNT (sizeof(PULSE_PRESETS) / sizeof(PULSE_PRESETS[0]))
static uint8_t  g_pulseDuty  = BPC_PULSE_DUTY;
static uint8_t  g_pulseIdx   = 0;
static char     g_toast[16]  = {0};
static uint32_t g_toastUntil = 0;

static struct tm pendingTm;              /* 负脉冲结束后再刷新的时间 */
static bool      pendingRender = false;
static uint32_t  renderAtUs    = 0;      /* 屏幕刷新的固定时刻（本秒内） */

/* ------------------------------------------------------------- 前向声明 -- */
static void maintainNet(uint32_t nowMs);
static void maintainButton(uint32_t nowMs);
static void signalTick();
static void updateLed(uint32_t nowMs);
static void provisionDisplay(const char* l1, const char* l2, const char* l3);
static void cyclePulseDuty();

/* ---------------------------------------------------------------- LED ---- */
/* 普通 GPIO 驱动（不再占用 LEDC，避免与载波通道共用定时器） */
static inline void ledWrite(bool on)
{
#if LED_ACTIVE_LOW
    digitalWrite(LED_PIN, on ? LOW : HIGH);
#else
    digitalWrite(LED_PIN, on ? HIGH : LOW);
#endif
}

/* -------------------------------------------------------------- 载波 ----- */
static void carrierInit()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttachChannel(BPC_PIN, BPC_FREQ_HZ, 8, BPC_LEDC_CHANNEL);
#else
    ledcSetup(BPC_LEDC_CHANNEL, BPC_FREQ_HZ, 8);
    ledcAttachPin(BPC_PIN, BPC_LEDC_CHANNEL);
#endif
}

static inline void carrierOn()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteChannel(BPC_LEDC_CHANNEL, 127);   /* 50% 占空比 */
#else
    ledcWrite(BPC_LEDC_CHANNEL, 127);
#endif
}

static inline void carrierSilent()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteChannel(BPC_LEDC_CHANNEL, 0);
#else
    ledcWrite(BPC_LEDC_CHANNEL, 0);
#endif
}

/* 负脉冲：载波幅度降低到 g_pulseDuty（而非完全关断） */
static inline void carrierPulse()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteChannel(BPC_LEDC_CHANNEL, g_pulseDuty);
#else
    ledcWrite(BPC_LEDC_CHANNEL, g_pulseDuty);
#endif
}

/* -------------------------------------------------------------- OLED ----- */
static void centerStr(int baselineY, const char* s)
{
    int w = (int)u8g2.getStrWidth(s);
    int x = OLED_OFF_X + (OLED_W - w) / 2;
    if (x < OLED_OFF_X) x = OLED_OFF_X;
    u8g2.drawStr(x, baselineY, s);
}

static const char* statusLine()
{
    if (!wifiUp)    return "WiFi ...";
    if (!timeValid) return "NTP ...";
    return "SYNC OK";
}

/* 通用三行状态页 */
static void drawStatusScreen(const char* top, const char* mid, const char* bottom)
{
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_4x6_tr);
    centerStr(OLED_OFF_Y + 6, top);
    u8g2.setFont(u8g2_font_7x13B_tr);
    centerStr(OLED_OFF_Y + 24, mid);
    u8g2.setFont(u8g2_font_4x6_tr);
    centerStr(OLED_OFF_Y + 38, bottom);
    u8g2.sendBuffer();
}

/* 配网/连接过程中的屏幕刷新（同时闪烁 LED 提示） */
static void provisionDisplay(const char* l1, const char* l2, const char* l3)
{
    static uint32_t nextToggle = 0;
    static bool     state      = false;
    uint32_t nowMs = millis();
    if ((int32_t)(nowMs - nextToggle) >= 0) {
        state = !state;
        ledWrite(state);
        nextToggle = nowMs + 300;
    }
    drawStatusScreen(l1, l2, l3);
}

/* ============================================================ 点阵数字 ====
 * 自己绘制 4x6 点阵数字：每个"点"是 2x2 方块，点与点之间留 1px 间隔，
 * 呈现真正的点阵(矩阵)外观。两行显示：第一行 时:分，第二行 秒。
 * ========================================================================= */
#define DM_DOT    2
#define DM_GAP    1
#define DM_ROWS   6
#define DM_PITCH  (DM_DOT + DM_GAP)                            /* 3 */
#define DM_LINE_H (DM_ROWS * DM_DOT + (DM_ROWS - 1) * DM_GAP)  /* 17 */

struct DmGlyph { uint8_t w; uint8_t rows[DM_ROWS]; };

static const DmGlyph DM_GLYPH_0 = {4, {0b1111,0b1001,0b1001,0b1001,0b1001,0b1111}};
static const DmGlyph DM_GLYPH_1 = {4, {0b0100,0b1100,0b0100,0b0100,0b0100,0b1110}};
static const DmGlyph DM_GLYPH_2 = {4, {0b1111,0b0001,0b0010,0b0100,0b1000,0b1111}};
static const DmGlyph DM_GLYPH_3 = {4, {0b1111,0b0001,0b0111,0b0001,0b0001,0b1111}};
static const DmGlyph DM_GLYPH_4 = {4, {0b1001,0b1001,0b1001,0b1111,0b0001,0b0001}};
static const DmGlyph DM_GLYPH_5 = {4, {0b1111,0b1000,0b1111,0b0001,0b0001,0b1111}};
static const DmGlyph DM_GLYPH_6 = {4, {0b1111,0b1000,0b1111,0b1001,0b1001,0b1111}};
static const DmGlyph DM_GLYPH_7 = {4, {0b1111,0b0001,0b0010,0b0100,0b0100,0b0100}};
static const DmGlyph DM_GLYPH_8 = {4, {0b1111,0b1001,0b1111,0b1001,0b1001,0b1111}};
static const DmGlyph DM_GLYPH_9 = {4, {0b1111,0b1001,0b1001,0b1111,0b0001,0b1111}};
static const DmGlyph DM_GLYPH_COLON = {1, {0,1,0,0,1,0}};   /* 两个独立的方点 */

static const DmGlyph* dmGlyph(char c)
{
    switch (c) {
        case '0': return &DM_GLYPH_0;
        case '1': return &DM_GLYPH_1;
        case '2': return &DM_GLYPH_2;
        case '3': return &DM_GLYPH_3;
        case '4': return &DM_GLYPH_4;
        case '5': return &DM_GLYPH_5;
        case '6': return &DM_GLYPH_6;
        case '7': return &DM_GLYPH_7;
        case '8': return &DM_GLYPH_8;
        case '9': return &DM_GLYPH_9;
        case ':': return &DM_GLYPH_COLON;
    }
    return nullptr;
}

static int dmGlyphWidth(const DmGlyph* g)
{
    return g->w * DM_DOT + (g->w - 1) * DM_GAP;
}

static int dmStringWidth(const char* s, int gap)
{
    int w = 0;
    bool first = true;
    for (; *s; ++s) {
        const DmGlyph* g = dmGlyph(*s);
        if (!g) continue;
        if (!first) w += gap;
        w += dmGlyphWidth(g);
        first = false;
    }
    return w;
}

static void dmDrawGlyph(int x, int y, const DmGlyph* g)
{
    for (int r = 0; r < DM_ROWS; ++r) {
        for (int c = 0; c < g->w; ++c) {
            if (g->rows[r] & (1 << (g->w - 1 - c))) {
                u8g2.drawBox(x + c * DM_PITCH, y + r * DM_PITCH, DM_DOT, DM_DOT);
            }
        }
    }
}

static void dmDrawString(int x, int y, const char* s, int gap)
{
    bool first = true;
    for (; *s; ++s) {
        const DmGlyph* g = dmGlyph(*s);
        if (!g) continue;
        if (!first) x += gap;
        first = false;
        dmDrawGlyph(x, y, g);
        x += dmGlyphWidth(g);
    }
}

static void dmDrawCentered(int y, const char* s, int gap)
{
    int x = OLED_OFF_X + (OLED_W - dmStringWidth(s, gap)) / 2;
    if (x < OLED_OFF_X) x = OLED_OFF_X;
    dmDrawString(x, y, s, gap);
}

/* 两行点阵时间：第一行 时:分，第二行 秒（或临时提示） */
static void renderClock(const struct tm* t)
{
    char hm[8];
    char ss[3];
    snprintf(hm, sizeof(hm), "%02d:%02d", t->tm_hour, t->tm_min);
    snprintf(ss, sizeof(ss), "%02d", t->tm_sec);

    const int gap     = 4;   /* 字符间距 */
    const int lineGap = 4;   /* 两行之间的间距，避免重叠 */

    u8g2.clearBuffer();
    dmDrawCentered(OLED_OFF_Y, hm, gap);
    if (g_toast[0] && (int32_t)(millis() - g_toastUntil) < 0) {
        u8g2.setFont(u8g2_font_4x6_tr);
        int w = (int)u8g2.getStrWidth(g_toast);
        int x = OLED_OFF_X + (OLED_W - w) / 2;
        if (x < OLED_OFF_X) x = OLED_OFF_X;
        u8g2.drawStr(x, OLED_OFF_Y + DM_LINE_H + lineGap + 12, g_toast);
    } else {
        dmDrawCentered(OLED_OFF_Y + DM_LINE_H + lineGap, ss, gap);
    }
    u8g2.sendBuffer();
}

/* BOOT 短按：切换负脉冲深度（保存在 NVS），并临时显示当前值 */
static void cyclePulseDuty()
{
    g_pulseIdx = (uint8_t)((g_pulseIdx + 1) % PULSE_PRESET_COUNT);
    g_pulseDuty = PULSE_PRESETS[g_pulseIdx];

    Preferences p;
    p.begin("bpc", false);
    p.putUChar("pulse", g_pulseDuty);
    p.end();

    snprintf(g_toast, sizeof(g_toast), "PULSE %d", (int)g_pulseDuty);
    g_toastUntil = millis() + 3000;
    Serial.printf("pulse duty -> %d (0=full off)\n", (int)g_pulseDuty);

    struct timeval tv;
    gettimeofday(&tv, nullptr);
    struct tm t;
    localtime_r(&tv.tv_sec, &t);
    renderClock(&t);
}

/* =============================================================== setup === */
void setup()
{
    /* LED（普通 GPIO） */
    pinMode(LED_PIN, OUTPUT);
    ledWrite(false);

    /* BOOT 按键 */
    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

    Serial.begin(115200);
    delay(100);
    Serial.println();
    Serial.println("=== ESP32-C3 BPC 68.5kHz 授时站 ===");

    /* OLED（软件 I2C，不依赖 Wire 外设） */
    Serial.printf("[init] oled: SW-I2C begin (SDA=%d,SCL=%d)...\n", OLED_SDA, OLED_SCL);
    u8g2.setI2CAddress(OLED_ADDR << 1);
    u8g2.begin();
    u8g2.setBusClock(400000);
    u8g2.setFontMode(1);
    u8g2.setFontPosBaseline();
    Serial.println("[init] oled: first draw...");
    drawStatusScreen("ESP32-C3", "BPC TX", "68.5 kHz");
    Serial.println("[init] oled: ready");

    /* 载波：先静默，等时间有效后再开启 */
    carrierInit();
    carrierSilent();
    Serial.printf("[init] BPC carrier %d Hz on GPIO%d\n", BPC_FREQ_HZ, BPC_PIN);

    /* 载入已保存的负脉冲深度（可用 BOOT 短按现场调节） */
    {
        Preferences p;
        p.begin("bpc", true);
        g_pulseDuty = p.getUChar("pulse", BPC_PULSE_DUTY);
        p.end();
        g_pulseIdx = 0;
        for (uint8_t i = 0; i < PULSE_PRESET_COUNT; ++i) {
            if (PULSE_PRESETS[i] == g_pulseDuty) g_pulseIdx = i;
        }
        Serial.printf("[init] pulse duty = %d (0=full off)\n", (int)g_pulseDuty);
    }

    /* Wi-Fi 配网 */
    wifiProvisionSetDisplay(provisionDisplay);
    Serial.println("[init] starting Wi-Fi provisioning");

    const bool forcePortal = esp_reset_reason() == ESP_RST_SW && portalRequest == PORTAL_MAGIC;
    portalRequest = 0;
    // 内置网络只补录一次，避免覆盖网页更新的密码或挤掉已有网络。
    if (!forcePortal && WIFI_SSID[0] && strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0) {
        String ss[WIFI_MAX_NETS], pp[WIFI_MAX_NETS];
        int n = wifiProvisionLoadList(ss, pp, WIFI_MAX_NETS);
        int i = 0;
        while (i < n && ss[i] != WIFI_SSID) ++i;
        if (i == n && n < WIFI_MAX_NETS) wifiProvisionAdd(WIFI_SSID, WIFI_PASSWORD);
    }

    int wifiCount = wifiProvisionCount();
    Serial.printf("[init] %d saved Wi-Fi network(s)\n", wifiCount);

    if (!forcePortal && wifiCount > 0) {
        Serial.println("[init] scanning & connecting to a known network...");
        if (wifiProvisionConnectAny(10000, g_ssid, g_pass)) {
            Serial.printf("[init] connected to \"%s\"\n", g_ssid.c_str());
        } else {
            Serial.println("[init] no known Wi-Fi in range; will keep retrying in loop");
        }
    } else {
        Serial.println("[init] starting setup AP");
        for (;;) {
            String s, p;
            if (!wifiProvisionRunPortal(PORTAL_TIMEOUT_MS, s, p)) {
                ESP.restart();
                return;
            }
            if (!wifiProvisionConnect(s, p, WIFI_CONNECT_TIMEOUT_MS)) {
                Serial.println("[portal] connection failed, reopening AP");
                continue;
            }
            if (!wifiProvisionAdd(s, p)) {
                Serial.println("[portal] save failed, reopening AP");
                continue;
            }
            g_ssid = s;
            g_pass = p;
            break;
        }
    }

    uint32_t now = millis();
    lastWifiTry = lastHouseMs = now;
    lastNtpPollMs = lastNtpForceMs = now;
    Serial.println("[init] setup complete");
}

/* ================================================================ loop === */
void loop()
{
    uint32_t nowMs = millis();

    maintainNet(nowMs);
    maintainButton(nowMs);

    if (timeValid) {
        signalTick();
    }

    updateLed(nowMs);

    /* 心跳日志（每 5 秒） */
    if (nowMs - lastLogMs >= 5000) {
        lastLogMs = nowMs;
        Serial.printf("[hb] wifi=%d time=%d ip=%s rssi=%d\n",
                      (int)wifiUp, (int)timeValid,
                      WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
    }

    /* 状态页刷新（仅在状态变化时） */
    if (nowMs - lastHouseMs >= 300) {
        lastHouseMs = nowMs;
        int st = !wifiUp ? 0 : (timeValid ? 2 : 1);
        if (st != lastStatus) {
            lastStatus = st;
            if (!timeValid) {
                drawStatusScreen("ESP32-C3", "BPC TX", statusLine());
            }
        }
    }

    delay(1);
}

/* ------------------------------------------------------------ Wi-Fi/NTP -- */
static void maintainNet(uint32_t nowMs)
{
    wl_status_t st = WiFi.status();

    if (st == WL_CONNECTED) {
        if (!wifiUp) {
            wifiUp = true;
            Serial.print("WiFi connected, IP = ");
            Serial.println(WiFi.localIP());
            configTime(TZ_OFFSET_SEC, DST_OFFSET_SEC,
                       NTP_SERVER1, NTP_SERVER2, NTP_SERVER3);
            lastNtpPollMs = lastNtpForceMs = nowMs;
        }

        if (!timeValid) {
            time_t now = time(nullptr);
            if (now > 1600000000) {           /* 时间已由 SNTP 写入 */
                timeValid = true;
                ledWrite(false);              /* 授时后熄灭指示灯 */
                struct tm t;
                localtime_r(&now, &t);
                bpc_encode(&t, bpcSym);       /* 预生成当前帧 */
                Serial.printf("NTP synced: %04d-%02d-%02d %02d:%02d:%02d\n",
                              t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                              t.tm_hour, t.tm_min, t.tm_sec);
            }
        } else if ((uint32_t)(nowMs - lastNtpForceMs) > NTP_FORCE_MS) {
            /* 每 2 小时：强制重新对时（不重连 Wi-Fi） */
            lastNtpForceMs = nowMs;
            lastNtpPollMs  = nowMs;
            configTime(TZ_OFFSET_SEC, DST_OFFSET_SEC,
                       NTP_SERVER1, NTP_SERVER2, NTP_SERVER3);
            Serial.println("NTP force resync (2h)");
        } else if ((uint32_t)(nowMs - lastNtpPollMs) > NTP_POLL_MS) {
            /* 每 1 小时：自动轮询 */
            lastNtpPollMs = nowMs;
            configTime(TZ_OFFSET_SEC, DST_OFFSET_SEC,
                       NTP_SERVER1, NTP_SERVER2, NTP_SERVER3);
            Serial.println("NTP poll (1h)");
        }
    } else {
        wifiUp = false;
        /* 断线：非阻塞地轮换尝试已保存的网络（不扫描，避免打断授时 BPC） */
        if ((st == WL_DISCONNECTED || st == WL_CONNECT_FAILED ||
             st == WL_NO_SSID_AVAIL) &&
            (uint32_t)(nowMs - lastWifiTry) > 12000) {
            lastWifiTry = nowMs;
            String ss[WIFI_MAX_NETS], pp[WIFI_MAX_NETS];
            int n = wifiProvisionLoadList(ss, pp, WIFI_MAX_NETS);
            if (n > 0) {
                if (g_wifiRotate >= n) g_wifiRotate = 0;
                Serial.printf("WiFi reconnect: try \"%s\"\n", ss[g_wifiRotate].c_str());
                WiFi.mode(WIFI_STA);
                WiFi.begin(ss[g_wifiRotate].c_str(), pp[g_wifiRotate].c_str());
                g_wifiRotate = (uint8_t)((g_wifiRotate + 1) % n);
            }
        }
    }
}

/* ------------------------------------------------------------ BOOT 按键 -- */
static void maintainButton(uint32_t nowMs)
{
    bool down = (digitalRead(BOOT_BTN_PIN) == LOW);
    if (down) {
        if (btnDownMs == 0) {
            btnDownMs = nowMs;
        }
        uint32_t held = (uint32_t)(nowMs - btnDownMs);

        if (held >= WIFI_PORTAL_HOLD_MS) {
            Serial.println("BOOT 2s -> setup AP");
            portalRequest = PORTAL_MAGIC;
            ESP.restart();
        }
    } else {
        if (btnDownMs != 0) {
            uint32_t held = (uint32_t)(nowMs - btnDownMs);
            /* <0.6s：短按，切换负脉冲深度 */
            if (held < 600) {
                cyclePulseDuty();
            } else if (held >= 1000) {
                // 松手后再对时，避免长按配网时同时触发 NTP。
                configTime(TZ_OFFSET_SEC, DST_OFFSET_SEC,
                           NTP_SERVER1, NTP_SERVER2, NTP_SERVER3);
                lastNtpPollMs = lastNtpForceMs = nowMs;
            }
        }
        btnDownMs = 0;
    }
}

/* ------------------------------------------------------- 授时信号发生 ---- */
static void signalTick()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    uint32_t nowUs = micros();

    if (tv.tv_sec != lastSec) {
        lastSec = tv.tv_sec;

        struct tm t;
        localtime_r(&tv.tv_sec, &t);
        int fs = t.tm_sec % 20;

        if (fs == 0) {
            bpc_encode(&t, bpcSym);         /* 每 20 秒重建一帧 */
        }

        /* 符号 0→100ms, 1→200ms, 2→300ms, 3→400ms；BPC_NO_GAP 表示无间隙 */
        int offMs = (bpcSym[fs] == BPC_NO_GAP) ? 0 : ((int)bpcSym[fs] + 1) * 100;

        if (carrierOff) {                   /* 上一秒的负脉冲收尾 */
            carrierOn();
            carrierOff = false;
        }
        if (offMs > 0) {
            carrierPulse();                 /* 整秒开始处的负脉冲（降幅） */
            carrierOff = true;
            offUntilUs = nowUs + (uint32_t)offMs * 1000;
        }
        /* 屏幕刷新固定在“整秒后 OLED_RENDER_DELAY_MS”这一时刻，
         * 与负脉冲宽度无关，秒数跳动才均匀 */
        pendingTm = t;
        renderAtUs = nowUs + (uint32_t)OLED_RENDER_DELAY_MS * 1000;
        pendingRender = true;
    }

    if (carrierOff && (int32_t)(nowUs - offUntilUs) >= 0) {
        carrierOn();
        carrierOff = false;
    }

    if (pendingRender && (int32_t)(nowUs - renderAtUs) >= 0) {
        pendingRender = false;
        renderClock(&pendingTm);
    }
}

/* ---------------------------------------------------------------- LED ---- */
static void updateLed(uint32_t nowMs)
{
    if (timeValid) {
        return;                 /* 授时后指示灯熄灭，不再动作 */
    }

    /* 尚未授时：有网无时间=快闪(对时中)，无网=慢闪 */
    static uint32_t nextToggle = 0;
    static bool     state      = false;
    uint32_t period = wifiUp ? 120 : 350;
    if ((int32_t)(nowMs - nextToggle) >= 0) {
        state = !state;
        ledWrite(state);
        nextToggle = nowMs + period;
    }
}
