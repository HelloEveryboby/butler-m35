#include "record_guard.h"

void rg_read_guard_init(rg_read_guard_t *g, uint32_t max_fails)
{
    if (g) {
        g->fails = 0;
        g->max_fails = max_fails;
    }
}

bool rg_read_guard_note(rg_read_guard_t *g, int frames)
{
    if (!g) return false;
    if (frames > 0) {
        g->fails = 0;
        return true;
    }
    if (g->max_fails == 0) return false;
    g->fails++;
    return g->fails < g->max_fails;
}

uint8_t rg_record_light(bool connected)
{
    return connected ? 1u : 4u;
}

bool rg_should_recover_fault(uint8_t soc_percent, bool charging, uint8_t recover_soc)
{
    return charging || soc_percent >= recover_soc;
}

bool rg_chunk_is_empty(uint32_t data_bytes)
{
    return data_bytes == 0;
}
