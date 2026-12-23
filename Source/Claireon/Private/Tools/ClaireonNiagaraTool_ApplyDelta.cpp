// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonNiagaraTool_ApplyDelta.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonNiagaraHelpers.h"
#include "Tools/ClaireonNiagaraScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"

FString FClaireonNiagaraTool_ApplyDelta::GetCategory() const { return TEXT("niagara"); }
FString FClaireonNiagaraTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonNiagaraTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Niagara System with 'script', short indented text. It is the text niagara_get_text shows. The whole script is checked on a copy first, an error changes nothing.");
}

TSharedPtr<FJsonObject> FClaireonNiagaraTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Niagara System asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form niagara_get_text shows, indentation is the tree. 'Emitter as Sparks' makes an empty emitter, an emitter asset name instead of 'Emitter' copies that one, '#Sparks' edits one. "
		"Under it properties ('SimTarget = GPUComputeSim'), stacks ('EmitterSpawn', 'EmitterUpdate', 'ParticleSpawn', 'ParticleUpdate'), 'EventHandler', 'SimulationStage' and renderers ('SpriteRenderer'). 'SystemSpawn' and 'SystemUpdate' are not indented. "
		"Under a stack modules by script name ('SpawnRate', 'InitializeParticle at 0'), '#id' edits one or moves it there. Under a module 'Input = value', 'Input <- User.Tint' links a parameter, 'Input <- RandomRangeFloat' is a dynamic input with its inputs below, "
		"'Input <- hlsl \"expression\"', 'Curve <- NiagaraDataInterfaceCurve' with 'Curve = 0: 1 | 1: 0 linear' below, 'del Input' brings the default back. 'SetParameters' takes 'Particles.Size:float = 1'. "
		"'User.Scale:float = 1' not indented is a user parameter. 'Enabled = false', 'del #id', '# comment'. niagara_get_text with defaults=true shows every input of a module."), true);
	S.AddBoolean(TEXT("compile"), TEXT("Wait for the compile and report its errors. Default: true"));
	S.AddBoolean(TEXT("save"), TEXT("Save, a read-only file is checked out first. Not saved when it does not compile."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonNiagaraTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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

IClaireonTool::FToolResult FClaireonNiagaraTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	UNiagaraSystem* System = ClaireonNiagaraHelpers::LoadNiagaraSystemAsset(Path, Error);
	if (!System)
	{
		return MakeErrorResult(Error);
	}

	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckNiagaraScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonNiagaraScript(FClaireonNiagaraScript::MakeCopy(System)).Run(Script, Error);
		Check.Cancel();
		if (!bOk)
		{
			return MakeErrorResult(Error + TEXT(" (nothing was changed)"));
		}
	}
	bool bFlag = false;
	if (Arguments->TryGetBoolField(TEXT("dry_run"), bFlag) && bFlag)
	{
		return MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok"));
	}

	FClaireonNiagaraScript Runner(System);
	{
		FClaireonScriptTransaction Transaction({ System });
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return MakeErrorResult(Error + Transaction.RollBack());
		}
	}
	FString Status = Runner.Report();
	bool bCompile = true;
	Arguments->TryGetBoolField(TEXT("compile"), bCompile);
	const FString Broken = bCompile ? Runner.CompileErrors() : FString();
	Status += !bCompile ? TEXT("") : Broken.IsEmpty() ? TEXT("\ncompiled") : *(TEXT("\ndoes NOT compile:\n") + Broken);
	bool bSaved = false;
	if (Arguments->TryGetBoolField(TEXT("save"), bFlag) && bFlag)
	{
		bSaved = Broken.IsEmpty() && ClaireonAssetUtils::SaveAsset(System, Error);
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + (Broken.IsEmpty() ? Error : TEXT("it does not compile")));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("compiled"), bCompile && Broken.IsEmpty());
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
