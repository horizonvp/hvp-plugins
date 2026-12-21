#include "HVPRecorderPrivate.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogHVPRecorder);

class FHVPRecorderModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		HVPRecorder::PrepareForLaunch();
	}
};

IMPLEMENT_MODULE(FHVPRecorderModule, HVPRecorder)
