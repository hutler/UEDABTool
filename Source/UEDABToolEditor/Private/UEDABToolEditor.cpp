#include "UEDABToolEditor.h"

#include "DABBake.h"
#include "DABBuildActions.h"
#include "DABBuilderCommands.h"
#include "DABBuilderMode.h"
#include "DABBuilderSubsystem.h"
#include "DABRoomVolumes.h"
#include "UEDABToolStyle.h"
#include "DABWall.h"
#include "DABWallDetails.h"
#include "EditorModeManager.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ToolMenus.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "UEDABToolEditor"

void FUEDABToolEditorModule::StartupModule()
{
	FUEDABToolStyle::Initialize();
	FDABBuilderCommands::Register();

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	PropertyEditor.RegisterCustomClassLayout(ADABWall::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FDABWallDetails::MakeInstance));
	PropertyEditor.NotifyCustomizationModuleChanged();

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FUEDABToolEditorModule::RegisterMenus));

	// Report unbaked or changed geometry at cook time. Project settings control the severity.
	CookCheckHandle = FCoreUObjectDelegates::OnObjectPreSave.AddStatic(&DABBake::CheckLevelBeforeCook);

	RoomsSyncedHandle = UDABBuilderSubsystem::OnRoomsSynced.AddLambda([](UDABBuilderSubsystem* Builder)
	{
		DABRoomVolumes::Refresh(Builder ? Builder->GetWorld() : nullptr);
	});

	SettingsChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&DABBuildActions::HandleSettingsChanged);

	auto ListenForDeletes = [this]()
	{
		ActorDeletedHandle = GEngine->OnLevelActorDeleted().AddStatic(&DABBuildActions::HandleDeletedActor);
	};
	if (GEngine)
	{
		ListenForDeletes();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda(ListenForDeletes);
	}
}

void FUEDABToolEditorModule::ShutdownModule()
{
	FCoreUObjectDelegates::OnObjectPreSave.Remove(CookCheckHandle);
	UDABBuilderSubsystem::OnRoomsSynced.Remove(RoomsSyncedHandle);
	FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(SettingsChangedHandle);
	if (GEngine)
	{
		GEngine->OnLevelActorDeleted().Remove(ActorDeletedHandle);
	}
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
	{
		PropertyEditor->UnregisterCustomClassLayout(ADABWall::StaticClass()->GetFName());
		PropertyEditor->NotifyCustomizationModuleChanged();
	}

	FDABBuilderCommands::Unregister();
	FUEDABToolStyle::Shutdown();
}

void FUEDABToolEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* Toolbar = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.LevelEditorToolBar.User"));
	FToolMenuSection& Section = Toolbar->FindOrAddSection(TEXT("UEDABTool"));
	Section.AddEntry(FToolMenuEntry::InitToolBarButton(
		TEXT("DABBuilder"),
		FUIAction(FExecuteAction::CreateLambda([]() { GLevelEditorModeTools().ActivateMode(UDABBuilderMode::ModeId); })),
		LOCTEXT("ToolbarLabel", "DAB Builder"),
		LOCTEXT("ToolbarTip", "Open the DAB Builder mode: pillars, walls, doors and windows."),
		FSlateIcon(FUEDABToolStyle::GetStyleSetName(), TEXT("UEDABTool.Mode"))));
}

IMPLEMENT_MODULE(FUEDABToolEditorModule, UEDABToolEditor)

#undef LOCTEXT_NAMESPACE
