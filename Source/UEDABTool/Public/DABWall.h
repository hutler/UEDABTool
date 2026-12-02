#pragma once

#include "CoreMinimal.h"
#include "DABGeometry.h"
#include "DABTypes.h"
#include "GameFramework/Actor.h"

#include "DABWall.generated.h"

class ADABColumn;
class UDABInsertionComponent;
class UDynamicMeshComponent;
class UMaterialInterface;
class UStaticMeshComponent;

/**
 * The wall between two linked pillars. Spawned and destroyed by the DAB builder, never placed by hand:
 * link or unlink pillars instead. Deleting a wall unlinks its pillars. Its transform and mesh are derived
 * from the pillars and rebuilt after every edit, move and undo.
 *
 * A wall can carry one door or window (an insertion): a rectangular hole cut with a mesh boolean, a frame
 * (procedural or a mesh), and optionally an actor of the preset's class placed in the opening.
 */
UCLASS(NotPlaceable, meta = (DisplayName = "DAB Wall"))
class UEDABTOOL_API ADABWall : public AActor
{
	GENERATED_BODY()

public:
	ADABWall();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	TObjectPtr<UDynamicMeshComponent> Mesh;

	/** The preset's frame mesh, when the preset uses one. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	TObjectPtr<UStaticMeshComponent> FrameMesh;

	/** Drag this to move the door or window along the wall and up and down. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	TObjectPtr<UDABInsertionComponent> InsertionHandle;

	/** The pillar the wall starts at. Walking from A to B, the Outer face is on the left unless flipped. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	TObjectPtr<ADABColumn> ColumnA;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	TObjectPtr<ADABColumn> ColumnB;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall", meta = (ClampMin = "1", Units = "cm"))
	float Thickness = 20.f;

	/** Centred on the pillars, or flush with them on the Outer or Inner side. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	EDABWallAlignment Alignment = EDABWallAlignment::Centre;

	/** Swap which face is Outer. Outer is only ever set by hand. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	bool bFlipSides = false;

	/** Set by the builder: the wall has a room on both sides. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	bool bIsPartition = false;

	/** On a partition, the Outer face shows the Inner material too. Untick to keep the Outer material there. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall")
	bool bPartitionInnerBothSides = true;

	// ---- Insertion (one door or window per wall) ----

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion")
	bool bHasInsertion = false;

	/** Picking a preset copies its size and sill here; its frame and actor class are read from it live. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion", meta = (EditCondition = "bHasInsertion", GetOptions = "GetInsertionPresetNames"))
	FName InsertionPreset;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion", meta = (EditCondition = "bHasInsertion", ClampMin = "1", Units = "cm"))
	float InsertionWidth = 90.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion", meta = (EditCondition = "bHasInsertion", ClampMin = "1", Units = "cm"))
	float InsertionHeight = 210.f;

	/** Opening centre from the middle of the wall's visible span, + towards pillar B. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion", meta = (EditCondition = "bHasInsertion", Units = "cm"))
	float InsertionHorizontalOffset = 0.f;

	/** Opening bottom above the interior floor (the sill). 0 for a door. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion", meta = (EditCondition = "bHasInsertion", Units = "cm"))
	float InsertionVerticalOffset = 0.f;

	/** Scale the preset's frame mesh from its nominal size to this opening. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion", meta = (EditCondition = "bHasInsertion"))
	bool bScaleFrameToOpening = true;

	/** The actor the preset spawned in the opening (owned by this wall). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Wall|Insertion")
	TObjectPtr<AActor> InsertionActor;

	/**
	 * Tag a bake puts on the door or window actor it detached. From then on the actor belongs to the baked building:
	 * the wall still moves it while the wall is edited, but no longer attaches it, and deleting the wall leaves it.
	 */
	static const FName BakedInsertionTag;

	// ---- Materials (empty = the project's default for the slot) ----

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Materials")
	TObjectPtr<UMaterialInterface> OuterMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Materials")
	TObjectPtr<UMaterialInterface> InnerMaterial;

	/** The ends, top and bottom. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Materials")
	TObjectPtr<UMaterialInterface> EdgeMaterial;

	/** The faces the opening cuts into the wall. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Materials")
	TObjectPtr<UMaterialInterface> RevealMaterial;

	/** The procedural frame. The preset's own frame material wins over this. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Wall|Materials")
	TObjectPtr<UMaterialInterface> FrameMaterial;

	/** Problems with this wall, refreshed on every rebuild. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "DAB Wall")
	TArray<FString> Warnings;

	/** Swaps the Outer and Inner faces (one undo step). */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "DAB Wall")
	void FlipSides();

	/** Puts a door or window of this preset into the wall, centred, as one undo step. */
	UFUNCTION(BlueprintCallable, Category = "DAB Wall")
	void SetInsertionPreset(FName PresetName);

	/** Puts a door or window of this preset into the wall at a horizontal offset (clamped), as one undo step. */
	UFUNCTION(BlueprintCallable, Category = "DAB Wall")
	void SetInsertionPresetAt(FName PresetName, float HorizontalOffset);

	/** Removes the wall's door or window (and its actor), as one undo step. */
	UFUNCTION(BlueprintCallable, Category = "DAB Wall")
	void ClearInsertion();

	/** Options for the InsertionPreset dropdown: settings rows, then preset assets. */
	UFUNCTION()
	TArray<FName> GetInsertionPresetNames() const;

	bool Joins(const ADABColumn* Column) const;
	bool Joins(const ADABColumn* First, const ADABColumn* Second) const;
	ADABColumn* GetOtherColumn(const ADABColumn* Column) const;

	FDABWallLayout ComputeLayout() const;

	/** The opening as the last rebuild cut it (invalid when there is none). */
	const FDABOpeningLayout& GetOpening() const { return CachedOpening; }

	/**
	 * Re-places the wall from its pillars, rebuilds mesh, frame, handle and materials, and re-places and
	 * re-configures its insertion actor. Never spawns or destroys anything, so it is safe during undo.
	 */
	void Rebuild();

	/** Spawns, replaces or removes the insertion actor to match the preset. Call inside a transaction. */
	void SyncInsertionActor();

	/** The handle was dragged to this wall-local position: turn it into offsets, clamp, rebuild. */
	void OnInsertionHandleMoved(const FVector& RelativeLocation);

	/** Copies thickness from the project settings. Called for newly spawned walls only. */
	void ApplySettingsDefaults();

	virtual void PostActorCreated() override;
	virtual void Destroyed() override;
	/**
	 * Keep the editable wall visible in PIE and Game View. Cooked levels use its baked static mesh.
	 */
	virtual bool NeedsLoadForClient() const override { return false; }
	virtual bool NeedsLoadForServer() const override { return false; }


#if WITH_EDITOR
	/** Also runs after every undo and redo (with no property), which is how the mesh follows an undo. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditMove(bool bFinished) override;
#endif

private:
	bool FindInsertionPreset(FDABInsertionPreset& OutPreset) const;
	void ApplyPresetSizes(const FDABInsertionPreset& Preset);
	FDABOpeningInput MakeOpeningInput(const FDABInsertionPreset* Preset) const;
	void UpdateFrameMesh(const FDABOpeningLayout& Opening, const FDABInsertionPreset* Preset);
	void UpdateHandle(const FDABOpeningLayout& Opening);
	void PlaceInsertionActor(const FDABWallLayout& Layout, const FDABOpeningLayout& Opening, const FDABInsertionPreset* Preset);
	void DestroyInsertionActor();

	FDABOpeningLayout CachedOpening;
};
