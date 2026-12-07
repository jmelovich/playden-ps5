/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PW_INPUT_MAP_H
#define PW_INPUT_MAP_H
/* The input event type of prospero-win's src/pw_input_map.h, without the profile parser: all that Playden's copy of
 * the Steam Input overlay (pw_sc_input.c) uses. Keep it the same as prospero-win's. */
#include <stdint.h>
enum { PW_INPUT_MAP_KEY = 1, PW_INPUT_MAP_MOUSE_MOVE, PW_INPUT_MAP_MOUSE_BUTTON, PW_INPUT_MAP_MOUSE_WHEEL };
typedef struct PwInputMapEvent {
    uint32_t type;
    uint32_t code;
    int32_t x, y;
    uint32_t down;
} PwInputMapEvent;
#endif
