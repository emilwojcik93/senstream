/* browse_in.h - what browse.c (pages, player) and options.c (settings, lists to pick from, the player's menu) share. */
#pragma once
/* short names here, long ones for the linker. Before anything is included, so that a struct with such a member has the same one everywhere */
#define px ui_px
#define py ui_py
#define pw ui_pw
#define ph ui_ph
#define tile ui_tile
#define moving ui_is_moving
#define now ui_now
#define pl ui_pl
#define touched ui_touched
#define words ui_words
#define field ui_field
#define shift ui_shift
#define signs ui_signs
#define on_page ui_on_page
#include "browse.h"
#include "subs.h"

/* ---- colours ---- */
typedef struct { const char *name; u32 ink, dim, faint, card, lift, back, accent, on, red; } theme;      /* on: what is written on the accent colour */
#define THEME_COUNT 8
extern const theme THEMES[THEME_COUNT];
extern theme ui_look;                                  /* the one in use */
#define INK ui_look.ink
#define DIM ui_look.dim
#define FAINT ui_look.faint
#define CARD ui_look.card
#define LIFT ui_look.lift
#define BACK ui_look.back
#define BLUE ui_look.accent
#define ON ui_look.on
#define RED ui_look.red
#define EDGE 24.0f

/* ---- the frame that is put together. All with LOCK_UI ---- */
extern float px, py, pw, ph;
extern int tile;
extern volatile int moving;
extern u32 now, touched;
extern ui_player pl;
extern char words[100];
extern int field, shift, signs;
extern int on_page;                                    /* 1: what is drawn now lies on a page that scrolls, so its press waits for the lift */

enum { H_NONE, H_FULL, H_BACK, H_SETTINGS, H_CARD, H_ALL, H_AGAIN, H_PLAY, H_PLAY_START, H_KEY, H_FIELD, H_CHECK, H_CONNECT, H_LOGIN, H_USE_PASSWORD, H_USE_CODE, H_OTHER,
  H_SET, H_LESS, H_MORE, H_LOGOUT, H_CLIP, H_QUIT, H_TOGGLE, H_LATER, H_EARLIER, H_BAR, H_NEXT, H_OPEN_PLAYER, H_STOP, H_SEARCH, H_FIND,
  H_USERS, H_USER, H_ADD_USER, H_CANCEL_ADD, H_TRACK, H_PLAYED, H_SHUFFLE, H_UPDATE_OK, H_UPDATE_SKIP, H_MENU, H_PICK, H_PICK_CLOSE, H_DIGIT,
  H_CHIP, H_LETTER, H_FAV, H_CHAPTER, H_SEASON, H_UPNEXT, H_SKIP, H_RECENT, H_FORGET, H_GENRE, H_NOTHING };
typedef struct { short id; int a, b; float x, y, w, h; int scrolls; } spot;      /* scrolls: it lies on a page that scrolls */
#define clip_to ui_clip_to
#define hot ui_hot
#define to ui_to
#define centred ui_centred
#define button ui_button
#define roll ui_roll
#define dots ui_dots
#define keyboard ui_keyboard
#define text_field ui_text_field
#define scroll_with ui_scroll_with
void clip_to(float x, float y, float w, float h);
float hot(int id, int a, int b, float x, float y, float w, float h);      /* this can be pressed; 0 to 1: how far it is pressed now */
float to(float a, float b, float ms);                  /* on its way from a to b */
void centred(int size, float cx, float y, const char *s, float most, u32 rgb, float a);
void button(int id, int a, float x, float y, float w, float h, const char *s, int strong);
void dots(float cx, float cy, float a);
void roll(float *at, float *v, float most);            /* moves on by itself after the finger has gone, and stops at the ends */
void scroll_with(float *at, float *v);                 /* what the finger moves up and down, from this frame on */
void keyboard(float bottom);
void text_field(int which, float y, const char *name, const char *text, const char *example);

/* ---- options.c ---- */
enum { L_NONE, L_QUALITY, L_SOUND_RATE, L_SOUND_LANG, L_SUB_LANG, L_VOICES, L_SUB_SIZE, L_SUB_COLOUR, L_SUB_EDGE, L_SUB_BACK, L_SUB_PLACE, L_THEME, L_FILM_BACK, L_TRACK_SOUND, L_TRACK_SUB, L_RATE, L_DRIVE_ASK, L_NAV, L_BACKING,
  L_PAGE = 100 };                                      /* from here on: browse.c's own lists, see page_list */
void options_start(void);                              /* after settings_load */
void options_settings(float top, float bottom);        /* the page of the settings */
void options_settings_open(void);
int options_act(const spot *s);                        /* a UI_..., or -1: not one of its */
/* a list to pick from, over everything else; it is drawn last. tr: whose tracks, for L_TRACK_... */
void options_list(int which, tracks *tr);
int options_list_open(void);
void options_list_close(void);
void options_list_draw(void);
void options_menu(int open);                           /* the player's */
int options_menu_open(void);
void options_menu_draw(void);
sub_look options_subs(void);
/* browse.c's lists: how many, what they are called and which is picked; and what a pick does (a UI_...) */
typedef struct { const char *title; int count, at; } list_about;
list_about page_list(int which);
const char *page_list_name(int which, int i, char *room, int cap);
int page_list_pick(int which, int i);
