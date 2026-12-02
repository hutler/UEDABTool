#include "UEDABToolStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleRegistry.h"

TSharedPtr<FSlateStyleSet> FUEDABToolStyle::StyleSet;

FName FUEDABToolStyle::GetStyleSetName()
{
	static const FName Name(TEXT("UEDABToolStyle"));
	return Name;
}

const TArray<FName>& FUEDABToolStyle::GetIconNames()
{
	static const TArray<FName> Names = {
		TEXT("Mode"), TEXT("Select"), TEXT("Column"), TEXT("Chain"), TEXT("Link"), TEXT("Unlink"),
		TEXT("Door"), TEXT("Window"), TEXT("RemoveOpening"), TEXT("RoomVolume"), TEXT("InsertPillar"), TEXT("Flip"), TEXT("Regenerate"), TEXT("Warning"), TEXT("Bake"), TEXT("Unbake") };
	return Names;
}

void FUEDABToolStyle::Initialize()
{
	if (StyleSet.IsValid())
	{
		return;
	}
	StyleSet = MakeShared<FSlateStyleSet>(GetStyleSetName());
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("UEDABTool"));
	StyleSet->SetContentRoot(Plugin.IsValid() ? Plugin->GetBaseDir() / TEXT("Resources") : FString());

	const FVector2D Icon16(16.0, 16.0);
	const FVector2D Icon20(20.0, 20.0);
	const FVector2D Icon40(40.0, 40.0);
	for (const FName& Name : GetIconNames())
	{
		const FString File = StyleSet->RootToContentDir(FString::Printf(TEXT("Icons/%s"), *Name.ToString()), TEXT(".svg"));
		const FString Key = Name.ToString();
		StyleSet->Set(*(TEXT("DABBuilder.") + Key), new FSlateVectorImageBrush(File, Icon20));
		StyleSet->Set(*(TEXT("DABBuilder.") + Key + TEXT(".Small")), new FSlateVectorImageBrush(File, Icon16));
		StyleSet->Set(*(TEXT("UEDABTool.") + Key), new FSlateVectorImageBrush(File, Icon20));
		StyleSet->Set(*(TEXT("UEDABTool.") + Key + TEXT(".Small")), new FSlateVectorImageBrush(File, Icon16));
		StyleSet->Set(*(TEXT("UEDABTool.") + Key + TEXT(".Large")), new FSlateVectorImageBrush(File, Icon40));
	}
	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet);
}

void FUEDABToolStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet);
		StyleSet.Reset();
	}
}

const ISlateStyle& FUEDABToolStyle::Get()
{
	check(StyleSet.IsValid());
	return *StyleSet;
}
