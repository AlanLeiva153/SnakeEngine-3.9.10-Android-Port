package com.snakeengine.mobile;

import org.libsdl.app.SDLActivity;

// La actividad del juego: SDL2 carga libSDL2.so y libmain.so (el motor + el port).
public class SnakeActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }
}
