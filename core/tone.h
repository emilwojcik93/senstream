/* tone.h - what is done to the film's sound between the decoder and the car.
 * Plain C with nothing of the unit in it and no library, so tests/tone_test.py runs the same file on a PC.
 *
 * The limiter always works. The server doubles the level when it mixes 5.1 to stereo (its option DownMixAudioBoost is 2), so a loud
 * scene goes far above full scale. The MP3 keeps that; a decoder that gives 16 bits cuts it off, and that is heard as distortion. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  int level;                                           /* 1: the same loudness for every film */
  int night;                                           /* 1: loud scenes quieter, quiet ones louder, less bass */
  int speech;                                          /* 0 to 2: how much voices are lifted */
  int hiss;                                            /* 1: hiss is taken away while nothing else sounds up there */
  int whistle;                                         /* 1: steady whistling tones are taken out */
  int gain;                                            /* in tenths of a dB, for a song: what the server says that it needs */
} tone_set;
typedef struct { int loudness, gain, limit, notches, notch[3]; unsigned over; } tone_now;      /* tenths of a dB, tenths of a dB, the most the limiter took, Hz; samples above full scale */

#define TONE_BLOCK 48                                  /* sound goes through in blocks of this many frames */
#define TONE_DELAY (5 * TONE_BLOCK)                    /* and comes out this many frames later */
void tone_start(int hz, int same);                     /* a new stream; what was chosen stays. same: of the same film, so its loudness is known */
void tone_choose(const tone_set *s);                   /* from any thread, at any time */
/* takes 1 or 2 channels, gives 2; the number of frames given: all that make whole blocks. `to` needs room for frames + TONE_BLOCK */
int tone_run(const float *from, int frames, int channels, short *to);
void tone_tell(tone_now *t);
#ifdef __cplusplus
}
#endif
