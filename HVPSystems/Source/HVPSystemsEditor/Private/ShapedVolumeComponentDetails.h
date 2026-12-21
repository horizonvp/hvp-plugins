#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

/**
 * The Shaped Volume component's categories, right under Transform and in order: its debug outline
 * first, then the shape, then its segments.
 */
class FShapedVolumeComponentDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
