#include "StereoButtonGlobals.h"

#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarDisableHandTracking(
		TEXT("hvp.StereoButton.DisableHandTracking"), 0,
		TEXT("1 = stereo buttons never search the player pawn for hand meshes (no fingertips)."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarDisableStereoLayer(
		TEXT("hvp.StereoButton.DisableStereoLayer"), 0,
		TEXT("1 = stereo button faces always use the in-world widget plane, never a stereo layer."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarSuppressRendering(
		TEXT("hvp.StereoButton.SuppressRendering"), 0,
		TEXT("1 = stereo button components are hidden from rendering; logic, scale and hidden state still work."),
		ECVF_Default);
}

bool FStereoButtonGlobals::IsHandTrackingDisabled() { return CVarDisableHandTracking.GetValueOnGameThread() != 0; }
bool FStereoButtonGlobals::IsStereoLayerDisabled() { return CVarDisableStereoLayer.GetValueOnGameThread() != 0; }
bool FStereoButtonGlobals::IsRenderingSuppressed() { return CVarSuppressRendering.GetValueOnGameThread() != 0; }

void FStereoButtonGlobals::SetHandTrackingDisabled(bool bDisabled) { CVarDisableHandTracking->Set(bDisabled ? 1 : 0, ECVF_SetByCode); }
void FStereoButtonGlobals::SetStereoLayerDisabled(bool bDisabled) { CVarDisableStereoLayer->Set(bDisabled ? 1 : 0, ECVF_SetByCode); }
void FStereoButtonGlobals::SetRenderingSuppressed(bool bSuppressed) { CVarSuppressRendering->Set(bSuppressed ? 1 : 0, ECVF_SetByCode); }

void FStereoButtonGlobals::SetHeadlessProfile(bool bEnabled)
{
	SetHandTrackingDisabled(bEnabled);
	SetStereoLayerDisabled(bEnabled);
	SetRenderingSuppressed(bEnabled);
}
