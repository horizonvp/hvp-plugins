#include "Modules/ModuleManager.h"
#include "NameEntryActor.h"
#include "NameEntryActorDetails.h"
#include "PropertyEditorModule.h"

class FHVPNameEntryEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(ANameEntryActor::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FNameEntryActorDetails::MakeInstance));
		PropertyModule.NotifyCustomizationModuleChanged();
	}

	virtual void ShutdownModule() override
	{
		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomClassLayout(ANameEntryActor::StaticClass()->GetFName());
			PropertyModule.NotifyCustomizationModuleChanged();
		}
	}
};

IMPLEMENT_MODULE(FHVPNameEntryEditorModule, HVPNameEntryEditor)
