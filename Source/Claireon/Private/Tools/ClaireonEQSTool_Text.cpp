// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonEQSTool_Text.h"
#include "Tools/ClaireonEQSScript.h"
#include "Tools/ClaireonScriptRunner.h"
#include "EnvironmentQuery/EnvQuery.h"

FString ClaireonEQSTool_GetText::GetDescription() const
{
	return TEXT("Read an EQS query as short indented text: the generators in the order they are tried, their tests under them with ids, "
				"properties that differ from the defaults. The same text is the script of eqs_apply_delta. "
				"Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonEQSTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("EQS query asset path"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonEQSTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	const FString Path = Arguments->GetStringField(TEXT("asset_path"));
	UEnvQuery* Asset = LoadObject<UEnvQuery>(nullptr, *Path);
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("[unknown-asset] no EQS query at '%s'"), *Path));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonEQSScript(Asset).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Asset->GetName()));
}

FString ClaireonEQSTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit an EQS query with a script in the form eqs_get_text prints, saves with save=true. All lines are tried on a copy first, so an error changes nothing. "
				"Lines: 'EnvQueryGenerator_SimpleGrid as grid at 0' adds a generator, 'EnvQueryTest_Distance' indented under one adds a test, "
				"'#id' opens a node, 'Name = value' under it sets a property, 'Generator = Class' replaces a generator, 'Enabled = False' turns a test off, "
				"'SearchRadius.DataBinding = AIDataProvider_QueryParams' binds a value, 'del #id' removes a node. Immediate, non-session.");
}

TSharedPtr<FJsonObject> ClaireonEQSTool_ApplyDelta::GetInputSchema() const
{
	return FClaireonScriptRunner::Schema(TEXT("EQS query asset path"), TEXT("Lines to run, as eqs_get_text prints them"));
}

IClaireonTool::FToolResult ClaireonEQSTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	const FString Path = Arguments->GetStringField(TEXT("asset_path"));
	UEnvQuery* Asset = LoadObject<UEnvQuery>(nullptr, *Path);
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("[unknown-asset] no EQS query at '%s', asset_create makes a new one"), *Path));
	}
	return FClaireonScriptRunner::Run<FClaireonEQSScript>(Asset, Arguments);
}
