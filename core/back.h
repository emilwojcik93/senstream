/* back.h - what is drawn around a film's picture: see BACK_... in jelly.h */
#pragma once
#include "draw.h"
#ifdef __cplusplus
extern "C" {
#endif
/* the drawing thread, while a frame is put together. room: the whole place, film: the picture in it as it comes, bars and all; w 0: there is none
 * yet. art: a slot of art.c for the poster, -1: none. rgb: the theme's colour. light: how bright, 0 to 100. Gives what is to be seen of the picture: without its own bars, if they are covered */
rect back_draw(int kind, rect room, rect film, int art, float aspect, u32 rgb, int light, u32 ticks);
#ifdef __cplusplus
}
#endif
