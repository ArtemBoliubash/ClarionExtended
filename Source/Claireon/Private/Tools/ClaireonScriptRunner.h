// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/FToolSchemaBuilder.h"
#include "EdGraph/EdGraphNode.h"
#include "ScopedTransaction.h"

/** Runs a text script on an asset: checks it on a copy, applies it in one undo step and saves */
class FClaireonScriptRunner
{
public:
	/** ScriptType has Run(Script, Error), Finish() and Report() */
	template <typename ScriptType, typename AssetType>
	static IClaireonTool::FToolResult Run(AssetType* Asset, const TSharedPtr<FJsonObject>& Arguments)
	{
		FString Error;
		FString Script;
		Arguments->TryGetStringField(TEXT("script"), Script);
		{
			// The copy takes the errors, its undo steps are dropped
			FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckScript", "[Claireon] Check Script"));
			AssetType* Copy = DuplicateObject<AssetType>(Asset, GetTransientPackage());
			Copy->ClearFlags(RF_Public | RF_Standalone);
			// Some graph nodes take a new id when they are copied
			TArray<UObject*> Inner;
			GetObjectsWithOuter(Asset, Inner);
			for (const UObject* Object : Inner)
			{
				const UEdGraphNode* Node = Cast<UEdGraphNode>(Object);
				UEdGraphNode* Twin = Node ? FindObject<UEdGraphNode>(Copy, *Node->GetPathName(Asset)) : nullptr;
				if (Twin)
				{
					Twin->NodeGuid = Node->NodeGuid;
				}
			}
			const bool bOk = ScriptType(Copy).Run(Script, Error);
			Check.Cancel();
			if (!bOk)
			{
				return IClaireonTool::MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + TEXT(" (nothing was changed)")));
			}
		}
		bool bDryRun = false;
		if (Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun) && bDryRun)
		{
			return IClaireonTool::MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok"));
		}

		FClaireonScriptTransaction Transaction({ Asset });
		ScriptType Runner(Asset);
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return IClaireonTool::MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + Transaction.RollBack()));
		}
		Transaction.End();
		Asset->MarkPackageDirty();
		FString Status = Runner.Report();
		bool bSave = false;
		bool bSaved = false;
		if (Arguments->TryGetBoolField(TEXT("save"), bSave) && bSave)
		{
			bSaved = ClaireonAssetUtils::SaveAsset(Asset, Error);
			Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
		}
		const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("saved"), bSaved);
		return IClaireonTool::MakeSuccessResult(Data, Status);
	}

	static TSharedPtr<FJsonObject> Schema(const TCHAR* AssetText, const TCHAR* ScriptText)
	{
		FToolSchemaBuilder S;
		S.AddString(TEXT("asset_path"), AssetText, true);
		S.AddString(TEXT("script"), ScriptText, true);
		S.AddBoolean(TEXT("save"), TEXT("Save the asset, a read-only file is checked out first."));
		S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
		return S.Build();
	}
};
