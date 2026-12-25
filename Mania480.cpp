#include "RSDK/Core/RetroEngine.hpp"
#include "RSDK/Core/Mania480.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <immintrin.h>

#ifndef TIMERR_NOERROR
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int uPeriod);
#endif

using namespace RSDK;

namespace {

struct Mania480Snapshot {
    Vector2 entPos[ENTITY_COUNT];
    uint16 entClass[ENTITY_COUNT];
    uint32 entGen[ENTITY_COUNT];

    Vector2 screenFixedPos[SCREEN_COUNT];
    int32 rawScreenPosX[SCREEN_COUNT];
    int32 rawScreenPosY[SCREEN_COUNT];
    int32 waterDrawPos[SCREEN_COUNT];
    Vector2 camEntPos[SCREEN_COUNT];
    bool hasCamEnt[SCREEN_COUNT];

    Vector2 layerPos[LAYER_COUNT];
    int32 layerScrollPos[LAYER_COUNT];
    int32 layerDeformOff[LAYER_COUNT];
    int32 layerDeformOffW[LAYER_COUNT];
    uint16 scrollInfoCount[LAYER_COUNT];
    int32 scrollInfoPos[LAYER_COUNT][0x100];
};

static Mania480Snapshot g_prevSnap;
static Mania480Snapshot g_currSnap;
static uint32 g_entityGen[ENTITY_COUNT] = {};
static uint16 g_postUpdateFB[SCREEN_COUNT][SCREEN_XMAX * SCREEN_YSIZE];
static size_t g_postUpdateFBBytes[SCREEN_COUNT] = {};

#if MANIA480_HAS_FULLPALETTE
static uint8 g_savedFullPal[sizeof(fullPalette)];
#endif
#if MANIA480_HAS_GFXLINEBUFFER
static uint8 g_savedGfxLines[sizeof(gfxLineBuffer)];
#endif

static bool g_interpValid            = false;
static bool g_pendingFirstDrawOfTick = false;
static bool g_inSubframeDraw         = false;
static bool g_isExtraSubframe        = false;

static bool g_showOSD           = true;  // F6 toggles On-Screen FPS HUD
static bool g_enableInterp      = true;  // F7 toggles Sub-Frame Interpolation
static int32 g_targetFPS        = 480;   // F8 cycles 480 / 240 / 120 / 60 / Uncapped
static bool g_enableSubpixelCam = false; // F9 toggles Fractional GPU Sub-Pixel Camera Glide

static int32 g_subframeCamFixedX[SCREEN_COUNT] = {};
static int32 g_subframeCamFixedY[SCREEN_COUNT] = {};
static float g_subframeCamFracX[SCREEN_COUNT]  = {};
static float g_subframeCamFracY[SCREEN_COUNT]  = {};

static uint64_t g_qpcFreq         = 0;
static uint64_t g_nextDeadline    = 0;
static uint64_t g_deadlineRem     = 0;
static uint64_t g_lastSimClock    = 0;
static uint64_t g_simAccumQPC     = 0;
static uint64_t g_simStepRem      = 0;

static uint64_t g_presentCount    = 0;
static uint64_t g_lastPresentQPC  = 0;
static uint64_t g_statWindowStart = 0;
static uint32 g_statRenderFrames  = 0;
static uint32 g_statSimTicks      = 0;
static double g_displayFPS        = 480.0;
static double g_displayFrameMs    = 2.08;
static double g_displaySimHz      = 60.0;
static char g_osdText[64]         = "480 FPS 2.08ms";
static FILE *g_logFile            = nullptr;

static void LogFmt(const char *fmt, ...)
{
    if (!g_logFile) {
        g_logFile = std::fopen("Mania480.log", "wb");
    }
    if (!g_logFile)
        return;

    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_logFile, fmt, args);
    va_end(args);
    std::fflush(g_logFile);
}

static inline int32 LerpFixed16(int32 a, int32 b, int32 alpha16, int32 maxSnapDelta)
{
    int64_t diff = (int64_t)b - (int64_t)a;
    if (diff > maxSnapDelta || diff < -maxSnapDelta)
        return b;
    return a + (int32)((diff * (int64_t)alpha16) >> 16);
}

static inline size_t ActiveFrameBufferBytes(int32 s)
{
    size_t maxBytes = sizeof(screens[s].frameBuffer);
    int32 pitch     = screens[s].pitch;
    if (pitch <= 0)
        return maxBytes;
    size_t active = (size_t)pitch * (size_t)SCREEN_YSIZE * sizeof(uint16);
    return (active > 0 && active <= maxBytes) ? active : maxBytes;
}

} // namespace

extern "C" int Mania480_IsExtraSubframe(void)
{
    return g_isExtraSubframe ? 1 : 0;
}

namespace RSDK {

const char *Mania480_GetVsyncHint()
{
    const char *env = std::getenv("MANIA480_VSYNC");
    if (env && env[0] == '1')
        return "1";
    return "0";
}

void Mania480_InitPacer()
{
    timeBeginPeriod(1);
    if (const char *envFps = std::getenv("MANIA480_FPS")) {
        int val = std::atoi(envFps);
        if (val >= 0 && val <= 1000)
            g_targetFPS = val;
    }

    g_qpcFreq         = SDL_GetPerformanceFrequency();
    uint64_t now      = SDL_GetPerformanceCounter();
    g_nextDeadline    = now;
    g_deadlineRem     = 0;
    g_lastSimClock    = 0;
    g_simAccumQPC     = 0;
    g_simStepRem      = 0;
    g_statWindowStart = now;

    LogFmt("Mania480 initialized | targetFPS=%d | qpcFreq=%llu | vsyncHint=%s\r\n",
           g_targetFPS, (unsigned long long)g_qpcFreq, Mania480_GetVsyncHint());
}

bool Mania480_CheckRenderCap()
{
    if (!g_qpcFreq)
        Mania480_InitPacer();

    if (engine.focusState & 1) {
        SDL_Delay(15);
        return true;
    }

    if (g_targetFPS <= 0)
        return true;

    uint64_t now = SDL_GetPerformanceCounter();
    if (now >= g_nextDeadline)
        return true;

    uint64_t remain = g_nextDeadline - now;
    if (g_targetFPS <= 120 && remain > (g_qpcFreq * 2) / 1000)
        SDL_Delay(1);
    else
        _mm_pause();

    return false;
}

void Mania480_UpdateRenderCap()
{
    if (g_targetFPS <= 0 || (engine.focusState & 1)) {
        g_nextDeadline = SDL_GetPerformanceCounter();
        g_deadlineRem  = 0;
        return;
    }

    uint64_t fps  = (uint64_t)g_targetFPS;
    uint64_t step = g_qpcFreq / fps;
    g_deadlineRem += g_qpcFreq % fps;
    if (g_deadlineRem >= fps) {
        ++step;
        g_deadlineRem -= fps;
    }
    g_nextDeadline += step;

    uint64_t now = SDL_GetPerformanceCounter();
    if (now > g_nextDeadline + step * 4) {
        g_nextDeadline = now;
        g_deadlineRem  = 0;
    }
}

int32_t Mania480_AdvanceClock(float *outAlpha)
{
    uint64_t now = SDL_GetPerformanceCounter();
    if (g_lastSimClock == 0) {
        g_lastSimClock = now;
        g_simAccumQPC  = 0;
        g_simStepRem   = 0;
        if (outAlpha)
            *outAlpha = 1.0f;
        g_statSimTicks += 1;
        return 1;
    }

    uint64_t elapsed = (now >= g_lastSimClock) ? (now - g_lastSimClock) : 0;
    g_lastSimClock   = now;

    // Clamp stalls longer than 4 logic ticks (e.g. scene/asset loads)
    uint64_t baseStep = g_qpcFreq / 60;
    if (elapsed > baseStep * 4)
        elapsed = baseStep * 4;

    g_simAccumQPC += elapsed;

    int32_t ticks = 0;
    while (ticks < 4) {
        uint64_t nextSimStep = baseStep + ((g_simStepRem + (g_qpcFreq % 60) >= 60) ? 1ULL : 0ULL);
        if (g_simAccumQPC < nextSimStep)
            break;

        g_simAccumQPC -= nextSimStep;
        g_simStepRem += g_qpcFreq % 60;
        if (g_simStepRem >= 60)
            g_simStepRem -= 60;
        ++ticks;
    }

    if (g_simAccumQPC >= baseStep)
        g_simAccumQPC = baseStep - 1;

    float alpha = (g_targetFPS == 60) ? 1.0f : (float)((double)g_simAccumQPC / (double)baseStep);
    if (alpha < 0.0f)
        alpha = 0.0f;
    if (alpha > 1.0f)
        alpha = 1.0f;

    if (outAlpha)
        *outAlpha = alpha;
    g_statSimTicks += (uint32)ticks;
    return ticks;
}

void Mania480_NotifySceneReset()
{
    g_interpValid            = false;
    g_pendingFirstDrawOfTick = false;
    for (int32 s = 0; s < SCREEN_COUNT; ++s) {
        g_subframeCamFracX[s] = 0.0f;
        g_subframeCamFracY[s] = 0.0f;
    }
}

void Mania480_NotifyEntityReset(Entity *entity)
{
    if (!entity)
        return;
    EntityBase *base = reinterpret_cast<EntityBase *>(entity);
    if (base >= &objectEntityList[0] && base < &objectEntityList[ENTITY_COUNT]) {
        size_t idx = static_cast<size_t>(base - &objectEntityList[0]);
        ++g_entityGen[idx];
    }
}

void Mania480_OnRegularLogicTickComplete()
{
    int32 screenCnt = videoSettings.screenCount;
    if (screenCnt < 0)
        screenCnt = 0;
    if (screenCnt > SCREEN_COUNT)
        screenCnt = SCREEN_COUNT;

    for (int32 s = 0; s < screenCnt; ++s) {
        size_t bytes          = ActiveFrameBufferBytes(s);
        g_postUpdateFBBytes[s]= bytes;
        std::memcpy(g_postUpdateFB[s], screens[s].frameBuffer, bytes);
    }

#if MANIA480_HAS_FULLPALETTE
    std::memcpy(g_savedFullPal, fullPalette, sizeof(fullPalette));
#endif
#if MANIA480_HAS_GFXLINEBUFFER
    std::memcpy(g_savedGfxLines, gfxLineBuffer, sizeof(gfxLineBuffer));
#endif

    if (g_interpValid && engine.gameSpeed <= 1) {
        g_prevSnap = g_currSnap;
    }

    uint16 camClassID                 = FindObject("Camera");
    int32 foundCamCount               = 0;
    Vector2 foundCamPos[SCREEN_COUNT] = {};
    bool hasCam[SCREEN_COUNT]         = {};

    for (int32 e = 0; e < ENTITY_COUNT; ++e) {
        const EntityBase &ent  = objectEntityList[e];
        g_currSnap.entPos[e]   = ent.position;
        g_currSnap.entClass[e] = ent.classID;
        g_currSnap.entGen[e]   = g_entityGen[e];

        if (camClassID != TYPE_DEFAULTOBJECT && ent.classID == camClassID && foundCamCount < SCREEN_COUNT) {
            foundCamPos[foundCamCount] = ent.position;
            hasCam[foundCamCount]      = true;
            ++foundCamCount;
        }
    }

    for (int32 s = 0; s < SCREEN_COUNT; ++s) {
        int32 scrX  = screens[s].position.x;
        int32 scrY  = screens[s].position.y;
        int32 fracX = 0;
        int32 fracY = 0;

        if (hasCam[s]) {
            int32 camIntX = foundCamPos[s].x >> 16;
            int32 camIntY = foundCamPos[s].y >> 16;

            if (!g_interpValid || !g_prevSnap.hasCamEnt[s]
                || (scrX - camIntX) == (g_prevSnap.rawScreenPosX[s] - (g_prevSnap.camEntPos[s].x >> 16))) {
                fracX = foundCamPos[s].x & 0xFFFF;
            }
            if (!g_interpValid || !g_prevSnap.hasCamEnt[s]
                || (scrY - camIntY) == (g_prevSnap.rawScreenPosY[s] - (g_prevSnap.camEntPos[s].y >> 16))) {
                fracY = foundCamPos[s].y & 0xFFFF;
            }
            g_currSnap.hasCamEnt[s] = true;
            g_currSnap.camEntPos[s] = foundCamPos[s];
        }
        else {
            g_currSnap.hasCamEnt[s]   = false;
            g_currSnap.camEntPos[s].x = 0;
            g_currSnap.camEntPos[s].y = 0;
        }

        g_currSnap.rawScreenPosX[s]    = scrX;
        g_currSnap.rawScreenPosY[s]    = scrY;
        g_currSnap.screenFixedPos[s].x = (scrX << 16) | fracX;
        g_currSnap.screenFixedPos[s].y = (scrY << 16) | fracY;
        g_currSnap.waterDrawPos[s]     = screens[s].waterDrawPos;
    }

    for (int32 l = 0; l < LAYER_COUNT; ++l) {
        const TileLayer &layer        = tileLayers[l];
        g_currSnap.layerPos[l]        = layer.position;
        g_currSnap.layerScrollPos[l]  = layer.scrollPos;
        g_currSnap.layerDeformOff[l]  = layer.deformationOffset;
        g_currSnap.layerDeformOffW[l] = layer.deformationOffsetW;

        uint16 cnt = layer.scrollInfoCount;
        if (cnt > 0x100)
            cnt = 0x100;
        g_currSnap.scrollInfoCount[l] = cnt;
        for (uint16 i = 0; i < cnt; ++i) {
            g_currSnap.scrollInfoPos[l][i] = layer.scrollInfo[i].scrollPos;
        }
    }

    if (!g_interpValid || engine.gameSpeed > 1) {
        g_prevSnap    = g_currSnap;
        g_interpValid = true;
    }

    g_pendingFirstDrawOfTick = true;
}

void Mania480_DrawOverlayIfEnabled()
{
    if (!g_showOSD || videoSettings.screenCount <= 0)
        return;

    ScreenInfo *savedScreen = currentScreen;
    currentScreen           = &screens[0];

    int32 boxW = (int32)std::strlen(g_osdText) * 8 + 8;
    int32 boxX = currentScreen->size.x - boxW - 4;
    int32 boxY = 4;
    if (boxX < 4)
        boxX = 4;

    DrawRectangle(boxX, boxY, boxW, 11, 0x000000, 0xB0, INK_ALPHA, true);
    uint32 textClr = g_enableInterp ? 0x00FF80 : 0xFFD040;
    DrawDevString(g_osdText, boxX + 4, boxY + 2, ALIGN_LEFT, textClr);

    currentScreen = savedScreen;
}

void Mania480_RenderRegularSubframe(float alpha, bool /*didLogicTick*/)
{
    if (!g_interpValid)
        return;

    float effAlpha = (g_enableInterp && engine.gameSpeed <= 1) ? alpha : 1.0f;
    if (effAlpha < 0.0f)
        effAlpha = 0.0f;
    if (effAlpha > 1.0f)
        effAlpha = 1.0f;

    int32 a16 = (int32)(effAlpha * 65536.0f + 0.5f);
    if (a16 < 0)
        a16 = 0;
    if (a16 > 65536)
        a16 = 65536;

    int32 screenCnt = videoSettings.screenCount;
    if (screenCnt < 0)
        screenCnt = 0;
    if (screenCnt > SCREEN_COUNT)
        screenCnt = SCREEN_COUNT;

    // 1. Restore post-update frameBuffer & scanline/palette state
    for (int32 s = 0; s < screenCnt; ++s) {
        size_t bytes = g_postUpdateFBBytes[s] ? g_postUpdateFBBytes[s] : ActiveFrameBufferBytes(s);
        std::memcpy(screens[s].frameBuffer, g_postUpdateFB[s], bytes);
    }
#if MANIA480_HAS_FULLPALETTE
    std::memcpy(fullPalette, g_savedFullPal, sizeof(fullPalette));
#endif
#if MANIA480_HAS_GFXLINEBUFFER
    std::memcpy(gfxLineBuffer, g_savedGfxLines, sizeof(gfxLineBuffer));
#endif

    // 2. Apply interpolated Screen, Camera, Water, Entity, and Parallax states
    Vector2 savedScreenPos[SCREEN_COUNT];
    int32 savedWaterPos[SCREEN_COUNT];

    for (int32 s = 0; s < screenCnt; ++s) {
        savedScreenPos[s] = screens[s].position;
        savedWaterPos[s]  = screens[s].waterDrawPos;

        int32 ix = LerpFixed16(g_prevSnap.screenFixedPos[s].x, g_currSnap.screenFixedPos[s].x, a16, TO_FIXED(96));
        int32 iy = LerpFixed16(g_prevSnap.screenFixedPos[s].y, g_currSnap.screenFixedPos[s].y, a16, TO_FIXED(96));

        screens[s].position.x  = ix >> 16;
        screens[s].position.y  = iy >> 16;
        g_subframeCamFixedX[s] = ix;
        g_subframeCamFixedY[s] = iy;
        g_subframeCamFracX[s]  = (float)(ix & 0xFFFF) / 65536.0f;
        g_subframeCamFracY[s]  = (float)(iy & 0xFFFF) / 65536.0f;

        int32 wPrev = g_prevSnap.waterDrawPos[s];
        int32 wCurr = g_currSnap.waterDrawPos[s];
        if (std::abs(wCurr - wPrev) <= 96) {
            screens[s].waterDrawPos = wPrev + (((wCurr - wPrev) * a16) >> 16);
        }
    }

    const int32 kEntitySnap = TO_FIXED(64);
    for (int32 e = 0; e < ENTITY_COUNT; ++e) {
        uint16 cls = g_currSnap.entClass[e];
        if (cls != 0 && cls == g_prevSnap.entClass[e] && g_currSnap.entGen[e] == g_prevSnap.entGen[e]) {
            objectEntityList[e].position.x = LerpFixed16(g_prevSnap.entPos[e].x, g_currSnap.entPos[e].x, a16, kEntitySnap);
            objectEntityList[e].position.y = LerpFixed16(g_prevSnap.entPos[e].y, g_currSnap.entPos[e].y, a16, kEntitySnap);
        }
    }

    const int32 kLayerSnap = TO_FIXED(96);
    for (int32 l = 0; l < LAYER_COUNT; ++l) {
        TileLayer &layer = tileLayers[l];
        if (!layer.layout)
            continue;

        layer.position.x = LerpFixed16(g_prevSnap.layerPos[l].x, g_currSnap.layerPos[l].x, a16, kLayerSnap);
        layer.position.y = LerpFixed16(g_prevSnap.layerPos[l].y, g_currSnap.layerPos[l].y, a16, kLayerSnap);
        layer.scrollPos  = LerpFixed16(g_prevSnap.layerScrollPos[l], g_currSnap.layerScrollPos[l], a16, kLayerSnap);

        uint16 cnt = g_currSnap.scrollInfoCount[l];
        if (cnt == g_prevSnap.scrollInfoCount[l]) {
            for (uint16 i = 0; i < cnt; ++i) {
                layer.scrollInfo[i].scrollPos =
                    LerpFixed16(g_prevSnap.scrollInfoPos[l][i], g_currSnap.scrollInfoPos[l][i], a16, kLayerSnap);
            }
        }
    }

    // 3. Run RSDKv5 draw pass with sub-frame side-effect guard
    bool isFirstDrawOfTick   = g_pendingFirstDrawOfTick;
    g_pendingFirstDrawOfTick = false;
    g_inSubframeDraw         = true;
    g_isExtraSubframe        = !isFirstDrawOfTick;

    ProcessObjectDrawLists();

    g_inSubframeDraw  = false;
    g_isExtraSubframe = false;

    // 4. Restore exact 60 Hz deterministic simulation state
    for (int32 s = 0; s < screenCnt; ++s) {
        screens[s].position     = savedScreenPos[s];
        screens[s].waterDrawPos = savedWaterPos[s];
    }

    for (int32 e = 0; e < ENTITY_COUNT; ++e) {
        if (g_currSnap.entClass[e] != 0) {
            objectEntityList[e].position = g_currSnap.entPos[e];
        }
    }

    for (int32 l = 0; l < LAYER_COUNT; ++l) {
        TileLayer &layer         = tileLayers[l];
        layer.position           = g_currSnap.layerPos[l];
        layer.scrollPos          = g_currSnap.layerScrollPos[l];
        layer.deformationOffset  = g_currSnap.layerDeformOff[l];
        layer.deformationOffsetW = g_currSnap.layerDeformOffW[l];
        uint16 cnt               = g_currSnap.scrollInfoCount[l];
        for (uint16 i = 0; i < cnt; ++i) {
            layer.scrollInfo[i].scrollPos = g_currSnap.scrollInfoPos[l][i];
        }
    }

    // 5. Stamp optional corner FPS HUD onto frameBuffer before texture upload
    Mania480_DrawOverlayIfEnabled();
}

bool Mania480_GetSubframeCamFixed(int32_t screenID, int64_t *outFixedX, int64_t *outFixedY)
{
    if (!g_inSubframeDraw || screenID < 0 || screenID >= SCREEN_COUNT)
        return false;
    if (outFixedX)
        *outFixedX = (int64_t)g_subframeCamFixedX[screenID];
    if (outFixedY)
        *outFixedY = (int64_t)g_subframeCamFixedY[screenID];
    return true;
}

bool Mania480_GetSubpixelCameraOffset(int32_t screenID, float *outDx, float *outDy)
{
    if (!g_enableSubpixelCam || !g_enableInterp || !g_interpValid || sceneInfo.state != ENGINESTATE_REGULAR)
        return false;
    if (screenID < 0 || screenID >= SCREEN_COUNT)
        return false;
    if (outDx)
        *outDx = 0.5f - g_subframeCamFracX[screenID];
    if (outDy)
        *outDy = 0.5f - g_subframeCamFracY[screenID];
    return true;
}

bool Mania480_HandleHotkey(int32_t scancode)
{
    if (engine.devMenu)
        return false;

    switch (scancode) {
        case SDL_SCANCODE_F6:
            g_showOSD = !g_showOSD;
            return true;
        case SDL_SCANCODE_F7:
            g_enableInterp = !g_enableInterp;
            return true;
        case SDL_SCANCODE_F8:
            if (g_targetFPS == 480)
                g_targetFPS = 240;
            else if (g_targetFPS == 240)
                g_targetFPS = 120;
            else if (g_targetFPS == 120)
                g_targetFPS = 60;
            else if (g_targetFPS == 60)
                g_targetFPS = 0;
            else
                g_targetFPS = 480;
            g_nextDeadline = SDL_GetPerformanceCounter();
            g_deadlineRem  = 0;
            return true;
        case SDL_SCANCODE_F9:
            g_enableSubpixelCam = !g_enableSubpixelCam;
            return true;
        default:
            return false;
    }
}

void Mania480_RecordPresent()
{
    if (!g_qpcFreq)
        return;

    uint64_t now = SDL_GetPerformanceCounter();
    ++g_presentCount;
    ++g_statRenderFrames;

    if (g_lastPresentQPC != 0) {
        double dtMs    = (double)(now - g_lastPresentQPC) * 1000.0 / (double)g_qpcFreq;
        double instFps = (dtMs > 0.0) ? (1000.0 / dtMs) : 0.0;
        if (g_presentCount <= 25 || (g_presentCount % 480) == 0) {
            LogFmt("Present #%llu dt=%.2f ms (%.1f FPS) | avg=%.1f FPS | sim=%.1f Hz | interp=%s | cap=%d\r\n",
                   (unsigned long long)g_presentCount, dtMs, instFps,
                   g_displayFPS, g_displaySimHz, g_enableInterp ? "ON" : "OFF", g_targetFPS);
        }
    }
    g_lastPresentQPC = now;

    double winSec = (double)(now - g_statWindowStart) / (double)g_qpcFreq;
    if (winSec >= 0.25) {
        g_displayFPS     = (double)g_statRenderFrames / winSec;
        g_displayFrameMs = (g_statRenderFrames > 0) ? (winSec * 1000.0 / (double)g_statRenderFrames) : 0.0;
        g_displaySimHz   = (double)g_statSimTicks / winSec;

        std::snprintf(g_osdText, sizeof(g_osdText), "%.0f FPS %.2fms%s",
                      g_displayFPS, g_displayFrameMs, g_enableInterp ? "" : " RAW");

#if RETRO_RENDERDEVICE_SDL2
        if (RenderDevice::window) {
            char titleBuf[192];
            std::snprintf(titleBuf, sizeof(titleBuf),
                          "%s [Mania480] %.1f FPS (%.2f ms) | Sim %.1f Hz | Interp:%s | SubPx:%s [F6:HUD F7:Interp F8:Cap F9:SubPx]",
                          gameVerInfo.gameTitle[0] ? gameVerInfo.gameTitle : "Sonic Mania",
                          g_displayFPS, g_displayFrameMs, g_displaySimHz,
                          g_enableInterp ? "ON" : "OFF", g_enableSubpixelCam ? "ON" : "OFF");
            SDL_SetWindowTitle(RenderDevice::window, titleBuf);
        }
#endif

        g_statWindowStart  = now;
        g_statRenderFrames = 0;
        g_statSimTicks     = 0;
    }
}

} // namespace RSDK