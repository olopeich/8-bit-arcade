#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_host.h"
#include "config.h"
#include "game_api.h"

static void apply_scenario_inputs(const GameDriver *drv, int frame, int is_play, int coin_frame) {
    GameInputs in;
    memset(&in, 0, sizeof(in));

    if (is_play) {
        if (frame >= coin_frame && frame <= coin_frame + 5) {
            in.coin = 1;
        }
        if (frame >= coin_frame + 30 && frame <= coin_frame + 35) {
            in.start1 = 1;
        }
        int act_start = coin_frame + 120;
        if (frame >= act_start) {
            if (drv->twin_stick) {
                int phase = ((frame - act_start) / 15) % 8;
                switch (phase) {
                    case 0: case 2: case 4:
                        in.up = 1;
                        break;
                    case 1: case 3: case 5:
                        in.r_up = 1;
                        break;
                    case 6:
                        in.right = 1;
                        in.r_right = 1;
                        break;
                    case 7:
                        in.left = 1;
                        in.r_left = 1;
                        break;
                }
            } else {
                int phase = ((frame - act_start) / 30) % 4;
                switch (phase) {
                    case 0: in.right = 1; break;
                    case 1: in.down  = 1; break;
                    case 2: in.left  = 1; break;
                    case 3: in.up    = 1; break;
                }
                if (((frame - act_start) % 45) < 6) {
                    in.jump = 1;
                }
                if (drv->num_buttons >= 2 && ((frame - act_start) % 60) < 6) {
                    in.button2 = 1;
                }
                if (drv->num_buttons >= 3 && ((frame - act_start) % 75) < 6) {
                    in.button3 = 1;
                }
            }
        }
    }

    drv->set_inputs(&in);
}

int main(int argc, char **argv) {
    const GameDriver *drv = game_get_driver();

    int max_frames = 30;
    const char *rom_dir = drv->default_rom_dir;
    const char *missing_path = drv->default_missing;
    const char *scenario = "attract";
    const char *dump_ppm = NULL;
    int is_play = 0;
    int coin_frame = 60;

    if (argc >= 2) {
        max_frames = atoi(argv[1]);
        if (max_frames <= 0) {
            fprintf(stderr, "[ERROR] Invalid frame count: %s\n", argv[1]);
            return 1;
        }
    }
    if (argc >= 3) {
        rom_dir = argv[2];
    }
    if (argc >= 4) {
        missing_path = argv[3];
    }
    if (argc >= 5) {
        scenario = argv[4];
        if (strcmp(scenario, "attract") == 0) {
            is_play = 0;
        } else if (strcmp(scenario, "play") == 0) {
            is_play = 1;
        } else {
            fprintf(stderr, "[ERROR] Unknown scenario: %s (use 'attract' or 'play')\n", scenario);
            return 1;
        }
    }
    if (argc >= 6 && argv[5][0] != '\0') {
        dump_ppm = argv[5];
    }
    if (argc >= 7 && atoi(argv[6]) > 0) {
        coin_frame = atoi(argv[6]);
    }

    const CpuHost *cpu = arcade_get_cpu_host();
    static DkongConfig cfg;
    dkong_config_defaults(&cfg);

    if (!drv->load_roms(rom_dir)) {
        return 1;
    }
    drv->audio_set_muted(1);
    cpu->reset(drv, &cfg, missing_path);

    uint64_t next_frame_cyc = 0;
    for (int frame = 0; frame < max_frames; frame++) {
        apply_scenario_inputs(drv, frame, is_play, coin_frame);
        next_frame_cyc += drv->cycles_per_frame;
        cpu->run(next_frame_cyc);
        drv->audio_catchup(cpu->get_cycles());

        uint32_t miss_key = 0, miss_from = 0;
        if (cpu->get_missing(&miss_key, &miss_from)) {
            if (miss_key > 0xFFFFu || miss_from > 0xFFFFu) {
                printf("[STOP] Game=%s | Scenario=%s | Frame %d | cycles=%llu | Missing PC=0x%06X from 0x%06X -> '%s'\n",
                       drv->id, scenario, frame, (unsigned long long)cpu->get_cycles(),
                       (unsigned)miss_key, (unsigned)miss_from, missing_path);
            } else {
                printf("[STOP] Game=%s | Scenario=%s | Frame %d | cycles=%llu | Missing PC=0x%04X from 0x%04X -> '%s'\n",
                       drv->id, scenario, frame, (unsigned long long)cpu->get_cycles(),
                       (unsigned)miss_key, (unsigned)miss_from, missing_path);
            }
            return 2;
        }
        cpu->on_vblank(drv);
    }

    if (dump_ppm) {
        cpu->render_frame(drv);
        if (!drv->save_ppm(dump_ppm)) {
            return 1;
        }
        printf("[VIDEO] Saved '%s' (%dx%d)\n", dump_ppm, drv->fb_w, drv->fb_h);
    }

    printf("[OK] Game=%s | Scenario=%s | %d frames | cycles=%llu | PC=0x%04X",
           drv->id, scenario, max_frames, (unsigned long long)cpu->get_cycles(), (unsigned)cpu->get_pc());
    if (drv->print_test_stats) {
        printf(" | ");
        drv->print_test_stats((uint64_t)max_frames, 0.0);
    }
    printf("\n");
    return 0;
}
