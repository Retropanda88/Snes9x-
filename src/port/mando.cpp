#include <stdio.h>
#include <string.h>
#include <vector>
#include "mando.h"

static Bind binds[ACT_COUNT];
static std::vector<SDL_Joystick *> pads;
static signed char axis_state[32];

// Lo que esta pulsado segun los EVENTOS. En algunos telefonos la consulta directa
// (SDL_JoystickGetButton) no se actualiza, o el boton baja y sube de golpe.
struct Held { Bind b; bool down; int latch; };
static std::vector<Held> held;

static void set_held(int type, int code, int value, bool down)
{
    for (size_t i = 0; i < held.size(); i++)
        if (held[i].b.type == type && held[i].b.code == code && held[i].b.value == value)
        {
            if (down && !held[i].down) held[i].latch = 3;
            held[i].down = down;
            return;
        }
    if (!down) return;
    Held h = { { type, code, value }, true, 3 };     // dura al menos 3 cuadros
    held.push_back(h);
}

static bool is_held(int type, int code, int value)
{
    for (size_t i = 0; i < held.size(); i++)
        if (held[i].b.type == type && held[i].b.code == code && held[i].b.value == value)
            return held[i].down || held[i].latch > 0;
    return false;
}

void mando_event(const SDL_Event &e)
{
    if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP)
        set_held(BIND_BUTTON, e.jbutton.button, 0, e.type == SDL_JOYBUTTONDOWN);
    else if (e.type == SDL_JOYHATMOTION)
        for (int bit = 1; bit <= 8; bit <<= 1)
            set_held(BIND_HAT, e.jhat.hat, bit, (e.jhat.value & bit) != 0);
    else if (e.type == SDL_JOYAXISMOTION)
    {
        set_held(BIND_AXIS, e.jaxis.axis, 1,  e.jaxis.value >  16000);
        if (e.jaxis.axis < 4) set_held(BIND_AXIS, e.jaxis.axis, -1, e.jaxis.value < -16000);
    }
    else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)
        set_held(BIND_KEY, e.key.keysym.scancode, 0, e.type == SDL_KEYDOWN);
}

void mando_frame(void)
{
    for (size_t i = 0; i < held.size(); i++)
        if (held[i].latch > 0) held[i].latch--;
}

static const char *const NAMES[ACT_COUNT] = { "Arriba", "Abajo", "Izquierda", "Derecha", "A", "B", "X", "Y", "L", "R",
    "Start", "Select", "Menu", "Guardar", "Cargar", "Rebobinar", "Avance", "Pausa" };

const char *mando_action_name(int a) { return NAMES[a]; }

// Numeracion de botones de SDL2 en Android: 0 Cruz, 1 Circulo, 2 Cuadrado, 3 Triangulo,
// 4 Share, 5 PS, 6 Options, 7 L3, 8 R3, 9 L1, 10 R1, 11-14 cruceta, 15 L2, 16 R2
static void defaults(void)
{
    static const int def[ACT_COUNT] = { 11, 12, 13, 14, 1, 0, 3, 2, 9, 10, 6, 4, 5, -1, -1, 15, 16, -1 };
    for (int i = 0; i < ACT_COUNT; i++)
    {
        Bind b = { def[i] < 0 ? BIND_NONE : BIND_BUTTON, def[i] < 0 ? 0 : def[i], 0 };
        binds[i] = b;
    }
}

static void save(void)
{
    FILE *f = fopen("controles.txt", "w");
    if (!f) return;
    for (int i = 0; i < ACT_COUNT; i++) fprintf(f, "%d %d %d %d\n", i, binds[i].type, binds[i].code, binds[i].value);
    fclose(f);
}

void mando_load(void)
{
    defaults();
    FILE *f = fopen("controles.txt", "r");
    if (!f) return;
    int i; Bind b;
    while (fscanf(f, "%d %d %d %d", &i, &b.type, &b.code, &b.value) == 4)
        if (i >= 0 && i < ACT_COUNT) binds[i] = b;
    fclose(f);
}

void mando_reset(void) { defaults(); save(); }

void mando_open_all(void)
{
    for (size_t i = 0; i < pads.size(); i++) SDL_JoystickClose(pads[i]);
    pads.clear();
    held.clear();
    memset(axis_state, 0, sizeof(axis_state));
    for (int i = 0; i < SDL_NumJoysticks(); i++)
    {
        SDL_Joystick *j = SDL_JoystickOpen(i);
        if (!j) continue;
        pads.push_back(j);
        // Los gatillos pueden reposar en un extremo: se parte de su valor actual
        for (int a = 0; a < SDL_JoystickNumAxes(j) && a < 32; a++)
        {
            int v = SDL_JoystickGetAxis(j, a);
            axis_state[a] = v > 20000 ? 1 : v < -20000 ? -1 : 0;
        }
    }
}

bool mando_press(const SDL_Event &e, Bind *out)
{
    Bind b = { BIND_NONE, 0, 0 };
    if (e.type == SDL_JOYBUTTONDOWN) { b.type = BIND_BUTTON; b.code = e.jbutton.button; }
    else if (e.type == SDL_JOYHATMOTION)
    {
        int v = e.jhat.value;       // solo direcciones puras, no diagonales
        if (v != SDL_HAT_UP && v != SDL_HAT_DOWN && v != SDL_HAT_LEFT && v != SDL_HAT_RIGHT) return false;
        b.type = BIND_HAT; b.code = e.jhat.hat; b.value = v;
    }
    else if (e.type == SDL_JOYAXISMOTION && e.jaxis.axis < 32)
    {
        int s = e.jaxis.value > 20000 ? 1 : e.jaxis.value < -20000 ? -1 : 0;
        if (s == axis_state[e.jaxis.axis]) return false;
        axis_state[e.jaxis.axis] = s;
        if (!s || (e.jaxis.axis >= 4 && s < 0)) return false;   // soltar un gatillo no cuenta
        b.type = BIND_AXIS; b.code = e.jaxis.axis; b.value = s;
    }
    else return false;
    *out = b;
    return true;
}

bool mando_is(const Bind &b, int a)
{
    return binds[a].type == b.type && binds[a].code == b.code && binds[a].value == b.value;
}

void mando_assign(int a, const Bind &b)
{
    for (int i = 0; i < ACT_COUNT; i++)     // un boton no puede hacer dos cosas
        if (i != a && mando_is(b, i)) binds[i].type = BIND_NONE;
    binds[a] = b;
    save();
}

bool mando_down(int a)
{
    const Bind &b = binds[a];
    if (b.type != BIND_NONE && is_held(b.type, b.code, b.value)) return true;
    if (a <= ACT_RIGHT)     // cruceta (hat) y palanca izquierda, segun los eventos
    {
        static const int hat[4] = { SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT };
        static const int axis[4] = { 1, 1, 0, 0 }, sign[4] = { -1, 1, -1, 1 };
        if (is_held(BIND_HAT, 0, hat[a]) || is_held(BIND_AXIS, axis[a], sign[a])) return true;
    }
    if (b.type == BIND_KEY) return SDL_GetKeyboardState(NULL)[b.code] != 0;
    for (size_t i = 0; i < pads.size(); i++)
    {
        SDL_Joystick *j = pads[i];
        if (b.type == BIND_BUTTON && SDL_JoystickGetButton(j, b.code)) return true;
        if (b.type == BIND_HAT && (SDL_JoystickGetHat(j, b.code) & b.value)) return true;
        if (b.type == BIND_AXIS && SDL_JoystickGetAxis(j, b.code) * b.value > 16000) return true;
        // La cruceta (hat) y la palanca izquierda siempre sirven como direcciones
        if (a <= ACT_RIGHT)
        {
            static const int hat[4] = { SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT };
            static const int axis[4] = { 1, 1, 0, 0 }, sign[4] = { -1, 1, -1, 1 };
            if (SDL_JoystickNumHats(j) > 0 && (SDL_JoystickGetHat(j, 0) & hat[a])) return true;
            if (SDL_JoystickNumAxes(j) > 1 && SDL_JoystickGetAxis(j, axis[a]) * sign[a] > 16000) return true;
        }
    }
    return false;
}

void mando_direction(const Bind &b, int *dx, int *dy)
{
    *dx = *dy = 0;
    if (mando_is(b, ACT_UP))    *dy = -1;
    if (mando_is(b, ACT_DOWN))  *dy = 1;
    if (mando_is(b, ACT_LEFT))  *dx = -1;
    if (mando_is(b, ACT_RIGHT)) *dx = 1;
    if (b.type == BIND_HAT)
    {
        *dx = b.value == SDL_HAT_LEFT ? -1 : b.value == SDL_HAT_RIGHT ? 1 : 0;
        *dy = b.value == SDL_HAT_UP ? -1 : b.value == SDL_HAT_DOWN ? 1 : 0;
    }
    if (b.type == BIND_AXIS && b.code == 0) *dx = b.value;
    if (b.type == BIND_AXIS && b.code == 1) *dy = b.value;
}

std::string mando_describe(const Bind &b)
{
    char t[40] = "---";
    if (b.type == BIND_BUTTON) snprintf(t, sizeof(t), "Boton %d", b.code);
    if (b.type == BIND_AXIS)   snprintf(t, sizeof(t), "Eje %d%s", b.code, b.value > 0 ? "+" : "-");
    if (b.type == BIND_HAT)    snprintf(t, sizeof(t), "Cruceta %s", b.value == SDL_HAT_UP ? "arriba" : b.value == SDL_HAT_DOWN ? "abajo"
                                        : b.value == SDL_HAT_LEFT ? "izq" : "der");
    if (b.type == BIND_KEY)    snprintf(t, sizeof(t), "Tecla %d", b.code);
    return t;
}

std::string mando_bind_name(int a) { return mando_describe(binds[a]); }
