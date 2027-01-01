// Snes9x para Android con SDL2: explorador de ROMs, controles tactiles y menu.
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include <string>
#include <vector>
#include <algorithm>

#include "snes9x.h"
#include "memmap.h"
#include "apu/apu.h"
#include "gfx.h"
#include "ppu.h"
#include "controls.h"
#include "snapshot.h"
#include "display.h"
#include "frontend.h"
#include "mando.h"
#include "assets_ids.h"

#ifndef SDL_TOUCH_MOUSEID
#define SDL_TOUCH_MOUSEID ((Uint32)-1)
#endif

// ------------------------------------------------------------------ log
static FILE *flog = NULL;
void log_msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n");
    if (flog)
    {
        va_start(ap, fmt); vfprintf(flog, fmt, ap); va_end(ap);
        fprintf(flog, "\n"); fflush(flog);
    }
}

// Si la app se cae, deja anotada la senal en el log
static void crash_handler(int sig)
{
    if (flog)
    {
        char msg[] = "CIERRE INESPERADO: senal 00\n";
        int n = sizeof(msg) - 1;
        msg[n - 3] = '0' + sig / 10 % 10; msg[n - 2] = '0' + sig % 10;
        if (write(fileno(flog), msg, n) < 0) { }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

// ------------------------------------------------------------------ estado
enum Scene { BROWSER, GAME, MENU, CREDITS, CONTROLS };
static SDL_Window   *win;
static SDL_Renderer *ren;
static SDL_Texture  *tex;
static int   W = 960, H = 540;
static Scene scene = BROWSER;
static bool  running = true, game_loaded = false;
static int   pad_mode = 2;                  // botones en pantalla: 0 nunca, 1 siempre, 2 auto
static Uint32 gamepad_time = 0;
static bool  using_gamepad = false, paused = false, rewinding = false;
static int   aspect = 0, turbo = 0, slot = 0;   // opciones guardadas
static Uint32 frame_count = 0;
static std::string toast;
static Uint32 toast_until = 0;

static const SDL_Color INK    = {  48,  46,  62, 255 };
static const SDL_Color GRAY   = { 120, 118, 135, 255 };
static const SDL_Color PURPLE = { 118,  92, 190, 255 };
static const SDL_Color WHITE  = { 240, 240, 245, 255 };
static const SDL_Color DIM    = { 150, 150, 170, 255 };
static const SDL_Color ACCENT = { 140, 110, 255, 255 };
static const SDL_Color PANEL  = {  34,  32,  50, 255 };

static void show_toast(const std::string &s) { toast = s; toast_until = SDL_GetTicks() + 2000; }
static int  text_scale(void) { int s = std::min(W, H) / 270; return s < 1 ? 1 : s; }

static bool pad_visible(void) { return pad_mode == 1 || (pad_mode == 2 && !using_gamepad); }
// El icono de menu se queda, salvo en "auto" mientras se juega con mando
static bool tool_visible(bool is_menu) { return pad_visible() || (is_menu && pad_mode == 0); }

static void save_options(void)
{
    FILE *f = fopen("snes9x_opciones.txt", "w");
    if (f) { fprintf(f, "%d %d %d %d\n", pad_mode, aspect, turbo, slot); fclose(f); }
}

static void load_options(void)
{
    int a = 2, b = 0, c = 0, d = 0;
    FILE *f = fopen("snes9x_opciones.txt", "r");
    if (!f) return;
    if (fscanf(f, "%d %d %d %d", &a, &b, &c, &d) == 4)
    { pad_mode = abs(a) % 3; aspect = abs(b) % 3; turbo = abs(c) % 6; slot = abs(d) % 3; }
    fclose(f);
}

// ------------------------------------------------------------------ botones SNES
enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y, B_L, B_R, B_START, B_SELECT, B_COUNT };
static const char *const B_CMD[B_COUNT] = { "Up", "Down", "Left", "Right", "A", "B", "X", "Y", "L", "R", "Start", "Select" };
static bool sent[B_COUNT];

static void setup_controls(void)
{
    S9xUnmapAllControls();
    S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
    S9xSetController(1, CTL_NONE, 0, 0, 0, 0);
    for (int i = 0; i < B_COUNT; i++)
    {
        char name[32];
        snprintf(name, sizeof(name), "Joypad1 %s", B_CMD[i]);
        S9xMapButton(i + 1, S9xGetCommandT(name), false);
    }
    S9xVerifyControllers();
}

// ------------------------------------------------------------------ dedos (multitactil)
struct Finger { SDL_FingerID id; int x, y; };
static std::vector<Finger> fingers;

struct Pad
{
    int u;                       // unidad de medida
    int dx, dy, dr;              // cruceta
    int ax, ay, br, gap;         // rombo ABXY
    SDL_Rect l, r, start, select, tool[6], game;
};
enum { T_REW, T_FF, T_PAUSE, T_MENU, T_QSAVE, T_QLOAD, T_COUNT };

static Pad layout(void)
{
    Pad p;
    bool portrait = H > W;
    p.u = (portrait ? W : H);
    int u = p.u;
    p.dr  = u * 17 / 100;
    p.br  = u * 65 / 1000;
    p.gap = u * 115 / 1000;
    int bottom = H - u * 24 / 100;
    p.dx = u * 21 / 100;      p.dy = bottom;
    p.ax = W - u * 21 / 100;  p.ay = bottom;
    int sw = u * 17 / 100, sh = u * 9 / 100;
    int lw = u * 25 / 100, lh = lw * 2 / 3;
    int shoulder_y = portrait ? bottom - p.dr - lh * 3 / 2 : u * 2 / 100;
    SDL_Rect l = { u * 2 / 100, shoulder_y, lw, lh };
    SDL_Rect r = { W - u * 2 / 100 - lw, shoulder_y, lw, lh };
    SDL_Rect sel_rc = { W / 2 - sw, H - sh - u / 100, sw, sh };
    SDL_Rect start_rc = { W / 2, H - sh - u / 100, sw, sh };
    p.l = l; p.r = r; p.select = sel_rc; p.start = start_rc;
    int t = u * 9 / 100, g = t / 4;
    int tx = (W - (T_COUNT * t + (T_COUNT - 1) * g)) / 2;
    int ty = portrait ? shoulder_y - t * 3 / 2 : u * 2 / 100;
    for (int i = 0; i < T_COUNT; i++) { SDL_Rect tr = { tx + i * (t + g), ty, t, t }; p.tool[i] = tr; }

    // pantalla del juego
    int area_h = portrait ? W * 3 / 4 : H;
    int gw = W, gh = area_h;
    if (aspect != 1)
    {
        int an = aspect == 0 ? 4 : 8, ad = aspect == 0 ? 3 : 7;   // 4:3 u 8:7 (pixel cuadrado)
        if (gw * ad > gh * an) gw = gh * an / ad; else gh = gw * ad / an;
    }
    p.game = { (W - gw) / 2, portrait ? u * 4 / 100 : (H - gh) / 2, gw, gh };
    return p;
}

static bool in_rect(int x, int y, const SDL_Rect &r, int grow)
{
    return x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

static void touch_buttons(const Pad &p, bool *b)
{
    for (size_t i = 0; i < fingers.size(); i++)
    {
        int x = fingers[i].x, y = fingers[i].y;
        float dx = x - p.dx, dy = y - p.dy, d = sqrtf(dx * dx + dy * dy);
        if (d < p.dr * 1.35f && d > p.dr * 0.15f)
        {   // 8 direcciones
            if (dx >  d * 0.38f) b[B_RIGHT] = true;
            if (dx < -d * 0.38f) b[B_LEFT]  = true;
            if (dy >  d * 0.38f) b[B_DOWN]  = true;
            if (dy < -d * 0.38f) b[B_UP]    = true;
        }
        const int bx[4] = { p.ax + p.gap, p.ax, p.ax, p.ax - p.gap };
        const int by[4] = { p.ay, p.ay + p.gap, p.ay - p.gap, p.ay };
        const int id[4] = { B_A, B_B, B_X, B_Y };
        for (int k = 0; k < 4; k++)
        {
            int ex = x - bx[k], ey = y - by[k], rr = p.br * 5 / 4;
            if (ex * ex + ey * ey <= rr * rr) b[id[k]] = true;
        }
        if (in_rect(x, y, p.l, p.br / 2))      b[B_L] = true;
        if (in_rect(x, y, p.r, p.br / 2))      b[B_R] = true;
        if (in_rect(x, y, p.start, p.br / 6))  b[B_START] = true;
        if (in_rect(x, y, p.select, p.br / 6)) b[B_SELECT] = true;
    }
}

static void update_input(void)
{
    bool b[B_COUNT] = { false };
    if (pad_visible()) touch_buttons(layout(), b);

    const Uint8 *k = SDL_GetKeyboardState(NULL);
    static const SDL_Scancode keys[B_COUNT] = {
        SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
        SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_S, SDL_SCANCODE_A,
        SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_RETURN, SDL_SCANCODE_RSHIFT };
    for (int i = 0; i < B_COUNT; i++) if (k[keys[i]]) b[i] = true;

    for (int i = 0; i < B_COUNT; i++) if (mando_down(i)) b[i] = true;

    static const int TURBO_MASK[6] = { 0, 1 << B_A, 1 << B_B, (1 << B_A) | (1 << B_B), (1 << B_X) | (1 << B_Y),
                                       (1 << B_A) | (1 << B_B) | (1 << B_X) | (1 << B_Y) };
    for (int i = 0; i < B_COUNT; i++)
        if (b[i] && (TURBO_MASK[turbo] & (1 << i))) b[i] = (frame_count / 2) & 1;
    for (int i = 0; i < B_COUNT; i++)
        if (b[i] != sent[i])
        {
            sent[i] = b[i];
            S9xReportButton(i + 1, b[i]);
            static int logged = 0;      // las primeras pulsaciones quedan en log.txt
            if (b[i] && logged < 60) { logged++; log_msg("Al juego: %s", B_CMD[i]); }
        }
}

// ------------------------------------------------------------------ biblioteca
enum { TAB_GAMES, TAB_FAVS, TAB_SYS, TAB_SAVES, TAB_COUNT };   // mismo orden que la lamina
static const char *const TAB_NAME[TAB_COUNT] = { "JUEGOS", "FAVORITOS", "SISTEMA", "PARTIDAS" };
static const int TAB_ICON[TAB_COUNT] = { IMG_F_GAMES, IMG_F_FAVS, IMG_F_SYS, IMG_F_SAVES };
enum { SYS_PAD, SYS_CONTROLS, SYS_ASPECT, SYS_TURBO, SYS_SLOT, SYS_CREDITS, SYS_QUIT, SYS_COUNT };

struct Entry { std::string name, path; bool dir; };
static std::string cur_dir;
static std::vector<Entry> files, entries;      // carpeta actual / lo que se muestra
static std::vector<std::string> favs;
static int tab = TAB_GAMES, scroll = 0, sel = 0;

static bool is_rom(const char *n)
{
    const char *e = strrchr(n, '.');
    return e && (!strcasecmp(e, ".smc") || !strcasecmp(e, ".sfc") || !strcasecmp(e, ".fig") || !strcasecmp(e, ".swc"));
}

static bool entry_less(const Entry &a, const Entry &b)
{
    if (a.dir != b.dir) return a.dir;
    return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
}

static bool is_fav(const std::string &p) { return std::find(favs.begin(), favs.end(), p) != favs.end(); }

// ------------------------------------------------------------------ estados y rebobinado
static std::string state_path(void)
{
    static const char *const ext[3] = { ".000", ".001", ".002" };
    return S9xGetFilename(ext[slot], SNAPSHOT_DIR);
}

#define REW_SLOTS 60        // una foto cada 10 cuadros = unos 10 segundos
static std::vector<uint8> rew[REW_SLOTS];
static int rew_head = 0, rew_count = 0;
static uint32 rew_size = 0;

static void rewind_reset(void) { rew_head = rew_count = 0; }

static void rewind_capture(void)
{
    if (!rew_size) return;
    rew[rew_head].resize(rew_size);
    S9xFreezeGameMem(&rew[rew_head][0], rew_size);
    rew_head = (rew_head + 1) % REW_SLOTS;
    if (rew_count < REW_SLOTS) rew_count++;
}

static void rewind_step(void)
{
    if (!rew_count) return;
    rew_head = (rew_head + REW_SLOTS - 1) % REW_SLOTS;
    rew_count--;
    S9xUnfreezeGameMem(&rew[rew_head][0], rew_size);
    IPPU.RenderThisFrame = TRUE;
    S9xMainLoop();                      // un cuadro para mostrar donde estamos
    audio_flush();
}

static void quick_save(void)
{
    char msg[48];
    bool ok = S9xFreezeGame(state_path().c_str()) != 0;
    snprintf(msg, sizeof(msg), ok ? "Estado %d guardado" : "No se pudo guardar el estado %d", slot + 1);
    show_toast(msg);
}

static void quick_load(void)
{
    char msg[48];
    bool ok = S9xUnfreezeGame(state_path().c_str()) != 0;
    snprintf(msg, sizeof(msg), ok ? "Estado %d cargado" : "No hay estado %d", slot + 1);
    if (ok) rewind_reset();
    show_toast(msg);
}

static void open_controls(void);

static bool has_save(const std::string &rom)
{
    std::string base = rom.substr(0, rom.rfind('.'));
    struct stat st;
    static const char *const ext[4] = { ".srm", ".000", ".001", ".002" };
    for (int i = 0; i < 4; i++) if (!stat((base + ext[i]).c_str(), &st)) return true;
    return false;
}

static void build_view(void)
{
    entries.clear();
    if (tab == TAB_GAMES) entries = files;
    else if (tab == TAB_SAVES)
    {
        for (size_t i = 0; i < files.size(); i++)
            if (!files[i].dir && has_save(files[i].path)) entries.push_back(files[i]);
    }
    else if (tab == TAB_FAVS)
    {
        for (size_t i = 0; i < favs.size(); i++)
        {
            struct stat st;
            if (stat(favs[i].c_str(), &st)) continue;
            Entry e = { S9xBasename(favs[i].c_str()), favs[i], false };
            entries.push_back(e);
        }
        std::sort(entries.begin(), entries.end(), entry_less);
    }
}

static int item_count(void) { return tab == TAB_SYS ? (int) SYS_COUNT : (int) entries.size(); }

static void set_tab(int t)
{
    tab = (t + TAB_COUNT) % TAB_COUNT;
    scroll = 0; sel = 0;
    build_view();
}

static bool open_dir(const std::string &path)
{
    char real[PATH_MAX + 1];
    if (!realpath(path.c_str(), real)) return false;
    DIR *d = opendir(real);
    if (!d) return false;
    cur_dir = real;
    files.clear();
    struct dirent *de;
    while ((de = readdir(d)))
    {
        if (de->d_name[0] == '.') continue;
        std::string full = cur_dir + "/" + de->d_name;
        struct stat st;
        if (stat(full.c_str(), &st)) continue;
        Entry e = { de->d_name, full, S_ISDIR(st.st_mode) != 0 };
        if (e.dir || is_rom(de->d_name)) files.push_back(e);
    }
    closedir(d);
    std::sort(files.begin(), files.end(), entry_less);
    if (cur_dir != "/") { Entry up = { "..", cur_dir + "/..", true }; files.insert(files.begin(), up); }
    scroll = 0; sel = 0;
    build_view();
    return true;
}

static void load_favs(void)
{
    char line[PATH_MAX + 2];
    FILE *f = fopen("favoritos.txt", "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) favs.push_back(line);
    }
    fclose(f);
}

static void toggle_fav(int i)
{
    if (tab == TAB_SYS || i < 0 || i >= (int) entries.size() || entries[i].dir) return;
    std::string p = entries[i].path;
    std::vector<std::string>::iterator it = std::find(favs.begin(), favs.end(), p);
    bool add = it == favs.end();
    if (add) favs.push_back(p); else favs.erase(it);
    FILE *f = fopen("favoritos.txt", "w");
    if (f) { for (size_t k = 0; k < favs.size(); k++) fprintf(f, "%s\n", favs[k].c_str()); fclose(f); }
    show_toast(add ? "Agregado a favoritos" : "Quitado de favoritos");
    if (tab == TAB_FAVS) { build_view(); sel = 0; }
}

static void load_config(void)
{
    char line[PATH_MAX + 1] = "";
    FILE *f = fopen("snes9x_sdl2.cfg", "r");
    if (f) { if (fgets(line, sizeof(line), f)) line[strcspn(line, "\r\n")] = 0; fclose(f); }
    load_favs();
    if (line[0] && open_dir(line)) return;
    if (!open_dir("/sdcard")) open_dir(".");
}

static void save_config(void)
{
    FILE *f = fopen("snes9x_sdl2.cfg", "w");
    if (f) { fprintf(f, "%s\n", cur_dir.c_str()); fclose(f); }
}

static bool load_game(const std::string &path)
{
    if (game_loaded) save_sram();
    game_loaded = false;
    log_msg("Cargando %s", path.c_str());
    if (!Memory.LoadROM(path.c_str()))
    {
        log_msg("Error: LoadROM fallo");
        show_toast("No se pudo cargar la ROM");
        return false;
    }
    Memory.LoadSRAM(S9xGetFilename(".srm", SRAM_DIR));
    setup_controls();
    memset(sent, 0, sizeof(sent));
    audio_flush();
    S9xSetSoundMute(FALSE);
    game_loaded = true;
    paused = false;
    rew_size = S9xFreezeSize();
    rewind_reset();
    scene = GAME;
    log_msg("ROM cargada: %s", Memory.ROMName);
    return true;
}

// ---------- disposicion ----------
struct Lib
{
    int u, s, cols, cw, ch, top;
    SDL_Rect header, tabs, path;
};

static Lib lib_layout(void)
{
    Lib l;
    l.u = std::min(W, H);
    l.s = text_scale();
    int hw = std::min(W * 94 / 100, l.u * 115 / 100);
    SDL_Rect header = { (W - hw) / 2, l.u / 60, hw, hw * 60 / 612 };
    l.header = header;
    int th = l.u * 19 / 100;
    int tw = std::min(W, l.u * 135 / 100);
    SDL_Rect tabs = { (W - tw) / 2, header.y + header.h + l.u / 60, tw, th };
    l.tabs = tabs;
    SDL_Rect path = { W / 50, tabs.y + tabs.h + l.u / 80, W - W / 25, l.u * 8 / 100 };
    l.path = path;
    l.top = path.y + path.h + l.u / 60;
    l.cols = std::max(2, W / (l.u * 36 / 100));
    l.cw = (W - W / 25) / l.cols;
    l.ch = l.cw * 80 / 100;
    return l;
}

static SDL_Rect card_rect(const Lib &l, int i)
{
    if (tab == TAB_SYS)
    {
        int cols = W > H ? 2 : 1;
        int bw = cols == 2 ? W * 44 / 100 : W * 84 / 100, bh = l.u * 11 / 100;
        int x0 = (W - cols * bw - (cols - 1) * bh / 4) / 2;
        SDL_Rect r = { x0 + (i % cols) * (bw + bh / 4), l.top + (i / cols) * (bh + bh / 4), bw, bh };
        return r;
    }
    SDL_Rect r = { W / 50 + (i % l.cols) * l.cw, l.top + (i / l.cols) * l.ch - scroll, l.cw, l.ch };
    return r;
}

static void clamp_scroll(void)
{
    Lib l = lib_layout();
    int rows = tab == TAB_SYS ? 0 : ((int) entries.size() + l.cols - 1) / l.cols;
    int max = rows * l.ch - (H - l.top);
    if (scroll > max) scroll = max;
    if (scroll < 0) scroll = 0;
}

// ---------- dibujo ----------
// Encaja la imagen dentro de la caja sin deformarla
static SDL_Rect fit_image(int id, const SDL_Rect &box)
{
    int iw, ih;
    ui_image_size(id, &iw, &ih);
    int w = box.w, h = w * ih / iw;
    if (h > box.h) { h = box.h; w = h * iw / ih; }
    SDL_Rect r = { box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h };
    ui_image(ren, id, r);
    return r;
}

static std::string clip_text(const std::string &t, int max_w, int s)
{
    size_t maxc = max_w > 0 ? max_w / (7 * s) : 0;
    if (t.size() <= maxc) return t;
    return maxc > 2 ? t.substr(0, maxc - 2) + ".." : t.substr(0, maxc);
}

static void text_center(int cx, int y, int s, SDL_Color c, const std::string &t)
{
    ui_text(ren, cx - ui_text_width(s, t.c_str()) / 2, y, s, c, t.c_str());
}

// Nombre sin extension ni etiquetas tipo (USA) [!]
static std::string pretty_name(const std::string &file)
{
    std::string n = file.substr(0, file.rfind('.'));
    size_t cut = n.find_first_of("([");
    if (cut != std::string::npos && cut > 0) n = n.substr(0, cut);
    for (size_t i = 0; i < n.size(); i++) if (n[i] == '_') n[i] = ' ';
    while (!n.empty() && n[n.size() - 1] == ' ') n.erase(n.size() - 1);
    return n;
}

static std::vector<std::string> wrap_two(const std::string &t, size_t maxc)
{
    std::vector<std::string> out;
    std::string rest = t;
    while (!rest.empty() && out.size() < 2)
    {
        if (rest.size() <= maxc) { out.push_back(rest); break; }
        size_t cut = rest.rfind(' ', maxc);
        if (cut == std::string::npos || cut == 0 || out.size() == 1) cut = maxc;
        std::string line = rest.substr(0, cut);
        rest = rest.substr(cut);
        while (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
        if (out.size() == 1 && !rest.empty() && line.size() > 2) line = line.substr(0, line.size() - 2) + "..";
        out.push_back(line);
    }
    return out;
}

// Posicion de la etiqueta blanca dentro de cada cartucho (en pixeles de la imagen)
static const SDL_Rect LABEL[4] = { { 20, 9, 190, 57 }, { 43, 3, 147, 60 }, { 43, 3, 147, 60 }, { 40, 3, 147, 60 } };

static void draw_cartridge(const Entry &e, const SDL_Rect &box)
{
    unsigned h = 0;
    for (size_t i = 0; i < e.name.size(); i++) h = h * 31 + (unsigned char) e.name[i];
    int k = h % 4, iw, ih;
    ui_image_size(IMG_CART0 + k, &iw, &ih);
    SDL_Rect r = fit_image(IMG_CART0 + k, box);
    SDL_Rect lab = { r.x + LABEL[k].x * r.w / iw, r.y + LABEL[k].y * r.h / ih, LABEL[k].w * r.w / iw, LABEL[k].h * r.h / ih };
    lab.y += lab.h / 5; lab.h -= lab.h / 5;       // debajo de la franja de color

    std::string name = pretty_name(e.name);
    int s = std::max(1, std::min(lab.h / 19, lab.w / 56));
    std::vector<std::string> lines = wrap_two(name, std::max(1, (lab.w - 4) / (7 * s)));
    int y = lab.y + (lab.h - (int) lines.size() * 9 * s) / 2;
    for (size_t i = 0; i < lines.size(); i++, y += 9 * s)
        text_center(lab.x + lab.w / 2, y, s, INK, lines[i]);

    if (is_fav(e.path))
    {   // estrella recortada de la carpeta de favoritos
        SDL_Rect star = { r.x + r.w - r.w / 7, r.y - r.h / 12, r.w / 6, r.w / 6 };
        SDL_Color c = { 150, 110, 240, 255 };
        ui_disc(ren, star.x + star.w / 2, star.y + star.h / 2, star.w / 2, c);
        int ss = std::max(1, star.w / 12);
        ui_text(ren, star.x + star.w / 2 - 4 * ss, star.y + star.h / 2 - 3 * ss, ss, WHITE, "*");
    }
}

// Botones con los paneles de la lamina (el seleccionado lleva el mando y el brillo morado)
static void draw_menu_button(const SDL_Rect &r, bool selected, const char *label)
{
    if (selected) ui_panel(ren, IMG_P_SEL, r, 88, 24);
    else          ui_panel(ren, IMG_P_NORM, r, 24, 24);
    int pad = selected ? 88 * r.h / 84 : r.h / 4;
    int s = std::max(1, std::min(r.h / 22, (r.w - pad - r.h / 4) / std::max(1, ui_text_width(1, label))));
    ui_text(ren, r.x + pad + (r.w - pad - r.h / 8 - ui_text_width(s, label)) / 2, r.y + (r.h - 9 * s) / 2, s, INK, label);
}

static const char *sys_label(int i);

// ---------- mapeo del mando ----------
enum { C_ALL = ACT_COUNT, C_RESET, C_BACK, C_COUNT };
static Scene  controls_from = BROWSER;
static int    capture = -1, controls_return_sel = 0;
static bool   wizard = false;
static Uint32 capture_from = 0, capture_until = 0;
static std::string last_input = "nada todavia";

static void open_controls(void)
{
    controls_from = scene;
    controls_return_sel = sel;
    scene = CONTROLS; sel = 0; capture = -1; wizard = false;
}

static void close_controls(void) { scene = controls_from; sel = controls_return_sel; capture = -1; }

static void start_capture(int a)
{
    capture = a; sel = a;
    capture_from = SDL_GetTicks() + 250;
    capture_until = SDL_GetTicks() + 6000;
}

static void finish_capture(const Bind &b)
{
    if (SDL_GetTicks() < capture_from) return;
    mando_assign(capture, b);
    if (wizard && capture + 1 < ACT_COUNT) start_capture(capture + 1);
    else { capture = -1; wizard = false; }
}

static void controls_activate(int i)
{
    if (capture >= 0) { capture = -1; wizard = false; return; }     // tocar de nuevo cancela
    if (i < ACT_COUNT) start_capture(i);
    else if (i == C_ALL) { wizard = true; start_capture(0); }
    else if (i == C_RESET) { mando_reset(); show_toast("Controles restablecidos"); }
    else if (i == C_BACK) close_controls();
}

static int controls_cols(void) { return W > H ? 3 : 2; }

static SDL_Rect controls_rect(int i)
{
    int cols = controls_cols(), rows = (C_COUNT + cols - 1) / cols;
    int u = std::min(W, H), top = u * 12 / 100, bottom = u * 9 / 100;
    int cell = (H - top - bottom) / rows;
    int bw = W * 96 / 100 / cols;
    SDL_Rect r = { W * 2 / 100 + (i % cols) * bw + 3, top + (i / cols) * cell, bw - 6, std::min(cell - 4, u * 12 / 100) };
    return r;
}

static void draw_controls(void)
{
    int s = text_scale();
    if (capture >= 0 && SDL_GetTicks() > capture_until) { capture = -1; wizard = false; }
    std::string title = capture >= 0 ? std::string("Pulsa el boton para: ") + mando_action_name(capture)
                                     : std::string("MANDO - toca una funcion para cambiarla");
    int ts = std::max(1, std::min(s, W / std::max(1, ui_text_width(1, title.c_str()) + 20)));
    text_center(W / 2, std::min(W, H) / 25, ts, PURPLE, title);
    for (int i = 0; i < C_COUNT; i++)
    {
        std::string label;
        if (i < ACT_COUNT) label = std::string(mando_action_name(i)) + ": " + (i == capture ? "..." : mando_bind_name(i));
        else label = i == C_ALL ? "Asignar todos" : i == C_RESET ? "Restablecer" : "Volver";
        draw_menu_button(controls_rect(i), i == sel, label.c_str());
    }
    char count[32];
    snprintf(count, sizeof(count), "%d", SDL_NumJoysticks());
    std::string info = std::string(count) + " mando(s)  -  ultimo: " + last_input;
    int is = std::max(1, std::min(s, W / (ui_text_width(1, info.c_str()) + 20)));
    text_center(W / 2, H - std::min(W, H) / 16, is, GRAY, info);
}

static const char *sys_label(int i)
{
    static const char *const TXT_ASPECT[3] = { "Imagen: 4:3", "Imagen: estirada", "Imagen: pixel 8:7" };
    static const char *const TXT_TURBO[6] = { "Turbo: NO", "Turbo: A", "Turbo: B", "Turbo: A y B", "Turbo: X y Y", "Turbo: A B X Y" };
    static const char *const TXT_SLOT[3] = { "Ranura de estado: 1", "Ranura de estado: 2", "Ranura de estado: 3" };
    static const char *const TXT_PAD[3] = { "Botones en pantalla: NO", "Botones en pantalla: SI", "Botones en pantalla: AUTO" };
    if (i == SYS_PAD)     return TXT_PAD[pad_mode];
    if (i == SYS_CONTROLS) return "Mando / Botones";
    if (i == SYS_ASPECT)  return TXT_ASPECT[aspect];
    if (i == SYS_TURBO)   return TXT_TURBO[turbo];
    if (i == SYS_SLOT)    return TXT_SLOT[slot];
    if (i == SYS_CREDITS) return "Creditos";
    return "Salir";
}

// Cambia una opcion y la guarda; devuelve false si la entrada no es una opcion
static bool change_option(int i)
{
    if (i == SYS_PAD)         pad_mode = (pad_mode + 1) % 3;
    else if (i == SYS_ASPECT) aspect = (aspect + 1) % 3;
    else if (i == SYS_TURBO)  turbo = (turbo + 1) % 6;
    else if (i == SYS_SLOT)   slot = (slot + 1) % 3;
    else return false;
    save_options();
    return true;
}

// ---------- creditos ----------
static void draw_credits(void)
{
    static const char *const LINES[] = {
        "#PORT ANDROID / SDL2", "RetroPanda", "",
        "#EMULADOR", "Snes9x 1.61 - equipo Snes9x", "Licencia Snes9x (uso no comercial)", "",
        "#INCLUIDOS", "SNES SPC700 / DSP - Shay Green (blargg)", "Chips especiales - byuu y neviksti",
        "SDL2 - Sam Lantinga y comunidad SDL", "zlib - J-L. Gailly y Mark Adler", "Fuente de texto de Snes9x", "",
        "#ARTE DE LA INTERFAZ", "Laminas aportadas por RetroPanda" };
    const int n = sizeof(LINES) / sizeof(LINES[0]);
    int u = std::min(W, H);
    int hw = std::min(W * 94 / 100, u * 110 / 100);
    SDL_Rect header = { (W - hw) / 2, u / 40, hw, hw * 60 / 612 };
    ui_image(ren, IMG_HEADER, header);
    int top = header.y + header.h + u / 40;
    int lh = (H - top - u / 12) / n;
    int s = std::max(1, std::min(lh / 11, (W - 20) / ui_text_width(1, "Licencia Snes9x (uso no comercial) ")));
    for (int i = 0; i < n; i++)
    {
        bool title = LINES[i][0] == '#';
        text_center(W / 2, top + i * lh, s, title ? PURPLE : INK, LINES[i] + (title ? 1 : 0));
    }
    text_center(W / 2, H - u / 20, std::max(1, s / 2 + 1), GRAY, "Toca para volver");
}

static void draw_browser(void)
{
    Lib l = lib_layout();

    // Tarjetas (primero: la cabecera las tapa al desplazar)
    for (int i = 0; i < item_count(); i++)
    {
        SDL_Rect r = card_rect(l, i);
        if (r.y + r.h < l.top || r.y > H) continue;
        if (tab == TAB_SYS) { draw_menu_button(r, i == sel, sys_label(i)); continue; }
        SDL_Rect in = { r.x + r.w / 30, r.y + r.h / 30, r.w - r.w / 15, r.h - r.h / 15 };
        if (i == sel)
        {
            SDL_Color glow = { 150, 110, 240, 80 }, core = { 222, 212, 248, 255 };
            ui_fill(ren, in.x - 4, in.y - 4, in.w + 8, in.h + 8, glow);
            ui_fill(ren, in.x, in.y, in.w, in.h, core);
        }
        SDL_Rect box = { in.x + in.w / 20, in.y + in.h / 14, in.w - in.w / 10, in.h - in.h / 7 };
        const Entry &e = entries[i];
        if (e.dir)
        {
            box.h -= 11 * l.s;
            fit_image(IMG_F_GAMES, box);
            std::string n = e.name == ".." ? "SUBIR" : e.name;
            text_center(in.x + in.w / 2, box.y + box.h + l.s, l.s, INK, clip_text(n, in.w, l.s));
        }
        else
            draw_cartridge(e, box);
    }

    SDL_Color bg = { 236, 238, 243, 255 };
    ui_fill(ren, 0, 0, W, l.top, bg);
    ui_image(ren, IMG_HEADER, l.header);

    int tw = l.tabs.w / TAB_COUNT;
    for (int i = 0; i < TAB_COUNT; i++)
    {
        SDL_Rect cell = { l.tabs.x + i * tw, l.tabs.y, tw, l.tabs.h };
        int ts = std::max(1, std::min(l.s, (tw - 4) / ui_text_width(1, TAB_NAME[i])));
        if (i == tab)
        {
            SDL_Color sel_bg = { 213, 202, 244, 255 };
            SDL_Rect mark = { cell.x + 4, cell.y, cell.w - 8, cell.h };
            ui_fill(ren, mark.x, mark.y, mark.w, mark.h, sel_bg);
            ui_fill(ren, mark.x, mark.y + mark.h - l.s * 2, mark.w, l.s * 2, PURPLE);
        }
        SDL_Rect icon = { cell.x + 6, cell.y + 2, cell.w - 12, cell.h - 9 * ts - l.s * 4 };
        fit_image(TAB_ICON[i], icon);
        text_center(cell.x + tw / 2, cell.y + cell.h - 9 * ts - l.s * 3, ts, i == tab ? PURPLE : GRAY, TAB_NAME[i]);
    }

    ui_panel(ren, IMG_P_DARK, l.path, 110, 110);
    std::string info = tab == TAB_GAMES ? cur_dir : tab == TAB_FAVS ? "Manten pulsado = favorito"
                     : tab == TAB_SAVES ? "Tus partidas guardadas" : "Ajustes";
    int ps = std::max(1, l.path.h / 20), room = l.path.w - l.path.h * 3;
    if (ui_text_width(ps, info.c_str()) > room && info.size() * 7 * ps > (size_t) room && room / (7 * ps) > 3)
        info = ".." + info.substr(info.size() - (room / (7 * ps) - 2));
    text_center(W / 2, l.path.y + (l.path.h - 9 * ps) / 2, ps, WHITE, info);

    if (tab != TAB_SYS && entries.empty())
        text_center(W / 2, l.top + l.u / 8, l.s, GRAY,
                    tab == TAB_FAVS ? "Aun no hay favoritos" : "No hay juegos aqui");
    else if (tab == TAB_GAMES && entries.size() == 1 && entries[0].name == "..")
        text_center(W / 2, l.top + l.ch + l.u / 20, l.s, GRAY, "No hay ROMs (.smc .sfc .fig .swc)");
}

static void browser_activate(int i)
{
    if (i < 0 || i >= item_count()) return;
    if (tab == TAB_SYS)
    {
        if (i == SYS_CONTROLS) open_controls();
        else if (i == SYS_CREDITS) scene = CREDITS;
        else if (i == SYS_QUIT) running = false;
        else change_option(i);
        return;
    }
    Entry e = entries[i];
    if (e.dir) { if (!open_dir(e.path)) show_toast("Sin permiso para abrir la carpeta"); }
    else { save_config(); load_game(e.path); }
}

static int card_at(int x, int y)
{
    Lib l = lib_layout();
    if (y < l.top) return -1;
    for (int i = 0; i < item_count(); i++)
        if (in_rect(x, y, card_rect(l, i), 0)) return i;
    return -1;
}

static bool tab_tap(int x, int y)
{
    Lib l = lib_layout();
    if (!in_rect(x, y, l.tabs, 0)) return false;
    set_tab((x - l.tabs.x) * TAB_COUNT / l.tabs.w);
    return true;
}

// ------------------------------------------------------------------ menu
enum { M_RESUME, M_SAVE, M_LOAD, M_SLOT, M_TURBO, M_ASPECT, M_PAD, M_CONTROLS, M_RESET, M_ROMS, M_QUIT, M_COUNT };

static SDL_Rect menu_rect(int i)
{
    int cols = W > H ? 2 : 1, rows = (M_COUNT + cols - 1) / cols;
    int u = std::min(W, H);
    int bh = std::min(H * 70 / 100 / rows * 4 / 5, u * 14 / 100);
    int bw = cols == 2 ? W * 42 / 100 : W * 84 / 100;
    int x0 = (W - bw * cols - bh / 4 * (cols - 1)) / 2;
    int y0 = (H - rows * (bh + bh / 4)) / 2 + bh / 2;
    SDL_Rect r = { x0 + (i % cols) * (bw + bh / 4), y0 + (i / cols) * (bh + bh / 4), bw, bh };
    return r;
}

static const char *menu_label(int i)
{
    switch (i)
    {
        case M_RESUME: return "Continuar";
        case M_SAVE:   return "Guardar estado";
        case M_LOAD:   return "Cargar estado";
        case M_RESET:  return "Reiniciar";
        case M_SLOT:   return sys_label(SYS_SLOT);
        case M_TURBO:  return sys_label(SYS_TURBO);
        case M_PAD:    return sys_label(SYS_PAD);
        case M_CONTROLS: return sys_label(SYS_CONTROLS);
        case M_ASPECT: return sys_label(SYS_ASPECT);
        case M_ROMS:   return "Cambiar juego";
        default:       return "Salir";
    }
}

static void open_menu(void)
{
    if (scene != GAME) return;
    scene = MENU; sel = 0;
    save_sram();
    audio_flush();
    fingers.clear();
}

static void resume(void) { scene = GAME; fingers.clear(); audio_flush(); }

static void menu_activate(int i)
{
    switch (i)
    {
        case M_RESUME: resume(); break;
        case M_SAVE:   quick_save(); resume(); break;
        case M_LOAD:   quick_load(); resume(); break;
        case M_SLOT:   change_option(SYS_SLOT); break;
        case M_TURBO:  change_option(SYS_TURBO); break;
        case M_RESET:  S9xReset(); rewind_reset(); resume(); break;
        case M_PAD:    change_option(SYS_PAD); break;
        case M_CONTROLS: open_controls(); break;
        case M_ASPECT: change_option(SYS_ASPECT); break;
        case M_ROMS:   scene = BROWSER; open_dir(cur_dir); break;
        case M_QUIT:   running = false; break;
    }
}

static void draw_menu(void)
{
    SDL_Color shade = { 30, 26, 48, 200 };
    ui_fill(ren, 0, 0, W, H, shade);
    SDL_Rect first = menu_rect(0);
    int hw = std::min(W * 90 / 100, std::min(W, H) * 115 / 100);
    SDL_Rect header = { (W - hw) / 2, std::max(2, first.y - hw * 60 / 612 - text_scale() * 14), hw, hw * 60 / 612 };
    ui_image(ren, IMG_HEADER, header);
    text_center(W / 2, first.y - text_scale() * 11, text_scale(), WHITE, Memory.ROMName);
    for (int i = 0; i < M_COUNT; i++)
        draw_menu_button(menu_rect(i), i == sel, menu_label(i));
}

// ------------------------------------------------------------------ dibujo del juego
// ------------------------------------------------------------------ mando en pantalla
static void draw_face(int id, int cx, int cy, int radius, bool down)
{
    int d = down ? radius * 23 / 10 : radius * 21 / 10;
    SDL_Rect r = { cx - d / 2, cy - d / 2, d, d };
    ui_image_alpha(ren, id, r, down ? 255 : 175);
}

static void draw_wide(int id, const SDL_Rect &box, bool down)
{
    int iw, ih;
    ui_image_size(id, &iw, &ih);
    int w = box.w, h = w * ih / iw;
    if (h > box.h) { h = box.h; w = h * iw / ih; }
    SDL_Rect r = { box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h };
    ui_image_alpha(ren, id, r, down ? 255 : 180);
}

static void draw_pad(const Pad &p)
{
    int d = p.dr * 23 / 10;
    SDL_Rect cross = { p.dx - d / 2, p.dy - d / 2, d, d };
    ui_image_alpha(ren, IMG_B_DPAD, cross, 185);
    SDL_Color on = { 160, 135, 255, 190 };
    int off = d * 27 / 100, rad = d / 11;
    if (sent[B_UP])    ui_disc(ren, p.dx, p.dy - off, rad, on);
    if (sent[B_DOWN])  ui_disc(ren, p.dx, p.dy + off, rad, on);
    if (sent[B_LEFT])  ui_disc(ren, p.dx - off, p.dy, rad, on);
    if (sent[B_RIGHT]) ui_disc(ren, p.dx + off, p.dy, rad, on);

    draw_face(IMG_B_A, p.ax + p.gap, p.ay, p.br, sent[B_A]);
    draw_face(IMG_B_B, p.ax, p.ay + p.gap, p.br, sent[B_B]);
    draw_face(IMG_B_X, p.ax, p.ay - p.gap, p.br, sent[B_X]);
    draw_face(IMG_B_Y, p.ax - p.gap, p.ay, p.br, sent[B_Y]);
    draw_wide(IMG_B_L, p.l, sent[B_L]);
    draw_wide(IMG_B_R, p.r, sent[B_R]);

    const SDL_Rect *pill[2] = { &p.select, &p.start };
    const int img_id[2] = { IMG_B_SELECT, IMG_B_START }, btn[2] = { B_SELECT, B_START };
    static const char *const name[2] = { "SELECT", "START" };
    int s = std::max(1, p.select.h / 22);
    for (int i = 0; i < 2; i++)
    {
        SDL_Rect pic = { pill[i]->x, pill[i]->y, pill[i]->w, pill[i]->h - 10 * s };
        draw_wide(img_id[i], pic, sent[btn[i]]);
        text_center(pill[i]->x + pill[i]->w / 2, pill[i]->y + pill[i]->h - 9 * s, s, GRAY, name[i]);
    }
}

static void draw_tools(const Pad &p)
{
    static const int icon[T_COUNT] = { IMG_I_REW, IMG_I_FF, IMG_I_PAUSE, IMG_I_MENU, IMG_I_QSAVE, IMG_I_QLOAD };
    for (int i = 0; i < T_COUNT; i++)
    {
        if (!tool_visible(i == T_MENU)) continue;
        bool lit = i == T_PAUSE && paused;
        for (size_t f = 0; f < fingers.size(); f++)
            if (in_rect(fingers[f].x, fingers[f].y, p.tool[i], 4)) lit = true;
        ui_image_alpha(ren, icon[i], p.tool[i], lit ? 255 : 165);
    }
}

// Rebobinar y avance rapido funcionan mientras se mantienen pulsados
static bool tool_held(int t, SDL_Scancode key)
{
    if (SDL_GetKeyboardState(NULL)[key]) return true;
    if (!pad_visible()) return false;
    Pad p = layout();
    for (size_t f = 0; f < fingers.size(); f++)
        if (in_rect(fingers[f].x, fingers[f].y, p.tool[t], 4)) return true;
    return false;
}

static void toggle_pause(void) { paused = !paused; audio_flush(); }

static void render(void)
{
    if (scene == BROWSER || scene == CREDITS || scene == CONTROLS) SDL_SetRenderDrawColor(ren, 236, 238, 243, 255);
    else                  SDL_SetRenderDrawColor(ren, 14, 12, 24, 255);
    SDL_RenderClear(ren);
    if (scene == BROWSER)
        draw_browser();
    else if (scene == CREDITS)
        draw_credits();
    else if (scene == CONTROLS)
        draw_controls();
    else
    {
        Pad p = layout();
        int gw = IPPU.RenderedScreenWidth, gh = IPPU.RenderedScreenHeight;
        if (gw > 0 && gh > 0)
        {
            SDL_Rect src = { 0, 0, gw, gh };
            SDL_UpdateTexture(tex, &src, GFX.Screen, GFX.Pitch);
            SDL_RenderCopy(ren, tex, &src, &p.game);
        }
        if (scene == GAME)
        {
            if (pad_visible()) draw_pad(p);
            draw_tools(p);
            if (paused)
            {
                int ps = text_scale() * 2, pw = ui_text_width(ps, "PAUSA") + 16 * ps;
                SDL_Rect box = { (W - pw) / 2, p.game.y + p.game.h / 2 - 9 * ps, pw, 18 * ps };
                SDL_Color dark = { 20, 16, 36, 225 };
                ui_pill(ren, box, dark);
                text_center(W / 2, box.y + 5 * ps, ps, WHITE, "PAUSA");
            }
        }
        else
            draw_menu();
    }
    if (SDL_GetTicks() < toast_until)
    {
        int s = text_scale(), w = ui_text_width(s, toast.c_str()) + 24 * s;
        SDL_Rect r = { (W - w) / 2, scene == GAME ? H * 36 / 100 : H - 34 * s, w, 24 * s };
        ui_panel(ren, IMG_P_NORM, r, 24, 24);
        text_center(W / 2, r.y + (r.h - 9 * s) / 2, s, INK, toast);
    }
    SDL_RenderPresent(ren);
}

// ------------------------------------------------------------------ eventos
static void navigate(int dx, int dy, bool ok, bool back);

static void gamepad_press(const Bind &b)
{
    using_gamepad = true;
    gamepad_time = SDL_GetTicks();
    last_input = mando_describe(b);
    log_msg("Mando: %s (pantalla %d)", last_input.c_str(), (int) scene);
    if (scene == CONTROLS && capture >= 0) { finish_capture(b); return; }
    if (scene == GAME)
    {
        if (mando_is(b, ACT_MENU))       open_menu();
        else if (mando_is(b, ACT_QSAVE)) quick_save();
        else if (mando_is(b, ACT_QLOAD)) quick_load();
        else if (mando_is(b, ACT_PAUSE)) toggle_pause();
        return;
    }
    if (scene == BROWSER)
    {
        if (mando_is(b, ACT_L)) { set_tab(tab - 1); return; }
        if (mando_is(b, ACT_R)) { set_tab(tab + 1); return; }
        if (mando_is(b, ACT_X)) { toggle_fav(sel); return; }
    }
    int dx, dy;
    mando_direction(b, &dx, &dy);
    // Cruz (B de SNES) acepta; Circulo (A de SNES) o Menu vuelven
    navigate(dx, dy, mando_is(b, ACT_B), mando_is(b, ACT_A) || mando_is(b, ACT_MENU));
}

static bool mando_press_key(SDL_Scancode code)
{
    Bind b = { BIND_KEY, code, 0 };
    for (int a = ACT_MENU; a < ACT_COUNT; a++)
        if (mando_is(b, a)) { gamepad_press(b); return true; }
    return false;
}

static void key_press(SDL_Scancode code)
{
    Bind b = { BIND_KEY, code, 0 };
    finish_capture(b);
}

static int    press_x, press_y, last_y;
static Uint32 press_time;
static bool   pressing = false, dragged = false;

static void pointer_down(SDL_FingerID id, int x, int y)
{
    Finger f = { id, x, y };
    fingers.push_back(f);
    press_x = x; press_y = last_y = y; pressing = true; dragged = false;
    press_time = SDL_GetTicks();
    if (id != -1 && using_gamepad)      // el primer toque solo vuelve a mostrar los botones
    {
        using_gamepad = false;
        if (scene == GAME && pad_mode == 2) { pressing = false; return; }
    }
    if (scene != GAME) return;
    Pad p = layout();
    for (int i = 0; i < T_COUNT; i++)
    {
        if (!tool_visible(i == T_MENU) || !in_rect(x, y, p.tool[i], 4)) continue;
        pressing = false;
        if (i == T_MENU) open_menu();
        else if (i == T_PAUSE) toggle_pause();
        else if (i == T_QSAVE) quick_save();
        else if (i == T_QLOAD) quick_load();
    }
}

static void pointer_move(SDL_FingerID id, int x, int y)
{
    for (size_t i = 0; i < fingers.size(); i++)
        if (fingers[i].id == id) { fingers[i].x = x; fingers[i].y = y; }
    if (!pressing) return;
    if (abs(x - press_x) + abs(y - press_y) > std::min(W, H) / 30) dragged = true;
    if (scene == BROWSER && dragged) { scroll -= y - last_y; clamp_scroll(); }
    last_y = y;
}

static void pointer_up(SDL_FingerID id, int x, int y)
{
    for (size_t i = 0; i < fingers.size(); )
        if (fingers[i].id == id) fingers.erase(fingers.begin() + i); else i++;
    if (!pressing) return;
    pressing = false;
    if (dragged) return;
    if (scene == CREDITS) scene = BROWSER;
    else if (scene == CONTROLS)
    {
        for (int i = 0; i < C_COUNT; i++)
            if (in_rect(x, y, controls_rect(i), 0)) { sel = i; controls_activate(i); return; }
        if (capture >= 0) { capture = -1; wizard = false; }
    }
    else if (scene == BROWSER)
    {
        if (tab_tap(x, y)) return;
        int i = card_at(x, y);
        if (i >= 0) { sel = i; browser_activate(i); }
    }
    else if (scene == MENU)
        for (int i = 0; i < M_COUNT; i++)
            if (in_rect(x, y, menu_rect(i), 0)) { menu_activate(i); break; }
}

// Pulsacion larga sobre un juego: favorito
static void check_long_press(void)
{
    if (scene != BROWSER || !pressing || dragged || SDL_GetTicks() - press_time < 550) return;
    int i = card_at(press_x, press_y);
    if (i >= 0) toggle_fav(i);
    pressing = false;
}

static void move_sel(int d, int count)
{
    if (count <= 0) return;
    sel = (sel + d + count) % count;
    if (scene == BROWSER && tab != TAB_SYS)
    {
        Lib l = lib_layout();
        int y = sel / l.cols * l.ch;
        if (y < scroll) scroll = y;
        if (y + l.ch > scroll + H - l.top) scroll = y + l.ch - (H - l.top);
    }
}

static void navigate(int dx, int dy, bool ok, bool back)
{
    if (scene == CREDITS) { if (ok || back) scene = BROWSER; return; }
    if (scene == CONTROLS)
    {
        if (dx) move_sel(dx, C_COUNT);
        if (dy) move_sel(dy * controls_cols(), C_COUNT);
        if (ok) controls_activate(sel);
        if (back) close_controls();
        return;
    }
    if (scene == BROWSER)
    {
        int step = tab == TAB_SYS ? 1 : lib_layout().cols;
        if (dx) move_sel(dx, item_count());
        if (dy) move_sel(dy * step, item_count());
        if (ok) browser_activate(sel);
        if (back)
        {
            if (game_loaded) scene = GAME;
            else if (tab != TAB_GAMES) set_tab(TAB_GAMES);
            else if (cur_dir != "/") open_dir(cur_dir + "/..");
            else if (!using_gamepad) running = false;   // el mando nunca cierra la app desde aqui
        }
    }
    else if (scene == MENU)
    {
        if (dy) move_sel(dy * (W > H ? 2 : 1), M_COUNT);
        if (dx) move_sel(dx, M_COUNT);
        if (ok)   menu_activate(sel);
        if (back) resume();
    }
    else if (back)
        open_menu();
}

static int app_main(int argc, char **argv)
{
#ifdef __ANDROID__
    // La app puede arrancar en "/", donde no se puede escribir
    if (chdir("/storage/emulated/0/work_dir/snes9x") != 0) chdir("/sdcard");
#endif
    rename("log.txt", "log_anterior.txt");     // no perder el log del cierre anterior
    flog = fopen("log.txt", "w");
    signal(SIGSEGV, crash_handler); signal(SIGABRT, crash_handler);
    signal(SIGBUS, crash_handler);  signal(SIGFPE, crash_handler); signal(SIGILL, crash_handler);
    log_msg("Inicio: SDL_main alcanzado");
    SDL_SetHint("SDL_ACCELEROMETER_AS_JOYSTICK", "0");   // que inclinar el telefono no mueva nada
    SDL_SetHint("SDL_TOUCH_MOUSE_EVENTS", "0");   // por nombre: SDL2 antiguos no traen la constante
    SDL_SetHint("SDL_ANDROID_TRAP_BACK_BUTTON", "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK) != 0)
    {
        log_msg("SDL_Init fallo: %s", SDL_GetError());
        return 1;
    }
    log_msg("Paso: SDL listo, creando ventana");
    win = SDL_CreateWindow("Snes9x", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, SDL_WINDOW_RESIZABLE);
    ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED) : NULL;
    if (win && !ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) { log_msg("No se pudo crear la ventana: %s", SDL_GetError()); return 1; }
    log_msg("Paso: ventana y renderer creados");
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING,
                            MAX_SNES_WIDTH, MAX_SNES_HEIGHT);

    // Configuracion del nucleo
    memset(&Settings, 0, sizeof(Settings));
    Settings.FrameTimePAL = 20000;
    Settings.FrameTimeNTSC = 16667;
    Settings.FrameTime = Settings.FrameTimeNTSC;
    Settings.SixteenBitSound = TRUE;
    Settings.Stereo = TRUE;
    Settings.SoundPlaybackRate = 48000;
    Settings.SoundInputRate = 32040;
    Settings.InterpolationMethod = 2;
    Settings.SupportHiRes = TRUE;
    Settings.Transparency = TRUE;
    Settings.AutoDisplayMessages = FALSE;
    Settings.BlockInvalidVRAMAccessMaster = TRUE;
    Settings.HDMATimingHack = 100;
    Settings.SuperFXClockMultiplier = 100;
    Settings.OneClockCycle = 6;
    Settings.OneSlowClockCycle = 8;
    Settings.TwoClockCycles = 12;
    Settings.MaxSpriteTilesPerLine = 34;
    Settings.AutoSaveDelay = 3;
    Settings.DontSaveOopsSnapshot = TRUE;

    // Orden importante: memoria -> APU -> sonido -> graficos -> ROM
    log_msg("Paso: preparando el emulador");
    if (!Memory.Init()) { log_msg("Memory.Init fallo"); return 1; }
    if (!S9xInitAPU())  { log_msg("S9xInitAPU fallo"); return 1; }
    S9xInitSound(64, 0);
    audio_open();
    S9xSetSoundMute(TRUE);

    GFX.Pitch = MAX_SNES_WIDTH * sizeof(uint16);
    GFX.Screen = (uint16 *) calloc(MAX_SNES_WIDTH * MAX_SNES_HEIGHT, sizeof(uint16));
    if (!GFX.Screen || !S9xGraphicsInit()) { log_msg("S9xGraphicsInit fallo"); return 1; }

    log_msg("Paso: cargando imagenes");
    if (!ui_init(ren)) { log_msg("No se pudo cargar la interfaz: %s", SDL_GetError()); return 1; }
    log_msg("Paso: leyendo carpeta de juegos");
    load_options();
    load_config();
    if (argc > 1) load_game(argv[1]);

    log_msg("Paso: abriendo mandos");
    mando_load();
    mando_open_all();
    double freq = (double) SDL_GetPerformanceFrequency();
    double next = SDL_GetPerformanceCounter();
    int skipped = 0;

    while (running)
    {
        SDL_GetRendererOutputSize(ren, &W, &H);
        SDL_Event e;
        while (SDL_PollEvent(&e))
        {
            mando_event(e);
            switch (e.type)
            {
                case SDL_QUIT: log_msg("Android pidio cerrar (SDL_QUIT)"); running = false; break;
                case SDL_APP_WILLENTERBACKGROUND: save_sram(); open_menu(); break;
                case SDL_FINGERDOWN:   pointer_down(e.tfinger.fingerId, e.tfinger.x * W, e.tfinger.y * H); break;
                case SDL_FINGERMOTION: pointer_move(e.tfinger.fingerId, e.tfinger.x * W, e.tfinger.y * H); break;
                case SDL_FINGERUP:     pointer_up(e.tfinger.fingerId, e.tfinger.x * W, e.tfinger.y * H); break;
                case SDL_MOUSEBUTTONDOWN:
                    if (e.button.which != SDL_TOUCH_MOUSEID) pointer_down(-1, e.button.x, e.button.y);
                    break;
                case SDL_MOUSEMOTION:
                    if (e.motion.which != SDL_TOUCH_MOUSEID) pointer_move(-1, e.motion.x, e.motion.y);
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (e.button.which != SDL_TOUCH_MOUSEID) pointer_up(-1, e.button.x, e.button.y);
                    break;
                case SDL_MOUSEWHEEL:
                    if (scene == BROWSER) { scroll -= e.wheel.y * (std::min(W, H) / 8); clamp_scroll(); }
                    break;
                case SDL_KEYDOWN:
                {
                    SDL_Keycode k = e.key.keysym.sym;
                    log_msg("Tecla: %d scancode %d (pantalla %d)", (int) k, (int) e.key.keysym.scancode, (int) scene);
                    // Algunos telefonos mandan ademas "Atras" al pulsar un boton del mando
                    if (k == SDLK_AC_BACK && using_gamepad && SDL_GetTicks() - gamepad_time < 400) break;
                    if (scene == CONTROLS && capture >= 0 && k != SDLK_ESCAPE && k != SDLK_AC_BACK)
                    { key_press(e.key.keysym.scancode); break; }
                    if (scene == GAME && mando_press_key(e.key.keysym.scancode)) break;
                    if (scene == GAME && k == SDLK_F5) quick_save();
                    else if (scene == GAME && k == SDLK_F7) quick_load();
                    else if (scene == GAME && k == SDLK_p) toggle_pause();
                    else if (scene == BROWSER && k == SDLK_TAB) set_tab(tab + 1);
                    else if (scene == BROWSER && k == SDLK_f) toggle_fav(sel);
                    else navigate((k == SDLK_RIGHT) - (k == SDLK_LEFT), (k == SDLK_DOWN) - (k == SDLK_UP),
                                  k == SDLK_RETURN, k == SDLK_ESCAPE || k == SDLK_AC_BACK);
                    break;
                }
                case SDL_JOYDEVICEADDED:
                case SDL_JOYDEVICEREMOVED:
                    mando_open_all();
                    log_msg("Mandos conectados: %d", SDL_NumJoysticks());
                    break;
                case SDL_JOYBUTTONDOWN:
                case SDL_JOYHATMOTION:
                case SDL_JOYAXISMOTION:
                {
                    Bind b;
                    if (mando_press(e, &b)) gamepad_press(b);
                    break;
                }
            }
        }

        if (scene == GAME && game_loaded && !paused)
        {
            frame_count++;
            double step = freq / (Settings.PAL ? 50.007 : 60.0988);
            double now = SDL_GetPerformanceCounter();
            bool back = tool_held(T_REW, SDL_SCANCODE_BACKSPACE) || mando_down(ACT_REW);
            bool fast = !back && (tool_held(T_FF, SDL_SCANCODE_TAB) || mando_down(ACT_FF));
            if (back)
            {
                rewinding = true;
                if (frame_count % 4 == 0) rewind_step();
                render();
            }
            else
            {
                if (rewinding) { rewinding = false; audio_flush(); }
                update_input();
                mando_frame();
                if (fast)       // 3 cuadros extra sin dibujar ni sonar
                    for (int i = 0; i < 3; i++) { IPPU.RenderThisFrame = FALSE; S9xMainLoop(); S9xClearSamples(); }
                // Salto de cuadros si el telefono va atrasado
                bool late = !fast && now > next + step && skipped < 4;
                IPPU.RenderThisFrame = !late;
                skipped = late ? skipped + 1 : 0;
                S9xMainLoop();
                audio_push_frame();
                if (frame_count % 10 == 0) rewind_capture();
                if (!late) render();
            }
            next += step;
            now = SDL_GetPerformanceCounter();
            if (next > now) SDL_Delay((Uint32)((next - now) * 1000.0 / freq));
            else if (now - next > step * 8) next = now;
        }
        else
        {
            check_long_press();
            render();
            static bool first = true;
            if (first) { first = false; log_msg("Paso: primera pantalla dibujada (%dx%d)", W, H); }
            SDL_Delay(16);
            next = SDL_GetPerformanceCounter();
        }
    }

    log_msg("Cerrando la app (salida normal)");
    if (game_loaded) save_sram();
    save_config();
    audio_close();
    S9xGraphicsDeinit();
    S9xDeinitAPU();
    Memory.Deinit();
    free(GFX.Screen);
    SDL_Quit();
    if (flog) fclose(flog);
    return 0;
}

// ------------------------------------------------------------------ entrada
// El SDL2 de C4droid (SDL_android_main) llama a "main"; otras versiones buscan
// "SDL_main". Se ofrecen las dos.
#ifdef __ANDROID__
#undef main
extern "C" __attribute__((visibility("default"))) int SDL_main(int argc, char **argv) { return app_main(argc, argv); }
#endif

int main(int argc, char **argv) { return app_main(argc, argv); }
