// board_pins.h —— Butler M35 全部引脚定义
// 与 ../引脚映射表.csv、Butler_M35_PCB.kicad_sch 一一对应，改板先改这里。
#pragma once

#include <driver/gpio.h>

/* ---------------- I2C：AW9523B + MAX17048 + OV2640 SCCB ---------------- */
#define PIN_I2C_SDA        GPIO_NUM_8
#define PIN_I2C_SCL        GPIO_NUM_9
#define I2C_PORT_NUM       0
#define I2C_FREQ_HZ        400000

/* ---------------- I2S 全双工：麦克风进、功放出 ---------------- */
#define PIN_I2S_BCLK       GPIO_NUM_16
#define PIN_I2S_WS         GPIO_NUM_17
#define PIN_I2S_DIN        GPIO_NUM_5     // ICS-43434 SD  -> ESP 收
#define PIN_I2S_DOUT       GPIO_NUM_18    // MAX98357A DIN <- ESP 发

/* ---------------- 摄像头 DVP (OV2640) ---------------- */
#define PIN_CAM_XCLK       GPIO_NUM_10
#define PIN_CAM_PCLK       GPIO_NUM_11
#define PIN_CAM_VSYNC      GPIO_NUM_7
#define PIN_CAM_HREF       GPIO_NUM_6
#define PIN_CAM_D0         GPIO_NUM_38
#define PIN_CAM_D1         GPIO_NUM_39
#define PIN_CAM_D2         GPIO_NUM_40
#define PIN_CAM_D3         GPIO_NUM_41
#define PIN_CAM_D4         GPIO_NUM_42
#define PIN_CAM_D5         GPIO_NUM_47
#define PIN_CAM_D6         GPIO_NUM_48
#define PIN_CAM_D7         GPIO_NUM_21
// PWDN / RST 不占 GPIO，走 AW9523B 的 P0_4 / P0_5

/* ---------------- eMMC：SDMMC 4-bit ---------------- */
#define PIN_EMMC_CLK       GPIO_NUM_14
#define PIN_EMMC_CMD       GPIO_NUM_15
#define PIN_EMMC_D0        GPIO_NUM_2
#define PIN_EMMC_D1        GPIO_NUM_4
#define PIN_EMMC_D2        GPIO_NUM_12
#define PIN_EMMC_D3        GPIO_NUM_13
// V2：eMMC RST 走 AW9523B P1_3，避开 Octal PSRAM 的 IO33～IO37

/* ---------------- 中断、自锁与红外 ---------------- */
#define PIN_IMU_INT1       GPIO_NUM_1     // LIS2DW12 INT1，数据就绪/唤醒
#define PIN_PWR_HOLD       GPIO_NUM_3     // P-MOS 自锁，低=保持供电
#define PIN_IR_TX          GPIO_NUM_43    // V2：原调试 UART 改作 RMT 红外收发
#define PIN_IR_RX          GPIO_NUM_44

/* ---------------- USB / 启动 ---------------- */
#define PIN_USB_DM         GPIO_NUM_19
#define PIN_USB_DP         GPIO_NUM_20
#define PIN_BOOT           GPIO_NUM_0
#define PIN_EN             (-1)           // EN 是芯片使能脚，不是 GPIO；由 R19 上拉

/* ---------------- AW9523B 寄存器与位 ---------------- */
#define AW9523B_ADDR       0x58
#define AW9523B_REG_IN0    0x00           // P0 输入
#define AW9523B_REG_IN1    0x01
#define AW9523B_REG_OUT0   0x02
#define AW9523B_REG_OUT1   0x03
#define AW9523B_REG_CFG0   0x04           // 1=输入 0=输出
#define AW9523B_REG_CFG1   0x05
#define AW9523B_REG_INT0   0x06
#define AW9523B_REG_ID     0x10           // 0x23
#define AW9523B_REG_CTL    0x11
#define AW9523B_REG_SW     0x12           // 软件复位 0x00
#define AW9523B_REG_LEDM0  0x20           // 0=LED 模式 1=GPIO
#define AW9523B_REG_LEDM1  0x21
#define AW9523B_REG_DIM0   0x2C           // 4 档电流

#define AW_P0_KEY1         (1u << 0)
#define AW_P0_KEY2         (1u << 1)
#define AW_P0_LED_R        (1u << 2)
#define AW_P0_LED_G        (1u << 3)
#define AW_P0_CAM_PWDN     (1u << 4)
#define AW_P0_CAM_RST      (1u << 5)
#define AW_P0_CHG_STAT     (1u << 6)      // BQ25100 PG，低=充电中
#define AW_P0_FUEL_ALRT    (1u << 7)      // MAX17048 ALRT，低=报警

/* V2：P1_0..2 灯带，P1_3/5 复位输出，P1_4/6/7 输入 */
#define AW_P1_LED_W1       (1u << 0)
#define AW_P1_LED_W2       (1u << 1)
#define AW_P1_LED_W3       (1u << 2)
#define AW_P1_EMMC_RST     (1u << 3)
#define AW_P1_IMU_INT2     (1u << 4)
#define AW_P1_NFC_RST      (1u << 5)
#define AW_P1_NFC_IRQ      (1u << 6)
#define AW_P1_PWR_KEY      (1u << 7)

/* ---------------- 其它器件地址 ---------------- */
#define MAX17048_ADDR      0x6D           // 7bit，ADDR 悬空取 0x6D
#define LIS2DW12_ADDR      0x19           // SAD 高 → 0x19
#define OV2640_ADDR        0x30           // SCCB 7bit
#define PN532_ADDR         0x24           // I2C 7bit
