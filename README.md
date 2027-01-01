# Snes9x + SDL2 para Android

Port de [Snes9x](https://github.com/snes9xgit/snes9x) 1.61 (emulador de Super Nintendo) a Android con SDL2, compilado en el propio teléfono con C4droid. Port de **RetroPanda**.

> Proyecto en desarrollo.

## Funciones

- Biblioteca con juegos, favoritos, ajustes y partidas guardadas
- Controles táctiles en pantalla (SÍ / NO / AUTO)
- Mandos (pensado para PS4) con botones configurables
- 3 ranuras de guardado rápido
- Rebobinado (unos 10 segundos), avance rápido, pausa y turbo
- Imagen en 4:3, estirada u 8:7

## Compilar

Requisitos: C4droid (aarch64, gcc 10.2.0) con SDL2 y zlib.

1. Copia el proyecto a tu teléfono.
2. En C4droid abre `main.cpp` (en modo SDL2) y compila.

O desde una terminal con el compilador configurado:

```sh
make
make clean   # para empezar de cero
```

Los archivos objeto quedan en `obj/`.

## Uso

Crea la carpeta `/storage/emulated/0/work_dir/snes9x/` y copia ahí tus juegos (`.smc`, `.sfc`, `.fig`, `.swc`). Los `.zip` hay que descomprimirlos antes. Si la carpeta no existe, la app usa `/sdcard`.

- Mantén pulsado un juego para marcarlo como favorito.
- En el juego, la barra superior tiene rebobinar y avance rápido (mantener), pausa, menú, guardado y carga rápida.

## Screenshots

<p align="center">
  <img src="Screenshot_2026-12-30-19-08-51-519_com.snes9x.jpg" width="30%" />
  <img src="Screenshot_2026-12-30-19-09-01-029_com.snes9x.jpg" width="30%" />
  <img src="Screenshot_2026-12-30-19-09-23-324_com.snes9x.jpg" width="30%" />
</p>

### Mando

Empareja el mando por Bluetooth antes de abrir la app. En **Sistema > Mando / Botones** toca una función y pulsa el botón. La asignación se guarda en `controles.txt`.

| PS4 (por defecto) | Función |
|---|---|
| Cruz | B |
| Círculo | A |
| Cuadrado | Y |
| Triángulo | X |
| PS | Menú |
| L2 | Rebobinar |
| R2 | Avance rápido |

## Estructura

```
main.cpp        Aplicación: menús, biblioteca, controles y bucle principal
Makefile
src/
  core/         Núcleo de Snes9x
    apu/        Emulación de audio
  port/         Capa SDL2: vídeo, audio, archivos, mando e interfaz
  assets/       Imágenes de la interfaz incrustadas
```

## Si algo falla

La app escribe `log.txt` en la carpeta de juegos (el anterior queda en `log_anterior.txt`). Adjúntalo al reportar un problema, junto con los errores de compilación.

## Créditos

- **RetroPanda**: port a Android e interfaz
- **Equipo de Snes9x**: el emulador
- **Shay Green (blargg)**: emulación de audio SPC700 / DSP
- **SDL2** y **zlib**

## Licencia

Snes9x se distribuye bajo la [licencia de Snes9x](https://github.com/snes9xgit/snes9x/blob/master/LICENSE), que permite el uso **no comercial**. Las partes de `src/core/apu/` de Shay Green son LGPL 2.1 o posterior (ver `src/core/apu/license.txt`).

Este proyecto no incluye juegos ni está afiliado a Nintendo. Super Nintendo es una marca de Nintendo.
