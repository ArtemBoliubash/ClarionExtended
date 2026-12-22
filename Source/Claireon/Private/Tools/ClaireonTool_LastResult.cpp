// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_LastResult.h"
#include "ClaireonModule.h"
#include "ClaireonServer.h"
#include "Tools/FToolSchemaBuilder.h"

FString ClaireonTool_LastResult::GetDescription() const
{
	return TEXT("Get the reply of the last call that took over 50 seconds. Many clients stop waiting after a minute, the editor finishes "
				"the work anyway and keeps the reply, so do not repeat the call. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_LastResult::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddInteger(TEXT("back"), TEXT("0 is the last long call, 1 the one before it, 5 are kept. Default: 0"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_LastResult::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	int32 Back = 0;
	Arguments->TryGetNumberField(TEXT("back"), Back);
	const TArray<FClaireonServer::FSlowCall>& Calls = FModuleManager::GetModuleChecked<FClaireonModule>(TEXT("Claireon")).GetServer()->GetSlowCalls();
	const int32 Index = Calls.Num() - 1 - Back;
	if (!Calls.IsValidIndex(Index))
	{
		return MakeErrorResult(FString::Printf(TEXT("%d call(s) over 50 seconds since the editor started, there is no such one"), Calls.Num()));
	}
	const FClaireonServer::FSlowCall& Found = Calls[Index];
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("tool"), Found.Tool);
	Data->SetNumberField(TEXT("seconds"), Found.Seconds);
	Data->SetStringField(TEXT("finished"), Found.Finished.ToString());
	Data->SetStringField(TEXT("text"), Found.Text);
	return MakeSuccessResult(Data, FString::Printf(TEXT("%s took %d s, finished at %s"), *Found.Tool, Found.Seconds, *Found.Finished.ToString(TEXT("%H:%M:%S"))));
}
