#include "../../../include/druid.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

//=====================================================================================================================
// GPU debug: object labels, debug groups, driver message log (KHR_debug)
//
// What it costs:
//   * Labels: one driver call when an object is created. Nothing per frame.
//   * Groups: one push and one pop per pass, about 7 passes a frame. Microseconds on the CPU.
//   * Driver messages, ON (default): the driver calls us only when it has something to say,
//     and notifications are filtered out inside the driver. No message, no cost. A message costs
//     a lock and a 300 byte copy. We never log from the callback itself: some drivers call it from
//     their own thread, and the log sinks (the editor console) are not thread safe.
//   * SYNC: the driver stops running ahead of the CPU so the callback fires inside the bad call.
//     That is slow. Debugging only.
//   * OFF: GL_DEBUG_OUTPUT is disabled. No cost.

#define MESSAGE_QUEUE_SIZE   64     // messages held between two frames; more are dropped and counted
#define MESSAGE_TEXT_SIZE    256    // longer driver messages are cut
#define DEDUP_TABLE_SIZE     64     // distinct messages remembered for repeat suppression
#define LABEL_MAX_LENGTH     128

typedef struct
{
    GLenum source;
    GLenum type;
    GLenum severity;
    GLuint id;
    c8     text[MESSAGE_TEXT_SIZE];
} QueuedMessage;

typedef struct
{
    u32 hash;
    u32 count;
    b8  used;
} DedupEntry;

static b8           g_available = false;
static GpuDebugMode g_mode      = GPU_DEBUG_MESSAGES_OFF;

static SDL_Mutex    *g_queueLock = NULL;
static QueuedMessage g_queue[MESSAGE_QUEUE_SIZE];
static u32           g_queueCount   = 0;
static u32           g_queueDropped = 0;

static DedupEntry g_dedup[DEDUP_TABLE_SIZE];
static u32        g_dedupNext = 0;     // round robin: the oldest entry is replaced when full

//---------------------------------------------------------------------------------------------------------------------
// Names for the log

static const c8 *sourceName(GLenum source)
{
    switch (source)
    {
        case GL_DEBUG_SOURCE_API:             return "api";
        case GL_DEBUG_SOURCE_WINDOW_SYSTEM:   return "window";
        case GL_DEBUG_SOURCE_SHADER_COMPILER: return "shader";
        case GL_DEBUG_SOURCE_THIRD_PARTY:     return "third-party";
        case GL_DEBUG_SOURCE_APPLICATION:     return "app";
        default:                              return "other";
    }
}

static const c8 *typeName(GLenum type)
{
    switch (type)
    {
        case GL_DEBUG_TYPE_ERROR:               return "error";
        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: return "deprecated";
        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR:  return "undefined";
        case GL_DEBUG_TYPE_PORTABILITY:         return "portability";
        case GL_DEBUG_TYPE_PERFORMANCE:         return "performance";
        case GL_DEBUG_TYPE_MARKER:              return "marker";
        case GL_DEBUG_TYPE_PUSH_GROUP:          return "push";
        case GL_DEBUG_TYPE_POP_GROUP:           return "pop";
        default:                                return "other";
    }
}

static LogLevel levelForType(GLenum type)
{
    switch (type)
    {
        case GL_DEBUG_TYPE_ERROR:
            return LOG_ERROR;
        case GL_DEBUG_TYPE_PERFORMANCE:
        case GL_DEBUG_TYPE_PORTABILITY:
        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR:
        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR:
            return LOG_WARNING;
        default:
            return LOG_DEBUG;
    }
}

//---------------------------------------------------------------------------------------------------------------------
// Callback: copy and leave. May run on a driver thread.

static void GLAPIENTRY gpuDebugCallback(GLenum source, GLenum type, GLuint id, GLenum severity,
                                        GLsizei length, const GLchar *message, const void *userParam)
{
    (void)userParam;
    if (!g_queueLock || !message || g_mode == GPU_DEBUG_MESSAGES_OFF) return;

    SDL_LockMutex(g_queueLock);
    if (g_queueCount >= MESSAGE_QUEUE_SIZE)
    {
        g_queueDropped++;
        SDL_UnlockMutex(g_queueLock);
        return;
    }
    QueuedMessage *m = &g_queue[g_queueCount++];
    m->source   = source;
    m->type     = type;
    m->severity = severity;
    m->id       = id;

    size_t n = (length > 0) ? (size_t)length : strlen(message);
    if (n >= MESSAGE_TEXT_SIZE) n = MESSAGE_TEXT_SIZE - 1;
    memcpy(m->text, message, n);
    // The driver's text often ends in a newline; the log adds its own.
    while (n > 0 && (m->text[n - 1] == '\n' || m->text[n - 1] == '\r')) n--;
    m->text[n] = '\0';
    SDL_UnlockMutex(g_queueLock);
}

//---------------------------------------------------------------------------------------------------------------------
// Repeat suppression (main thread only)

static u32 hashMessage(const QueuedMessage *m)
{
    u32 h = 2166136261u;                       // FNV-1a
    h = (h ^ (u32)m->source) * 16777619u;
    h = (h ^ (u32)m->type)   * 16777619u;
    h = (h ^ (u32)m->id)     * 16777619u;
    for (const c8 *p = m->text; *p; p++)
        h = (h ^ (u8)*p) * 16777619u;
    return h;
}

// How many times this message has now been seen, counting this one.
static u32 countRepeat(u32 hash)
{
    for (u32 i = 0; i < DEDUP_TABLE_SIZE; i++)
    {
        if (g_dedup[i].used && g_dedup[i].hash == hash)
            return ++g_dedup[i].count;
    }
    g_dedup[g_dedupNext].used  = true;
    g_dedup[g_dedupNext].hash  = hash;
    g_dedup[g_dedupNext].count = 1;
    g_dedupNext = (g_dedupNext + 1) % DEDUP_TABLE_SIZE;
    return 1;
}

// Log the first time, then again at 10, 100, 1000... so a message that repeats every
// frame costs one line per decade, and the count still shows that it is going on.
static b8 shouldLogRepeat(u32 count)
{
    if (count == 1) return true;
    for (u64 decade = 10; decade <= count; decade *= 10)
    {
        if (count == decade) return true;
    }
    return false;
}

static void logMessage(const QueuedMessage *m, u32 count)
{
    LogLevel level = levelForType(m->type);
    const c8 *repeat = (count > 1) ? " (repeated)" : "";
    c8 countText[32] = "";
    if (count > 1) snprintf(countText, sizeof(countText), " x%u", count);

    if (level == LOG_ERROR)
        ERROR("GL %s/%s id=%u: %s%s%s", sourceName(m->source), typeName(m->type), m->id, m->text, repeat, countText);
    else if (level == LOG_WARNING)
        WARN("GL %s/%s id=%u: %s%s%s", sourceName(m->source), typeName(m->type), m->id, m->text, repeat, countText);
    else
        DEBUG("GL %s/%s id=%u: %s%s%s", sourceName(m->source), typeName(m->type), m->id, m->text, repeat, countText);
}

void gpuDebugDrainMessages(void)
{
    if (!g_available || !g_queueLock) return;

    // Take the queue in one go so the callback is never blocked while we log.
    static QueuedMessage local[MESSAGE_QUEUE_SIZE];
    SDL_LockMutex(g_queueLock);
    u32 count   = g_queueCount;
    u32 dropped = g_queueDropped;
    if (count > 0) memcpy(local, g_queue, sizeof(QueuedMessage) * count);
    g_queueCount   = 0;
    g_queueDropped = 0;
    SDL_UnlockMutex(g_queueLock);

    for (u32 i = 0; i < count; i++)
    {
        u32 repeats = countRepeat(hashMessage(&local[i]));
        if (shouldLogRepeat(repeats))
            logMessage(&local[i], repeats);
    }
    if (dropped > 0)
        WARN("GL debug: %u driver messages dropped (more than %d in one frame)", dropped, MESSAGE_QUEUE_SIZE);
}

//---------------------------------------------------------------------------------------------------------------------
// Switching

static b8 parseMode(const c8 *text, GpuDebugMode *out)
{
    if (!text) return false;
    if (strcmp(text, "off") == 0 || strcmp(text, "0") == 0)     { *out = GPU_DEBUG_MESSAGES_OFF;     return true; }
    if (strcmp(text, "on") == 0  || strcmp(text, "1") == 0)     { *out = GPU_DEBUG_MESSAGES_ON;      return true; }
    if (strcmp(text, "verbose") == 0)                           { *out = GPU_DEBUG_MESSAGES_VERBOSE; return true; }
    if (strcmp(text, "sync") == 0)                              { *out = GPU_DEBUG_MESSAGES_SYNC;    return true; }
    return false;
}

void gpuDebugSetMessages(GpuDebugMode mode)
{
    if (!g_available) return;

    g_mode = mode;   // the callback checks this too: NVIDIA still delivers some messages with output disabled

    if (mode == GPU_DEBUG_MESSAGES_OFF)
    {
        glDisable(GL_DEBUG_OUTPUT);
        glDisable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, NULL, GL_FALSE);
        return;
    }

    glEnable(GL_DEBUG_OUTPUT);
    if (mode == GPU_DEBUG_MESSAGES_SYNC) glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    else                                 glDisable(GL_DEBUG_OUTPUT_SYNCHRONOUS);

    // Start from "everything", then switch noise off inside the driver, where it costs nothing.
    glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, NULL, GL_TRUE);

    // Notifications are the driver's running commentary ("buffer 5 uses video memory...").
    if (mode != GPU_DEBUG_MESSAGES_VERBOSE)
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, NULL, GL_FALSE);

    // Our own debug groups echo as a message at every push and pop (14 a frame): never useful.
    glDebugMessageControl(GL_DEBUG_SOURCE_APPLICATION, GL_DEBUG_TYPE_PUSH_GROUP, GL_DONT_CARE, 0, NULL, GL_FALSE);
    glDebugMessageControl(GL_DEBUG_SOURCE_APPLICATION, GL_DEBUG_TYPE_POP_GROUP,  GL_DONT_CARE, 0, NULL, GL_FALSE);
}

GpuDebugMode gpuDebugGetMessages(void) { return g_mode; }
b8           gpuDebugAvailable(void)   { return g_available; }

void gpuDebugInit(void)
{
    g_available = false;

    // KHR_debug is core in GL 4.3. Some older drivers offer it as an extension.
    if (!GLEW_VERSION_4_3 && !GLEW_KHR_debug)
    {
        INFO("GPU debug: KHR_debug not available (needs GL 4.3), labels, groups and driver messages are off");
        return;
    }
    if (!glDebugMessageCallback || !glObjectLabel || !glPushDebugGroup)
    {
        INFO("GPU debug: KHR_debug entry points are missing, labels, groups and driver messages are off");
        return;
    }

    // initDisplay runs once per window (the hub, then the editor): each new context needs its
    // own callback, but the lock and the queue are shared.
    if (!g_queueLock) g_queueLock = SDL_CreateMutex();
    if (!g_queueLock)
    {
        ERROR("GPU debug: cannot create the message queue lock (%s); driver messages are off", SDL_GetError());
        return;
    }
    g_available = true;

    glDebugMessageCallback(gpuDebugCallback, NULL);

    GpuDebugMode mode = GPU_DEBUG_MESSAGES_ON;
    const c8 *env = getenv("DRUID_GL_DEBUG");
    if (env && !parseMode(env, &mode))
        WARN("GPU debug: DRUID_GL_DEBUG=\"%s\" is not off, on, verbose or sync; using on", env);
    gpuDebugSetMessages(mode);

    static const c8 *modeNames[] = { "off", "on", "verbose", "sync" };
    INFO("GPU debug: KHR_debug available, labels and groups on, driver messages %s", modeNames[g_mode]);
}

//---------------------------------------------------------------------------------------------------------------------
// Labels and groups

void gpuLabel(GLenum identifier, u32 name, const c8 *label)
{
    if (!g_available || name == 0 || !label) return;
    glObjectLabel(identifier, name, -1, label);
}

void gpuLabelf(GLenum identifier, u32 name, const c8 *fmt, ...)
{
    if (!g_available || name == 0 || !fmt) return;
    c8 text[LABEL_MAX_LENGTH];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    glObjectLabel(identifier, name, -1, text);
}

b8 gpuGetLabel(GLenum identifier, u32 name, c8 *out, u32 outSize)
{
    if (!g_available || name == 0 || !out || outSize == 0) return false;
    GLsizei length = 0;
    out[0] = '\0';
    glGetObjectLabel(identifier, name, (GLsizei)outSize, &length, out);
    return length > 0;
}

void gpuPushGroup(const c8 *name)
{
    if (!g_available || !name) return;
    glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, name);
}

void gpuPopGroup(void)
{
    if (!g_available) return;
    glPopDebugGroup();
}
