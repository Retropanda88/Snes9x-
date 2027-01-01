// Funciones que el nucleo de Snes9x exige al "port".
#include <stdio.h>
#include <string.h>
#include "snes9x.h"
#include "memmap.h"
#include "apu/apu.h"
#include "gfx.h"
#include "display.h"
#include "controls.h"
#include "stream.h"
#include "frontend.h"

// ---------- Video: el nucleo dibuja en GFX.Screen; main.cpp lo presenta ----------
bool8 S9xInitUpdate(void)                        { return TRUE; }
bool8 S9xDeinitUpdate(int width, int height)     { return TRUE; }
bool8 S9xContinueUpdate(int width, int height)   { return TRUE; }
void  S9xSyncSpeed(void)                         { }   // el ritmo lo marca main.cpp

// ---------- Audio ----------
static SDL_AudioDeviceID audio_dev = 0;

bool audio_open(void)
{
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq     = Settings.SoundPlaybackRate;
    want.format   = AUDIO_S16SYS;
    want.channels = 2;
    want.samples  = 1024;
    audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!audio_dev) { log_msg("Sin audio: %s", SDL_GetError()); return false; }
    SDL_PauseAudioDevice(audio_dev, 0);
    return true;
}

void audio_close(void) { if (audio_dev) SDL_CloseAudioDevice(audio_dev); audio_dev = 0; }
void audio_flush(void) { if (audio_dev) SDL_ClearQueuedAudio(audio_dev); S9xClearSamples(); }

void audio_push_frame(void)
{
    static int16 buf[16384];
    S9xFinalizeSamples();
    int n = S9xGetSampleCount() & ~1;           // muestras int16 (L+R)
    if (n > 16384) n = 16384;
    if (n <= 0) return;
    S9xMixSamples((uint8 *) buf, n);
    // Si ya hay mas de ~120 ms en cola se descarta, para no acumular retraso
    Uint32 limit = Settings.SoundPlaybackRate * 4 * 12 / 100;
    if (audio_dev && SDL_GetQueuedAudioSize(audio_dev) < limit)
        SDL_QueueAudio(audio_dev, buf, n * sizeof(int16));
}

bool8 S9xOpenSoundDevice(void)     { return TRUE; }   // SDL se abre en audio_open()
void  S9xToggleSoundChannel(int c) { }

// ---------- Mensajes ----------
void S9xMessage(int type, int number, const char *message) { log_msg("[snes9x] %s", message); }

// ---------- Rutas ----------
void _splitpath(const char *path, char *drive, char *dir, char *name, char *ext)
{
    *drive = 0;
    const char *slash = strrchr(path, SLASH_CHAR);
    const char *dot   = strrchr(path, '.');
    if (dot && slash && dot < slash) dot = NULL;

    size_t dlen = slash ? (size_t)(slash - path) : 0;
    if (slash && dlen == 0) dlen = 1;               // raiz "/"
    memcpy(dir, path, dlen); dir[dlen] = 0;

    const char *base = slash ? slash + 1 : path;
    size_t nlen = dot ? (size_t)(dot - base) : strlen(base);
    memcpy(name, base, nlen); name[nlen] = 0;
    strcpy(ext, dot ? dot + 1 : "");
}

void _makepath(char *path, const char *drive, const char *dir, const char *name, const char *ext)
{
    if (dir && *dir)
        snprintf(path, PATH_MAX + 1, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
    else
        snprintf(path, PATH_MAX + 1, "%s", name);
    if (ext && *ext)
    {
        size_t n = strlen(path);
        snprintf(path + n, PATH_MAX + 1 - n, ".%s", ext);
    }
}

// Partidas y estados se guardan junto a la ROM
const char *S9xGetDirectory(enum s9x_getdirtype type)
{
    static char drive[_MAX_DRIVE + 1], dir[_MAX_DIR + 1], name[_MAX_FNAME + 1], ext[_MAX_EXT + 1];
    _splitpath(Memory.ROMFilename, drive, dir, name, ext);
    return dir[0] ? dir : ".";
}

const char *S9xGetFilename(const char *ex, enum s9x_getdirtype type)
{
    // Varios buferes: el nucleo vuelve a llamar aqui mientras aun usa el anterior
    static char bufs[8][PATH_MAX + 1];
    static int turn = 0;
    char *out = bufs[turn = (turn + 1) % 8];
    char drive[_MAX_DRIVE + 1], dir[_MAX_DIR + 1], name[_MAX_FNAME + 1], ext[_MAX_EXT + 1];
    _splitpath(Memory.ROMFilename, drive, dir, name, ext);
    snprintf(out, PATH_MAX + 1, "%s/%s%s", dir[0] ? dir : ".", name, ex);
    return out;
}

const char *S9xGetFilenameInc(const char *ex, enum s9x_getdirtype type) { return S9xGetFilename(ex, type); }

const char *S9xBasename(const char *path)
{
    const char *p = strrchr(path, '/');
    return p ? p + 1 : path;
}

// ---------- SRAM y estados ----------
void save_sram(void)
{
    if (Memory.ROMFilename[0])
        Memory.SaveSRAM(S9xGetFilename(".srm", SRAM_DIR));
}
void S9xAutoSaveSRAM(void) { save_sram(); }

static gzFile snap_file = NULL;

bool8 S9xOpenSnapshotFile(const char *path, bool8 read_only, STREAM *stream)
{
    snap_file = gzopen(path, read_only ? "rb" : "wb");
    if (!snap_file) return FALSE;
    *stream = new fStream(snap_file);
    return TRUE;
}

void S9xCloseSnapshotFile(STREAM stream)
{
    delete stream;
    if (snap_file) gzclose(snap_file);
    snap_file = NULL;
}

// ---------- Controles / sistema ----------
void        S9xHandlePortCommand(s9xcommand_t cmd, int16 data1, int16 data2) { }
const char *S9xStringInput(const char *s)                             { return NULL; }
bool        S9xPollPointer(uint32 id, int16 *x, int16 *y)             { return false; }
bool        S9xPollButton(uint32 id, bool *pressed)                   { return false; }
bool        S9xPollAxis(uint32 id, int16 *value)                      { return false; }
void        S9xExit(void)                                             { save_sram(); SDL_Quit(); exit(0); }
