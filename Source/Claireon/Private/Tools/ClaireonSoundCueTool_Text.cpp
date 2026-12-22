// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonSoundCueTool_Text.h"
#include "Tools/ClaireonSoundCueScript.h"
#include "Tools/ClaireonScriptRunner.h"
#include "Sound/SoundCue.h"

FString ClaireonSoundCueTool_GetText::GetDescription() const
{
	return TEXT("Read a Sound Cue as short indented text: its own values, then the nodes from 'Output' to the wave players with ids, inputs in order, "
				"'at 2' for an input after an empty one, 'Input[1] <- #id' for a node that is written above. "
				"The same text is the script of soundcue_apply_delta. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonSoundCueTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Sound Cue asset path"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonSoundCueTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	const FString Path = Arguments->GetStringField(TEXT("asset_path"));
	USoundCue* Asset = LoadObject<USoundCue>(nullptr, *Path);
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("[unknown-asset] no Sound Cue at '%s'"), *Path));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonSoundCueScript(Asset).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Asset->GetName()));
}

FString ClaireonSoundCueTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Sound Cue with a script in the form soundcue_get_text prints, saves with save=true. All lines are tried on a copy first, so an error changes nothing. "
				"Lines: 'SoundNodeRandom as rnd at 0' adds a node into an input of the node above it, under 'Output' it becomes the output, '#id' opens a node "
				"or moves it under another one, 'Name = value' sets a property (of the cue when not indented), 'Input[1] <- #id' plays a node twice, "
				"'Input[1] <- None' cuts it, 'del #id' removes a node. New nodes are placed on their own. Immediate, non-session.");
}

TSharedPtr<FJsonObject> ClaireonSoundCueTool_ApplyDelta::GetInputSchema() const
{
	return FClaireonScriptRunner::Schema(TEXT("Sound Cue asset path"), TEXT("Lines to run, as soundcue_get_text prints them"));
}

IClaireonTool::FToolResult ClaireonSoundCueTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	const FString Path = Arguments->GetStringField(TEXT("asset_path"));
	USoundCue* Asset = LoadObject<USoundCue>(nullptr, *Path);
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("[unknown-asset] no Sound Cue at '%s', asset_create makes a new one"), *Path));
	}
	return FClaireonScriptRunner::Run<FClaireonSoundCueScript>(Asset, Arguments);
}
