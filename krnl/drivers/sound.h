// sound.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void sound__init(void);
void sound__tone_on(u32 freq_hz);
void sound__stop(void);
void sound__beep(u32 freq_hz, u32 dur_ms);
void sound__play_notes(const char *notes);

// end