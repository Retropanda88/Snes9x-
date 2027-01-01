// Mando (PS4 u otro) con mapeo configurable. Usa la API de joystick de SDL2
// para que funcione aunque SDL no reconozca el mando como "GameController".
#ifndef MANDO_H
#define MANDO_H
#include <string>
#include "sdl_inc.h"

// Los 12 primeros coinciden con los botones SNES de main.cpp
enum { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_A, ACT_B, ACT_X, ACT_Y, ACT_L, ACT_R, ACT_START, ACT_SELECT,
       ACT_MENU, ACT_QSAVE, ACT_QLOAD, ACT_REW, ACT_FF, ACT_PAUSE, ACT_COUNT };

enum { BIND_NONE, BIND_BUTTON, BIND_AXIS, BIND_HAT, BIND_KEY };
struct Bind { int type, code, value; };

void mando_load(void);                  // valores por defecto + controles.txt
void mando_reset(void);                 // vuelve a los valores por defecto
void mando_open_all(void);              // abre los mandos conectados
bool mando_press(const SDL_Event &e, Bind *out);   // true si el evento es una pulsacion
bool mando_is(const Bind &b, int action);
void mando_assign(int action, const Bind &b);      // asigna y guarda
bool mando_down(int action);            // esta pulsado ahora mismo?
void mando_event(const SDL_Event &e);   // llamar con TODOS los eventos
void mando_frame(void);                 // llamar una vez por cuadro de juego
void mando_direction(const Bind &b, int *dx, int *dy);   // para moverse por los menus
const char *mando_action_name(int action);
std::string mando_bind_name(int action);
std::string mando_describe(const Bind &b);
#endif
