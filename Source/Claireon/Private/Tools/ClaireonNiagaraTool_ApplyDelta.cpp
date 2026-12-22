// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonNiagaraTool_ApplyDelta.h"
#include "Tools/FClaireonDeltaApplicator_Niagara.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonNiagaraEditToolBase.h"
#include "Tools/ClaireonNiagaraHelpers.h"
#include "Tools/ClaireonNiagaraScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"

FString FClaireonNiagaraTool_ApplyDelta::GetCategory() const { return TEXT("niagara"); }
FString FClaireonNiagaraTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonNiagaraTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Niagara System in one call. Best with 'script', short text that is checked on a copy first. "
				"Without it: apply an atomic batch of Niagara User-parameter edits in one transactional call. Execution "
				"order: remove -> create; any phase failure cancels the transaction so nothing lands. No "
				"disconnect/connect phases, emitters, modules and renderers only with 'script'. Counterpart "
				"to niagara_apply_spec. Pass session_id for an already open niagara session (niagara_open), "
				"or asset_path for a temporary one.");
}

TSharedPtr<FJsonObject> FClaireonNiagaraTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing niagara edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("Niagara System asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form niagara_get_text shows, indentation is the tree. 'Emitter as Sparks' makes an empty emitter, an emitter asset name instead of 'Emitter' copies that one, '#Sparks' edits one. "
		"Under it properties ('SimTarget = GPUComputeSim'), stacks ('EmitterSpawn', 'EmitterUpdate', 'ParticleSpawn', 'ParticleUpdate'), 'EventHandler', 'SimulationStage' and renderers ('SpriteRenderer'). 'SystemSpawn' and 'SystemUpdate' are not indented. "
		"Under a stack modules by script name ('SpawnRate', 'InitializeParticle at 0'), '#id' edits one or moves it there. Under a module 'Input = value', 'Input <- User.Tint' links a parameter, 'Input <- RandomRangeFloat' is a dynamic input with its inputs below, "
		"'Input <- hlsl \"expression\"', 'Curve <- NiagaraDataInterfaceCurve' with 'Curve = 0: 1 | 1: 0 linear' below, 'del Input' brings the default back. 'SetParameters' takes 'Particles.Size:float = 1'. "
		"'User.Scale:float = 1' not indented is a user parameter. 'Enabled = false', 'del #id', '# comment'. niagara_get_text with defaults=true shows every input of a module."));
	S.AddBoolean(TEXT("compile"), TEXT("With script: wait for the compile and report its errors. Default: true"));
	S.AddBoolean(TEXT("save"), TEXT("With script: save, a read-only file is checked out first. Not saved when it does not compile. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: strings or {name|id} objects. Per AR6, accepts both local-ids (resolved via id_map) and literal 'User.<Name>'."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: {id, name, type, value?, kind?}. kind defaults to 'parameter'; anything else returns the L4 emitter-stub error (F1 backlog)."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonNiagaraTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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
	FClaireonDeltaApplicator_Niagara Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply Niagara Delta (batch)"));
}

IClaireonTool::FToolResult FClaireonNiagaraTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Id;
	UNiagaraSystem* System = nullptr;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FNiagaraEditToolData* Session = ClaireonNiagaraEditToolBase::ToolData.Find(Id);
		System = Session ? Session->System.Get() : nullptr;
		Error = FString::Printf(TEXT("session_id '%s' not found"), *Id);
	}
	else
	{
		FString Path;
		Arguments->TryGetStringField(TEXT("asset_path"), Path);
		System = ClaireonNiagaraHelpers::LoadNiagaraSystemAsset(Path, Error);
	}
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
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyNiagaraScript", "[Claireon] Apply Script"));
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return MakeErrorResult(Error);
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
