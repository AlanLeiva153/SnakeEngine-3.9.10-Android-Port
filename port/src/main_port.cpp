// Punto de entrada: SDL arranca la app y llama al main() original del motor (renombrado).
#ifndef __ANDROID__
#define SDL_MAIN_HANDLED
#endif
#include <SDL.h>
#include "port_internal.h"

extern int SnakeEngine_main(int argc, char* argv[]);

int main(int argc, char* argv[])
{
#ifndef __ANDROID__
	SDL_SetMainReady();
#endif
	Port_Log("Snake Engine Mobile - iniciando");
	int r = SnakeEngine_main(argc, argv);
	Port_Log("Snake Engine Mobile - fin (%d)", r);
	SDL_Quit();
	return r;
}
