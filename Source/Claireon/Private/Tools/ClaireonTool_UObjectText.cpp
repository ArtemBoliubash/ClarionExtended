// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_UObjectText.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonCameraText.h"
#include "Tools/ClaireonChooserText.h"
#include "Tools/ClaireonCurveText.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonSkeletonText.h"
#include "Tools/ClaireonTableText.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "BehaviorTree/BlackboardData.h"
#include "Chooser.h"
#include "Curves/CurveBase.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/CurveTable.h"
#include "Editor.h"
#include "Internationalization/StringTable.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "Sound/SoundClass.h"

FString ClaireonTool_UObjectGetText::GetDescription() const
{
	return TEXT("Read a Data Asset or another asset without a graph (Blackboard, Input Action, Input Mapping Context, Sound Class, "
				"Sound Mix, attenuation, concurrency, Blend Space, Proxy Table) as 'Name = value' lines, only what differs from the "
				"class defaults. A Data Table prints as 'row Name' blocks, a String Table as 'Key = \"text\"' lines, "
				"a curve or Curve Table as 'Keys.Name = time: value linear | time: value', a Chooser Table as 'column', 'row' and 'fallback' blocks, "
				"a Skeleton as 'socket', 'virtual bone', 'curve', 'notify', 'slot', 'profile' and 'retarget' lines, "
				"a Camera Rig as 'RootNode.Children[0] = BoomArmCameraNode' and 'param' lines. "
				"The same lines are the script of uobject_apply_script. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_UObjectGetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Asset path"), true);
	S.AddString(TEXT("filter"), TEXT("Tables and Skeletons: only rows, strings, curves or lines with this text. 'bone' lists the bones of a Skeleton"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_UObjectGetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	const FString Path = Arguments->GetStringField(TEXT("asset_path"));
	const UObject* Asset = LoadObject<UObject>(nullptr, *Path);
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("[unknown-asset] failed to load '%s'"), *Path));
	}
	FString Filter;
	Arguments->TryGetStringField(TEXT("filter"), Filter);
	const UChooserTable* Chooser = Cast<UChooserTable>(Asset);
	const USkeleton* Skeleton = Cast<USkeleton>(Asset);
	FString Text = FClaireonTableText::IsTable(Asset) ? FClaireonTableText::Write(Asset, Filter)
		: Chooser ? FClaireonChooserText::Write(Chooser, Filter)
		: Skeleton ? FClaireonSkeletonText::Write(Skeleton, Filter)
		: FClaireonPropertyText::Write(Asset, FString());
	Text += FClaireonCameraText::IsCamera(Asset) ? FClaireonCameraText::WriteParameters(Asset) : FString();
	Text += FClaireonCurveText::HasCurves(Asset) ? FClaireonCurveText::Write(Asset, Filter) : FString();
	const UBlackboardData* Blackboard = Cast<UBlackboardData>(Asset);
	for (const FBlackboardEntry& Key : Blackboard ? Blackboard->ParentKeys : TArray<FBlackboardEntry>())
	{
		Text += FString::Printf(TEXT("# from the parent: %s, %s\n"), *Key.EntryName.ToString(), *GetNameSafe(Key.KeyType ? Key.KeyType->GetClass() : nullptr));
	}
	const USoundClass* SoundClass = Cast<USoundClass>(Asset);
	if (SoundClass && SoundClass->ParentClass)
	{
		Text += FString::Printf(TEXT("# child of %s\n"), *SoundClass->ParentClass->GetPathName());
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("class"), Asset->GetClass()->GetPathName());
	Data->SetStringField(TEXT("text"), Text);
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Asset->GetName()));
}

FString ClaireonTool_UObjectApplyScript::GetDescription() const
{
	return TEXT("Set many properties of a Data Asset or another asset without a graph in one call. Script lines: "
				"'Name = value', 'Struct.Member = value', 'Items[2].Name = value' (one past the end adds an element), 'Items[2].Object = Class', 'Items += value', 'del Items[2]', 'move Items[2] to 0', '# comment'. "
				"Data Table: 'row Name' adds or opens a row for the lines below it, 'del row Name'. String Table: 'Key = \"text\"', 'del Key'. "
				"Curves: 'Keys.X = 0: 1 | 2: 5 linear', 'Keys.X += 3: 4', 'del Keys.X[3]', without '.X' when there is one curve. "
				"Chooser: 'column Speed = FloatRange <- Movement.Speed', 'row = /Game/Anim' and below it 'Speed = 0..100', 'row 2 at 0', 'del row 3', 'table Name' for a nested one. "
				"Skeleton: 'socket Name = bone' and below it 'RelativeLocation = (X=1,Y=0,Z=0)', 'virtual bone VB a = source -> target', "
				"'curve Name = morph, material, lod 2, bone jaw', 'notify Name', 'slot Name = Group', 'retarget pelvis = Skeleton children', "
				"'profile Name = WeightFactor' and below it 'spine_01 = 0.5 children', 'rename socket A = B', 'del curve Name'. "
				"Camera Rig: 'RootNode = ArrayCameraNode', 'RootNode.Children += OffsetCameraNode', 'param Name = RootNode.Children[0].Property'. "
				"An 'asset /Game/A /Game/B' line gives the lines below it to those assets. All lines are tried on copies first, "
				"so an error changes nothing. uobject_get_text reads the same form. Immediate, non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_UObjectApplyScript::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("script"), TEXT("Lines to run"), true);
	S.AddString(TEXT("asset_path"), TEXT("Asset of the lines above the first 'asset' line"));
	S.AddBoolean(TEXT("save"), TEXT("Save the assets, read-only files are checked out first. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check the script. Default: false"));
	return S.Build();
}

bool ClaireonTool_UObjectApplyScript::Parse(const FString& AssetPath, const FString& Script, TArray<FPart>& OutParts, FString& OutError)
{
	const auto AddPart = [&OutParts, &OutError](const FString& Path)
	{
		FPart Part;
		Part.Asset = LoadObject<UObject>(nullptr, *Path);
		if (!Part.Asset)
		{
			OutError = FString::Printf(TEXT("failed to load '%s'"), *Path);
			return false;
		}
		if (Part.Asset->IsA<UBlueprint>())
		{
			OutError = FString::Printf(TEXT("'%s' is a Blueprint, use 'default Name = value' lines of bp_apply_delta"), *Path);
			return false;
		}
		OutParts.Add(MoveTemp(Part));
		return true;
	};
	if (!AssetPath.IsEmpty() && !AddPart(AssetPath))
	{
		return false;
	}
	// The lines go to every part from this one on
	int32 First = 0;
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FString Line = FClaireonPropertyText::CleanLine(Lines[Index]).TrimStart();
		if (Line.IsEmpty())
		{
			continue;
		}
		if (Line.StartsWith(TEXT("asset /")))
		{
			First = OutParts.Num();
			TArray<FString> Paths;
			Line.Mid(6).Replace(TEXT(","), TEXT(" ")).ParseIntoArrayWS(Paths);
			for (const FString& Path : Paths)
			{
				if (!AddPart(Path))
				{
					OutError = FString::Printf(TEXT("script line %d: %s"), Index + 1, *OutError);
					return false;
				}
			}
			continue;
		}
		bool bTable = false;
		for (int32 Part = First; Part < OutParts.Num(); ++Part)
		{
			bTable |= FClaireonTableText::IsTable(OutParts[Part].Asset) || OutParts[Part].Asset->IsA<UChooserTable>() || OutParts[Part].Asset->IsA<USkeleton>();
		}
		if (!bTable && !Line.StartsWith(TEXT("del ")) && !Line.StartsWith(TEXT("move ")) && !FClaireonPropertyText::IsAssignment(Line))
		{
			OutError = FString::Printf(TEXT("script line %d: '%s' is not 'Name = value', 'Items += value' or 'del Items[2]'"), Index + 1, *Line);
			return false;
		}
		if (OutParts.IsEmpty())
		{
			OutError = FString::Printf(TEXT("script line %d: no asset yet, pass asset_path or start with an 'asset /Game/...' line"), Index + 1);
			return false;
		}
		for (int32 Part = First; Part < OutParts.Num(); ++Part)
		{
			OutParts[Part].Lines.Emplace(Index + 1, Line);
		}
	}
	return true;
}

bool ClaireonTool_UObjectApplyScript::CheckSamples(UBlendSpace* BlendSpace, FString& OutError)
{
	const TArray<FBlendSample> Before = BlendSpace->GetBlendSamples();
	for (int32 Index = 0; Index < Before.Num(); ++Index)
	{
		const UAnimSequence* Animation = Before[Index].Animation;
		if (Animation && !BlendSpace->GetSkeleton()->IsCompatibleForEditor(Animation->GetSkeleton()))
		{
			OutError = FString::Printf(TEXT("SampleData[%d]: %s is of another skeleton"), Index, *Animation->GetName());
			return false;
		}
	}
	BlendSpace->ValidateSampleData();
	BlendSpace->ResampleData();
	if (BlendSpace->GetBlendSamples().Num() != Before.Num())
	{
		OutError = TEXT("SampleData has two samples at one place");
		return false;
	}
	return true;
}

bool ClaireonTool_UObjectApplyScript::RunLines(UObject* Object, const FPart& Part, const bool bCheckOnly, FString& OutError)
{
	if (FClaireonTableText::IsTable(Object))
	{
		return FClaireonTableText::Run(Object, Part.Lines, bCheckOnly, OutError);
	}
	if (UChooserTable* Chooser = Cast<UChooserTable>(Object))
	{
		return FClaireonChooserText::Run(Chooser, Part.Lines, OutError);
	}
	if (USkeleton* Skeleton = Cast<USkeleton>(Object))
	{
		return FClaireonSkeletonText::Run(Skeleton, Part.Lines, OutError);
	}
	const bool bCamera = FClaireonCameraText::IsCamera(Object);
	const TMap<UObject*, FString> Nodes = bCamera ? FClaireonCameraText::Collect(Object) : TMap<UObject*, FString>();
	USoundClass* SoundClass = Cast<USoundClass>(Object);
	UBlendSpace* BlendSpace = Cast<UBlendSpace>(Object);
	const bool bCurves = FClaireonCurveText::HasCurves(Object);
	for (const TPair<int32, FString>& Line : Part.Lines)
	{
		// A copy of a Sound Class that hears of a change would take the real children
		const bool bOk = bCurves && FClaireonCurveText::IsCurveLine(Line.Value) ? FClaireonCurveText::Run(Object, Line.Value, OutError)
			: bCamera && FClaireonCameraText::IsParameterLine(Line.Value) ? FClaireonCameraText::RunParameterLine(Object, Line.Value, OutError)
			: FClaireonPropertyText::Apply(Object, Line.Value, OutError, !SoundClass || !bCheckOnly);
		if (!bOk)
		{
			OutError = FString::Printf(TEXT("script line %d: %s: %s"), Line.Key, *Part.Asset->GetName(), *OutError);
			return false;
		}
	}
	if (bCurves)
	{
		Object->PostEditChange();
		if (const UCurveTable* Table = Cast<UCurveTable>(Object))
		{
			const_cast<UCurveTable*>(Table)->OnCurveTableChanged().Broadcast();
		}
	}
	if (bCamera)
	{
		FClaireonCameraText::UpdateGraphs(Object, Nodes);
	}
	if (BlendSpace && !CheckSamples(BlendSpace, OutError))
	{
		OutError = Part.Asset->GetName() + TEXT(": ") + OutError;
		return false;
	}
	for (USoundClass* Child : SoundClass && !bCheckOnly ? SoundClass->ChildClasses : TArray<TObjectPtr<USoundClass>>())
	{
		// The engine does it for one child per change
		if (Child && Child->ParentClass != SoundClass)
		{
			Child->SetParentClass(SoundClass);
		}
	}
	if (UBlackboardData* Blackboard = Cast<UBlackboardData>(Object))
	{
		Blackboard->UpdateParentKeys();
		Blackboard->UpdateKeyIDs();
		TSet<FName> Names;
		for (const UBlackboardData* From = Blackboard; From; From = From->Parent)
		{
			for (const FBlackboardEntry& Key : From->Keys)
			{
				bool bTaken = false;
				Names.Add(Key.EntryName, &bTaken);
				if (bTaken || Key.EntryName.IsNone() || !Key.KeyType)
				{
					OutError = FString::Printf(TEXT("key '%s' of %s %s"), *Key.EntryName.ToString(), *Part.Asset->GetName(), bTaken ? TEXT("is there twice, a parent can have it too") : TEXT("needs EntryName and KeyType"));
					return false;
				}
			}
		}
	}
	return true;
}

IClaireonTool::FToolResult ClaireonTool_UObjectApplyScript::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString AssetPath;
	FString Script;
	bool bSave = false;
	bool bDryRun = false;
	Arguments->TryGetStringField(TEXT("asset_path"), AssetPath);
	Arguments->TryGetStringField(TEXT("script"), Script);
	Arguments->TryGetBoolField(TEXT("save"), bSave);
	Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun);

	FString Error;
	TArray<FPart> Parts;
	if (!Parse(AssetPath, Script, Parts, Error))
	{
		return MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error));
	}

	// A second part of the same asset can need what the first one makes, so copies are kept
	TMap<UObject*, UObject*> Copies;
	int32 Count = 0;
	{
		// The engine starts undo steps in some calls, those of the copies go away with this one
		const TUniquePtr<FScopedTransaction> Check = GEditor->IsTransactionActive() ? nullptr : MakeUnique<FScopedTransaction>(NSLOCTEXT("Claireon", "CheckScript", "[Claireon] Check Script"));
		ON_SCOPE_EXIT
		{
			if (Check)
			{
				Check->Cancel();
			}
		};
		for (const FPart& Part : Parts)
		{
			UObject*& Copy = Copies.FindOrAdd(Part.Asset);
			if (!Copy)
			{
				// A String Table checks its lines without a copy
				Copy = Part.Asset;
				if (!Part.Asset->IsA<UStringTable>())
				{
					// The copy leaves no undo steps and goes away with the next garbage collection
					Copy = DuplicateObject<UObject>(Part.Asset, GetTransientPackage());
					Copy->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
				}
			}
			if (!RunLines(Copy, Part, true, Error))
			{
				return MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + TEXT(" (no asset was changed)")));
			}
			Count += Part.Lines.Num();
		}
	}
	FString Status = FString::Printf(TEXT("%d value(s) in %d asset(s)"), Count, Copies.Num());
	if (bDryRun)
	{
		return MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok: ") + Status);
	}

	{
		// Proxy tables build their runtime data when it ends, before the save
		TArray<UObject*> Assets;
		Copies.GetKeys(Assets);
		FClaireonScriptTransaction Transaction(Assets);
		for (const FPart& Part : Parts)
		{
			if (!RunLines(Part.Asset, Part, false, Error))
			{
				return MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + Transaction.RollBack()));
			}
			Part.Asset->MarkPackageDirty();
		}
		for (const TPair<UObject*, UObject*>& Pair : Copies)
		{
			Status += FClaireonCameraText::IsCamera(Pair.Key) ? FClaireonCameraText::Build(Pair.Key) : FString();
		}
	}
	Status = TEXT("set ") + Status;
	bool bSaved = bSave;
	for (const TPair<UObject*, UObject*>& Pair : Copies)
	{
		if (Pair.Key->IsA<UChooserTable>() || Pair.Key->IsA<UBlendSpace>() || Pair.Key->IsA<USkeleton>() || FClaireonCameraText::IsCamera(Pair.Key) || FClaireonCurveText::HasCurves(Pair.Key))
		{
			// Their editors do not see changes made from outside
			ClaireonAssetUtils::RefreshAssetEditorIfOpen(Pair.Key);
		}
		if (bSave && !ClaireonAssetUtils::SaveAsset(Pair.Key, Error))
		{
			bSaved = false;
			Status += FString::Printf(TEXT(", %s NOT saved: %s"), *Pair.Key->GetName(), *Error);
		}
	}
	Status += bSaved ? TEXT(", saved") : TEXT("");
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
