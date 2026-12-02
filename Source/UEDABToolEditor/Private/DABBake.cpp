#include "DABBake.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/DynamicMeshComponent.h"
#include "DABColumn.h"
#include "UEDABToolSettings.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Selection.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "Materials/Material.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Level.h"
#include "Misc/PackageName.h"
#include "UObject/MetaData.h"
#include "UObject/ObjectSaveContext.h"
#include "PhysicsEngine/BodySetup.h"
#include "ScopedTransaction.h"
#include "StaticMeshCompiler.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "DABBake"

DEFINE_LOG_CATEGORY_STATIC(LogDABBake, Log, All);

const FName DABBake::BakedActorTag(TEXT("DAB.Baked"));

namespace
{
	const TCHAR* SourcePrefix = TEXT("DAB.BakedFrom.");
	const TCHAR* PartPrefix = TEXT("DAB.BakedPart.");
	const TCHAR* FramePart = TEXT("FrameMesh");
	const TCHAR* HashPrefix = TEXT("DAB.BakedHash.");

	// ---- Fingerprints: what a bake baked, compared later (also by the cook, in a world nobody started) ----

	void Mix(uint32& Crc, const void* Data, int32 Size)
	{
		Crc = FCrc::MemCrc32(Data, Size, Crc);
	}

	void MixVector(uint32& Crc, const FVector& V)
	{
		// To a hundredth of a millimetre: a rebuild from the same inputs gives the same numbers.
		const int64 Q[3] = { FMath::RoundToInt64(V.X * 1000.0), FMath::RoundToInt64(V.Y * 1000.0), FMath::RoundToInt64(V.Z * 1000.0) };
		Mix(Crc, Q, sizeof(Q));
	}

	void MixObject(uint32& Crc, const UObject* Object)
	{
		FString Path = Object ? Object->GetPathName() : FString(TEXT("None"));
		// Bake hashes are stored in maps and mesh metadata. Keep the original mount name in their wire format.
		if (Path.RemoveFromStart(TEXT("/UEDABTool/")))
		{
			Path = TEXT("/DABTool/") + Path;
		}
		Mix(Crc, *Path, Path.Len() * sizeof(TCHAR));
	}

	/**
	 * The component's place from its saved relative transforms, which a loaded level always has. GetComponentTransform()
	 * is only valid once the component has been registered or updated; a planted switch to it still passed the real
	 * cook check, so the cooker does update it today, but nothing here relies on that.
	 */
	FTransform SavedWorldTransform(const USceneComponent* Component)
	{
		FTransform Transform = Component->GetRelativeTransform();
		for (const USceneComponent* Parent = Component->GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
		{
			Transform = Transform * Parent->GetRelativeTransform();
		}
		return Transform;
	}

	void MixTransform(uint32& Crc, const FTransform& Transform)
	{
		MixVector(Crc, Transform.GetLocation());
		MixVector(Crc, Transform.GetRotation().Euler());
		MixVector(Crc, Transform.GetScale3D());
	}

	/** Everything the asset and the baked actor are made from: place, slot materials, the bake settings, and per
	 *  triangle its corners, UVs and material ID. */
	uint32 Fingerprint(UDynamicMeshComponent* Component, int32 SlotCount, EDABCollisionMode Collision)
	{
		uint32 Crc = 0;
		MixTransform(Crc, SavedWorldTransform(Component));
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			MixObject(Crc, Component->GetMaterial(Slot));
		}
		const UUEDABToolSettings* Settings = UUEDABToolSettings::Get();
		const int32 BakeSettings[] = { int32(Collision), Settings->bBakeNanite ? 1 : 0, Settings->bBakeLightmapUVs ? 1 : 0 };
		Mix(Crc, BakeSettings, sizeof(BakeSettings));
		Component->GetDynamicMesh()->ProcessMesh([&Crc](const UE::Geometry::FDynamicMesh3& Mesh)
		{
			const UE::Geometry::FDynamicMeshMaterialAttribute* Ids = Mesh.HasAttributes() ? Mesh.Attributes()->GetMaterialID() : nullptr;
			const UE::Geometry::FDynamicMeshUVOverlay* UVs = (Mesh.HasAttributes() && Mesh.Attributes()->NumUVLayers() > 0) ? Mesh.Attributes()->GetUVLayer(0) : nullptr;
			for (const int32 Tid : Mesh.TriangleIndicesItr())
			{
				const UE::Geometry::FIndex3i Tri = Mesh.GetTriangle(Tid);
				for (int32 K = 0; K < 3; ++K)
				{
					MixVector(Crc, FVector(Mesh.GetVertex(Tri[K])));
				}
				if (UVs && UVs->IsSetTriangle(Tid))
				{
					const UE::Geometry::FIndex3i Corners = UVs->GetTriangle(Tid);
					for (int32 K = 0; K < 3; ++K)
					{
						const FVector2f UV = UVs->GetElement(Corners[K]);
						const int64 Q[2] = { FMath::RoundToInt64(double(UV.X) * 100000.0), FMath::RoundToInt64(double(UV.Y) * 100000.0) };
						Mix(Crc, Q, sizeof(Q));
					}
				}
				const int32 Id = Ids ? Ids->GetValue(Tid) : 0;
				Mix(Crc, &Id, sizeof(Id));
			}
		});
		return Crc;
	}

	uint32 Fingerprint(const UStaticMeshComponent* Frame)
	{
		uint32 Crc = 0;
		MixTransform(Crc, SavedWorldTransform(Frame));
		MixObject(Crc, Frame->GetStaticMesh());
		for (int32 Slot = 0; Slot < Frame->GetNumMaterials(); ++Slot)
		{
			MixObject(Crc, Frame->GetMaterial(Slot));
		}
		return Crc;
	}

	FName HashTag(uint32 Hash)
	{
		return FName(*FString::Printf(TEXT("%s%08x"), HashPrefix, Hash));
	}

	/** The asset remembers which fingerprint it was written with (package metadata, saved with it). Asset writes are
	 *  not undoable, so after an undo past a re-bake the level's tags and the asset can disagree; this tells. */
	const TCHAR* AssetHashKey = TEXT("DAB.BakedHash");

	FString AssetHash(const UStaticMesh* Mesh)
	{
		if (!Mesh)
		{
			return FString();
		}
		const FString* Value = Mesh->GetPackage()->GetMetaData().FindValue(Mesh, AssetHashKey);
		return Value ? *Value : FString();
	}

	FString HashText(uint32 Hash)
	{
		return FString::Printf(TEXT("%08x"), Hash);
	}

	/** By the source's actor GUID: it survives a rename, and no class-like object name ends up in a cooked level. */
	FName SourceTag(const AActor* Source)
	{
		return FName(*(FString(SourcePrefix) + Source->GetActorGuid().ToString(EGuidFormats::Digits)));
	}

	FName PartTag(const FString& Part)
	{
		return FName(*(FString(PartPrefix) + Part));
	}

	FString TagValue(const AActor* Actor, const TCHAR* Prefix)
	{
		for (const FName& Tag : Actor->Tags)
		{
			const FString Text = Tag.ToString();
			if (Text.StartsWith(Prefix))
			{
				return Text.RightChop(FCString::Strlen(Prefix));
			}
		}
		return FString();
	}

	FString Sanitize(const FString& In)
	{
		FString Out;
		for (const TCHAR Ch : In)
		{
			Out.AppendChar(FChar::IsAlnum(Ch) || Ch == TEXT('_') ? Ch : TEXT('_'));
		}
		return Out;
	}

	/** The generated meshes that have something to bake, in component order. */
	TArray<UDynamicMeshComponent*> MeshesOf(const AActor* Source)
	{
		TArray<UDynamicMeshComponent*> Components;
		Source->GetComponents<UDynamicMeshComponent>(Components);
		Components.RemoveAll([](UDynamicMeshComponent* Component)
		{
			return !Component->GetVisibleFlag() || !Component->GetDynamicMesh() || Component->GetDynamicMesh()->GetTriangleCount() == 0;
		});
		return Components;
	}

	EDABCollisionMode CollisionFor(const AActor* Source)
	{
		const UUEDABToolSettings* Settings = UUEDABToolSettings::Get();
		if (Source->IsA<ADABWall>())
		{
			return Settings->WallCollision;
		}
		return Settings->ColumnCollision;
	}

	/** Writes one generated mesh into its static mesh asset (created or overwritten). Not undoable. */
	UStaticMesh* WriteAsset(UDynamicMeshComponent* Component, const FString& PackageName, const TArray<FName>& Slots,
		EDABCollisionMode Collision, uint32 Hash, FString& OutError)
	{
		const FString AssetName = FPackageName::GetShortName(PackageName);
		const FString ObjectPath = PackageName + TEXT(".") + AssetName;
		UStaticMesh* Mesh = FindObject<UStaticMesh>(nullptr, *ObjectPath);
		if (!Mesh && FPackageName::DoesPackageExist(PackageName))
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		}
		bool bNew = false;
		if (!Mesh)
		{
			if (FindObject<UObject>(nullptr, *ObjectPath) || FPackageName::DoesPackageExist(PackageName))
			{
				OutError = FString::Printf(TEXT("%s exists and is not a static mesh"), *ObjectPath);
				return nullptr;
			}
			UPackage* Package = CreatePackage(*PackageName);
			Mesh = NewObject<UStaticMesh>(Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
			bNew = true;
		}

		// One slot per material ID, named, holding what the source shows in that slot.
		const UUEDABToolSettings* Settings = UUEDABToolSettings::Get();
		FGeometryScriptCopyMeshToAssetOptions Options;
		Options.bReplaceMaterials = true;
		for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
		{
			UMaterialInterface* Material = Component->GetMaterial(Slot);
			Options.NewMaterials.Add(Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface));
		}
		Options.NewMaterialSlotNames = Slots;
		Options.GenerateLightmapUVs = Settings->bBakeLightmapUVs
			? EGeometryScriptGenerateLightmapUVOptions::GenerateLightmapUVs
			: EGeometryScriptGenerateLightmapUVOptions::DoNotGenerateLightmapUVs;
		Options.bApplyNaniteSettings = true;
		Options.NewNaniteSettings.bEnabled = Settings->bBakeNanite;
		Options.bEmitTransaction = false;
		// The build happens once, below, after the lightmap channel is set.
		Options.bDeferMeshPostEditChange = true;

		FGeometryScriptMeshWriteLOD TargetLOD;
		TargetLOD.LODIndex = 0;
		EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
		UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshToStaticMesh(Component->GetDynamicMesh(), Mesh, Options, TargetLOD, Outcome, true, nullptr);
		if (Outcome != EGeometryScriptOutcomePins::Success)
		{
			OutError = FString::Printf(TEXT("could not write %s"), *ObjectPath);
			return nullptr;
		}
		// CopyMeshToStaticMesh leaves a new mesh lighting from UV channel 0, the tiling UVs (the engine's own
		// create-asset helper sets this itself). Light from the generated channel instead, and give a new mesh the
		// resolution an imported one gets; a resolution the user set on an existing asset stays.
		Mesh->SetLightMapCoordinateIndex(Settings->bBakeLightmapUVs ? Mesh->GetSourceModel(0).BuildSettings.DstLightmapIndex : 0);
		if (bNew)
		{
			Mesh->SetLightMapResolution(64);
		}
		Mesh->PostEditChange();
		// The build may run on a worker: wait for it, the collision below needs the finished mesh.
		FStaticMeshCompilingManager::Get().FinishCompilation({ Mesh });

		Mesh->CreateBodySetup();
		UBodySetup* Body = Mesh->GetBodySetup();
		Body->RemoveSimpleCollision();
		switch (Collision)
		{
		case EDABCollisionMode::ComplexAsSimple:
			// The render triangles collide, openings included: a door stays walkable.
			Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
			break;
		case EDABCollisionMode::SimpleBox:
		{
			const FBox Bounds = Mesh->GetBoundingBox();
			const FVector Size = Bounds.GetSize();
			FKBoxElem Box(Size.X, Size.Y, Size.Z);
			Box.Center = Bounds.GetCenter();
			Body->AggGeom.BoxElems.Add(Box);
			Body->CollisionTraceFlag = CTF_UseDefault;
			break;
		}
		case EDABCollisionMode::NoCollision:
			Body->CollisionTraceFlag = CTF_UseDefault;
			break;
		}
		Body->InvalidatePhysicsData();
		Body->CreatePhysicsMeshes();
		Mesh->GetPackage()->GetMetaData().SetValue(Mesh, AssetHashKey, *HashText(Hash));
		Mesh->MarkPackageDirty();
		if (bNew)
		{
			FAssetRegistryModule::AssetCreated(Mesh);
		}
		return Mesh;
	}

	/** One part to show in the level. */
	struct FPart
	{
		FString Name;
		uint32 Hash = 0;
		UStaticMesh* Mesh = nullptr;
		FTransform Transform;
		bool bCollision = true;
		/** For a preset's frame mesh: the wall's component, whose materials the baked actor copies. */
		const UStaticMeshComponent* MaterialsFrom = nullptr;
	};

	AStaticMeshActor* PlacePart(UWorld* World, AActor* Source, const FPart& Part, const TArray<AStaticMeshActor*>& Existing)
	{
		const FName Tag = PartTag(Part.Name);
		AStaticMeshActor* Baked = nullptr;
		for (AStaticMeshActor* Candidate : Existing)
		{
			if (Candidate->ActorHasTag(Tag))
			{
				Baked = Candidate;
				break;
			}
		}
		if (!Baked)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transactional;
			// Next to its source, in the source's level: that is where the cook check looks for it.
			Params.OverrideLevel = Source->GetLevel();
			Baked = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Part.Transform, Params);
			if (!Baked)
			{
				return nullptr;
			}
		}
		Baked->Modify();
		UStaticMeshComponent* Component = Baked->GetStaticMeshComponent();
		Component->Modify();
		Component->SetStaticMesh(Part.Mesh);
		Baked->SetActorTransform(Part.Transform);
		if (Part.MaterialsFrom)
		{
			for (int32 Slot = 0; Slot < Part.MaterialsFrom->GetNumMaterials(); ++Slot)
			{
				Component->SetMaterial(Slot, Part.MaterialsFrom->GetMaterial(Slot));
			}
		}
		if (Part.bCollision)
		{
			Component->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		}
		else
		{
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		Baked->Tags = { DABBake::BakedActorTag, SourceTag(Source), Tag, HashTag(Part.Hash) };
		Baked->SetActorLabel(Source->GetActorLabel() + TEXT("_Baked") + (Part.Name == TEXT("Mesh") ? FString() : TEXT("_") + Part.Name));
		Baked->SetFolderPath(TEXT("DAB/Baked"));
		Component->RecreatePhysicsState();
		Component->MarkRenderStateDirty();
		return Baked;
	}

	void SetSourceShown(AActor* Source, bool bShown)
	{
		Source->Modify();
		Source->bHiddenEd = !bShown;
		Source->SetActorHiddenInGame(!bShown);
		Source->SetActorEnableCollision(bShown);
		Source->MarkComponentsRenderStateDirty();
	}
}

namespace DABBake
{
	bool IsBakeable(const AActor* Actor)
	{
		return IsValid(Actor) && !Actor->IsActorBeingDestroyed() && Actor->GetWorld() && Actor->GetWorld()->WorldType == EWorldType::Editor
			&& (Actor->IsA<ADABColumn>() || Actor->IsA<ADABWall>());
	}

	AActor* FindSource(const AStaticMeshActor* Baked)
	{
		if (!IsValid(Baked) || !Baked->ActorHasTag(BakedActorTag) || !Baked->GetLevel())
		{
			return nullptr;
		}
		FGuid Guid;
		if (!FGuid::Parse(TagValue(Baked, SourcePrefix), Guid))
		{
			return nullptr;
		}
		for (AActor* Actor : Baked->GetLevel()->Actors)
		{
			if (IsBakeable(Actor) && Actor->GetActorGuid() == Guid)
			{
				return Actor;
			}
		}
		return nullptr;
	}

	TArray<AActor*> SourcesOf(const TArray<AActor*>& Actors)
	{
		TArray<AActor*> Out;
		for (AActor* Actor : Actors)
		{
			if (IsBakeable(Actor))
			{
				Out.AddUnique(Actor);
			}
			else if (AActor* Source = FindSource(Cast<AStaticMeshActor>(Actor)))
			{
				Out.AddUnique(Source);
			}
		}
		return Out;
	}

	TArray<AActor*> GetSelectedSources()
	{
		TArray<AActor*> Selected;
		if (GEditor)
		{
			for (FSelectionIterator It(GEditor->GetSelectedActorIterator()); It; ++It)
			{
				Selected.Add(Cast<AActor>(*It));
			}
		}
		return SourcesOf(Selected);
	}

	TArray<AActor*> AllSources(UWorld* World)
	{
		TArray<AActor*> Out;
		if (World)
		{
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				if (IsBakeable(*It))
				{
					Out.Add(*It);
				}
			}
		}
		return Out;
	}

	TArray<FName> SlotNames(const AActor* Source)
	{
		if (Source && Source->IsA<ADABWall>())
		{
			return { TEXT("Outer"), TEXT("Inner"), TEXT("Edge"), TEXT("Reveal"), TEXT("Frame") };
		}
		return { TEXT("Body") };
	}

	FString LevelFolder(const FString& LevelPackageName)
	{
		FString Path = LevelPackageName;
		if (Path.StartsWith(TEXT("/Game/")))
		{
			Path.RightChopInline(6);
		}
		Path.RemoveFromStart(TEXT("/"));
		TArray<FString> Segments;
		Path.ParseIntoArray(Segments, TEXT("/"));
		for (FString& Segment : Segments)
		{
			Segment = Sanitize(Segment);
		}
		return FString::Join(Segments, TEXT("/"));
	}

	FString AssetPackageName(const AActor* Source, const UDynamicMeshComponent* Component)
	{
		FString Folder = UUEDABToolSettings::Get()->BakeFolder.Path;
		if (Folder.IsEmpty())
		{
			Folder = TEXT("/Game/DAB/Baked");
		}
		if (!Folder.StartsWith(TEXT("/")))
		{
			Folder = TEXT("/") + Folder;
		}
		Folder.RemoveFromEnd(TEXT("/"));
		const FString Level = LevelFolder(Source->GetLevel()->GetOutermost()->GetName());

		FString Name = TEXT("SM_") + Sanitize(Source->GetActorLabel());
		// Labels need not be unique; when two DAB actors of a level share one, the object name keeps their assets apart.
		int32 SameLabel = 0;
		for (TActorIterator<AActor> It(Source->GetWorld()); It; ++It)
		{
			if (IsBakeable(*It) && It->GetLevel() == Source->GetLevel() && Sanitize(It->GetActorLabel()) == Sanitize(Source->GetActorLabel()))
			{
				++SameLabel;
			}
		}
		if (SameLabel > 1)
		{
			Name += TEXT("_") + Sanitize(Source->GetName());
		}
		TArray<UDynamicMeshComponent*> All;
		Source->GetComponents<UDynamicMeshComponent>(All);
		if (All.Num() > 1)
		{
			Name += TEXT("_") + Sanitize(Component->GetName());
		}
		return Folder / Level / Name;
	}

	TArray<AStaticMeshActor*> FindBakedActors(const AActor* Source)
	{
		TArray<AStaticMeshActor*> Out;
		const ULevel* Level = Source ? Source->GetLevel() : nullptr;
		if (!Level)
		{
			return Out;
		}
		// The source's own level, actor by actor: that is where the bake puts them, and it needs no started world
		// (the cook check runs in a world the cooker loaded; actor iterators there were not tried).
		const FName Tag = SourceTag(Source);
		for (AActor* Actor : Level->Actors)
		{
			AStaticMeshActor* Baked = Cast<AStaticMeshActor>(Actor);
			if (IsValid(Baked) && !Baked->IsActorBeingDestroyed() && Baked->ActorHasTag(BakedActorTag) && Baked->ActorHasTag(Tag))
			{
				Out.Add(Baked);
			}
		}
		return Out;
	}

	bool IsBaked(const AActor* Source)
	{
		return !FindBakedActors(Source).IsEmpty();
	}

	bool IsSourceClass(const AActor* Actor)
	{
		return IsValid(Actor) && (Actor->IsA<ADABColumn>() || Actor->IsA<ADABWall>());
	}

	EDABBakeState GetBakeState(const AActor* Source)
	{
		const TArray<AStaticMeshActor*> Baked = FindBakedActors(Source);
		// What a bake of the source would make now, part by part, with its fingerprint; our own assets are checked
		// against what they were written with too (a preset's frame mesh is not ours).
		struct FExpected
		{
			FString Name;
			uint32 Hash;
			bool bOwnAsset;
		};
		TArray<FExpected> Parts;
		for (UDynamicMeshComponent* Component : MeshesOf(Source))
		{
			Parts.Add({ Component->GetName(), Fingerprint(Component, SlotNames(Source).Num(), CollisionFor(Source)), true });
		}
		if (const ADABWall* Wall = Cast<ADABWall>(Source))
		{
			if (Wall->FrameMesh && Wall->FrameMesh->GetVisibleFlag() && Wall->FrameMesh->GetStaticMesh())
			{
				Parts.Add({ FramePart, Fingerprint(Wall->FrameMesh), false });
			}
		}
		if (Parts.IsEmpty())
		{
			return Baked.IsEmpty() ? EDABBakeState::NothingToBake : EDABBakeState::OutOfDate;
		}
		if (Baked.IsEmpty())
		{
			return EDABBakeState::NotBaked;
		}
		if (Parts.Num() != Baked.Num())
		{
			return EDABBakeState::OutOfDate;
		}
		for (const FExpected& Part : Parts)
		{
			const AStaticMeshActor* const* Match = Baked.FindByPredicate([&Part](const AStaticMeshActor* Actor) { return Actor->ActorHasTag(PartTag(Part.Name)); });
			if (!Match || !(*Match)->ActorHasTag(HashTag(Part.Hash)))
			{
				return EDABBakeState::OutOfDate;
			}
			if (Part.bOwnAsset && AssetHash((*Match)->GetStaticMeshComponent()->GetStaticMesh()) != HashText(Part.Hash))
			{
				return EDABBakeState::OutOfDate;
			}
		}
		return EDABBakeState::UpToDate;
	}

	/** The level's pillars and walls a cooked game would not show as they are now, in the level's order. */
	TArray<TPair<const AActor*, EDABBakeState>> NotReadyToCook(const ULevel* Level)
	{
		TArray<TPair<const AActor*, EDABBakeState>> Out;
		if (!Level)
		{
			return Out;
		}
		for (const AActor* Actor : Level->Actors)
		{
			if (!IsSourceClass(Actor))
			{
				continue;
			}
			const EDABBakeState State = GetBakeState(Actor);
			if (State != EDABBakeState::UpToDate && State != EDABBakeState::NothingToBake)
			{
				Out.Emplace(Actor, State);
			}
		}
		return Out;
	}

	TArray<FString> CookProblems(const ULevel* Level)
	{
		TArray<FString> Out;
		for (const TPair<const AActor*, EDABBakeState>& Entry : NotReadyToCook(Level))
		{
			Out.Add(FString::Printf(TEXT("%s %s"), *Entry.Key->GetActorLabel(),
				Entry.Value == EDABBakeState::NotBaked ? TEXT("is not baked") : TEXT("changed since it was baked")));
		}
		return Out;
	}

	FDABCookReport MakeCookReport(const FString& PackageName, const ULevel* Level)
	{
		FDABCookReport Report;
		const TArray<TPair<const AActor*, EDABBakeState>> Entries = NotReadyToCook(Level);
		if (Entries.IsEmpty())
		{
			return Report;
		}
		// Counts per kind of trouble: "4 pillars and 4 walls are not baked; 1 wall changed since it was baked".
		auto Clause = [&Entries](EDABBakeState State, const TCHAR* One, const TCHAR* Many) -> FString
		{
			int32 Pillars = 0;
			int32 Walls = 0;
			for (const TPair<const AActor*, EDABBakeState>& Entry : Entries)
			{
				if (Entry.Value == State)
				{
					(Entry.Key->IsA<ADABColumn>() ? Pillars : Walls)++;
				}
			}
			TArray<FString> Counts;
			if (Pillars > 0)
			{
				Counts.Add(FString::Printf(TEXT("%d %s"), Pillars, Pillars == 1 ? TEXT("pillar") : TEXT("pillars")));
			}
			if (Walls > 0)
			{
				Counts.Add(FString::Printf(TEXT("%d %s"), Walls, Walls == 1 ? TEXT("wall") : TEXT("walls")));
			}
			return Counts.IsEmpty() ? FString() : FString::Join(Counts, TEXT(" and ")) + TEXT(" ") + (Pillars + Walls == 1 ? One : Many);
		};
		TArray<FString> Clauses;
		for (const FString& Text : { Clause(EDABBakeState::NotBaked, TEXT("is not baked"), TEXT("are not baked")),
			Clause(EDABBakeState::OutOfDate, TEXT("changed since it was baked"), TEXT("changed since they were baked")) })
		{
			if (!Text.IsEmpty())
			{
				Clauses.Add(Text);
			}
		}
		constexpr int32 Named = 5;
		TArray<FString> Names;
		for (int32 Index = 0; Index < FMath::Min(Named, Entries.Num()); ++Index)
		{
			Names.Add(Entries[Index].Key->GetActorLabel());
		}
		FString List = FString::Join(Names, TEXT(", "));
		if (Entries.Num() > Named)
		{
			List += FString::Printf(TEXT(" and %d more"), Entries.Num() - Named);
		}

		Report.bError = GetDefault<UUEDABToolSettings>()->bFailCookOnUnbakedGeometry;
		Report.Text = FString::Printf(TEXT("Cooking %s: %s (%s). "), *PackageName, *FString::Join(Clauses, TEXT("; ")), *List);
		Report.Text += Report.bError
			? FString(TEXT("DAB pillars and walls never ship in a cooked game, which shows only their baked meshes, and Fail Cook On Unbaked Geometry is on (Project Settings > Plugins > UEDABTool): open the level, Bake all in the DAB Builder panel, save, and cook again."))
			: FString(TEXT("The cooked game uses the saved baked meshes. To include the current geometry, open the level, choose Bake all in the DAB Builder panel, and save the level and mesh assets."));
		return Report;
	}

	void CheckLevelBeforeCook(UObject* Object, FObjectPreSaveContext Context)
	{
		const UWorld* World = Cast<UWorld>(Object);
		if (!Context.IsCooking() || !World || !World->PersistentLevel)
		{
			return;
		}
		const FDABCookReport Report = MakeCookReport(World->GetOutermost()->GetName(), World->PersistentLevel);
		if (Report.Text.IsEmpty())
		{
			return;
		}
		if (Report.bError)
		{
			UE_LOG(LogDABBake, Error, TEXT("%s"), *Report.Text);
		}
		else
		{
			UE_LOG(LogDABBake, Display, TEXT("%s"), *Report.Text);
		}
	}

	FDABBakeResult Bake(const TArray<AActor*>& InSources)
	{
		FDABBakeResult Result;
		TArray<AActor*> Sources;
		for (AActor* Source : InSources)
		{
			if (IsBakeable(Source))
			{
				Sources.AddUnique(Source);
			}
		}
		if (Sources.IsEmpty())
		{
			return Result;
		}

		// 1. The assets. Not undoable: an asset edit never is. A source with a part that failed is left as it is.
		TMap<AActor*, TArray<FPart>> PartsBySource;
		for (AActor* Source : Sources)
		{
			TArray<FPart> Parts;
			bool bFailed = false;
			for (UDynamicMeshComponent* Component : MeshesOf(Source))
			{
				FString Error;
				const uint32 Hash = Fingerprint(Component, SlotNames(Source).Num(), CollisionFor(Source));
				UStaticMesh* Mesh = WriteAsset(Component, AssetPackageName(Source, Component), SlotNames(Source), CollisionFor(Source), Hash, Error);
				if (!Mesh)
				{
					Result.Errors.Add(FString::Printf(TEXT("%s: %s"), *Source->GetActorLabel(), *Error));
					bFailed = true;
					continue;
				}
				Result.Meshes.Add(Mesh);
				FPart& Part = Parts.AddDefaulted_GetRef();
				Part.Name = Component->GetName();
				Part.Hash = Hash;
				Part.Mesh = Mesh;
				Part.Transform = Component->GetComponentTransform();
				Part.bCollision = CollisionFor(Source) != EDABCollisionMode::NoCollision;
			}
			// A preset's frame mesh is already a static mesh: the baked building gets its own actor showing it.
			if (const ADABWall* Wall = Cast<ADABWall>(Source))
			{
				if (Wall->FrameMesh && Wall->FrameMesh->GetVisibleFlag() && Wall->FrameMesh->GetStaticMesh())
				{
					FPart& Part = Parts.AddDefaulted_GetRef();
					Part.Name = FramePart;
					Part.Hash = Fingerprint(Wall->FrameMesh);
					Part.Mesh = Wall->FrameMesh->GetStaticMesh();
					Part.Transform = Wall->FrameMesh->GetComponentTransform();
					Part.bCollision = Wall->FrameMesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
					Part.MaterialsFrom = Wall->FrameMesh;
				}
			}
			if (!bFailed)
			{
				// No parts: nothing to bake. Its old baked actors (if any) still go in step 2.
				PartsBySource.Add(Source, MoveTemp(Parts));
			}
		}
		if (PartsBySource.IsEmpty())
		{
			return Result;
		}

		// 2. The level: one undo step.
		const FScopedTransaction Transaction(LOCTEXT("Bake", "DAB: Bake"));
		for (AActor* Source : Sources)
		{
			const TArray<FPart>* Parts = PartsBySource.Find(Source);
			if (!Parts)
			{
				continue;
			}
			if (Parts->IsEmpty())
			{
				// Nothing to bake (a wall between pillars too close together, a hidden mesh): no baked actor stands for
				// it, and a source an earlier bake hid is shown again, so no warning says its baked mesh is gone.
				for (AStaticMeshActor* Old : FindBakedActors(Source))
				{
					Source->GetWorld()->EditorDestroyActor(Old, true);
				}
				if (Source->bHiddenEd)
				{
					SetSourceShown(Source, true);
				}
				++Result.NothingToBake;
				continue;
			}
			UWorld* World = Source->GetWorld();
			const TArray<AStaticMeshActor*> Existing = FindBakedActors(Source);
			TSet<AStaticMeshActor*> Used;
			for (const FPart& Part : *Parts)
			{
				if (AStaticMeshActor* Baked = PlacePart(World, Source, Part, Existing))
				{
					Used.Add(Baked);
					Result.Actors.Add(Baked);
				}
			}
			// A part the source no longer has (a frame mesh removed) goes.
			for (AStaticMeshActor* Old : Existing)
			{
				if (!Used.Contains(Old))
				{
					World->EditorDestroyActor(Old, true);
				}
			}
			SetSourceShown(Source, false);
			if (ADABWall* Wall = Cast<ADABWall>(Source))
			{
				if (IsValid(Wall->InsertionActor))
				{
					// The door or window stays where it is and now belongs to the baked building (PLAN.md 3.7).
					Wall->InsertionActor->Modify();
					Wall->InsertionActor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
					Wall->InsertionActor->Tags.AddUnique(ADABWall::BakedInsertionTag);
				}
			}
			++Result.Sources;
		}
		return Result;
	}

	FDABBakeResult BakeAll(UWorld* World)
	{
		return Bake(AllSources(World));
	}

	void Report(const FDABBakeResult& Result)
	{
		for (const FString& Error : Result.Errors)
		{
			UE_LOG(LogDABBake, Warning, TEXT("Bake: %s"), *Error);
		}
		FNotificationInfo Info(Result.Sources + Result.NothingToBake > 0
			? FText::Format(LOCTEXT("Baked", "Baked {0} DAB {0}|plural(one=actor,other=actors) into {1} static {1}|plural(one=mesh,other=meshes)"), Result.Sources, Result.Meshes.Num())
			: LOCTEXT("NothingBaked", "Nothing baked: select DAB pillars or walls (or their baked meshes)"));
		TArray<FString> Lines = Result.Errors;
		if (Result.NothingToBake > 0)
		{
			Lines.Add(FString::Printf(TEXT("%d with no geometry (nothing to bake)"), Result.NothingToBake));
		}
		if (!Lines.IsEmpty())
		{
			Info.SubText = FText::FromString(FString::Join(Lines, TEXT("\n")));
		}
		Info.ExpireDuration = Result.Errors.IsEmpty() ? 4.f : 10.f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	int32 Unbake(const TArray<AActor*>& InSources)
	{
		// Also sources that are hidden with no baked actor left (deleted by hand), so they can be brought back.
		TArray<AActor*> Sources;
		for (AActor* Source : InSources)
		{
			if (IsBakeable(Source) && (Source->bHiddenEd || IsBaked(Source)))
			{
				Sources.AddUnique(Source);
			}
		}
		if (Sources.IsEmpty())
		{
			return 0;
		}
		const FScopedTransaction Transaction(LOCTEXT("Unbake", "DAB: Unbake"));
		for (AActor* Source : Sources)
		{
			for (AStaticMeshActor* Baked : FindBakedActors(Source))
			{
				Source->GetWorld()->EditorDestroyActor(Baked, true);
			}
			SetSourceShown(Source, true);
			if (ADABWall* Wall = Cast<ADABWall>(Source))
			{
				if (IsValid(Wall->InsertionActor) && Wall->InsertionActor->ActorHasTag(ADABWall::BakedInsertionTag))
				{
					Wall->InsertionActor->Modify();
					Wall->InsertionActor->Tags.Remove(ADABWall::BakedInsertionTag);
					Wall->InsertionActor->AttachToActor(Wall, FAttachmentTransformRules::KeepWorldTransform);
				}
			}
		}
		return Sources.Num();
	}
}

#undef LOCTEXT_NAMESPACE
