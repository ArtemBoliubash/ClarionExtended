// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonNiagaraTool_GetText.h"
#include "Tools/ClaireonNiagaraHelpers.h"
#include "Tools/ClaireonNiagaraScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "NiagaraSystem.h"

FString ClaireonNiagaraTool_GetText::GetDescription() const
{
	return TEXT("Read a Niagara System as short indented text: user parameters, then every emitter with its stacks, modules, inputs and renderers, changed values only. "
				"'Input <- User.Name' is a linked parameter, 'Input <- Script' a dynamic input with its own inputs below. The same text is the script of "
				"niagara_apply_delta. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonNiagaraTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Niagara System asset path"), true);
	S.AddBoolean(TEXT("defaults"), TEXT("Also the inputs that keep the default of their module, shows what a module can take. Default: false"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonNiagaraTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Path;
	FString Error;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	UNiagaraSystem* System = ClaireonNiagaraHelpers::LoadNiagaraSystemAsset(Path, Error);
	if (!System)
	{
		return MakeErrorResult(Error);
	}
	bool bDefaults = false;
	Arguments->TryGetBoolField(TEXT("defaults"), bDefaults);
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonNiagaraScript(System).Write(bDefaults));
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *System->GetName()));
}
