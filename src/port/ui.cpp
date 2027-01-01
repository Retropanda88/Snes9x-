// Dibujo de la interfaz: imagenes (assets_data.h), paneles estirables y texto.
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <zlib.h>
#include "snes9x.h"
#include "font.h"
#include "assets_data.h"
#include "frontend.h"

static SDL_Texture *img[IMG_COUNT];
static SDL_Texture *font_tex = NULL;

static SDL_Texture *make_texture(SDL_Renderer *r, int w, int h, const void *rgba)
{
    SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t) return NULL;
    SDL_UpdateTexture(t, NULL, rgba, w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}

bool ui_init(SDL_Renderer *r)
{
    SDL_SetHint("SDL_RENDER_SCALE_QUALITY", "1");   // imagenes suavizadas
    for (int i = 0; i < IMG_COUNT; i++)
    {
        const AssetData &a = ASSETS[i];
        uLongf len = (uLongf) a.w * a.h * 4;
        Bytef *px = (Bytef *) malloc(len);
        if (!px || uncompress(px, &len, a.z, a.size) != Z_OK) { free(px); return false; }
        img[i] = make_texture(r, a.w, a.h, px);
        free(px);
        if (!img[i]) return false;
    }
    SDL_SetHint("SDL_RENDER_SCALE_QUALITY", "0");   // texto nitido

    // Atlas de la fuente 8x9 de Snes9x (16 columnas x 6 filas), en blanco
    static Uint32 atlas[128 * 54];
    memset(atlas, 0, sizeof(atlas));
    for (int y = 0; y < 54; y++)
        for (int x = 0; x < 128; x++)
            if (font[y][x] == '#') atlas[y * 128 + x] = 0xFFFFFFFFu;
    font_tex = make_texture(r, 128, 54, atlas);
    return font_tex != NULL;
}

void ui_image_size(int id, int *w, int *h) { *w = ASSETS[id].w; *h = ASSETS[id].h; }

void ui_image(SDL_Renderer *r, int id, const SDL_Rect &dst) { SDL_RenderCopy(r, img[id], NULL, &dst); }

void ui_image_alpha(SDL_Renderer *r, int id, const SDL_Rect &dst, Uint8 alpha)
{
    SDL_SetTextureAlphaMod(img[id], alpha);
    SDL_RenderCopy(r, img[id], NULL, &dst);
    SDL_SetTextureAlphaMod(img[id], 255);
}

// Panel estirable: los extremos conservan su forma y solo se estira el centro
void ui_panel(SDL_Renderer *r, int id, const SDL_Rect &d, int left, int right)
{
    int w = ASSETS[id].w, h = ASSETS[id].h;
    int dl = left * d.h / h, dr = right * d.h / h;
    if (dl + dr > d.w) { dl = d.w * left / (left + right); dr = d.w - dl; }
    SDL_Rect s1 = { 0, 0, left, h },          d1 = { d.x, d.y, dl, d.h };
    SDL_Rect s2 = { left, 0, w - left - right, h }, d2 = { d.x + dl, d.y, d.w - dl - dr, d.h };
    SDL_Rect s3 = { w - right, 0, right, h }, d3 = { d.x + d.w - dr, d.y, dr, d.h };
    SDL_RenderCopy(r, img[id], &s1, &d1);
    SDL_RenderCopy(r, img[id], &s2, &d2);
    SDL_RenderCopy(r, img[id], &s3, &d3);
}

void ui_fill(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c)
{
    SDL_Rect rc = { x, y, w, h };
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(r, &rc);
}

int ui_text_width(int scale, const char *s) { return (int) strlen(s) * 7 * scale; }

void ui_text(SDL_Renderer *r, int x, int y, int scale, SDL_Color c, const char *s)
{
    SDL_SetTextureColorMod(font_tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(font_tex, c.a);
    for (; *s; s++, x += 7 * scale)
    {
        unsigned char ch = (unsigned char) *s;
        if (ch < 32 || ch > 126) ch = '?';
        SDL_Rect src = { ((ch - 32) & 15) * 8, ((ch - 32) >> 4) * 9, 8, 9 };
        SDL_Rect dst = { x, y, 8 * scale, 9 * scale };
        SDL_RenderCopy(r, font_tex, &src, &dst);
    }
}

void ui_disc(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color c)
{
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (int y = -radius; y <= radius; y++)
    {
        int x = (int) sqrt((double)(radius * radius - y * y));
        SDL_RenderDrawLine(r, cx - x, cy + y, cx + x, cy + y);
    }
}

void ui_pill(SDL_Renderer *r, const SDL_Rect &rc, SDL_Color c)
{
    int rad = rc.h / 2;
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (int y = 0; y < rc.h; y++)
    {
        int dy = y - rad;
        int x = rad - (int) sqrt((double)(rad * rad - dy * dy > 0 ? rad * rad - dy * dy : 0));
        SDL_RenderDrawLine(r, rc.x + x, rc.y + y, rc.x + rc.w - 1 - x, rc.y + y);
    }
}
