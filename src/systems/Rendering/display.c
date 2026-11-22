#include "../../../include/druid.h"

static Display s_display = {0};
Display *display = NULL;

// The renderer creates and edits GL objects by name (direct state access: glCreate*,
// glNamed*, glTexture*), which is core in OpenGL 4.5. There is no older code path.
#define REQUIRED_GL_MAJOR 4
#define REQUIRED_GL_MINOR 5

void returnError(const c8* errorString)
{
	printf("[DISPLAY ERROR]%s/n",errorString);
	printf("press any key to quit...\n");
	getchar();
	SDL_Quit();
}

void swapBuffer(const Display* display)
{
	SDL_GL_SwapWindow(display->sdlWindow);
}

void clearDisplay(f32 r, f32 g, f32 b, f32 a)
{
	glClearColor(r, g, b, a);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void initDisplay(const c8* title, f32 width, f32 height)
{
    display = &s_display;
    display->sdlWindow   = NULL;
    display->screenWidth  = width;
    display->screenHeight = height;

    SDL_Init(SDL_INIT_EVENTS | SDL_INIT_GAMEPAD);

    SDL_GL_SetAttribute(SDL_GL_RED_SIZE,    8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE,  8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,   8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,  16);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // A compatibility profile, not core: asking for no profile (as this code did before)
    // already gave a compatibility context, so the shaders, the editor's Dear ImGui backend
    // and every draw keep the rules they were written for. DSA is complete in a 4.5
    // compatibility context; core would only add a second set of changes to test.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, REQUIRED_GL_MAJOR);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, REQUIRED_GL_MINOR);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);

    display->sdlWindow = SDL_CreateWindow(title,
        (i32)display->screenWidth, (i32)display->screenHeight,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);

    if (!display->sdlWindow)
        returnError("window failed to create");

    display->glContext = SDL_GL_CreateContext(display->sdlWindow);
    if (!display->glContext)
    {
        // The usual reason: the driver cannot give a 4.5 context. Stop here; nothing after
        // this can work without a context.
        FATAL("Druid needs an OpenGL %d.%d context for direct state access (DSA); creating one failed: %s",
              REQUIRED_GL_MAJOR, REQUIRED_GL_MINOR, SDL_GetError());
        exit(EXIT_FAILURE);
    }

    GLenum error = glewInit();
    if (error != GLEW_OK)
        returnError("GLEW failed to initialise");

    // A driver may hand out an older context than asked for. Check what we really got.
    GLint major = 0;
    GLint minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    INFO("OpenGL %s, %s, %s", (const c8 *)glGetString(GL_VERSION),
         (const c8 *)glGetString(GL_RENDERER), (const c8 *)glGetString(GL_VENDOR));
    b8 versionOk = (major > REQUIRED_GL_MAJOR) || (major == REQUIRED_GL_MAJOR && minor >= REQUIRED_GL_MINOR);
    if (!versionOk)
    {
        FATAL("Druid needs OpenGL %d.%d for direct state access (DSA); this machine reported OpenGL %d.%d (\"%s\" on %s)",
              REQUIRED_GL_MAJOR, REQUIRED_GL_MINOR, major, minor,
              (const c8 *)glGetString(GL_VERSION), (const c8 *)glGetString(GL_RENDERER));
        exit(EXIT_FAILURE);
    }

    gpuDebugInit();   // labels, debug groups and driver messages, if the driver has KHR_debug

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glClearColor(0.0f, 1.0f, 1.0f, 1.0f);
}

void setVSync(i32 interval)
{
    if (!SDL_GL_SetSwapInterval(interval))
    {
        WARN("setVSync: SDL_GL_SetSwapInterval(%d) failed: %s", interval, SDL_GetError());
        if (interval == -1)
            SDL_GL_SetSwapInterval(1);
    }
}

void onDestroy(Display* d)
{
    SDL_GL_DestroyContext(d->glContext);
    SDL_DestroyWindow(d->sdlWindow);
    // display is &s_display (static) — no free
}
