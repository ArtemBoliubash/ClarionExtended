// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_LandscapeText.h"
#include "Tools/ClaireonLandscapeText.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeInfo.h"
#include "ScopedTransaction.h"

FString ClaireonTool_LandscapeGetText::GetDescription() const
{
	return TEXT("Read a landscape of the open level: size and world bounds, edit layers, paint layers, changed properties, and splines as 'point 0 = (X=1,Y=2,Z=3)' and 'segment 0 = 0 -> 1' "
				"with their properties below. The lines are a script of landscape_apply_script. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_LandscapeGetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("landscape"), TEXT("Label of the landscape, not needed when the level has one"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_LandscapeGetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Name;
	FString Error;
	Arguments->TryGetStringField(TEXT("landscape"), Name);
	ULandscapeInfo* Info = FClaireonLandscapeText::Find(GEditor->GetEditorWorldContext().World(), Name, Error);
	if (!Info || !Info->LandscapeActor.IsValid())
	{
		return MakeErrorResult(Info ? TEXT("the main landscape actor is not loaded") : Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonLandscapeText::Write(Info));
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Info->LandscapeActor->GetActorLabel()));
}

FString ClaireonTool_LandscapeApplyScript::GetDescription() const
{
	return TEXT("Make, sculpt and paint a landscape of the open level and lay its splines in one call. All places, radii and heights are in world units. Script lines: "
				"'create Name size 505 at (0, 0, 0) scale (100, 100, 100)' ('at' is the middle, 'section 63x1' and 'from \"C:/Height.png\"' can follow), "
				"'raise (X, Y) radius 500 by 200', 'lower ...', 'flatten (X, Y) radius 500 to 300' (without 'to' the height in the middle), 'smooth (X, Y) radius 500', "
				"'paint Grass (X, Y) radius 500', 'erase Grass ...', 'hole (X, Y) radius 300', 'fill ...'. 'all' in place of '(X, Y) radius 500' is the whole landscape, "
				"'falloff 0.5' is the soft part of the radius, 'strength 0.5' does half. "
				"'import height \"C:/File.png\"', 'import Grass \"C:/File.png\"', 'layer Grass = /Game/Grass_LayerInfo' (made when missing), "
				"'edit layer Name' (made when missing, the lines below it work in it, '= splines' for one that takes splines in by itself), "
				"'point 0 = (X, Y)' or '(X, Y, Z)', 'segment 0 = 0 -> 1', indented 'Name = value' lines below them, 'apply splines', 'del point 2', 'del segment 0', 'del layer Grass', 'del edit layer Name', "
				"'LandscapeMaterial = /Game/M_Ground'. An error takes all of it back. landscape_get_text reads the state. Immediate, non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_LandscapeApplyScript::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("script"), TEXT("Lines to run"), true);
	S.AddString(TEXT("landscape"), TEXT("Label of the landscape, not needed when the level has one or the script starts with 'create'"));
	S.AddBoolean(TEXT("save"), TEXT("Save the level, or the actor files of a partitioned one, and new layer infos. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("Run the script and take it back. Default: false"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_LandscapeApplyScript::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Name;
	FString Script;
	bool bSave = false;
	bool bDryRun = false;
	Arguments->TryGetStringField(TEXT("landscape"), Name);
	Arguments->TryGetStringField(TEXT("script"), Script);
	Arguments->TryGetBoolField(TEXT("save"), bSave);
	Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun);

	UWorld* World = GEditor->GetEditorWorldContext().World();
	FString Error;
	ULandscapeInfo* Info = Script.TrimStart().StartsWith(TEXT("create")) ? nullptr : FClaireonLandscapeText::Find(World, Name, Error);
	if (!Error.IsEmpty() || GEditor->IsTransactionActive())
	{
		return MakeErrorResult(Error.IsEmpty() ? TEXT("[busy] another edit is open, a script could not be taken back") : Error);
	}

	TSet<UPackage*> Clean;
	const auto AddClean = [&Clean](UPackage* Package)
	{
		if (!Package->IsDirty())
		{
			Clean.Add(Package);
		}
	};
	AddClean(World->GetPackage());
	if (Info)
	{
		Info->ForEachLandscapeProxy([&AddClean](ALandscapeProxy* Proxy)
		{
			AddClean(Proxy->GetPackage());
			return true;
		});
	}

	FClaireonLandscapeText Runner(World, Info);
	bool bOk = false;
	const FGuid Before = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "LandscapeScript", "[Claireon] Landscape Script"));
		bOk = Runner.Run(Script, Error);
	}
	if (!bOk || bDryRun)
	{
		// A script that changed nothing leaves no undo step
		if (GEditor->Trans->GetUndoContext(false).TransactionId != Before)
		{
			GEditor->UndoTransaction(false);
		}
		Runner.Discard();
		for (UPackage* Package : Clean)
		{
			Package->SetDirtyFlag(false);
		}
		return bOk ? MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok") + Runner.GetNotes()) : MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + TEXT(" (nothing was changed)")));
	}
	FString Status = FString::Printf(TEXT("changed %s%s"), *Runner.GetInfo()->LandscapeActor->GetActorLabel(), *Runner.GetNotes());
	const bool bSaved = bSave && Runner.Save(Error);
	Status += bSaved ? TEXT(", saved") : bSave ? TEXT(", NOT saved: ") + Error : FString();
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
