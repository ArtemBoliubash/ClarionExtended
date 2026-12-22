// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonLevelSequenceTool_GetText.h"
#include "Tools/ClaireonSequenceHelpers.h"
#include "Tools/ClaireonSequenceScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "LevelSequence.h"

FString ClaireonLevelSequenceTool_GetText::GetDescription() const
{
	return TEXT("Read a Level Sequence as short indented text: playback range, then every binding with its tracks, sections and keys, changed values only. "
				"Keys are 'Keys.Location.X = 0: 100 | 30: 200 linear', frames of the display rate. The same text is the script of "
				"level_sequence_apply_delta. The events are in the director Blueprint, bp_get_graph reads it at the same asset path. "
				"Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonLevelSequenceTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Level Sequence asset path"), true);
	S.AddInteger(TEXT("max_keys"), TEXT("A channel with more keys is only counted, 0 shows all. Default: 40"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonLevelSequenceTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Path;
	FString Error;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	ULevelSequence* Sequence = FClaireonSequenceHelpers::LoadLevelSequenceAsset(Path, Error);
	if (!Sequence || !Sequence->GetMovieScene())
	{
		return MakeErrorResult(Error.IsEmpty() ? TEXT("the sequence is empty") : Error);
	}
	int32 MaxKeys = 40;
	Arguments->TryGetNumberField(TEXT("max_keys"), MaxKeys);
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonSequenceScript(Sequence).Write(MaxKeys));
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Sequence->GetName()));
}
