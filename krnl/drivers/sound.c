// sound.c
// last updated: 13/12/2026
#include "sound.h"
#include "core/io.h"
#include "core/task.h"
#include "dlib/string.h"
// i don't even use the speakers and i am not sure if they even work
// so this is a big tbd for later
#define PIT_CH2_DATA 0x42
#define PIT_COMMAND 0x43
#define SPEAKER_PORT 0x61
extern volatile u64 timer_ticks__;
struct note_freq
{
    const char *name_;
    u32 hz_;
};
static const struct note_freq note_tbl__[] =
    {
        {"C4", 261}, {"C#4", 277}, {"D4", 294}, {"D#4", 311}, {"E4", 329}, {"F4", 349}, {"F#4", 370}, {"G4", 392}, {"G#4", 415}, {"A4", 440}, {"A#4", 466}, {"B4", 493}, {"C5", 523}, {"C#5", 554}, {"D5", 587}, {"D#5", 622}, {"E5", 659}, {"F5", 698}, {"F#5", 740}, {"G5", 784}, {"G#5", 830}, {"A5", 880}, {"A#5", 932}, {"B5", 987}, {"C6", 1046}, {0, 0}};
void sound__init(void)
{
    sound__stop();
}
void sound__tone_on(u32 freq_hz)
{
    if (freq_hz == 0)
    {
        sound__stop();
        return;
    }
    if (freq_hz < 20)
        freq_hz = 20;
    if (freq_hz > 20000)
        freq_hz = 20000;
    u32 divisor = 1193180 / freq_hz;
    outb(PIT_COMMAND, 0xB6);
    outb(PIT_CH2_DATA, (u8)(divisor & 0xFF));
    outb(PIT_CH2_DATA, (u8)((divisor >> 8) & 0xFF));
    u8 cur = inb(SPEAKER_PORT);
    if ((cur & 3) != 3)
        outb(SPEAKER_PORT, (u8)(cur | 3));
}
void sound__stop(void)
{
    u8 cur = inb(SPEAKER_PORT);
    outb(SPEAKER_PORT, (u8)(cur & 0xFC));
}
static void sound__wait_ms(u32 ms)
{
    if (ms > 5000U)
        ms = 5000U;
    u64 ticks = ((u64)ms + 9ULL) / 10ULL;
    if (ticks == 0)
        ticks = 1;
    u64 start = timer_ticks__;
    while ((timer_ticks__ - start) < ticks)
    {
        if (cur_task && task__pending_unblocked(cur_task))
            break;
        task__yield();
    }
}
void sound__beep(u32 freq_hz, u32 dur_ms)
{
    if (freq_hz == 0 || dur_ms == 0)
        return;
    sound__tone_on(freq_hz);
    sound__wait_ms(dur_ms);
    sound__stop();
}
static u32 grp_note_hz(const char *name, int len)
{
    for (int i = 0; note_tbl__[i].name_ != 0; i++)
    {
        if (strncmp(note_tbl__[i].name_, name, (usize)len) == 0 && note_tbl__[i].name_[len] == '\0')
            return note_tbl__[i].hz_;
    }
    return 0;
}
void sound__play_notes(const char *notes)
{
    if (!notes)
        return;
    if (strcmp(notes, "mario") == 0)
    {
        sound__beep(659, 100);
        sound__wait_ms(40);
        sound__beep(659, 100);
        sound__wait_ms(120);
        sound__beep(659, 100);
        sound__wait_ms(120);
        sound__beep(523, 100);
        sound__wait_ms(40);
        sound__beep(659, 120);
        sound__wait_ms(120);
        sound__beep(784, 150);
        sound__wait_ms(200);
        sound__beep(392, 150);
        sound__wait_ms(100);
        return;
    }
    if (strcmp(notes, "alert") == 0)
    {
        sound__beep(880, 80);
        sound__wait_ms(40);
        sound__beep(1174, 120);
        return;
    }
    if (strcmp(notes, "chime") == 0)
    {
        sound__beep(523, 80);
        sound__wait_ms(20);
        sound__beep(659, 80);
        sound__wait_ms(20);
        sound__beep(784, 120);
        return;
    }
    int i = 0;
    while (notes[i])
    {
        while (notes[i] == ' ' || notes[i] == '\t')
            i++;
        if (!notes[i])
            break;
        if (notes[i] == 'R' || notes[i] == 'r')
        {
            sound__stop();
            sound__wait_ms(120);
            i++;
            continue;
        }
        int start = i;
        while (notes[i] && notes[i] != ' ' && notes[i] != '\t')
            i++;
        int len = i - start;
        u32 hz = grp_note_hz(&notes[start], len);
        if (hz > 0)
        {
            sound__beep(hz, 120);
            sound__wait_ms(25);
        }
    }
}

// end