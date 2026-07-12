#include "data_store.h"

#include <string.h>

static dashboard_values_t values;
static uint32_t dirty_bits;
static data_store_commands_t commands;

void data_store_init(void)
{
    memset(&values, 0, sizeof(values));
    dirty_bits = 0;
    memset(&commands, 0, sizeof(commands));

    values.fuel_pct    = -1.0f;
    values.fresh_pct   = -1.0f;
    values.gray_pct    = -1.0f;
    values.temp_in_f   = -999.0f;
    values.temp_out_f  = -999.0f;
    values.temp_batt_f = -999.0f;
    values.battery.soc_pct = -1.0f;

    for(int i = 0; i < DS_NODE_COUNT; i++) {
        values.nodes[i].online = false;
    }
}

dashboard_values_t *data_store(void)
{
    return &values;
}

void data_store_mark_dirty(uint32_t bits)
{
    dirty_bits |= bits;
}

uint32_t data_store_take_dirty(uint32_t bits)
{
    uint32_t hit = dirty_bits & bits;
    dirty_bits &= ~hit;
    return hit;
}

bool data_store_node_online(ds_node_id_t node, uint32_t now_ms)
{
    if(node < 0 || node >= DS_NODE_COUNT) return false;
    const ds_node_t *n = &values.nodes[node];
    if(n->last_seen_ms == 0) return false;
    return (now_ms - n->last_seen_ms) < 90000u;
}

void data_store_set_commands(const data_store_commands_t *cmds)
{
    if(cmds) commands = *cmds;
    else memset(&commands, 0, sizeof(commands));
}

const data_store_commands_t *data_store_commands(void)
{
    return &commands;
}
