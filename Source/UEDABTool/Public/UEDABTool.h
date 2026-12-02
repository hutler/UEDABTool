#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

UEDABTOOL_API DECLARE_LOG_CATEGORY_EXTERN(LogUEDABTool, Log, All);

class FUEDABToolModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
