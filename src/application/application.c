#include "../../include/druid.h"

f64 performanceFreq = 0.0;
u64 previousTime = 0;
f32 frameCount = 0;
f64 FPS = 0.0;
u32 fps = 0;

void inputUpdate(Application* app)
{
	// Every app is expected to pump SDL itself via app->inputProcess (hub and
	// editor each do their own self-contained SDL_PollEvent loop — see
	// hubProcessInput / editorProcessInput). Do NOT hard-call the shared
	// processInput() here: routing the SDL_PollEvent drain through druid.dll
	// and calling back into the exe via a function pointer per event was
	// found to trigger an NVIDIA-driver-level hang (main thread stuck inside
	// ImGui_ImplOpenGL3_RenderDrawData -> nvoglv64 -> GetExitCodeThread).
	// processInput() is still available in input.c for callers (e.g. a game
	// runtime with no ImGui/editor concerns) that want the plain default
	// pump and are fine wiring app->inputProcess = processInput directly.
	if (app->inputProcess)
		app->inputProcess(app);
	updateInputAxes();
}

Application* createApplication(const c8* title, FncPtr init, FncPtrFloat update, FncPtrFloat render, FncPtr destroy)
{
	// initialise the memory before doing anything
	MemoryConfig memCfg = memDefaultConfig();
	if (!memLoadConfig("memory.conf", &memCfg))
		memLoadConfig("../memory.conf", &memCfg);
	memorySystemInit(&memCfg);

	// Engine-owned transforms. Created right after memory so every later system
	// (scene load, physics, renderer, game init) can hand out TransformIDs.
	if (!transformStoreCreate(TRANSFORM_DEFAULT_CAPACITY))
		FATAL("createApplication: could not create the transform store");
	if (!renderableStoreCreate(RENDER_DEFAULT_CAPACITY))
		FATAL("createApplication: could not create the renderable store");
	// Bodies live as long as the other stores, not the physics world: archetype rows
	// own body ids and can outlive a world (the editor stops physics first).
	if (!bodyStoreCreate(BODY_DEFAULT_CAPACITY))
		FATAL("createApplication: could not create the body store");

	//add
	//allocate the app
	// TEMP bisect: calloc instead of dalloc() to test if the arena-backed
	// allocation is what's causing the render hang.
	Application* app = (Application*)calloc(1, sizeof(Application));

	if(!app)
	{
		ERROR("Failed to allocate memory for Application");
		return NULL;
	}

	app->state = RUN;

	assert(init    != NULL && "Init function pointer is null");
	assert(update  != NULL && "Update function pointer is null");
	assert(render  != NULL && "Render function pointer is null");
	assert(destroy != NULL && "Destroy function pointer is null");

	strncpy(app->title, title, MAX_PATH_LENGTH - 1);
	((c8 *)app->title)[MAX_PATH_LENGTH - 1] = '\0';

	app->init    = init;
	app->update  = update;
	app->render  = render;
	app->destroy = destroy;

	return app;
}

void destroyApplication(Application* app)
{



	// Check before calling destroy to avoid potential null dereference
	if (app && app->destroy)
	{
		app->destroy();
	}

	if(resources)
	{
	    const c8 *resPath = fileExists("./"RES_FOLDER"shader.vert") ? "./"RES_FOLDER : "../"RES_FOLDER;
 	   	c8 texMetaPath[256];
 	   	snprintf(texMetaPath, sizeof(texMetaPath), "%stextures.meta", resPath);
  	  	saveTextureMetadata(texMetaPath);
    	audioShutdown();
    	cleanUpResourceManager(resources);
	}
	else 
	{
		ERROR("Resource Manager should not be NULL during application destruction");
	}

	if(display)
		onDestroy(display);
	else
		ERROR("Display should not be NULL during application destruction");

	
    shutdownLogging();
	bodyStoreDestroy();           // before transforms: bodies point at them
	renderableStoreDestroy();     // before transforms: renderables point at them
	transformStoreDestroy();
	memorySystemShutdown();
    free(app);
}

void run(Application* app)
{
	assert(app != NULL && "Application is null");
	initSystems(app);
	startApplication(app);
}


#define MATERIAL_COUNT 8192
#define TEXTURE_COUNT  2048
#define MESH_COUNT     8192
#define MODEL_COUNT    2048
#define SHADER_COUNT   128
#define AUDIO_COUNT    256

void initSystems(const Application* app)
{
    f32 width  = app->width  == 0 ? 1920 : app->width;
    f32 height = app->height == 0 ? 1080 : app->height;



	
	if(!initLogging())
	{
		printf("Fallback to printf:Failed to initialize logging system\n");
		exit(EXIT_FAILURE);
	}
	resources = createResourceManager(
		MATERIAL_COUNT,
		TEXTURE_COUNT, 
		MESH_COUNT, 
		MODEL_COUNT, 
		SHADER_COUNT, 
		AUDIO_COUNT
	);
	if(resources == NULL)
	{
		ERROR("Resource Manager not created correctly");
		exit(EXIT_FAILURE);
	}

	//check each resource buffer allocation
	if(resources->materialBuffer == NULL)
	{
		ERROR("Material buffer not created");
		exit(EXIT_FAILURE);
	}

	if(resources->meshBuffer == NULL)
	{
		ERROR("Mesh buffer not created");
		exit(EXIT_FAILURE);
	}

	if(resources->modelBuffer == NULL)
	{
		ERROR("Model buffer not created");
		exit(EXIT_FAILURE);
	}

	if(resources->textureHandles == NULL)
	{
		ERROR("Texture handles not created");
		exit(EXIT_FAILURE);
	}

	if(resources->shaderHandles == NULL)
	{
		ERROR("Shader handles not created");
		exit(EXIT_FAILURE);
	}

	if(resources->textureFlags == NULL)
	{
		ERROR("Texture flags not created");
		exit(EXIT_FAILURE);
	}

	if(resources->textureAlphaThresholds == NULL)
	{
		ERROR("Texture alpha thresholds not created");
		exit(EXIT_FAILURE);
	}
	if(resources->textureWrapModes == NULL)
	{
		ERROR("Texture wrap modes not created");
		exit(EXIT_FAILURE);
	}

	if(resources->textureFilterModes == NULL)
	{
		ERROR("Texture filter modes not created");
		exit(EXIT_FAILURE);
	}

	if(resources->audioBuffer == NULL)
	{
		ERROR("Audio buffer not created");
		exit(EXIT_FAILURE);
	}



	profileCalibrate();

	// A built game starts in its project folder, where the editor's Settings menu keeps
	// project.settings. The editor's own folder has no such file, so it is not affected.
	// The window is made at the asked size from the start, so it never shows at one
	// size and then jumps to another.
	ProjectSettings projectSettings = projectSettingsRead(".");
	const c8 *title = app->title;
	if (projectSettings.found)
	{
		if (projectSettings.windowWidth > 0 && projectSettings.windowHeight > 0)
		{
			width  = (f32)projectSettings.windowWidth;
			height = (f32)projectSettings.windowHeight;
		}
		if (projectSettings.windowTitle[0] != '\0')
			title = projectSettings.windowTitle;
	}

	initDisplay(title, width, height);
	if (!display)
	{
		ERROR("Display not created correctly");
		exit(EXIT_FAILURE);
	}

	if (projectSettings.found)
	{
		if (projectSettings.fullscreen)
		{
			if (!SDL_SetWindowFullscreen(display->sdlWindow, true))
				WARN("project.settings: could not go fullscreen: %s", SDL_GetError());
			// Fullscreen takes the monitor's size. Ask what the window really got.
			SDL_SyncWindow(display->sdlWindow);
			i32 pixelWidth = 0, pixelHeight = 0;
			if (SDL_GetWindowSizeInPixels(display->sdlWindow, &pixelWidth, &pixelHeight) &&
			    pixelWidth > 0 && pixelHeight > 0)
			{
				display->screenWidth  = (f32)pixelWidth;
				display->screenHeight = (f32)pixelHeight;
				glViewport(0, 0, pixelWidth, pixelHeight);
			}
		}
		setVSync(projectSettings.vsync ? 1 : 0);
		INFO("project.settings: window %.0fx%.0f, %s, vsync %s, %s pipeline",
		     display->screenWidth, display->screenHeight,
		     projectSettings.fullscreen ? "fullscreen" : "windowed",
		     projectSettings.vsync ? "on" : "off",
		     projectSettings.forwardPipeline ? "forward" : "deferred");
	}


	//TODO: Make this configurable
	resources->geoBuffer = geometryBufferCreate(2000000, 6000000);
	if (!resources->geoBuffer)
	{
		ERROR("GeometryBuffer creation failed");
		exit(EXIT_FAILURE);
	}
	const c8 *resPath = fileExists("./"RES_FOLDER"shader.vert") ? "./"RES_FOLDER : "../"RES_FOLDER;
	readResources(resources, resPath);
	
	// Load texture metadata (alpha cutoff settings)
	c8 texMetaPath[256];
	snprintf(texMetaPath, sizeof(texMetaPath), "%stextures.meta", resPath);
	loadTextureMetadata(texMetaPath);

	if(!audioInit())
	{
		ERROR("Failed to initialize audio system");
		exit(EXIT_FAILURE);
	}

	app->init();

    // Flush any SDL events that queued during init or from a previous
    // application run (hub window-destroy events, stale focus-loss, etc.)
    // so they never reach this application's event loop.
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

	previousTime = SDL_GetPerformanceCounter();
	performanceFreq = (f64)SDL_GetPerformanceFrequency();
}

void startApplication(Application* app)
{
	assert(app != NULL && "Application is null");

	previousTime = SDL_GetPerformanceCounter();
	u64 fpsTime  = previousTime;
	while (app->state != EXIT)
	{
		frameReset();
		profileBeginFrame();

		u64 current = SDL_GetPerformanceCounter();
		f32 dt = (f32)((f64)(current - previousTime) / performanceFreq);
		previousTime = current;

		{ PROFILE_SCOPE("Input");  inputUpdate(app); }
		{ PROFILE_SCOPE("Update"); app->update(dt);  }
		{ PROFILE_SCOPE("Audio");  audioPump();       }
		{ PROFILE_SCOPE("Render"); applicationRenderStep(app, dt); }

		profileEndFrame();

		frameCount++;
		f64 elapsedTime = (f64)(current - fpsTime) / performanceFreq;
		if (elapsedTime >= 1.0)
		{
			FPS = frameCount / elapsedTime;
			frameCount = 0;
			fpsTime = current;
		}
		app->fps = FPS;
	}

	destroyApplication(app);
}

void applicationRenderStep(Application* app, f32 dt)
{
	clearDisplay(0.0f, 0.0f, 0.0f, 1.0f);
	app->render(dt);
	swapBuffer(renderer ? renderer->display : display);
}
