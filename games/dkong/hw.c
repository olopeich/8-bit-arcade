#include "hw.h"
#include "audio.h"

#include <string.h>

#define DMA_MODE_ROTATING_PRIORITY 0x10u
#define DMA_MODE_TC_STOP           0x40u
#define DMA_MODE_AUTOLOAD          0x80u

#define DMA_XFER_VERIFY 0u
#define DMA_XFER_WRITE  1u
#define DMA_XFER_READ   2u

void dkong_hw_init(DkongHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->dma.last_channel = 3;
    hw->dsw0 = 0x80u; /* 3 lives, bonus 7000, 1C_1C, Upright */
}

void dkong_hw_attach(Z80CPU *cpu, DkongHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x4FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x6000u, 0x6BFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x7000u, 0x73FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x7400u, 0x77FFu, Z80_PAGE_RAM_NOTIFY);

    cpu->hw_read = dkong_hw_read;
    cpu->hw_write = dkong_hw_write;
    cpu->port_read = NULL;
    cpu->port_write = NULL;
    cpu->user = hw;
}

static int dma_next_channel(const DkongDMA8257 *d, int *out_ch) {
    int priority[4] = { 0, 1, 2, 3 };

    if (d->transfer_mode & DMA_MODE_ROTATING_PRIORITY) {
        int last = d->last_channel;
        for (int i = 3; i >= 0; i--) {
            priority[i] = last;
            last--;
            if (last < 0) last = 3;
        }
    }

    for (int i = 0; i < 4; i++) {
        int ch = priority[i];
        if (((d->request >> ch) & 1u) && ((d->transfer_mode >> ch) & 1u)) {
            *out_ch = ch;
            return 1;
        }
    }
    return 0;
}

/* Matches i8257_device + dkong_state (m_dma8257->set_reverse_rw_mode(true)) */
void dkong_dma_run(Z80CPU *c, DkongHW *hw) {
    DkongDMA8257 *d = &hw->dma;
    int ch = 0;
    int started = 0;

    /* Safety bound prevents runaway loops if software misconfigures DMA */
    uint32_t max_steps = 0x10000u;

    while (max_steps-- > 0 && dma_next_channel(d, &ch)) {
        if (!started) {
            d->transfers++;
            started = 1;
        }
        d->last_channel = ch;

        DkongDMAChannel *chan = &d->ch[ch];
        uint16_t addr = chan->address;
        int tc = (chan->count == 0u);

        switch (chan->mode) {
            case DMA_XFER_VERIFY:
                break;

            case DMA_XFER_READ:
                /* Memory -> dma_latch (ch0 in Donkey Kong) */
                d->dma_latch = rt_r8(c, addr);
                break;

            case DMA_XFER_WRITE:
                /* dma_latch -> memory (ch1 in Donkey Kong) */
                rt_w8(c, addr, d->dma_latch);
                d->bytes_copied++;
                break;

            default:
                break;
        }

        int al = ((d->transfer_mode & DMA_MODE_AUTOLOAD) != 0) && (ch == 2);
        if (tc) {
            d->status |= (uint8_t)(1u << ch);
            if (al) {
                d->ch[2] = d->ch[3];
            } else if (d->transfer_mode & DMA_MODE_TC_STOP) {
                d->transfer_mode &= (uint8_t)(~(1u << ch));
            }
        }

        if (!(al && tc)) {
            chan->count = (uint16_t)((chan->count - 1u) & 0x3FFFu);
            chan->address = (uint16_t)(chan->address + 1u);
        }

        /* Account for Z80 BUSREQ steal cycles */
        c->cycles += 4u;
    }
}

static uint8_t dma_read_reg(DkongHW *hw, uint8_t offset) {
    DkongDMA8257 *d = &hw->dma;
    uint8_t data = 0xFFu;

    if (offset < 8u) {
        int ch = (offset >> 1) & 3;
        if (offset & 1u) {
            /* Word count + mode register */
            if (d->msb) {
                uint8_t mode = d->ch[ch].mode;
                data = (uint8_t)(((d->ch[ch].count >> 8) & 0x3Fu) | ((mode & 3u) << 6));
            } else {
                data = (uint8_t)(d->ch[ch].count & 0xFFu);
            }
        } else {
            /* Address register */
            if (d->msb) {
                data = (uint8_t)((d->ch[ch].address >> 8) & 0xFFu);
            } else {
                data = (uint8_t)(d->ch[ch].address & 0xFFu);
            }
        }
        d->msb ^= 1u;
    } else if (offset == 8u) {
        /* Status register: return and clear TC bits 0..3 */
        data = d->status;
        d->status &= 0xF0u;
    }

    return data;
}

static void dma_write_reg(Z80CPU *c, DkongHW *hw, uint8_t offset, uint8_t data) {
    DkongDMA8257 *d = &hw->dma;

    if (offset < 8u) {
        int ch = (offset >> 1) & 3;
        int autoload_ch2 = ((d->transfer_mode & DMA_MODE_AUTOLOAD) != 0) && (ch == 2);

        if (offset & 1u) {
            /* Word count + mode register */
            if (d->msb) {
                uint8_t mode = (uint8_t)(data >> 6);
                /* reverse_rw_mode(true) from dkong.cpp:1786 */
                if (mode == 1u) mode = 2u;
                else if (mode == 2u) mode = 1u;

                d->ch[ch].count = (uint16_t)(((uint16_t)(data & 0x3Fu) << 8) | (d->ch[ch].count & 0xFFu));
                d->ch[ch].mode = mode;

                if (autoload_ch2) {
                    d->ch[3].count = d->ch[ch].count;
                    d->ch[3].mode = mode;
                }
            } else {
                d->ch[ch].count = (uint16_t)((d->ch[ch].count & 0x3F00u) | data);
                if (autoload_ch2) {
                    d->ch[3].count = (uint16_t)((d->ch[3].count & 0x3F00u) | data);
                }
            }
        } else {
            /* Address register */
            if (d->msb) {
                d->ch[ch].address = (uint16_t)(((uint16_t)data << 8) | (d->ch[ch].address & 0xFFu));
                if (autoload_ch2) {
                    d->ch[3].address = d->ch[ch].address;
                }
            } else {
                d->ch[ch].address = (uint16_t)((d->ch[ch].address & 0xFF00u) | data);
                if (autoload_ch2) {
                    d->ch[3].address = d->ch[ch].address;
                }
            }
        }
        d->msb ^= 1u;
    } else if (offset == 8u) {
        d->transfer_mode = data;
    }

    if ((d->transfer_mode & d->request & 0x0Fu) != 0u) {
        dkong_dma_run(c, hw);
    }
}

uint8_t dkong_hw_read(Z80CPU *c, uint16_t addr) {
    DkongHW *hw = (DkongHW *)c->user;
    hw->mmio_reads++;

    if (addr >= 0x7800u && addr <= 0x780Fu) {
        return dma_read_reg(hw, (uint8_t)(addr & 0x0Fu));
    }

    switch (addr) {
        case 0x7C00u: return hw->in0;
        case 0x7C80u: return hw->in1;
        case 0x7D00u: {
            uint8_t val = hw->in2;
            if (hw->audio) {
                dkong_audio_catchup(hw->audio, c->cycles);
                val = (uint8_t)((val & ~0x40u) | i8035_get_in2_bit6(&hw->audio->mcu));
            }
            return val;
        }
        case 0x7D80u: return hw->dsw0;
        default:      return 0xFFu;
    }
}

void dkong_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    DkongHW *hw = (DkongHW *)c->user;

    if (addr >= 0x7400u && addr < 0x7800u) {
        /* Video RAM backing store is already updated in rt_w8() */
        return;
    }
    hw->mmio_writes++;

    if (addr >= 0x7800u && addr <= 0x780Fu) {
        dma_write_reg(c, hw, (uint8_t)(addr & 0x0Fu), val);
        return;
    }

    if (addr >= 0x7D00u && addr <= 0x7D07u) {
        uint8_t bit_idx = (uint8_t)(addr & 7u);
        uint8_t bit = (uint8_t)(1u << bit_idx);
        if (val & 1u) hw->sound_bits |= bit;
        else hw->sound_bits &= (uint8_t)(~bit);
        if (hw->audio) {
            dkong_audio_catchup(hw->audio, c->cycles);
            i8035_set_6h_bit(&hw->audio->mcu, bit_idx, val & 1u);
            if (bit_idx <= 2u) {
                dkong_audio_set_discrete(hw->audio, bit_idx, val & 1u);
            }
        }
        return;
    }

    switch (addr) {
        case 0x7C00u:
            hw->sound_latch = val;
            if (hw->audio) {
                dkong_audio_catchup(hw->audio, c->cycles);
                i8035_set_cmd(&hw->audio->mcu, val);
            }
            break;
        case 0x7C80u: hw->grid_color = (uint8_t)((val & 7u) ^ 7u); break;
        case 0x7D80u:
            hw->sound_irq = val;
            if (hw->audio) {
                dkong_audio_catchup(hw->audio, c->cycles);
                i8035_set_irq(&hw->audio->mcu, val != 0u);
            }
            break;
        case 0x7D81u: hw->grid_enable = val & 1u; break;
        case 0x7D82u: hw->flipscreen = val & 1u; break;
        case 0x7D83u: hw->sprite_bank = val & 1u; break;
        case 0x7D84u:
            hw->nmi_mask = val & 1u;
            if (!hw->nmi_mask) {
                c->nmi_pending = 0u;
            }
            break;
        case 0x7D85u: {
            /* p8257_drq_w: drives both DREQ0 and DREQ1 */
            if (val & 1u) {
                hw->dma.request |= 0x03u;
                if ((hw->dma.transfer_mode & hw->dma.request & 0x0Fu) != 0u) {
                    dkong_dma_run(c, hw);
                }
            } else {
                hw->dma.request &= (uint8_t)(~0x03u);
            }
            break;
        }
        case 0x7D86u:
            hw->palette_bank = (uint8_t)((hw->palette_bank & ~1u) | (val & 1u));
            break;
        case 0x7D87u:
            hw->palette_bank = (uint8_t)((hw->palette_bank & ~2u) | ((val & 1u) << 1));
            break;
        default:
            break;
    }
}
