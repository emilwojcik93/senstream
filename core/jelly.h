/* jelly.h - the settings, the login, and what the Jellyfin server knows */
#pragma once
#include "http.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- settings, kept in data\settings.txt ---- */
typedef struct {
  char address[160], token[80], user[40], name[48], device[40];
  int check;                                           /* only a server whose certificate is valid */
  int quality;                                         /* in QUALITIES; the last of them is the rate that was typed. Or QUALITY_AUTO */
  int rate;                                            /* that one, in kbit/s */
  int sound_rate;                                      /* in SOUND_RATES */
  int sound_lang, sub_lang;                            /* in LANGS; 0: as the film has it, or no subtitles */
  int autoplay;                                        /* the next episode by itself */
  int delay;                                           /* ms that the pictures are held back, for speakers that lag */
  int drive_video;                                     /* 1: films also while driving, for a passenger. 0 unless the person has allowed it */
  int hardware;                                        /* the unit's own decoder for films, where it has filters for it */
  int level, night, speech, hiss, whistle;             /* what is done to the sound: tone.h */
  int sub_size, sub_colour, sub_edge, sub_back, sub_place, sub_delay;      /* how subtitles look: subs.h */
  int sub_burn;                                        /* 1: the server draws all subtitles into the picture, as before */
  int theme;                                           /* in THEMES, browse_in.h */
  int lib_sort, lib_desc;                              /* the order a library was last looked at in: SORT_..., and turned round */
  int remote;                                          /* 0 or 1, off at first: see options.c */
  int film_back;                                       /* what is around a film's picture: BACK_... */
  int film_light;                                      /* how bright that is, 0 to 100 */
  int small_film;                                      /* the unit's video plane shows the film in the small place as well */
  int background;                                      /* a film's sound goes on when the app is not on the screen */
  int hush;                                            /* the sound is silent while the navigation of Android Auto+ speaks: src/hush.c */
  int update_check;                                    /* 1: look for a newer version, and say so */
  char skip_update[16];                                /* the newer version that "Skip this version" was pressed for */
  int display;                                         /* 1: what plays is told to the driver display */
  int backing;                                         /* what is paused while the car has the reversing camera on the screen: BACKING_... */
  int detail;                                          /* 1: a line about the playing each second */
} settings;
enum { BACKING_NONE, BACKING_VIDEO, BACKING_ALL };
/* black; light in the colours of the film's edges, which follows it; the film itself, large and blurred; its poster; the theme's colour; nothing: the car's own background */
enum { BACK_BLACK, BACK_GLOW, BACK_BLUR, BACK_ART, BACK_THEME, BACK_CAR, BACK_COUNT };
/* how much a film may take, and how wide it is for that. A width above 736 only for the unit's own decoder */
typedef struct { int kbit, width; } quality;
#define QUALITY_COUNT 10
#define QUALITY_AUTO QUALITY_COUNT                     /* shown first, but stored last: the others are in settings files already */
#define RATE_LEAST 300
#define RATE_MOST 20000
extern const quality QUALITIES[QUALITY_COUNT];
#define SOUND_RATE_COUNT 4
extern const int SOUND_RATES[SOUND_RATE_COUNT];        /* kbit/s */
quality quality_now(int lower);                        /* what is asked for: with the typed rate, and within what the unit can do. lower: Automatic has gone down a step */
extern settings g_set;
extern int jelly_plane;                                /* 1: this unit can put films on its video plane (video.c) */
extern volatile int jelly_refused;                     /* not 0: it was refused for this film (video.c), so the processor's limits; player.c ends it */
/* the other people signed in on this unit; g_set has the one using it now */
typedef struct { char address[160], token[80], user[40], name[48], device[40]; int check; } login;
#define OTHERS 3
extern login g_others[OTHERS];
extern int g_other_count;
void settings_load(void);
#ifndef APP_BUILD
#define APP_BUILD "unknown"                            /* build.py gives the short commit */
#endif
const char *ident(void);                               /* this install: 4 of 0-9 A-F, made at the first start and kept. No number of the unit */
void unlike(u8 *p, u32 n);                             /* numbers that are not those of the last time, for names. They need not be secret, so the clock will do if there are none better */
void settings_save(void);
void settings_tell(void);                              /* into the log, without server, user and token */
typedef struct { const char *name, *code, *other; } language;
#define LANG_COUNT 24
extern const language LANGS[LANG_COUNT];

/* ---- what there is to see and hear ---- */
enum { T_MOVIE, T_SERIES, T_SEASON, T_EPISODE, T_ALBUM, T_ARTIST, T_SONG, T_FOLDER, T_PLAYLIST, T_OTHER, T_BOXSET, T_PERSON, T_GENRE, T_LIBRARY };
typedef struct {
  char id[36], art[36], tag[36], wide[36];             /* art: whose picture it is, "" for none. wide: the tag of a film's wide one */
  char series[36];
  char name[100], sub[72];
  int type, playable, played, number, season;
  u32 length, at;                                      /* ms; at: how far it has been seen */
  int gain;                                            /* tenths of a dB that a song needs, by the server; 0: it does not say */
  int pick_sound, pick_subs;                           /* 0: as the settings say. Else the stream's Index + 1; pick_subs -1: none */
  int fav, unplayed;                                   /* unplayed: a series' episodes not seen */
  char of[100];                                        /* a song's album, an episode's series */
  int lower;                                           /* 1: Automatic has gone down a step for it */
  u32 dry;                                             /* the player's: the tick when it last ran dry, 0: not yet */
} item;
/* what a film can be played with, and what it is made of */
typedef struct { int index, text; char name[64], about[40], lang[8]; } track;      /* index: the stream's. text: subtitles that can be sent as text */
#define TRACKS 24
typedef struct { char id[36], video[64]; int sound_count, sub_count, sound_at, sub_at; track sounds[TRACKS], subs[TRACKS]; } tracks;      /* at: the one picked; sub_at -1: none */
extern tracks g_tracks;                                /* of the film in the player; LOCK_UI. id "": not known (yet) */
enum { SHAPE_TALL, SHAPE_SQUARE, SHAPE_WIDE, SHAPE_LIST };
typedef struct {
  char title[64], parent[36];
  int shape, count, total, cap;
  item *items;
  float x, v;                                          /* how far it has been pushed aside */
} row;
#define ROWS 16
enum { FILL_HOME, FILL_GRID, FILL_SERIES, FILL_ALBUM, FILL_MOVIE, FILL_SEARCH, FILL_LIBRARY };      /* FILL_SEARCH: for about.name */
/* the kinds of library; a library's card has it in item.number */
enum { LIB_MIXED, LIB_MOVIES, LIB_TV, LIB_MUSIC, LIB_HOMEVIDEOS, LIB_MUSICVIDEOS, LIB_BOXSETS, LIB_PLAYLISTS };
enum { MODE_MAIN, MODE_SECOND, MODE_THIRD };           /* films: films, collections. series: shows, episodes, next up. music: below */
enum { MUSIC_ALBUMS, MUSIC_ARTISTS, MUSIC_PLAYLISTS, MUSIC_SONGS, MUSIC_GENRES };
enum { FILTER_ALL, FILTER_UNPLAYED, FILTER_PLAYED, FILTER_FAVOURITE, FILTER_RESUMABLE, FILTER_COUNT };
enum { SORT_NAME, SORT_ADDED, SORT_RELEASED, SORT_RATING, SORT_LENGTH, SORT_RANDOM, SORT_COUNT };
typedef struct {                                       /* how a library is looked at. season: a series' page, 1 + which one, 0: the one that is next */
  int kind, mode, filter, sort, desc, season;
  char letter;                                         /* 0: all; '#': what comes before A */
  char genre[36], genre_name[48];
} libview;
typedef struct { char id[36], name[48]; u32 ms; } choice;      /* a genre, a season (ms: its number), a chapter (ms: where it begins) */
typedef struct page {
  int kind, fill, busy, loaded, dropped;               /* busy: the worker has it. Its rows are the worker's then, but for a grid that only grows */
  item about;                                          /* what the page is of */
  char text[900], error[200];
  int rows;
  row r[ROWS];
  float y, vy;
  libview v;                                           /* how a library is looked at */
  int more;                                            /* a grid: the next part is wanted */
  tracks t;                                            /* a film's */
  choice *list;                                        /* genres, seasons or chapters; set once, under LOCK_UI */
  int list_count, season;                              /* season: which one of them is shown */
  char facts[160];                                     /* rating, age, genres */
  item up;                                             /* a series: the episode that is next; id "": none */
  row strip;                                           /* only its x and v: how far the seasons or chapters are pushed aside */
} page;
void page_free(page *p);

/* ---- the login ---- */
enum { LOGIN_NONE, LOGIN_WORKING, LOGIN_CODE, LOGIN_IN, LOGIN_FAILED, LOGIN_NO_CODES };
extern volatile int login_state;
extern char login_code[12], login_text[200], login_server[64];

void jelly_start(void);                                /* the worker */
/* all of these come back at once; the worker does it */
void jelly_fill(page *p);
void jelly_connect(void);                              /* reaches the server at g_set.address and asks for a Quick Connect code */
void jelly_password(const char *name, const char *password);
void jelly_logout(void);                               /* then the next one who is signed in, if there is one */
extern volatile int login_switching;                   /* 1 from jelly_switch until it is done */
void jelly_switch(int other);                          /* g_others[other] uses it now, and the one before goes to their place */
void jelly_add(void);                                  /* the one using it goes to g_others, and a new one can sign in */
void jelly_cancel(void);
enum { REPORT_START, REPORT_PROGRESS, REPORT_STOP };
int jelly_who(void);                                   /* the login used now, as a number that changes with every change of login */
void jelly_report(int what, const item *i, const char *session, u32 at, int paused, int who);      /* who: jelly_who when it began to play. Sent only with that login */
void jelly_played(const item *i);                     /* tells the server i->played */
void jelly_favourite(const item *i);                   /* tells the server i->fav */
/* the parts of a film that can be skipped, as the server knows them. LOCK_UI */
#define SEGMENTS 8
typedef struct { char id[36]; int count; struct { u32 from, till; int credits; } s[SEGMENTS]; } segments;
extern segments g_segments;
void jelly_segments(const char *id);                   /* asks for them */

/* for threads of their own, with a connection of their own */
int jelly_server(server *s);
int jelly_login(server *s, char *auth, int cap);       /* the server and the header line that says who we are, of one login also while it switches. 0: no server */
/* where to stream it from; 0: it cannot be found out, http_error says why */
int jelly_stream(http *h, const item *i, u32 from, const char *session, char *path, int cap, int *subs);      /* *subs: the text subtitles to fetch beside it, -1: none */
int jelly_subs(char *path, int cap, const item *i, int index);      /* where they are, all of them from the film's beginning */
int jelly_next(http *h, const item *after, item *next);      /* the episode after this one; 0: there is none */
/* the items with these ids, in this order, at most 20; those that the server does not have are left out. How many, -1: it did not work */
int jelly_items(http *h, const char (*ids)[36], int count, item *out);
#ifdef __cplusplus
}
#endif
