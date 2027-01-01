#ifndef FRONTEND_H
#define FRONTEND_H
#include "sdl_inc.h"

// main.cpp
void log_msg(const char *fmt, ...);

// stubs.cpp (capa de plataforma)
bool audio_open(void);
void audio_close(void);
void audio_push_frame(void);
void audio_flush(void);
void save_sram(void);

// ui.cpp
bool ui_init(SDL_Renderer *r);
void ui_image_size(int id, int *w, int *h);
void ui_image(SDL_Renderer *r, int id, const SDL_Rect &dst);
void ui_image_alpha(SDL_Renderer *r, int id, const SDL_Rect &dst, Uint8 alpha);
void ui_panel(SDL_Renderer *r, int id, const SDL_Rect &dst, int left, int right);
void ui_text(SDL_Renderer *r, int x, int y, int scale, SDL_Color c, const char *s);
int  ui_text_width(int scale, const char *s);
void ui_fill(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c);
void ui_disc(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color c);
void ui_pill(SDL_Renderer *r, const SDL_Rect &rc, SDL_Color c);

#endif
