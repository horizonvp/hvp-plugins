#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

/**
 * The Name Entry actor's categories, right under Transform and in order, its Debug buttons first so
 * they can be reached during play without scrolling.
 */
class FNameEntryActorDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
