/* ============================================================================
 * include/sound.h — Sound Card
 *
 * Purpose : Plays what programs hand in, several at the same time. Supports
 *           AC'97 cards, which QEMU and VirtualBox can both provide.
 *
 * Sound is 48000 frames per second. A frame is two 16-bit samples: left, right.
 * ============================================================================ */

#ifndef SOUND_H
#define SOUND_H

#include <stdint.h>

/* Find the card. Returns 0, or -1 if there is none. */
int  sound_init(void);

/* Queue sound of the running task. Waits while its queue is full; what is left
 * goes on playing when the task ends. Returns 0 or an error. */
int  sound_play(const int16_t *frames, uint32_t count);

/* Set the volume, 0 to 100, unless it is negative. Returns the volume. */
int  sound_volume(int percent);

/* Called by the timer 100 times per second */
void sound_tick(void);

/* A task has ended. `now` = do not play the rest of its sound. */
void sound_task_ended(int task, int now);

#endif /* SOUND_H */
