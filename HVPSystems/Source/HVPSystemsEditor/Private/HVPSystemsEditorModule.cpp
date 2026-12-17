#include "HVPTextFontMaker.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ShapedVolumeComponent.h"
#include "ShapedVolumeComponentDetails.h"

class FHVPSystemsEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		HVPTextFontMaker::Register();

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(UShapedVolumeComponent::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FShapedVolumeComponentDetails::MakeInstance));
		PropertyModule.NotifyCustomizationModuleChanged();
	}

	virtual void ShutdownModule() override
	{
		HVPTextFontMaker::Unregister();

		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomClassLayout(UShapedVolumeComponent::StaticClass()->GetFName());
			PropertyModule.NotifyCustomizationModuleChanged();
		}
	}
};

IMPLEMENT_MODULE(FHVPSystemsEditorModule, HVPSystemsEditor)
