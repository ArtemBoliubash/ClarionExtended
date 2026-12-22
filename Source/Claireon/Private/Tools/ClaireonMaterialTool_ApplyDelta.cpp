// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMaterialTool_ApplyDelta.h"
#include "Tools/FClaireonDeltaApplicator_Material.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "ClaireonPathResolver.h"
#include "Tools/ClaireonMaterialEditToolBase.h"
#include "Tools/ClaireonMaterialScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Editor.h"
#include "MaterialEditingLibrary.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"

FString FClaireonMaterialTool_ApplyDelta::GetCategory() const { return TEXT("material"); }
FString FClaireonMaterialTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonMaterialTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit the graph of a material or a material function in one call. Best with 'script', short text that is checked on a copy first. "
				"Without it: apply an atomic batch of UMaterial edits in one transactional call. Execution order: "
				"disconnect -> remove -> create -> connect; any phase failure cancels the transaction so "
				"nothing lands. Counterpart to material_apply_spec. Pass session_id for an open material "
				"session (material_open) or asset_path for a temporary one. UMaterial only; "
				"UMaterialInstanceConstant uses the material_instance_* tools.");
}

TSharedPtr<FJsonObject> FClaireonMaterialTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing material edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("UMaterial asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form material_get_text shows. 'Multiply as Tint' makes an expression, '#Tint' edits it, "
		"indented under it 'ConstB = 2' sets a value and 'A <- #Tex.RGB' connects an input ('A <- None' cuts it). Not indented, "
		"'BaseColor <- #Tint' connects a material output and 'BlendMode = BLEND_Masked' sets a material property. 'del #Tint', '# comment'."));
	S.AddBoolean(TEXT("compile"), TEXT("With script: wait for the shaders of a material and list errors. Default: false"));
	S.AddBoolean(TEXT("save"), TEXT("With script: save, a read-only file is checked out first. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("disconnect"), TEXT("Phase 1 entries: {from_expr_id?, from_output?, to_expr_id, to_input}. Disconnect ToInput on ToExpr."));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: expression ids (strings) or {id|name} objects."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: {id, type, x?, y?, properties?{}}. type is expression class (short or full path)."));
	S.AddObject(TEXT("connections"), TEXT("Phase 4 entries: {from, from_output?, to, to_input?} OR {from, from_output?, attribute}. Dispatch on presence of 'attribute' field."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonMaterialTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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
	FClaireonDeltaApplicator_Material Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply Material Delta (batch)"));
}

UObject* FClaireonMaterialTool_ApplyDelta::Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
	FString Id;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FMaterialEditToolData* Session = ClaireonMaterialEditToolBase::ToolData.Find(Id);
		OutError = FString::Printf(TEXT("session_id '%s' not found"), *Id);
		return Session ? Session->Material.Get() : nullptr;
	}
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	const auto Resolved = ClaireonPathResolver::Resolve(Path);
	if (!Resolved.bSuccess)
	{
		OutError = Resolved.Error;
		return nullptr;
	}
	UObject* Asset = LoadObject<UObject>(nullptr, *Resolved.ResolvedPath.Path);
	OutError = Asset ? FString::Printf(TEXT("'%s' is a %s, not a Material or a MaterialFunction"), *Path, *Asset->GetClass()->GetName()) : FString::Printf(TEXT("failed to load '%s'"), *Path);
	return Asset && (Asset->IsA<UMaterial>() || Asset->GetClass() == UMaterialFunction::StaticClass()) ? Asset : nullptr;
}

IClaireonTool::FToolResult FClaireonMaterialTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	UObject* Asset = Load(Arguments, Error);
	if (!Asset)
	{
		return MakeErrorResult(Error);
	}
	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckMaterialScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonMaterialScript(FClaireonMaterialScript::MakeCopy(Asset)).Run(Script, Error);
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
	// The editor works on its own copy and would write over the changes
	if (GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(Asset, /*bFocusIfOpen=*/false))
	{
		return MakeErrorResult(TEXT("the asset is locked by its open Material Editor window, close it first (editor_close_asset)"));
	}

	UMaterial* Material = Cast<UMaterial>(Asset);
	FClaireonMaterialScript Runner(Asset);
	bool bOk = false;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyMaterialScript", "[Claireon] Apply Script"));
		Asset->SetFlags(RF_Transactional);
		Asset->Modify();
		if (Material)
		{
			Material->GetEditorOnlyData()->SetFlags(RF_Transactional);
			Material->GetEditorOnlyData()->Modify();
			// Expressions compile the material after every value otherwise
			Material->bIsPreviewMaterial = true;
			bOk = Runner.Run(Script, Error);
			Material->bIsPreviewMaterial = false;
		}
		else
		{
			UMaterialFunction* Function = CastChecked<UMaterialFunction>(Asset);
			Function->GetEditorOnlyData()->SetFlags(RF_Transactional);
			Function->GetEditorOnlyData()->Modify();
			bOk = Runner.Run(Script, Error);
		}
		Runner.PlaceNew();
	}
	if (Material)
	{
		Material->BuildEditorParameterList();
		UMaterialEditingLibrary::RecompileMaterial(Material);
	}
	else
	{
		UMaterialEditingLibrary::UpdateMaterialFunction(CastChecked<UMaterialFunction>(Asset));
	}
	Asset->MarkPackageDirty();
	if (!bOk)
	{
		return MakeErrorResult(Error);
	}

	FString Status = Runner.Report();
	bool bCompile = false;
	bool bSave = false;
	Arguments->TryGetBoolField(TEXT("compile"), bCompile);
	Arguments->TryGetBoolField(TEXT("save"), bSave);
	FMaterialResource* Resource = bCompile && Material ? Material->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
	if (Resource)
	{
		Resource->FinishCompilation();
		Status += FString::Printf(TEXT("\ncompiled: %d error(s)"), Resource->GetCompileErrors().Num());
		for (const FString& Message : Resource->GetCompileErrors())
		{
			Status += TEXT("\n  ") + Message;
		}
	}
	else if (bCompile)
	{
		Status += TEXT("\na function has no shaders of its own, compile a material that uses it");
	}
	const bool bSaved = bSave && ClaireonAssetUtils::SaveAsset(Asset, Error);
	if (bSave)
	{
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
