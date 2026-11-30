#pragma once

#include "CoreMinimal.h"

/**
 * Process-wide switches for every stereo button (and, via the same API, the game module's
 * horizontal buttons). Backed by console variables so they can also be flipped by hand.
 * The game sets them at startup for builds with no HMD (the Android tablet): the plugin cannot
 * see the game module's platform query, so the game tells it.
 *
 *   hvp.StereoButton.DisableHandTracking  1 = never search the pawn for hand meshes (no fingertips,
 *                                            no log); the grab-sphere fallback is skipped too.
 *   hvp.StereoButton.DisableStereoLayer   1 = the face always draws on the in-world widget plane,
 *                                            never on a stereo layer, and the hidden-plane
 *                                            material is never swapped in.
 *   hvp.StereoButton.SuppressRendering    1 = every primitive component of the button is hidden in
 *                                            game, so it draws nothing while its logical state
 *                                            (actor hidden flag, scale, IsButtonOffered, TriggerButton)
 *                                            keeps working.
 */
struct HVPSTEREOBUTTON_API FStereoButtonGlobals
{
	static bool IsHandTrackingDisabled();
	static bool IsStereoLayerDisabled();
	static bool IsRenderingSuppressed();

	static void SetHandTrackingDisabled(bool bDisabled);
	static void SetStereoLayerDisabled(bool bDisabled);
	static void SetRenderingSuppressed(bool bSuppressed);

	/** Sets all three at once: the tablet profile (no hands, no stereo layers, no 3D drawing). */
	static void SetHeadlessProfile(bool bEnabled);
};
