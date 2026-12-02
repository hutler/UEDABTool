#pragma once

#include "CoreMinimal.h"
#include "DABTypes.h"

class AActor;
class AStaticMeshActor;
class ULevel;
class UObject;
class FObjectPreSaveContext;
class UDynamicMeshComponent;
class UStaticMesh;
class UWorld;

/** How a pillar or wall stands against its bake. */
enum class EDABBakeState : uint8
{
	NotBaked,
	UpToDate,
	/** Baked, but its geometry, UVs, materials, place or bake settings changed since (or a part was added or removed),
	 *  or its asset no longer holds what this bake wrote (an undo went back past a re-bake). */
	OutOfDate,
	/** No geometry (a wall between pillars too close together, a hidden mesh) and no baked actor: nothing a cooked game misses. */
	NothingToBake,
};

/** What one bake did. */
struct FDABBakeResult
{
	/** Every static mesh asset written (new or overwritten), in bake order. */
	TArray<UStaticMesh*> Meshes;
	/** Every baked actor spawned or updated, in bake order. */
	TArray<AStaticMeshActor*> Actors;
	/** One line per part that could not be baked. */
	TArray<FString> Errors;
	/** DAB actors baked. */
	int32 Sources = 0;
	/** DAB actors with no geometry: their old baked actors (if any) were removed, nothing new was made. */
	int32 NothingToBake = 0;
};

/**
 * Bake (PLAN.md 3.6): each generated mesh of a DAB pillar or wall becomes a static mesh asset with one
 * named material slot per material ID (3.1), and a static mesh actor in the level shows it; the source is hidden
 * (editor and game) and stops colliding. Door and window actors are detached and stay. Re-baking overwrites the
 * same assets and reuses the same actors.
 *
 * The assets are written first and are not undoable (like any asset edit); the level side is one undo step.
 */
namespace DABBake
{
	/** On every baked actor. */
	extern const FName BakedActorTag;

	/** The pillars and walls among the given actors (the baked parts' tags lead back to their sources). */
	bool IsBakeable(const AActor* Actor);
	TArray<AActor*> SourcesOf(const TArray<AActor*>& Actors);
	TArray<AActor*> GetSelectedSources();
	TArray<AActor*> AllSources(UWorld* World);

	/** Material slot names in material-ID order: pillar Body; wall Outer, Inner, Edge, Reveal, Frame. */
	TArray<FName> SlotNames(const AActor* Source);

	/** Long package name of the asset for one generated mesh: <BakeFolder>/<LevelFolder>/SM_<Label>[_<Component>]. */
	FString AssetPackageName(const AActor* Source, const UDynamicMeshComponent* Component);

	/**
	 * The level's own folder under the bake folder, from its whole package path, so two levels with one name in two
	 * folders never share assets: "/Game/Maps/Town/Main" -> "Maps/Town/Main", "/Temp/Untitled_1" -> "Temp/Untitled_1".
	 */
	FString LevelFolder(const FString& LevelPackageName);

	/** The baked actors standing in for a source. */
	TArray<AStaticMeshActor*> FindBakedActors(const AActor* Source);
	bool IsBaked(const AActor* Source);
	/** The source a baked actor came from (nullptr if it is not a DAB baked actor or the source is gone). */
	AActor* FindSource(const AStaticMeshActor* Baked);

	FDABBakeResult Bake(const TArray<AActor*>& Sources);
	FDABBakeResult BakeAll(UWorld* World);

	/** Says what a bake did: a notification, and each error in the log. */
	void Report(const FDABBakeResult& Result);

	/** A pillar or wall, in any world (also the unstarted worlds a cook loads). */
	bool IsSourceClass(const AActor* Actor);

	/** Compares the source's current geometry, materials and place with the fingerprints its baked actors carry. */
	EDABBakeState GetBakeState(const AActor* Source);

	/** One line per pillar or wall of the level that a cooked game would not show as it is now; empty when ready. */
	TArray<FString> CookProblems(const ULevel* Level);

	/** One log entry per affected level. Empty for a level ready to cook. */
	struct FDABCookReport
	{
		FString Text;
		/** True when Fail Cook On Unbaked Geometry is enabled. */
		bool bError = false;
	};

	/**
	 * The cook check's line for a level saved as PackageName: how many pillars and walls are not baked or changed since
	 * their bake, the first five names, and what to do (owner, 2026-11-05: 333 lines for one level were too many).
	 */
	FDABCookReport MakeCookReport(const FString& PackageName, const ULevel* Level);

	/**
	 * FCoreUObjectDelegates::OnObjectPreSave hook (registered by the editor module): while a level is cooked, logs its
	 * MakeCookReport line at Display verbosity by default. Enabling Fail Cook On Unbaked Geometry makes it a cook error.
	 */
	void CheckLevelBeforeCook(UObject* Object, FObjectPreSaveContext Context);

	/** One undo step: deletes the baked actors and shows the sources again; door and window actors go back on their walls. The assets stay. */
	int32 Unbake(const TArray<AActor*>& Sources);
}
