// power_key_logic.c —— 见头文件里的时长语义；这里只有状态机，没有硬件依赖。
#include "power_key_logic.h"

void pwr_logic_init(pwr_logic_t *st, bool armed)
{
    if (!st) return;
    st->armed = armed;
    st->pressed = false;
    st->woke = false;
    st->off_sent = false;
    st->t_press = 0;
}

pwr_action_t pwr_logic_tick(pwr_logic_t *st, bool now_pressed, uint32_t now_ms)
{
    if (!st) return PWR_ACT_NONE;

    if (now_pressed && !st->pressed) {          // 按下沿：重新计时
        st->pressed = true;
        st->t_press = now_ms;
        st->woke = false;
        st->off_sent = false;
        return PWR_ACT_NONE;
    }

    if (now_pressed && st->pressed) {           // 按住中
        uint32_t held = now_ms - st->t_press;
        if (!st->armed) return PWR_ACT_NONE;    // 开机那次按压：全程不动作
        if (!st->off_sent && held >= PWR_POWER_OFF_MS) {
            st->off_sent = true;
            return PWR_ACT_POWER_OFF;
        }
        if (!st->woke && held >= PWR_WAKE_MS) {
            st->woke = true;
            return PWR_ACT_WAKE;
        }
        return PWR_ACT_NONE;
    }

    if (!now_pressed && st->pressed) {          // 松开
        st->pressed = false;
        if (!st->armed) {                       // 开机按压结束：之后才认按键
            st->armed = true;
            return PWR_ACT_NONE;
        }
        if (st->woke) {
            st->woke = false;
            return PWR_ACT_RELEASE;
        }
        if (now_ms - st->t_press >= PWR_MIN_MS) {
            return PWR_ACT_SHORT;                // 短按：不再关机，只回报
        }
        return PWR_ACT_NONE;                    // 抖动：连短按都不算
    }

    return PWR_ACT_NONE;
}
