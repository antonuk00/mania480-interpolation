#ifndef MANIA480_HPP
#define MANIA480_HPP

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int Mania480_IsExtraSubframe(void);

#ifdef __cplusplus
}

namespace RSDK {

struct Entity;

void Mania480_InitPacer();
bool Mania480_CheckRenderCap();
void Mania480_UpdateRenderCap();
int32_t Mania480_AdvanceClock(float *outAlpha);

void Mania480_NotifySceneReset();
void Mania480_NotifyEntityReset(Entity *entity);
void Mania480_OnRegularLogicTickComplete();
void Mania480_RenderRegularSubframe(float alpha, bool didLogicTick);
void Mania480_DrawOverlayIfEnabled();
void Mania480_RecordPresent();

bool Mania480_HandleHotkey(int32_t scancode);
const char *Mania480_GetVsyncHint();
bool Mania480_GetSubpixelCameraOffset(int32_t screenID, float *outDx, float *outDy);
bool Mania480_GetSubframeCamFixed(int32_t screenID, int64_t *outFixedX, int64_t *outFixedY);

} // namespace RSDK
#endif

#endif