#include "HVPTextFontMaker.h"
#include "Modules/ModuleManager.h"
#include "NameEntryActor.h"
#include "NameEntryActorDetails.h"
#include "PropertyEditorModule.h"

class FHVPSystemsEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		HVPTextFontMaker::Register();

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(ANameEntryActor::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FNameEntryActorDetails::MakeInstance));
		PropertyModule.NotifyCustomizationModuleChanged();
	}

	virtual void ShutdownModule() override
	{
		HVPTextFontMaker::Unregister();

		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomClassLayout(ANameEntryActor::StaticClass()->GetFName());
			PropertyModule.NotifyCustomizationModuleChanged();
		}
	}
};

IMPLEMENT_MODULE(FHVPSystemsEditorModule, HVPSystemsEditor)
