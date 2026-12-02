#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateStyle.h"

/**
 * The DAB Builder icons: SVG line icons from Plugins/UEDABTool/Resources/Icons (made by Tools/make_icons.py).
 * Each icon is registered three ways: "DABBuilder.<Name>" (+ ".Small") so TCommands finds it for the command of
 * the same name, and "UEDABTool.<Name>" for the panel.
 */
class FUEDABToolStyle
{
public:
	static void Initialize();
	static void Shutdown();
	static const ISlateStyle& Get();
	static FName GetStyleSetName();
	static bool IsInitialized() { return StyleSet.IsValid(); }

	/** Every icon the set registers (file names without extension). */
	static const TArray<FName>& GetIconNames();

private:
	static TSharedPtr<FSlateStyleSet> StyleSet;
};
