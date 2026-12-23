// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonLevelSequenceTool_ApplyDelta.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "MovieScene.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonSequenceHelpers.h"
#include "Tools/ClaireonSequenceScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "LevelSequence.h"
#include "ScopedTransaction.h"

FString FClaireonLevelSequenceTool_ApplyDelta::GetCategory() const { return TEXT("level_sequence"); }
FString FClaireonLevelSequenceTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonLevelSequenceTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Level Sequence with 'script', short indented text. It is the text level_sequence_get_text shows. The whole script is checked on a copy first, an error changes nothing.");
}

TSharedPtr<FJsonObject> FClaireonLevelSequenceTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("LevelSequence asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form level_sequence_get_text shows, indentation is the tree. 'Possessable:PointLight as Lamp' or 'Spawnable:CineCameraActor as Cam' makes a binding, "
		"'#Lamp' or '#id' edits one, under it tracks by class ('3DTransformTrack', 'FloatTrack' with 'Property = Intensity', 'EventTrack'), under a track 'Section', not indented a track of the whole sequence. "
		"Under a section: 'Range = 0..150', 'Location.X = 5' for the value without keys, 'Keys.Location.X = 0: 100 | 30: 200 linear' sets all keys, '+=' adds or replaces some, 'del Keys.Location.X[30]'. "
		"Interpolation: nothing is smooth, linear, constant, user <slope>. A channel without a name is 'Keys = 30: OpenDoor(Speed=3)', an event that does not exist is made in the director Blueprint. "
		"'0..20: 5' is a key on every frame. 'Actor = Label' binds an actor of the open level, a component is 'Possessable as ComponentName' under its actor, 'Template.X = value' is for a spawnable. 'Folder = Lights/Key' under a binding or a track puts it into a folder. 'Playback = 0..150', 'Marks = 30: \"Door\" | 60', 'del #id', '# comment'."), true);
	S.AddBoolean(TEXT("save"), TEXT("Save, a read-only file is checked out first."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonLevelSequenceTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	Arguments->TryGetStringField(TEXT("script"), Script);
	FToolResult Result = RunScript(Arguments, Script);
	if (Result.bIsError)
	{
		Result.ErrorMessage = ClaireonTool_ApplyBlueprintDelta::WithCode(Result.ErrorMessage);
	}
	return Result;
}

IClaireonTool::FToolResult FClaireonLevelSequenceTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	ULevelSequence* Sequence = FClaireonSequenceHelpers::LoadLevelSequenceAsset(Path, Error);
	if (!Sequence || !Sequence->GetMovieScene())
	{
		return MakeErrorResult(Error);
	}

	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckSequenceScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonSequenceScript(FClaireonSequenceScript::MakeCopy(Sequence), Sequence).Run(Script, Error);
		Check.Cancel();
		if (!bOk)
		{
			return MakeErrorResult(Error + TEXT(" (nothing was changed)"));
		}
	}
	bool bDryRun = false;
	if (Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun) && bDryRun)
	{
		return MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok"));
	}

	FClaireonSequenceScript Runner(Sequence);
	{
		FClaireonScriptTransaction Transaction({ Sequence, Sequence->GetMovieScene() });
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return MakeErrorResult(Error + Transaction.RollBack());
		}
	}
	FString Status = Runner.Report();
	bool bSave = false;
	bool bSaved = false;
	if (Arguments->TryGetBoolField(TEXT("save"), bSave) && bSave)
	{
		bSaved = ClaireonAssetUtils::SaveAsset(Sequence, Error);
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
