// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_AssetCreate.h"
#include "Tools/FToolSchemaBuilder.h"

#include "Animation/Skeleton.h"
#include "AssetToolsModule.h"
#include "Components/ActorComponent.h"
#include "Factories/DataTableFactory.h"
#include "Factories/Factory.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectIterator.h"

FString ClaireonTool_AssetCreate::GetDescription() const
{
	return TEXT("Make an empty asset of any class, such as BehaviorTree, BlackboardData, LevelSequence, Material, MaterialInstanceConstant, NiagaraSystem or DataTable. Fill it with the *_apply_delta tool of its type or with uobject_apply_script. "
				"Blueprints, State Trees and other assets that need a parent or schema have their own create tools. Does not save.");
}

TSharedPtr<FJsonObject> ClaireonTool_AssetCreate::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Path of the new asset, /Game/Folder/Name"), true);
	S.AddString(TEXT("asset_class"), TEXT("Class name or path"), true);
	S.AddString(TEXT("row_struct"), TEXT("Struct of the rows, name or path. Only a DataTable needs it"));
	S.AddString(TEXT("skeleton"), TEXT("Skeleton path. Only assets of one, such as BlendSpace, BlendSpace1D, AimOffsetBlendSpace or AnimMontage, need it"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_AssetCreate::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Path;
	FString ClassName;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	Arguments->TryGetStringField(TEXT("asset_class"), ClassName);
	FText Reason;
	if (!FPackageName::IsValidLongPackageName(Path, false, &Reason))
	{
		return MakeErrorResult(FString::Printf(TEXT("'%s' is no asset path: %s"), *Path, *Reason.ToString()));
	}
	if (LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		return MakeErrorResult(FString::Printf(TEXT("'%s' exists already"), *Path));
	}
	UClass* Class = ClassName.StartsWith(TEXT("/")) ? LoadObject<UClass>(nullptr, *ClassName, nullptr, LOAD_NoWarn | LOAD_Quiet)
		: FindFirstObject<UClass>(*ClassName, EFindFirstObjectOptions::NativeFirst);
	if (!Class || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated) || Class->IsChildOf<AActor>() || Class->IsChildOf<UActorComponent>())
	{
		return MakeErrorResult(FString::Printf(TEXT("'%s' is no class of an asset, write it like 'BehaviorTree' or '/Script/AIModule.BehaviorTree'"), *ClassName));
	}
	UFactory* Factory = nullptr;
	for (TObjectIterator<UClass> It; It && !Factory; ++It)
	{
		if (It->IsChildOf<UFactory>() && !It->HasAnyClassFlags(CLASS_Abstract))
		{
			const UFactory* Default = It->GetDefaultObject<UFactory>();
			Factory = Default->CanCreateNew() && Default->GetSupportedClass() == Class ? NewObject<UFactory>(GetTransientPackage(), *It) : nullptr;
		}
	}
	if (UDataTableFactory* Table = Cast<UDataTableFactory>(Factory))
	{
		FString Row;
		Arguments->TryGetStringField(TEXT("row_struct"), Row);
		const UScriptStruct* Struct = Row.StartsWith(TEXT("/")) ? LoadObject<UScriptStruct>(nullptr, *Row, nullptr, LOAD_NoWarn | LOAD_Quiet)
			: FindFirstObject<UScriptStruct>(*Row, EFindFirstObjectOptions::NativeFirst);
		if (!Struct)
		{
			return MakeErrorResult(FString::Printf(TEXT("'%s' is no struct, 'row_struct' of a DataTable is written like 'GameplayTagTableRow' or '/Game/Data/S_Row'"), *Row));
		}
		Table->Struct = Struct;
	}
	const FObjectProperty* Target = Factory ? FindFProperty<FObjectProperty>(Factory->GetClass(), TEXT("TargetSkeleton")) : nullptr;
	if (Target)
	{
		FString SkeletonPath;
		Arguments->TryGetStringField(TEXT("skeleton"), SkeletonPath);
		USkeleton* Skeleton = SkeletonPath.IsEmpty() ? nullptr : LoadObject<USkeleton>(nullptr, *SkeletonPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Skeleton)
		{
			return MakeErrorResult(FString::Printf(TEXT("'%s' is no skeleton, a %s needs 'skeleton', the path of one"), *SkeletonPath, *Class->GetName()));
		}
		Target->SetObjectPropertyValue_InContainer(Factory, Skeleton);
	}
	UObject* Asset = FAssetToolsModule::GetModule().Get().CreateAsset(FPackageName::GetShortName(Path), FPackageName::GetLongPackagePath(Path), Class, Factory);
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("a %s was not made, it may need a create tool of its own"), *Class->GetName()));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("asset_path"), Path);
	return MakeSuccessResult(Data, FString::Printf(TEXT("Made %s '%s'"), *Class->GetName(), *Path));
}
