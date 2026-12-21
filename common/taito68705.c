#include "taito68705.h"

static inline uint8_t pa_value(const Taito68705 *t) {
    return (uint8_t)(t->pa_output & (t->latch_driven ? t->host_latch : 0xFFu));
}

static uint8_t taito_port_r_cb(void *ctx, int port) {
    const Taito68705 *t = (const Taito68705 *)ctx;
    if (port == M68705_PORT_C) {
        /* PC0 = host semaphore (active high), PC1 = MCU semaphore (active low) */
        return (uint8_t)((t->host_flag ? 0x01u : 0x00u) |
                         (t->mcu_flag ? 0x00u : 0x02u) |
                         0xFCu);
    }
    if (port == M68705_PORT_A) {
        return t->latch_driven ? t->host_latch : 0xFFu;
    }
    return 0xFFu;
}

static void taito_port_w_cb(void *ctx, int port, uint8_t data, uint8_t ddr_mask) {
    Taito68705 *t = (Taito68705 *)ctx;
    (void)ddr_mask;
    if (port == M68705_PORT_A) {
        t->pa_output = data;
        return;
    }
    if (port == M68705_PORT_B) {
        /* Preserve PA before updating latch_driven (matches latch propagation delay). */
        uint8_t old_pa = pa_value(t);

        /* PB1: active-low latch enable; rising edge clears host semaphore & IRQ. */
        if (data & 0x02u) {
            t->latch_driven = 0u;
            m68705_set_port_input(&t->mcu, M68705_PORT_A, 0xFFu);
            if (!(t->pb_output & 0x02u)) {
                t->host_flag = 0u;
                m68705_set_irq(&t->mcu, 0);
            }
        } else {
            t->latch_driven = 1u;
            m68705_set_port_input(&t->mcu, M68705_PORT_A, t->host_latch);
        }

        /* PB2: active-low MCU semaphore; falling edge latches PA into mcu_latch. */
        if (!(data & 0x04u)) {
            if (!t->reset_input) {
                t->mcu_flag = 1u;
            }
            if (t->pb_output & 0x04u) {
                t->mcu_latch = old_pa;
            }
        }

        t->pb_output = data;
    }
}

void taito68705_init(Taito68705 *t, const uint8_t rom[0x800]) {
    t->latch_driven = 0u;
    t->reset_input  = 0u;
    t->host_flag    = 0u;
    t->mcu_flag     = 0u;
    t->host_latch   = 0xFFu;
    t->mcu_latch    = 0xFFu;
    t->pa_output    = 0xFFu;
    t->pb_output    = 0xFFu;
    m68705_init(&t->mcu, rom, taito_port_r_cb, taito_port_w_cb, t);
}

void taito68705_reset(Taito68705 *t) {
    t->latch_driven = 0u;
    t->reset_input  = 0u;
    t->host_flag    = 0u;
    t->mcu_flag     = 0u;
    t->pa_output    = 0xFFu;
    t->pb_output    = 0xFFu;
    m68705_set_irq(&t->mcu, 0);
    t->mcu.in_reset = 0u;
    m68705_reset(&t->mcu);
}

void taito68705_reset_w(Taito68705 *t, int asserted) {
    t->reset_input = asserted ? 1u : 0u;
    if (asserted) {
        t->host_flag = 0u;
        t->mcu_flag  = 0u;
        m68705_set_irq(&t->mcu, 0);
    }
    m68705_set_reset(&t->mcu, asserted);
}

uint8_t taito68705_data_r(Taito68705 *t) {
    uint8_t res = t->mcu_latch;
    t->mcu_flag = 0u;
    return res;
}

void taito68705_data_w(Taito68705 *t, uint8_t data) {
    if (!t->reset_input) {
        t->host_flag = 1u;
    }
    t->host_latch = data;
    if (t->latch_driven) {
        m68705_set_port_input(&t->mcu, M68705_PORT_A, data);
    }
    m68705_set_irq(&t->mcu, t->host_flag ? 1 : 0);
}

int taito68705_host_semaphore_r(const Taito68705 *t) {
    return t->host_flag ? 1 : 0;
}

int taito68705_mcu_semaphore_r(const Taito68705 *t) {
    return t->mcu_flag ? 1 : 0;
}

void taito68705_run(Taito68705 *t, uint64_t target_cycles) {
    m68705_run(&t->mcu, target_cycles);
}
