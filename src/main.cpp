#include <atomic>
/*
 * ============================================================================
 *  ESP32-C3 BPC 68.5 kHz 授时站 / Time-signal station
 * ----------------------------------------------------------------------------
 *  - 载波：68.5 kHz (LEDC) 从 GPIO0 经串联电阻驱动磁耦合线圈天线
 *  - 时间：Wi-Fi 连接 + NTP 同步（中国标准时间 UTC+8）
 *  - 显示：0.42" OLED (SSD1306 128x64 显存, 可见 72x40, 偏移 30,24)
 *          大号时分，底栏显示日期、星期和秒数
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
#include "display_settings.h"

/* ---------------------------------------------------------------- OLED --- */
/* 使用软件 I2C（bit-bang），避免 ESP32-C3 新版 I2C 驱动在 begin() 中卡死。
 * 注意：SW-I2C 构造函数参数顺序为 (rotation, clock, data, reset)，
 *       与 HW-I2C 的 (rotation, reset, clock, data) 不同。 */
// VCOMH0 扩展可调范围，同时保留已校准的显存尺寸和窗口偏移。
static U8G2_SSD1306_128X64_VCOMH0_F_SW_I2C u8g2(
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
static std::atomic<uint8_t> g_pulseDuty  = BPC_PULSE_DUTY;
static SemaphoreHandle_t pulseLock;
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
static void cyclePulseDuty();

/* ---------------------------------------------------------------- LED ---- */
/* 普通 GPIO 驱动（不再占用 LEDC，避免与载波通道共用定时器） */
static inline void ledWrite(bool on)
{
    on = on && displaySettings().led;
#if LED_ACTIVE_LOW
    digitalWrite(LED_PIN, on ? LOW : HIGH);
#else
    digitalWrite(LED_PIN, on ? HIGH : LOW);
#endif
}

/* -------------------------------------------------------------- 载波 ----- */
static bool carrierReady = false;

static void carrierInit()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    carrierReady = ledcAttachChannel(BPC_PIN, BPC_FREQ_HZ, 8, BPC_LEDC_CHANNEL);
#else
    carrierReady = ledcSetup(BPC_LEDC_CHANNEL, BPC_FREQ_HZ, 8) > 0;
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
static inline void carrierPulse(uint8_t duty)
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteChannel(BPC_LEDC_CHANNEL, duty);
#else
    ledcWrite(BPC_LEDC_CHANNEL, duty);
#endif
}

/* -------------------------------------------------------------- OLED ----- */
// 在可见窗口内居中，按实测字宽降级。无法容纳的外部文本用省略号标明。
static void centerStr(int baselineY, const char* s)
{
    if (u8g2.getStrWidth(s) > OLED_W) u8g2.setFont(u8g2_font_6x10_tr);
    if (u8g2.getStrWidth(s) > OLED_W) u8g2.setFont(u8g2_font_4x6_tr);
    char shortened[19];
    if (u8g2.getStrWidth(s) > OLED_W) {
        snprintf(shortened, sizeof(shortened), "%.15s...", s);
        s = shortened;
    }
    int w = u8g2.getStrWidth(s);
    u8g2.drawStr(OLED_OFF_X + (OLED_W - w) / 2, baselineY, s);
}

// 以每秒约 16 像素往返，首尾各停 1.5 秒。短名称保持居中。
static int portalOffset(int extra, uint32_t elapsed)
{
    if (extra <= 0) return 0;
    const uint32_t pause = 1500;
    const uint32_t travel = extra * 60U;
    const uint32_t half = pause + travel;
    uint32_t phase = elapsed % (half * 2);
    bool back = phase >= half;
    if (back) phase -= half;
    int step = phase < pause ? 0 : (phase - pause) / 60;
    return back ? extra - step : step;
}

static void drawPortal(const char* ap, const char* ip, uint32_t elapsed)
{
    u8g2.setFont(u8g2_font_7x13B_tr);
    int extra = (int)u8g2.getStrWidth(ap) - OLED_W;
    int offset = extra > 0 ? portalOffset(extra, elapsed) : extra / 2;
    // 首尾停留时不重复占用软件 I2C 总线。
    static int previous = 0;
    if (elapsed && offset == previous) return;
    previous = offset;
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_5x8_tr);
    centerStr(OLED_OFF_Y + 7, "WI-FI SETUP");
    u8g2.setFont(u8g2_font_7x13B_tr);
    u8g2.setClipWindow(OLED_OFF_X, OLED_OFF_Y, OLED_OFF_X + OLED_W, OLED_OFF_Y + OLED_H);
    u8g2.drawStr(OLED_OFF_X - offset, OLED_OFF_Y + 23, ap);
    u8g2.setMaxClipWindow();
    u8g2.drawHLine(OLED_OFF_X + 2, OLED_OFF_Y + 28, OLED_W - 4);
    u8g2.setFont(u8g2_font_6x10_tr);
    centerStr(OLED_OFF_Y + 38, ip);
    u8g2.sendBuffer();
}

// 只有主循环操作屏幕，网页任务仅发布新设置。
static void updateContrast(int minute)
{
    const DisplaySettings settings = displaySettings();
    const int target = settings.contrast(minute);
    static int applied = -1;
    if (target != applied) {
        // 满档恢复 NONAME 初始化参数。退出满档时也要恢复 VCOMH0。
        const bool full = target == 255;
        const int precharge = full ? 0xF1 : 0x22 + ((target * 8 / 255) << 4);
        const int vcomh = full ? 0x40 : 0x00;
        u8g2.sendF("ca", 0xD9, precharge);
        u8g2.sendF("ca", 0xDB, vcomh);
        u8g2.setContrast(target);
        applied = target;
        const bool night = settings.isNight(minute);
        Serial.printf("[oled] %s level=%u%% contrast=%d precharge=0x%02X vcomh=0x%02X\n",
                      night ? "night" : "day", (unsigned)(night ? settings.night : settings.day),
                      target, precharge, vcomh);
    }
}

// 11×9 单色符号，逐行从高位到低位绘制。
static const uint16_t wifiIcon[]  = {0x0f8,0x306,0x401,0x0f8,0x104,0,0x070,0,0x020};
static const uint16_t checkIcon[] = {0,0x001,0x003,0x006,0x40c,0x618,0x330,0x1e0,0x0c0};
static const uint16_t failIcon[]  = {0x104,0x18c,0x0d8,0x070,0x020,0x070,0x0d8,0x18c,0x104};
static const uint16_t syncIcon[]  = {0x070,0x18c,0x124,0x222,0x232,0x20a,0x104,0x18c,0x070};

static void drawStatusScreen(const uint16_t (&icon)[9], const char* label,
                             const char* mainText, const char* footer)
{
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_5x8_tr);
    int x = OLED_OFF_X + (OLED_W - 15 - (int)u8g2.getStrWidth(label)) / 2;
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 11; ++col)
            if (icon[row] & (0x400 >> col)) u8g2.drawPixel(x + col, OLED_OFF_Y + row);
    u8g2.drawStr(x + 15, OLED_OFF_Y + 8, label);
    u8g2.setFont(u8g2_font_7x13B_tr);
    centerStr(OLED_OFF_Y + 24, mainText);
    u8g2.drawHLine(OLED_OFF_X + 2, OLED_OFF_Y + 28, OLED_W - 4);
    u8g2.setFont(u8g2_font_6x10_tr);
    centerStr(OLED_OFF_Y + 38, footer);
    u8g2.sendBuffer();
}

static void drawBoot()
{
    u8g2.clearBuffer();
    // 对称电波和发射塔，右侧留给台名。
    const int x = OLED_OFF_X + 17, y = OLED_OFF_Y + 12;
    for (int side : {-1, 1}) {
        for (int radius : {6, 10}) {
            int edge = x + side * radius;
            int dy = radius / 2;
            u8g2.drawVLine(edge, y - dy, 2 * dy + 1);
            u8g2.drawLine(edge, y - dy, edge - side * 3, y - dy - 3);
            u8g2.drawLine(edge, y + dy, edge - side * 3, y + dy + 3);
        }
        u8g2.drawLine(x, y + 2, x + side * 4, y + 12);
    }
    u8g2.drawHLine(x - 2, y + 9, 5);
    u8g2.drawDisc(x, y, 2);
    u8g2.setFont(u8g2_font_10x20_tr);
    u8g2.drawStr(OLED_OFF_X + 35, OLED_OFF_Y + 21, "BPC");
    u8g2.setFont(u8g2_font_6x10_tr);
    centerStr(OLED_OFF_Y + 38, "68.5 kHz");
    u8g2.drawHLine(OLED_OFF_X + 1, OLED_OFF_Y + 34, 8);
    u8g2.drawHLine(OLED_OFF_X + 63, OLED_OFF_Y + 34, 8);
    u8g2.sendBuffer();
}

static void provisionDisplay(WifiScreen page, const char* detail, const char* footer)
{
    static uint32_t nextToggle = 0;
    static bool     state      = false;
    uint32_t nowMs = millis();
    if ((int32_t)(nowMs - nextToggle) >= 0) {
        state = !state;
        ledWrite(state);
        nextToggle = nowMs + 300;
    }
    static bool inPortal = false;
    static uint32_t started;
    updateContrast(-1);
    if (page == WifiScreen::Portal && !inPortal) started = nowMs;
    inPortal = page == WifiScreen::Portal;
    switch (page) {
        case WifiScreen::Portal: drawPortal(detail, footer, nowMs - started); break;
        case WifiScreen::Connecting: drawStatusScreen(wifiIcon, "CONNECT", detail, footer); break;
        case WifiScreen::Online: drawStatusScreen(checkIcon, "WI-FI", detail, footer); break;
        case WifiScreen::Failed: drawStatusScreen(failIcon, "FAILED", detail, footer); break;
    }
}

/* 24 像素高的实心数字。底栏独立显示秒数，主时钟保持固定。 */
static void renderClock(const struct tm* t)
{
    updateContrast(t->tm_hour * 60 + t->tm_min);
    static const char* const days[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    char hours[3], minutes[3], date[6], sec[3];
    strftime(hours, sizeof(hours), "%H", t);
    strftime(minutes, sizeof(minutes), "%M", t);
    strftime(date, sizeof(date), "%m/%d", t);
    strftime(sec, sizeof(sec), "%S", t);

    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_logisoso24_tn);
    // 每位数字步进 15px，冒号单独居中，避免窄字形导致整行左右跳动。
    u8g2.drawStr(OLED_OFF_X, OLED_OFF_Y + 24, hours);
    u8g2.drawStr(OLED_OFF_X + 41, OLED_OFF_Y + 24, minutes);
    u8g2.drawRBox(OLED_OFF_X + 34, OLED_OFF_Y + 6, 4, 4, 1);
    u8g2.drawRBox(OLED_OFF_X + 34, OLED_OFF_Y + 15, 4, 4, 1);
    if (g_toast[0] && (int32_t)(millis() - g_toastUntil) < 0) {
        u8g2.drawRBox(OLED_OFF_X, OLED_OFF_Y + 27, OLED_W, 13, 3);
        u8g2.setDrawColor(0);
        u8g2.setFont(strlen(g_toast) > 11 ? u8g2_font_4x6_tr : u8g2_font_6x10_tr);
        centerStr(OLED_OFF_Y + 37, g_toast);
        u8g2.setDrawColor(1);
    } else {
        u8g2.setFont(u8g2_font_6x10_tr);
        u8g2.drawStr(OLED_OFF_X + 1, OLED_OFF_Y + 37, date);
        u8g2.drawStr(OLED_OFF_X + 34, OLED_OFF_Y + 37, days[t->tm_wday]);
        u8g2.drawRBox(OLED_OFF_X + 54, OLED_OFF_Y + 27, 18, 13, 2);
        u8g2.setDrawColor(0);
        u8g2.setFont(u8g2_font_7x13B_tr);
        u8g2.drawStr(OLED_OFF_X + 56, OLED_OFF_Y + 38, sec);
        u8g2.setDrawColor(1);
    }
    u8g2.sendBuffer();
}

/* BOOT 短按：切换负脉冲深度（保存在 NVS），并临时显示当前值 */
// Serialize the two writers. The timing loop only reads the atomic value.
static bool updatePulse(int requested)
{
    if (!pulseLock || xSemaphoreTake(pulseLock, pdMS_TO_TICKS(250)) != pdTRUE) return false;
    bool saved = false;
    for (unsigned i = 0; i < PULSE_PRESET_COUNT; ++i) {
        if (PULSE_PRESETS[i] != (requested < 0 ? g_pulseDuty.load() : requested)) continue;
        uint8_t next = requested < 0 ? PULSE_PRESETS[(i + 1) % PULSE_PRESET_COUNT] : requested;
        saved = next == g_pulseDuty.load();
        if (!saved) {
            Preferences p;
            if (p.begin("bpc", false)) {
                saved = p.putUChar("pulse", next) == 1;
                p.end();
            }
            if (saved) g_pulseDuty.store(next);
        }
        break;
    }
    xSemaphoreGive(pulseLock);
    return saved;
}

bool savePulseDuty(uint8_t duty)
{
    return updatePulse(duty);
}

static void cyclePulseDuty()
{
    if (!updatePulse(-1)) return;
    snprintf(g_toast, sizeof(g_toast), "PULSE %d", (int)g_pulseDuty);
    g_toastUntil = millis() + 3000;
    Serial.printf("pulse duty -> %d (0=full off)\n", (int)g_pulseDuty);

    if (!timeValid) {
        drawStatusScreen(checkIcon, "SAVED", g_toast, "PULSE DUTY");
        lastStatus = -1;
        return;
    }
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
    loadDisplaySettings();
    u8g2.begin();
    updateContrast(-1);
    u8g2.setBusClock(400000);
    u8g2.setFontMode(1);
    u8g2.setFontPosBaseline();
    Serial.println("[init] oled: first draw...");
    drawBoot();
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
        pulseLock = xSemaphoreCreateMutex();
        bool valid = false;
        for (auto preset : PULSE_PRESETS) valid |= preset == g_pulseDuty.load();
        if (!valid) g_pulseDuty.store(BPC_PULSE_DUTY);
        Serial.printf("[init] pulse duty = %d (0=full off)\n", (int)g_pulseDuty);
    }

    /* Wi-Fi 配网 */
    wifiProvisionInit();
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
        if (i == n && n < WIFI_MAX_NETS && !wifiProvisionSkipBuiltin()) {
            wifiProvisionAdd(WIFI_SSID, WIFI_PASSWORD);
        }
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
                drawStatusScreen(failIcon, "FAILED", "SAVE ERROR", "RETRY");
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
    startSettingsServer();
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
        if (!timeValid) updateContrast(-1);
        int st = !wifiUp ? 0 : (timeValid ? 2 : 1);
        if (st != lastStatus && (timeValid || !g_toast[0] || (int32_t)(nowMs - g_toastUntil) >= 0)) {
            lastStatus = st;
            if (!timeValid) {
                if (wifiUp) drawStatusScreen(syncIcon, "TIME SYNC", "NTP", WiFi.localIP().toString().c_str());
                else drawStatusScreen(wifiIcon, "OFFLINE", "RETRYING", "BOOT 2s: AP");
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
        if ((uint32_t)(nowMs - lastWifiTry) >= 12000) {
            lastWifiTry = nowMs;
            String ss[WIFI_MAX_NETS], pp[WIFI_MAX_NETS];
            int n = wifiProvisionLoadList(ss, pp, WIFI_MAX_NETS);
            if (n > 0) {
                if (g_wifiRotate >= n) g_wifiRotate = 0;
                Serial.printf("WiFi reconnect: try \"%s\"\n", ss[g_wifiRotate].c_str());
                wifiProvisionStart(ss[g_wifiRotate], pp[g_wifiRotate]);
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
                // 同时显示本机地址，方便不支持 mDNS 的手机访问。
                if (wifiUp && timeValid) {
                    WiFi.localIP().toString().toCharArray(g_toast, sizeof(g_toast));
                    g_toastUntil = nowMs + 8000;
                }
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
        const uint8_t duty = g_pulseDuty.load();
        int offMs = (bpcSym[fs] == BPC_NO_GAP) ? 0 : ((int)bpcSym[fs] + 1) * 100;

        if (carrierOff) {                   /* 上一秒的负脉冲收尾 */
            carrierOn();
            carrierOff = false;
        }
        if (offMs > 0) {
            carrierPulse(duty);                 /* 整秒开始处的负脉冲（降幅） */
            carrierOff = true;
            offUntilUs = nowUs + (uint32_t)offMs * 1000;
        } else {
            // 首次对时恰逢帧起点时，载波仍可能处于启动静默状态。
            carrierOn();
        }
        publishBpcStatus(t, bpcSym, duty, carrierReady);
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
static std::atomic<bool> ledTestRequested{false};

void startLedTest()
{
    ledTestRequested.store(true);
}

static void updateLed(uint32_t nowMs)
{
    static bool idle = false;
    static bool testing = false;
    static uint32_t started;
    if (ledTestRequested.exchange(false)) {
        started = nowMs;
        testing = true;
    }
    if (testing) {
        uint32_t elapsed = nowMs - started;
        if (elapsed < 5000 && displaySettings().led) {
            ledWrite((elapsed / 500) % 2 == 0);
            return;
        }
        testing = false;
        ledWrite(false);
    }
    if (timeValid || !displaySettings().led) {
        if (!idle) ledWrite(false);
        idle = true;
        return;
    }
    idle = false;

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
