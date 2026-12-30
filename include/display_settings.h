#pragma once
#include <stdint.h>
#include "config.h"

class WebServer;

// 时间使用从本地零点开始的分钟数，亮度使用 1–100 的百分比。
struct DisplaySettings {
    uint16_t start = OLED_NIGHT_START * 60;
    uint16_t end = OLED_NIGHT_END * 60;
    uint8_t day = (OLED_DAY_CONTRAST * 100 + 127) / 255;
    uint8_t night = (OLED_NIGHT_CONTRAST * 100 + 127) / 255;
    uint8_t led = 1;
    uint8_t version = 1;

    bool valid() const {
        return version == 1 && start < 1440 && end < 1440 && led <= 1 &&
               day >= 1 && day <= 100 && night >= 1 && night <= 100;
    }

    bool isNight(int minute) const {
        if (minute < 0) return false;  // 尚未对时
        return start > end ? (minute >= start || minute < end)
                           : (minute >= start && minute < end);
    }

    uint8_t contrast(int minute) const {
        return ((isNight(minute) ? night : day) * 255 + 99) / 100;
    }
};

void loadDisplaySettings();
DisplaySettings displaySettings();
void attachDisplayPage(WebServer& server, bool onPortal);
void startSettingsServer();

// 每秒由发射任务发布一次，网页任务只读取快照。
void publishBpcStatus(const struct tm& local, const uint8_t (&symbols)[20],
                      uint8_t duty, bool ready);

bool savePulseDuty(uint8_t duty);
void startLedTest();
