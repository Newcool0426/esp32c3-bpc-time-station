/*
 * wifi_provision.h - Wi-Fi 配网（热点 + 网页配置，支持保存多组网络）
 *
 * 可保存多组 Wi-Fi 凭据到 NVS；开机/断线时扫描周围网络，
 * 自动连接其中信号最好的一组已知网络。
 */
#pragma once
#include <Arduino.h>

// 事件回调同步执行，detail 和 footer 仅在回调内有效。
enum class WifiScreen { Portal, Connecting, Online, Failed };
using ProvisionDisplayFn = void (*)(WifiScreen page, const char* detail, const char* footer);

void wifiProvisionSetDisplay(ProvisionDisplayFn fn);

#define WIFI_MAX_NETS 8                  /* 最多保存的网络组数 */

enum class WifiSaveResult { Added, Updated, Full, Invalid, Failed };

/* NVS 中的多组 Wi-Fi 凭据 */
int  wifiProvisionCount();
int  wifiProvisionLoadList(String ssids[], String passes[], int maxN);
int  wifiProvisionLoadSsids(String ssids[], int maxN);           /* 仅读取名称，不读取密码 */
bool wifiProvisionHasRoom(const String& ssid);
WifiSaveResult wifiProvisionSave(const String& ssid, const String& pass); /* 原子校验并添加/更新 */
bool wifiProvisionAdd(const String& ssid, const String& pass);   /* 添加/更新一组 */
bool wifiProvisionSkipBuiltin();                                 /* 用户已删除内置网络 */

/* 启动时注册一次事件日志。所有连接尝试都由应用调度。 */
void wifiProvisionInit();
bool wifiProvisionStart(const String& ssid, const String& pass);

/* 阻塞式连接指定网络，返回是否成功 */
bool wifiProvisionConnect(const String& ssid, const String& pass, uint32_t timeoutMs);

/* 扫描周围网络，自动连接已知网络中信号最好的一组 */
bool wifiProvisionConnectAny(uint32_t perNetTimeoutMs, String& outSsid, String& outPass);

/* 开启配置热点并等待用户提交，成功则通过 outSsid/outPass 返回待验证的网络，不写入 NVS */
bool wifiProvisionRunPortal(uint32_t timeoutMs, String& outSsid, String& outPass);
