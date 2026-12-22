// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonLevelSequenceTool_ApplyDelta.h"
#include "Tools/FClaireonDeltaApplicator_LevelSequence.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonLevelSequenceEditToolBase.h"
#include "Tools/ClaireonSequenceHelpers.h"
#include "Tools/ClaireonSequenceScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "LevelSequence.h"
#include "ScopedTransaction.h"

FString FClaireonLevelSequenceTool_ApplyDelta::GetCategory() const { return TEXT("level_sequence"); }
FString FClaireonLevelSequenceTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonLevelSequenceTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Level Sequence in one call. Best with 'script', short text that is checked on a copy first. "
	            "Without it: apply a batch of level_sequence removals and creations in one atomic transactional call; "
	            "counterpart to level_sequence_apply_spec. Order: remove -> create (no disconnect/connect "
	            "phases). remove_nodes entries use composite identity binding_label+track_name+row_index+"
	            "start_frame; omitted fields select the parent. Pass session_id, or asset_path to open a "
	            "temporary session.");
}

TSharedPtr<FJsonObject> FClaireonLevelSequenceTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing level_sequence edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("LevelSequence asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form level_sequence_get_text shows, indentation is the tree. 'Possessable:PointLight as Lamp' or 'Spawnable:CineCameraActor as Cam' makes a binding, "
		"'#Lamp' or '#id' edits one, under it tracks by class ('3DTransformTrack', 'FloatTrack' with 'Property = Intensity', 'EventTrack'), under a track 'Section', not indented a track of the whole sequence. "
		"Under a section: 'Range = 0..150', 'Location.X = 5' for the value without keys, 'Keys.Location.X = 0: 100 | 30: 200 linear' sets all keys, '+=' adds or replaces some, 'del Keys.Location.X[30]'. "
		"Interpolation: nothing is smooth, linear, constant, user <slope>. A channel without a name is 'Keys = 30: OpenDoor(Speed=3)', an event that does not exist is made in the director Blueprint. "
		"'0..20: 5' is a key on every frame. 'Actor = Label' binds an actor of the open level, a component is 'Possessable as ComponentName' under its actor, 'Template.X = value' is for a spawnable. 'Playback = 0..150', 'del #id', '# comment'."));
	S.AddBoolean(TEXT("save"), TEXT("With script: save, a read-only file is checked out first. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: composite-id refs {binding_label, track_name?, row_index?, start_frame?}. Sorted DEEPEST-FIRST before applying (M4)."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: {kind: \"binding\", id, label, object_class}."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonLevelSequenceTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	if (Arguments->TryGetStringField(TEXT("script"), Script) && !Script.IsEmpty())
	{
		FToolResult Result = RunScript(Arguments, Script);
		if (Result.bIsError)
		{
			Result.ErrorMessage = ClaireonTool_ApplyBlueprintDelta::WithCode(Result.ErrorMessage);
		}
		return Result;
	}
	FClaireonDeltaApplicator_LevelSequence Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply LevelSequence Delta (batch)"));
}

IClaireonTool::FToolResult FClaireonLevelSequenceTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Id;
	ULevelSequence* Sequence = nullptr;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FSequenceEditToolData* Session = ClaireonLevelSequenceEditToolBase::ToolData.Find(Id);
		Sequence = Session ? Session->Sequence.Get() : nullptr;
		Error = FString::Printf(TEXT("session_id '%s' not found"), *Id);
	}
	else
	{
		FString Path;
		Arguments->TryGetStringField(TEXT("asset_path"), Path);
		Sequence = FClaireonSequenceHelpers::LoadLevelSequenceAsset(Path, Error);
	}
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
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplySequenceScript", "[Claireon] Apply Script"));
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return MakeErrorResult(Error);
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
