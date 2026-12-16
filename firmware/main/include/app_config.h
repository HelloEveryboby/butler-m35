// app_config.h —— 运行参数集中处，Kconfig 覆盖不了的放这里
#pragma once

#define APP_SAMPLE_RATE        16000      // Hz，语音够用，30 秒才 960 KB
#define APP_BITS_IN            32         // I2S 槽位宽（麦克风 24bit 数据）
#define APP_BITS_OUT           32         // 功放同样吃 32bit 槽
#define APP_CHANNELS           1          // 单声道，麦克风 L/R 接地取左
#define APP_FRAME_MS           20         // 一次 I2S 读的长度
#define APP_FRAME_SAMPLES      (APP_SAMPLE_RATE / 1000 * APP_FRAME_MS)

#define APP_CHUNK_SECONDS      30         // 每个 WAV 分片时长
#define APP_CHUNK_SAMPLES      (APP_SAMPLE_RATE * APP_CHUNK_SECONDS)

#define STORAGE_MOUNT_POINT    "/sdcard"
#define STORAGE_MAX_BYTES      (2ULL * 1024 * 1024 * 1024)   // 超了删最旧
#define STORAGE_MIN_FREE       (64ULL * 1024 * 1024)         // 低于此值停止录音

#define UPLOAD_TIMEOUT_MS      15000
#define UPLOAD_RETRY_MS        { 1000, 5000, 30000 }
#define UPLOAD_RETRY_COUNT     3

#define UI_TASK_PERIOD_MS      20         // 按键扫描 + 灯带刷新；INTN 作为事件提示，仍以轮询消抖
#define UI_LONG_PRESS_MS       3000
#define UI_SHOT_PRESS_MS       2000

#define IMU_POLL_MS            100        // IMU 读取周期；INT1 就绪中断，无中断时轮询兜底
#define POWER_POLL_MS          10000

#define APP_AUDIO_READ_MAX_FAILS  50      // 录音连续读失败上限（次），超过放弃本分片
#define APP_FAULT_RECOVER_SOC     15      // 低电故障恢复电量阈值（%）

#define NVS_NS                 "butler"
#define NVS_KEY_SSID           "ssid"
#define NVS_KEY_PASS           "pass"
#define NVS_KEY_NAME           "dev_name"
#define NVS_KEY_HOST           "host"     // "192.168.1.10:8421"
#define NVS_KEY_HOTSPOT        "hotspot"  // 1 = 当前连的是手机热点（决定链路档位）
#define NVS_KEY_SEQ            "seq"      // 分片序号，掉电续号
#define NVS_KEY_TOKEN          "token"    // 32 B 配对 token，存在即已配对
#define NVS_KEY_SECRET         "dev_secret" // 32 B 设备密钥（预留给后续派生用）
#define NVS_KEY_CODE           "pair_code"  // 6 位十进制配对码（字符串）
